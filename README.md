![PoternX Snow 1.3 desktop](https://github.com/wetpunt/PoternX/releases/download/Snow-1.3/Banner1.3.png)

# PoternX — Snow 1.3

**Open Source:** PoternX is released under the [MIT License](LICENSE).

**PotLoader** — a two-stage BIOS bootloader
**PoternX Kernel** — an x86-64 long-mode kernel, written from scratch in
freestanding C and NASM

No GRUB, no Limine, no libc, no external dependencies. The bootloader is compiled
into a raw disk image, loads the kernel off the disk with ATA PIO, builds its own
page tables, enters 64-bit long mode and hands control to the kernel.

```
PotLoader (MBR)  ->  PotLoader stage2  ->  PoternX Kernel (long mode)  ->  shell
                                          display: VBE framebuffer or VirtIO-GPU
```

## Status

| Feature | State |
|---|---|
| BIOS boot sector + stage 2 | working |
| E820 memory map | working (7 entries in QEMU) |
| A20 gate, protected mode, long mode | working |
| Identity map of the first 1 GiB (2 MiB pages) | working |
| VBE linear framebuffer + graphics text console | working (1280x1024x32 in QEMU) |
| VirtIO-GPU 2D display (virtio 1.0 PCI) | working (1600x900x32 in QEMU) |
| Graphical desktop (teal palette) | working on both display backends |
| RAM userfs v3 + disk snapshot | working (`savefs` commit, `loadfs` undo, autosave, v2 migration) |
| VirtIO-Net (user-mode, poll-only) | working (`net`, `arp`, `ping`, `dns`) |
| Embedded Noto Sans 10x16 in graphics mode | working (BIOS 8x16 fallback) |
| Window / launcher animations | working on virtio-gpu (VBE stays immediate) |
| VGA text fallback when neither is available | working |
| VGA text + COM1 console, `kprintf` | working |
| GDT + TSS, IDT, 32 exception stubs | working |
| ELF64 userland (static Linux ABI) | working (`runelf hello/info/heap/writefile/cat/ls/stat/rm/dir/abi/proc`, 50+ syscalls) |
| PIC remap, PIT 100 Hz, PS/2 keyboard | working |
| Physical page allocator (bitmap) | working |
| Kernel heap (`kmalloc`/`kfree`/`krealloc`) | working |
| CPUID, CMOS RTC, panic screen | working |
| Interactive shell | working |
| Self-tests | 9 passed, 0 failed |

## Snow 1.3 — what's new

- **Open Source (MIT).** The whole source tree is now published under the MIT
  License instead of the previous restrictive terms.
- **Real process model.** `fork(57)`, `execve(59)`, `wait4(61)` and `pipe(22)`
  work with per-process 2 MiB address windows, per-process fd/socket tables and
  refcounted open-file descriptions. Blocking syscalls are restart-safe
  (they re-run from `return_rip - 2`), and since batch 10 the PIT timer
  also preempts ring-3 execution round-robin (10 ms slices).
- **ABI batch 3.** `mmap`, `munmap`, `mprotect`, `poll`, `select`, `dup`,
  `dup2`, uid/gid/ppid/tid stubs, `arch_prctl`, `set_tid_address`,
  `set_robust_list` and `rseq`.
- **ABI batch 4 (main, after 1.3).** `fcntl` with `F_DUPFD`/`F_DUPFD_CLOEXEC`,
  `F_GETFD`/`F_SETFD`, `F_GETFL`/`F_SETFL`; close-on-exec descriptors
  (`O_CLOEXEC`, `SOCK_CLOEXEC`) closed by a successful `execve`; `readv`,
  `writev`, `pread64`, `pwrite64` and `pipe2`; sockets live in a shared pool
  and are inherited across `fork` and shared by `dup`/`dup2`; `O_APPEND`
  seeks to EOF on every write.
- **ABI batch 5 (main, after 1.3).** TCP servers: `bind`, `listen`, `accept`
  and `accept4` complete a real handshake with a host peer (the offline
  regression connects from the host over TAP and gets a reply) and answer
  ARP requests while waiting. `SOCK_NONBLOCK`/`O_NONBLOCK` are honored on
  sockets (`recv` and `accept` return `-EAGAIN` instead of blocking,
  `MSG_DONTWAIT` works per call; a non-blocking `connect` still completes
  its handshake inline). `setsockopt`/`getsockopt` cover `SO_REUSEADDR`,
  `SO_RCVTIMEO`/`SO_SNDTIMEO`, `SO_RCVBUF`/`SO_SNDBUF`, `SO_TYPE`,
  `SO_ERROR` and `TCP_NODELAY`.
- **ABI batch 6 (main, after 1.3).** File-backed `mmap` for regular userfs
  files (`MAP_PRIVATE` snapshot copy-in, `MAP_SHARED` flushed back on
  `munmap`/`execve`/exit) and vector I/O on pipes: `readv`/`writev` never
  block after making progress, so a restarted syscall cannot re-read or
  re-write earlier segments (small writes stay all-or-block).
- **userfs v3 (main, after 1.3).** Files grow to 4 KiB each and snapshot
  slots to 288 sectors (144 KiB) at LBA 4096/4384 with the commit header at
  LBA 4672. A legacy v2 snapshot (128-sector slots, 1 KiB files) is still
  found at boot and migrated to the new format on the next save; the
  regression stamps a v2 fixture into the image to prove it.
- **ABI batch 8 (main, after 1.3).** Minimal signals: `rt_sigaction`,
  `rt_sigprocmask`, `rt_sigreturn`, `kill` and `tgkill`. Caught signals run
  their handler on a frame built on the user stack and return through the
  `SA_RESTORER` trampoline; delivery happens on syscall boundaries only,
  a signal that wakes a blocked syscall aborts it with `-EINTR`, writes to
  a readerless pipe raise `SIGPIPE`, and death by signal is reported in the
  low 7 bits of the `wait4` status. There is no job control
  (`SIGSTOP`/`SIGTSTP` are dropped) and no process groups (`kill(pid 0)`
  means self).
- **Copy-on-write fork (main, after 1.3).** The user window is mapped with
  4 KiB pages: `fork` shares the parent's frames read-only and the first
  write to a shared page faults in a private copy (`CR0.WP` makes kernel
  `copy_to_user` writes take the same path). Unresolvable ring-3 faults
  kill the process with `SIGSEGV` instead of panicking the kernel.
- **Preemptible scheduler (main, after 1.3).** The PIT timer preempts
  ring-3 execution on a 10 ms round-robin slice by swapping the interrupt
  frame; syscalls are never interrupted mid-flight, so restartable
  blocking syscalls keep working unchanged.
- **ACPI poweroff (main, after 1.3).** The kernel scans for the RSDP (EBDA
  and the BIOS window), walks RSDT/XSDT to the FADT and takes the PM1
  control blocks plus the `\_S5` sleep types from the DSDT, so `poweroff`
  performs a real S5 transition on hardware; `reboot` uses the FADT reset
  register when present. QEMU port writes and `isa-debug-exit` remain as
  fallbacks.
- **AHCI driver (main, after 1.3).** A polled SATA AHCI driver finds the
  controller by PCI class, brings up the first populated port and serves
  the userfs snapshot disk with DMA EXT transfers (`READ`/`WRITE` +
  `FLUSH CACHE EXT`); legacy ATA PIO remains the fallback when no SATA
  disk is present. PotLoader stage2 carries the same polled AHCI
  bring-up and loads the kernel with `READ DMA EXT` whenever a SATA
  controller and disk are present (falling back to ATA PIO, and
  restarting the load over PIO if a DMA sector fails), so an image that
  lives only on a SATA drive boots too — the regression test's sixth
  boot attaches no IDE disk at all to prove it.
- **NVMe driver (main, after 1.3).** A polled NVMe driver (PCI class
  `0x010802`) brings up one admin and one I/O queue pair and serves the
  snapshot disk with Read/Write commands (PRP1/PRP2/PRP-list, up to 128
  sectors per command). Disk priority is NVMe, then AHCI, then EHCI and
  UHCI USB storage, then ATA PIO;
  a fourth `check.sh` boot proves the NVMe round-trip the same way.
- **UEFI boot (main, after 1.3).** `make uefi` builds a GPT disk whose
  FAT16 ESP (`tools/mkesp.py`) holds `BOOTX64.EFI`, a clang/lld PE
  application that embeds the kernel, converts the UEFI memory map to
  the same boot-info block the BIOS path uses, takes the GOP
  framebuffer and RSDP, exits boot services and jumps to the kernel.
  `make run-uefi` boots it under OVMF (`apt install ovmf`); the BIOS
  image rides along as the snapshot disk, since userfs slots at LBA
  4096 must not live inside the ESP. A fifth `check.sh` boot exercises
  it whenever OVMF is present.
- **Runtime display modes (main, after 1.3).** On the virtio-gpu backend
  the scanout can be recreated at 800x600, 1024x576, 1024x768, 1280x720,
  1280x800 or 1600x900 — from **Settings → Display** or with the shell's
  `video WxH` command; windows, the mouse bounds and the wallpaper are
  re-clamped to the new size, and a rejected mode keeps the old scanout.
  The PotLoader VBE and UEFI GOP framebuffers stay at the mode the
  bootloader/firmware chose, so Settings shows them as fixed and window
  transitions apply instantly there instead of animating.
- **SMP bring-up (main, after 1.3).** The kernel parses the ACPI MADT,
  initializes each local APIC and starts the application processors
  through an INIT/SIPI trampoline at `0x8000`; every AP adopts the
  kernel GDT/IDT, enables its LAPIC and answers a fixed-vector IPI
  probe (the `smp` shell command re-runs the probe and lists per-CPU
  IPI counts). Scheduling and drivers stay on the BSP for now — the
  APs park in `hlt` after reporting online, so extra cores are proven
  reachable without racing the single-core kernel state. A seventh
  `check.sh` boot (`-smp 4`) proves the bring-up.
- **AC97 sound (main, after 1.3).** A polled Intel 82801AA AC97 driver
  finds the controller by PCI id/class, cold-resets the codec, enables
  variable-rate 48 kHz stereo output and plays tones through the
  PCM-out bus-master stream (buffer-descriptor list, BCIS/DCH polling).
  The shell's `beep` uses AC97 when present and falls back to the PC
  speaker; `sound [hz] [ms]` reports status or plays a tone. The
  seventh `check.sh` boot attaches the device and proves playback.
- **USB mass storage + HID pointer (main, after 1.3).** A polled UHCI
  host driver finds the controller by PCI class, resets the port,
  enumerates devices (SET_ADDRESS, descriptors, SET_CONFIGURATION) and
  speaks Bulk-Only Transport to a mass-storage endpoint pair (INQUIRY,
  READ CAPACITY, READ(10)/WRITE(10) with persistent data toggles).
  userfs uses the USB disk as its snapshot store below NVMe/AHCI and
  above ATA PIO, and the `usb` shell command reports the device. A
  report-protocol HID tablet on the second port is polled through an
  interrupt-IN transfer descriptor chained off the control QH; its
  absolute reports feed the same mouse state as PS/2, so the desktop
  cursor follows the tablet (relative boot-mouse devices are ignored).
  The regression test's eighth boot attaches a `usb-storage` image and
  a tablet pinned to explicit ports, round-trips a file through BOT
  and injects an absolute pointer report over QMP. A boot-protocol HID
  keyboard (class 03, subclass 1, protocol 1) is enumerated the same
  way on its own interrupt QH chained after the pointer QH, switched
  to boot mode with SET_PROTOCOL, and polled into the shared keyboard
  queue: press edges become the same ASCII/KEY_* events as PS/2 typing
  (modifiers and CapsLock tracked per report), so the shell and the
  desktop accept USB keystrokes identically. The tenth regression boot
  attaches `usb-kbd` and types a `net` command over QMP (`tools/qmp_keys.py`).
- **EHCI high-speed USB storage (main, after 1.3).** A second polled
  host driver finds an EHCI controller by PCI class 0x0C0320, resets
  it, builds a static MMIO async schedule (control + bulk-in/out QHs,
  32-byte-aligned qTDs), detects high-speed ports (companion-owned
  ports are skipped), enumerates at 64-byte control packets and
  speaks BOT in chunks of up to 2048 bytes, synchronised through the
  IOC interrupt-status bit. userfs prefers the EHCI disk below
  NVMe/AHCI and above UHCI-USB/ATA PIO (and `fatfs` shares the
  dispatch), and the `usb` shell command reports it alongside UHCI.
  The ninth regression boot attaches a `usb-storage` image to EHCI
  and round-trips both userfs and FAT32 files through it. The same
  driver also claims HID devices: high-speed keyboards and tablets
  at root ports (and full-speed devices behind a hub, via the hub
  address/port split fields) are polled through interrupt endpoints
  on a static periodic frame-list schedule, harvested into the
  shared keyboard/pointer queues exactly like the UHCI devices
  (boot-protocol keyboard via SET_PROTOCOL). The twelfth regression
  boot attaches `usb-kbd` and `usb-tablet` to EHCI and types/moves
  over QMP.
- **xHCI USB 3 host controller, HID + mass storage (main, after
  1.3).** A third polled host driver finds an xHCI controller by
  PCI class 0x0C0330 (e.g. QEMU's `qemu-xhci`), halts/resets it,
  and programs a DCBAA, command ring and event ring; ports are
  reset, slots are enabled and addressed, and interrupt or bulk
  endpoints are configured with input/output contexts. Commands
  and transfers complete through transfer/command-completion
  events harvested by polling the event ring (interrupts stay
  disabled); HID reports feed the same shared keyboard/pointer
  queues as UHCI/EHCI, and one mass-storage device is driven over
  bulk endpoints with BOT (INQUIRY, READ CAPACITY, READ/WRITE(10)
  in 4-sector chunks, stall recovery via Reset Endpoint +
  CLEAR_FEATURE), sitting in the snapshot-disk priority below
  EHCI and above UHCI. The thirteenth regression boot attaches
  `usb-kbd` and `usb-tablet` to xHCI and types/moves over QMP;
  the fourteenth round-trips userfs and FAT32 files over xHCI
  bulk transfers.
- **DHCP client (main, after 1.3).** IPv4 configuration (address,
  mask, gateway, DNS) lives in one `net_config` module instead of
  per-driver macros; it boots with the QEMU defaults
  (10.0.2.15/24 via 10.0.2.2, dns 10.0.2.3) and `net dhcp` runs a
  polled DISCOVER/OFFER/REQUEST/ACK exchange (broadcast replies,
  xid/chaddr/cookie matching) that replaces them with a real lease.
  With no server answering it keeps the static configuration. The
  `net` status shows the current source (static or dhcp + lease
  time), and the eighth regression boot leases against slirp.
- **FAT12/16/32 file exchange (main, after 1.3).** The disk image
  carries a real FAT32 volume (~34 MiB at LBA 8192, generated by
  `tools/mkfat.py` into every `make`, no dosfstools needed) that the
  `fatfs` driver reads and writes over the same priority disk
  dispatch as userfs: `fat [path]` lists, `fatcat` prints,
  `fatwrite` creates/overwrites, `fatrm` deletes, with subdirectory
  traversal, mirrored FATs and FSInfo maintenance. Files written in
  the guest are ordinary files on the host (mtools/Windows see
  them), and host-written files appear with `fatcat`. The eighth
  regression boot round-trips a file through the driver.
- **ext2 read-only file exchange (main, after 1.3).** The disk image
  also carries a small ext2 volume (8 MiB at LBA 77824, generated by
  `tools/mkext2.py` into every `make`, no e2fsprogs needed) that the
  `ext2fs` driver reads over the same priority disk dispatch:
  `ext2 [path]` lists a directory, `ext2cat` prints a file, with
  inode/directory resolution and direct + single-indirect block
  streaming (double-indirect files are rejected; the volume is never
  written). Host tools (debugfs, a loop mount) read it too, so files
  can be exchanged with a Linux host. The eleventh regression boot
  lists / and /docs and cats the baked files.
- **TCP hardening.** IP/TCP checksum validation, sequence-number checks,
  partial ACKs that only consume what the caller's buffer can hold, duplicate
  and out-of-order re-ACKs, RST/FIN handling, and SYN retransmission.
- **DNS hardening.** Randomised transaction IDs, strict question/answer
  matching, compression-pointer bounds and loop limits, and a resolver that
  discards spoofed or malformed replies while it keeps waiting. The offline
  regression feeds three deliberate decoys before the valid answer.
- **Crash-safe storage.** RAM userfs v3 with two 144 KiB slots plus a commit
  header at LBA 4672: write the inactive slot first, then flip the header.
  `savefs`, `loadfs` (undo) and dirty autosave are exercised across reboots,
  and a v2 snapshot is migrated automatically.
- **Teal desktop.** GUI on VirtIO-GPU 2D or VBE, with the VGA text console as
  the last fallback; animations only run on the virtio-gpu backend — on
  VBE/GOP the desktop applies window changes immediately.
- **Boot splash.** Virtio-gpu boots start with a black screen, the PoternX logo
  centred and a white loading indicator below it — the morphing blob from
  Google's Material Design 3 expressive loading indicator (Apache-2.0),
  traced from reference frames supplied with the project, recoloured white
  with the background removed, and redrawn from radius profiles by our own
  polygon rasteriser; no reference image data is checked in, and this is not
  affiliated with or endorsed by Google. The boot log keeps going to serial
  while the splash is up, then the console is restored for the desktop;
  VBE/GOP and VGA text skip the animation. The logo bitmap is checked in
  (`PoternX_Kernel/include/logo_rle.h`); `make logo` regenerates it from
  `logo.png` with a stdlib-only generator.
- **Verified offline.** `make test` reports 181 checks, 0 failures
  (178 without OVMF, which skips the UEFI boot), and
  `tools/offline_verify.sh` passes the TAP/guestfwd HTTP/DNS and visible
  teal-GUI gate without internet access.

## Requirements (WSL / Debian)

```bash
sudo apt install nasm clang lld make python3 qemu-system-x86_64
sudo apt install ovmf   # optional: enables the UEFI boot in make test / make run-uefi
```

## Build and run

```bash
make            # build/poternx.img
make run        # boot in QEMU (serial on stdio)
make uefi       # build/poternx-uefi.img (GPT ESP with BOOTX64.EFI)
make run-uefi   # boot the UEFI image under OVMF (needs the ovmf package)
make test       # headless boot test, checks the serial log
make logo       # regenerate the boot splash bitmap from logo.png (stdlib only)
make verify     # clean build + offline test + visible GUI/HTTP check
make screenshot # drive the shell over the monitor, save build/shot_*.png
make clean
```

`./run.sh` is a shortcut for `make run`.

QEMU is started with `-device virtio-vga` (see `QFLAGS` in the Makefile and
`run.sh`): that is a virtio-gpu device with a VGA compatibility part, so the
kernel gets a 1600x900 virtio scanout. Graphics text uses the embedded Noto
Sans bitmap, so no BIOS font is required; `-device virtio-gpu-pci -vga none`
works too. Without any linear framebuffer the kernel keeps the VGA text
console.

## Disk layout

| LBA | Contents |
|---|---|
| 0 | `boot.bin` — 512-byte MBR, loads stage 2 via INT 13h |
| 1 – 32 | `stage2.bin` — 16 KiB, 16-bit real mode + 32-bit trampoline |
| 33 + | `kernel.bin` — flat binary of the ELF kernel |

## Physical memory map

| Address | Use |
|---|---|
| `0x4000` | boot info block (`pot_bootinfo_t`) |
| `0x5000` | E820 entries (24 bytes each) |
| `0x5800` | VBE controller info (temporary, boot only) |
| `0x6000` | 8x16 font, 96 glyphs for chars 32..127 |
| `0x6C00` | VBE mode info block (temporary, boot only) |
| `0x70000` | PML4 |
| `0x71000` | PDPT |
| `0x72000` | page directory, first 1 GiB |
| `0x73000` | page directory, the 1 GiB window holding the framebuffer |
| `0x74000` | page directory, `0xC0000000..0xFFFFFFFF` (PCI MMIO) |
| `0x90000` | initial stack top |
| `0x100000` | kernel load address (`__kernel_start`) |

The kernel is also linked at `0x100000` and identity mapped. `__kernel_end` is
passed to the bootloader so the page allocator reserves the whole image
including `.bss`.

The page tables always map the first 1 GiB and the `0xC0000000..0xFFFFFFFF`
window, which is where QEMU places PCI MMIO — that is how the VirtIO-GPU
registers stay reachable even on a machine without any VBE framebuffer. If the
VBE framebuffer lives in another 1 GiB window, stage 2 maps that window too.

## Display backends

`gfx.c` picks the display once, at boot, in this order:

1. **VirtIO-GPU** (`virtio_gpu.c`) — if a `1af4:1050` PCI device is present;
2. **VBE framebuffer** — the 1280x1024x32 mode PotLoader sets up;
3. **VGA text** — 80x25 at `0xB8000`.

`gfx_backend_name()` reports the active one, `video` prints the details, and
the console (`console.c`), the drawing primitives (`gfx.c`) and the desktop
canvas (`ui.c`) all use whichever surface won. Nothing above `gfx.c` knows
whether the pixels land in VBE memory or in a virtio resource.

## VirtIO-GPU display

QEMU 10 exposes both `virtio-vga` and `virtio-gpu-pci` as PCI vendor `1af4`
device `0x1050` with the modern virtio 1.0 capability layout — no legacy I/O
BAR, only a memory BAR holding the common, notify, ISR and device
configuration structures. `virtio_gpu.c` is a modern virtio-pci driver
(the older `0x1010` id is accepted as well) that:

1. walks the PCI vendor capabilities to find the common and notify regions;
2. runs the 1.0 handshake (reset, ACK, DRIVER, `VIRTIO_F_VERSION_1`,
   FEATURES_OK, queue setup, DRIVER_OK);
3. sets up the control virtqueue (queue 0) with two descriptors per command:
   the request and a 4 KiB response buffer;
4. creates resource 1 as a `B8G8R8X8` 2D resource, attaches the guest surface
   as its backing store and makes it scanout 0;
5. pushes updates with `TRANSFER_TO_HOST_2D` followed by `RESOURCE_FLUSH`.

The queue is polled, so the driver needs no interrupts, no MSI-X, no PCI IRQ
and no heap — every buffer it uses (the virtqueue, the command and response
blocks and the 5.6 MiB surface) lives in `.bss`. That is what lets it run
during `console_init()`, before the physical allocator and the heap exist.

The surface is 1600x900, 32 bpp, pitch 6400 bytes; the device gets its guest
physical address directly because the kernel is identity mapped. A device
that rejects any step of the setup (no capabilities, queue failure, resource
creation failure) simply loses, and `gfx.c` falls back to VBE or VGA text.

Flushing is batched by damage rectangle, not by pixel: the text console sends
the two cells it just touched after every character, while the desktop calls
`gfx_flush_all()` once per frame after `draw_scene()`. Both paths go through
`gfx_flush()`/`gfx_flush_all()`, which are no-ops on a VBE framebuffer.

`test` covers the allocator, not the GPU; the display is verified by
`make test` (the serial log must contain `virtio-gpu 2D`) and by the
screenshots `make screenshot` saves from the QEMU monitor.

## Graphics console

If no virtio-gpu is available, stage 2 asks the BIOS for the largest 32 bpp
direct-colour VBE mode with a linear framebuffer, up to 1280x1024
(`INT 10h AX=4F00h/4F01h/4F02h`). It also copies the 8x16 ROM font to
`0x6000` as a fallback.

The kernel renders graphics text with the embedded Noto Sans 10x16 bitmap
(`gfx.c`); the BIOS 8x16 font is used only if that embedded font is unusable.
Colours come from the standard VGA palette, and the same stream is still
mirrored to COM1.

If no graphics mode is available, the kernel keeps using plain VGA text mode.

## Desktop GUI

The `gui` command (`gui.c`) starts the PoternX Snow desktop layer on top of the
active surface (virtio-gpu or VBE), with a custom teal primary palette and cool
neutral surfaces. It has a tonal wallpaper,
desktop icons, elevated windows, a dark navigation panel with pill-shaped task
chips, and a rounded bottom-sheet launcher with a scrim. Everything is drawn
by `ui.c` (clipped rectangles, rounded corners, soft shadows, alpha blending
and the active embedded font); colours are plain `0x00RRGGBB` and the adapter's
channel masks are applied as each pixel is written.

The wallpaper is not stored as a bitmap. It is generated straight into the
surface on every repaint from a row gradient, a per-column vignette and four
large tonal washes (teal, blue, sand and green), plus a deterministic scatter
of fine grain. At 1600x900 that replaces a 5.6 MiB full-screen pixel cache
with a few KiB, leaving the kernel heap free for applications. The whole
repaint is handed to virtio-gpu in one `RESOURCE_FLUSH` per frame.

Graphics mode uses a baked-in **Noto Sans** bitmap font (10x16, ASCII 32..126,
3040 bytes) rather than the firmware 8x16 font; the BIOS font remains a
fallback. `tools/mkfont.py` regenerates `include/notofont.h` from the installed
`NotoSans-Regular.ttf` with `make font`, so normal builds need no font tools.
The `video` command reports the active font: `160x56 cells, Noto Sans 10x16`.

When virtio-gpu is the active backend, window open/close, restore/maximise
and launcher transitions use a smoothstep curve over about 260 ms. Windows
grow and rise on launch, shrink and settle on close, and flash a teal rim;
the launcher slides up with a fading scrim (from the panel button, right
click or keyboard alike). `Ctrl+W` closes the focused window. Clicks on
the shell and app input are not forwarded while a transition is running,
and a window restored from the taskbar cancels a pending close. The VBE
path stays immediate so its software-only refresh never waits on
animations.

```
poternx> gui
```

`ESC` leaves the desktop (closing the launcher first); `Ctrl+Q` quits from
anywhere. Right-click toggles the launcher.

In Files, `Up/Down`, `PgUp/PgDn` and the wheel move the selection; `Enter`
opens a directory or previews a file, `E` edits a file, `N`/`M` create a
file/directory, `R` renames and `X` deletes. The editor uses `Left/Right`,
`Home/End`, `Up/Down`, `PgUp/PgDn`, mouse clicks and the wheel to move the
cursor; `Ctrl+S` saves and `Esc` closes (discarding unsaved changes). In the
Terminal, `PgUp/PgDn`, `Home/End` and the wheel scroll through the output
buffer; typing resumes live output. Shell output is written through a
per-window console stream, so terminal windows keep their own parser
state and colour attributes instead of borrowing the global console.

## Shell commands

```
help              about / version   sysinfo        mem
heap              cpu               video          time
uptime / ticks    echo <text>       clear          color <0-15>
beep [hz] [ms]    logo / snow       test           panic
gui / net         desktop / virtio-net status (net arp tests TX/RX,
                  net dhcp takes a DHCP lease)
fat [path]        list the FAT volume (fatcat/fatwrite/fatrm files)
ext2 [path]       list the ext2 volume, read-only (ext2cat files)
ping [host]       ICMP echo test via virtio-net
dns [name]        UDP DNS lookup via 10.0.2.3
runelf dns        ring-3 socket(AF_INET/SOCK_DGRAM) DNS client
runelf http       ring-3 socket(AF_INET/SOCK_STREAM) HTTP client
http [host] [path] minimal TCP/HTTP GET (offline test: http 10.0.2.100)
runelf            [hello|info|heap|writefile|cat|ls|stat|rm|dir|abi|proc]
ls [-l] [path]    cat <file>        write <f> <text>
touch <f>         mkdir <dir>       rmdir <dir>
rm <f>            mv <old> <new>    cp <src> <dst>
stat <f>          cd [path]         pwd
savefs / loadfs   commit / undo userfs snapshot
smp               list CPUs, IPI probe
sound [hz] [ms]   AC97 status / play tone
usb               USB UHCI/EHCI storage + HID status
halt              poweroff / quit
```

`video` reports the active backend, the geometry, the channel masks and, on
virtio-gpu, the PCI id, the control queue size and the number of control
commands the driver has completed.

## Layout of this repository

```
PotLoader/boot.asm        stage 1: MBR, INT 13h extended read, jumps to stage 2
PotLoader/stage2.asm      stage 2: A20, E820, font, VBE, ATA PIO, page tables,
                          long mode
PotLoader/efi_main.c      UEFI loader: GOP framebuffer, memory-map conversion,
                          ExitBootServices, jumps to kernel at 0x100000
PoternX_Kernel/linker.ld  link script, entry at 0x100000
PoternX_Kernel/include/   kernel headers
PoternX_Kernel/src/       kernel implementation
  entry.asm               entry point, clears .bss, calls kmain
  isr.asm                 exception + IRQ stubs, common frame
  kmain.c                 boot sequence and banner
  console.c               kprintf with %d %u %x %#x %p %s %c, gfx/VGA dispatch
  gfx.c                   linear framebuffer text console (backend selection)
  virtio_gpu.c            virtio-gpu 2D driver (virtio 1.0 PCI, control queue)
  gui.c                   Snow desktop layer behind the "gui" command
  vga.c serial.c          text-mode and serial backends
  gdt.c idt.c pic.c pit.c
  keyboard.c pmm.c heap.c cpu.c rtc.c panic.c selftest.c shell.c
tools/mkimage.py          assembles boot + stage2 + kernel into a raw image
tools/boottest.sh         headless QEMU boot, serial log, screenshot
tools/check.sh            make test driver
tools/shelltest.sh        drives the shell via the QEMU monitor
tools/monitor.py          QEMU monitor TCP client
tools/ppm2png.py          dependency-free PPM to PNG converter
```

## Boot info block (version 2)

`stage2.asm` writes this at `0x4000` and passes the pointer in `RDI`:

```c
typedef struct {
    u32 magic;            /* 0x31544F50 = "POT1" */
    u32 version;          /* 2 */
    u32 memmap_addr;      /* 0x5000 */
    u32 memmap_count;
    u32 memmap_entry_size;/* 24 */
    u32 boot_drive;
    u64 kernel_phys;
    u64 kernel_size;      /* includes .bss */
    u64 kernel_entry;
    u64 stack_top;
    u64 vga_base;
    u32 vga_width;
    u32 vga_height;
    u64 rsdp;
    u64 fb_addr;          /* identity mapped physical address */
    u32 fb_width, fb_height, fb_pitch, fb_bpp;
    u32 fb_red_pos,   fb_red_size;
    u32 fb_green_pos, fb_green_size;
    u32 fb_blue_pos,  fb_blue_size;
    u32 fb_available;
    u32 font_addr;        /* 0x6000 */
    u32 font_width;       /* 8 */
    u32 font_height;
    u32 text_mode;        /* 1 = bootloader kept VGA text mode */
} PACKED pot_bootinfo_t;
```

The virtio-gpu surface is not part of the boot info: the driver owns it and
exports it through `vgpu_framebuffer()`/`vgpu_width()`/`vgpu_height()`.

## Userland

`runelf` loads a baked-in static ELF64 image into a fixed 32..34 MiB virtual
window, builds a CR3 with that window marked user-accessible, and enters ring 3
via `IRETQ`. Eleven programs are embedded by the normal build:
`hello` (`tools/userland/hello.S`), `info` (`tools/userland/info.c`),
`heap` (`tools/userland/uheap.c`), `writefile` (`tools/userland/uwritefile.c`),
`cat` (`tools/userland/ucat.c`), `ls` (`tools/userland/uls.c`),
`stat` (`tools/userland/ustat.c`), `rm` (`tools/userland/urm.c`),
`dir` (`tools/userland/udir.c`), `abi` (`tools/userland/uabi.c`) and
`proc` (`tools/userland/uproc.c`).
User `SYSCALL` lands in `syscall_entry`, which switches to a shared kernel
stack. A blocking syscall snapshots the full register file, parks the process
and resumes another runnable one; when it is scheduled again it restarts the
2-byte `SYSCALL` instruction against the updated state. The root process's
`exit` returns to the shell.

Implemented Linux syscall numbers: `read`, `write`, `open`, `close`,
`lseek`, `getdents64`, `brk`, `mmap`, `munmap`, `mprotect`, `poll`, `select`,
`pipe`, `dup`, `dup2`, `fork`, `execve`, `wait4`, `nanosleep`, `getpid`,
`getppid`, `gettid`, `getuid`, `geteuid`, `getgid`, `getegid`, `exit`,
`gettimeofday`, `uname`, `clock_gettime`, `newfstatat`, `fstat`, `unlink`,
`rename`, `mkdir`, `rmdir`, `chdir`, `getcwd`, `access`, `fsync`,
`getrandom`, `shutdown`, `getsockname`, `getpeername`, `ioctl`
(`TIOCGWINSZ` on stdio, `ENOTTY` otherwise), `arch_prctl`, `set_tid_address`,
`set_robust_list`, `rseq`, `readv`, `writev`, `pread64`, `pwrite64`, `pipe2`,
`fcntl` (`F_DUPFD`, `F_DUPFD_CLOEXEC`, `F_GETFD`, `F_SETFD`, `F_GETFL`,
`F_SETFL`), `bind`, `listen`, `accept`, `accept4`, `setsockopt`,
`getsockopt`, `rt_sigaction`, `rt_sigprocmask`, `rt_sigreturn`, `kill`
and `tgkill`.
The generated files in `tools/userland/fs` seed a small writable RAM fs.
`runelf writefile` creates `/notes.txt`, `runelf cat` reads it back and
`runelf ls` lists the root through `getdents64`. Files are capped at 4 KiB
each. Two 144 KiB snapshot slots live at LBA 4096 and 4384 in `poternx.img`,
with a one-sector commit header at LBA 4672 (a legacy v2 snapshot at the old
128-sector layout is migrated on boot). `savefs` writes the inactive slot
and flips the header, so a torn write cannot destroy the last good state;
`loadfs` restores the previous snapshot as an undo, and the kernel loads the
current valid snapshot at boot. Any shell or userfs mutation is flushed
automatically after the command, and GUI Files edits also commit a snapshot.

The fixed user window also hosts an anonymous `mmap` arena. `brk` grows up
from 32 MiB + 64 KiB and `mmap` grows down from 32 MiB + 1.875 MiB, so the two
allocators meet in the middle and reject collisions. `mmap` supports
anonymous mappings and file-backed mappings of regular userfs files (the
file is copied into the arena at map time; `MAP_SHARED` writes are flushed
back on `munmap`, `execve` and process exit). `MAP_FIXED` outside the arena
returns an error. `mprotect` validates its
arguments; permissions stay advisory, but the 4 KiB window pages are
read-only while shared after a copy-on-write `fork`.
`dup`/`dup2` share a refcounted open-file description, so duplicated
descriptors share one file offset; sockets share a reference-counted pool
entry the same way (`dup`/`dup2` between the file range 0-7 and the socket
range 16-19 is rejected). `poll` and
`select` are non-destructive: the virtio-net software RX ring is inspected
with a peek helper, timeouts wait in 10 ms PIT slices, and TCP/UDP sockets
report readiness from their pending segments.

The process model is round-robin: blocking syscalls park the process and
restart later, and a 100 Hz PIT timer preempts ring-3 code between syscalls
(a process inside a syscall always finishes it first). `fork` shares the
parent's 2 MiB window frames copy-on-write (see above) and bumps the
reference counts of shared open-file descriptions. `execve` resolves an embedded
image by name, reloads it into the caller's window and resumes at its entry
with a fresh stack. `wait4` sleeps until a child becomes a zombie and returns
its `WEXITSTATUS`-encoded status. Pipes are 4 KiB in-kernel ring buffers:
`read` blocks only when the buffer is empty and a writer remains, `write`
blocks only when a large write does not fit, EOF is reported once all writers
close, and `EPIPE` once all readers close. Each process has its own file
descriptor table, socket table, cwd, `brk`, `mmap` floor and TLS base, while
the RAM filesystem and open-file descriptions stay shared. Sockets are
inherited across `fork` through the shared pool: the child gets the same
connection and its `close` only drops its reference. `execve` closes
descriptors marked close-on-exec (`O_CLOEXEC` on `open`/`pipe2`,
`SOCK_CLOEXEC` on `socket`, or `F_SETFD`/`F_DUPFD_CLOEXEC` via `fcntl`);
a failed `execve` leaves the table untouched. `readv`/`writev` and
`pread64`/`pwrite64` cover regular files, stdio, and pipes; sockets keep
using `read`/`write`. Because a blocked syscall restarts from its first
byte, the vector pipe calls never block after making progress (they
return a short count instead), and small pipe writes stay all-or-block.

The poll-only TCP client validates IP and TCP checksums, checks sequence
numbers against the expected ACK before consuming payload, ACKs only the bytes
that fit the caller's buffer, re-ACKs duplicate or out-of-order segments,
handles RST/FIN, and retransmits the SYN a few times before giving up. The
same stack also serves: a listening socket completes the handshake with a
peer (answering ARP requests while it waits, resending SYN-ACK on a
retransmitted SYN, and abandoning attempts the peer has already reset), and
non-blocking sockets return `-EAGAIN` from `recv`/`accept` instead of
blocking. DNS
queries use a randomised transaction ID and accept a reply only when the ID,
question name, question type/class and A-record shape all match; malformed
names, out-of-range or looping compression pointers, truncated messages and
spoofed/wrong-question replies are discarded while the resolver keeps waiting
inside a 3 s budget. The offline regression feeds `decoy.test` three deliberate
bad replies (wrong ID, self-referential pointer, wrong question) before the
valid answer to prove the guest ignores them.

Time syscalls combine the CMOS clock with PIT uptime.

This remains a minimal ABI rather than a general process loader: there is no
dynamic linker, no signals and no preemptive scheduling.

## Notes and limitations

- BIOS only (no UEFI), single CPU.
- The page tables cover the first 1 GiB plus `0xC0000000..0xFFFFFFFF`; every
  process maps its own 2 MiB physical window at the same 32..34 MiB virtual
  range, and the root process uses that range identity-mapped.
- Framebuffers above 4 GiB are not mapped (the page tables are built from
  32-bit addresses).
- The virtio-gpu surface is a fixed 1600x900 panel (`VGPU_MAX_WIDTH`/
  `VGPU_MAX_HEIGHT` in `include/virtio_gpu.h`); the QEMU window is resized to
  match once scanout 0 is set.
- Only the 2D command set is implemented. No virgl, no blob resources, no
  cursor queue: the pointer is drawn by `gui.c` into the surface.
- All graphics backends use the embedded Noto Sans font; the BIOS 8x16 ROM
  font is only a fallback if the embedded bitmap is unusable. A machine with
  no linear framebuffer keeps the VGA text console.
- Kernel size for the page allocator comes from the ELF symbol `__kernel_end`;
  `objcopy -O binary` alone loses `.bss`, which is why the bootloader is given
  that number separately.
- QEMU must use `-machine pc` so the legacy ATA ports at `0x1F0` exist.
- `poweroff` performs an ACPI S5 transition via the FADT PM1 control blocks
  (found through the RSDP scan); the QEMU legacy ports and the
  `isa-debug-exit` device (`0xF4`) are fallbacks, then it halts.
- `stage2.asm` has optional serial tracing: build it with `-D POT_DEBUG` to see
  the VBE mode scan and the page-table setup on COM1.

## PoternX Snow

`PoternX Snow` is the existing Rust/Limine desktop OS. The plan is to keep it as
a separate desktop layer and point it at this kernel instead of the Limine
template. The framebuffer console here is the prerequisite for that: Snow draws
into a linear framebuffer, and PoternX can now provide one without Limine —
either the VBE mode from PotLoader or the virtio-gpu scanout.

## License

PoternX is open source under the [MIT License](LICENSE).

Copyright (c) 2026 wetpunt.






С новым 2027 годом.
Я знаю, что это может и никто не читает.. Я могу написать здесь что угодно
Например: бегающие инопланетные нейроны.
Но это может и никто не прочитает.
Или.. Прочитает?
Тут должно было быть описание про этот проект, но видимо нет?
Я не знаю, кто бы это читал но все равно:
С новым 2027 годом..
