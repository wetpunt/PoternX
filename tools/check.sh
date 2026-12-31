#!/bin/bash
# Headless regression test (PoternX Zero): boot the image in VGA text mode
# (80x25, -vga std), capture the serial log, check it.
set -u
cd "$(dirname "$0")/.." || exit 1

IMG=build/poternx.img
LOG=build/serial.log
LOG2=build/serial2.log
PORT=4556
TAP=tap9
HTTPLOG=/tmp/poternx-http.log
DNSLOG=/tmp/poternx-dns.log
HPID=
DPID=
CPID=
BPID=
PXAL_FIX=build/pxal-fixtures
TCPLOG=/tmp/poternx-tcpserv.log

[ -f "$IMG" ] || { echo "check: $IMG missing, run make first" >&2; exit 1; }

cleanup() {
  if [ -n "$HPID" ]; then
    kill $HPID 2>/dev/null
    wait $HPID 2>/dev/null
  fi
  if [ -n "$DPID" ]; then
    kill $DPID 2>/dev/null
    wait $DPID 2>/dev/null
  fi
  if [ -n "$CPID" ]; then
    kill $CPID 2>/dev/null
    wait $CPID 2>/dev/null
  fi
  if [ -n "$BPID" ]; then
    kill $BPID 2>/dev/null
    wait $BPID 2>/dev/null
  fi
  ip link set $TAP down 2>/dev/null
  ip tuntap del dev $TAP mode tap 2>/dev/null
}
trap cleanup EXIT

mkdir -p build
rm -f "$LOG"
pkill -f "qemu-system-x86_64.*$IMG" 2>/dev/null
sleep 0.3

ip tuntap del dev $TAP mode tap 2>/dev/null || true
ip tuntap add dev $TAP mode tap || { echo "check: cannot create $TAP" >&2; exit 1; }
ip addr add 10.0.2.2/24 dev $TAP || { echo "check: cannot address $TAP" >&2; exit 1; }
ip addr add 10.0.2.3/24 dev $TAP || { echo "check: cannot address DNS on $TAP" >&2; exit 1; }
ip addr add 10.0.2.100/24 dev $TAP || { echo "check: cannot address HTTP on $TAP" >&2; exit 1; }
ip link set $TAP up || { echo "check: cannot bring up $TAP" >&2; exit 1; }
python3 -m http.server 80 --bind 10.0.2.100 >"$HTTPLOG" 2>&1 &
HPID=$!
python3 tools/local_dns.py 10.0.2.3 >"$DNSLOG" 2>&1 &
DPID=$!
python3 tools/mkpxal_fixture.py --out "$PXAL_FIX" >/tmp/poternx-pxal-fixture.log 2>&1
python3 tools/pxal_bridge.py mock --host 10.0.2.2 --port 8765 \
    --fixtures "$PXAL_FIX" >/tmp/poternx-pxal-bridge.log 2>&1 &
BPID=$!
sleep 0.5

# Stamp a legacy v2 userfs snapshot into slot 0: boot must migrate it.
python3 tools/make_legacy_userfs.py "$IMG"

qemu-system-x86_64 -machine pc -m 256M -vga std -no-reboot -no-shutdown \
  -netdev tap,id=n0,ifname=$TAP,script=no,downscript=no \
  -device virtio-net-pci,netdev=n0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu.out 2>&1 &
QPID=$!

send_cmd() {
  local s="$1"
  local wait=${2:-0.6}
  local keys=()
  local i c
  for ((i=0; i<${#s}; i++)); do
    c="${s:i:1}"
    case "$c" in
      ' ') keys+=("sendkey spc") ;;
      '/') keys+=("sendkey slash") ;;
      '.') keys+=("sendkey dot") ;;
      '-') keys+=("sendkey minus") ;;
      '_') keys+=("sendkey shift-minus") ;;
      *)   keys+=("sendkey $c") ;;
    esac
  done
  keys+=("sendkey ret")
  python3 tools/monitor.py $PORT "${keys[@]}" >/dev/null 2>&1
  sleep "$wait"
}

sleep 4
send_cmd "runelf"
send_cmd "runelf info"
send_cmd "runelf heap"
send_cmd "runelf writefile"
send_cmd "runelf cat"
send_cmd "runelf ls"
send_cmd "runelf stat"
send_cmd "runelf rm"
send_cmd "runelf dir"
send_cmd "runelf abi"
send_cmd "pxal --version"
send_cmd "pxal install demo/demoapp" 2.0
send_cmd "pxal info demoapp" 1.2
send_cmd "pxal verify demoapp" 1.5
send_cmd "fat /apps/db"
send_cmd "runelf app_one" 1.0
send_cmd "pxal install demo/demoapp -p app_two" 2.0
send_cmd "pxal verify demoapp" 1.5
send_cmd "pxal info demo/demoapp" 1.5
send_cmd "pxal remove demoapp" 1.2
send_cmd "fat /apps/db"
rm -f "$TCPLOG"
python3 tools/tcp_probe.py 10.0.2.15 18081 >"$TCPLOG" 2>&1 &
CPID=$!
send_cmd "runelf proc"
send_cmd "cat /legacy.txt"
send_cmd "mkdir /tmp"
send_cmd "cd /tmp"
send_cmd "pwd"
send_cmd "ls /"
send_cmd "cd /"
send_cmd "rmdir /tmp"
send_cmd "mkdir /tmp"
send_cmd "mkdir /tmp/a"
send_cmd "rmdir /tmp"
send_cmd "rmdir /tmp/a"
send_cmd "rmdir /tmp"
send_cmd "cat /"
send_cmd "net"
send_cmd "net arp"
send_cmd "ping"
send_cmd "dns localhost"
send_cmd "dns decoy.test"
send_cmd "runelf dns"
send_cmd "http 10.0.2.100"
send_cmd "runelf http"
send_cmd "ls -l /"
send_cmd "cp /sysinfo.txt /c.txt"
send_cmd "rm /c.txt"
send_cmd "write /persist.txt keepme"
send_cmd "savefs"
send_cmd "rm /persist.txt"
send_cmd "loadfs"
send_cmd "cat /persist.txt"
send_cmd "write /autosave.txt later"
send_cmd "video"
send_cmd "video 1280x720"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Second boot: prove the snapshot restores automatically after a reboot.
rm -f "$LOG2"
qemu-system-x86_64 -machine pc -m 256M -vga std -no-reboot -no-shutdown \
  -netdev tap,id=n0,ifname=$TAP,script=no,downscript=no \
  -device virtio-net-pci,netdev=n0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG2" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu2.out 2>&1 &
QPID=$!
sleep 4
send_cmd "cat /persist.txt"
send_cmd "cat /autosave.txt"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Third boot: the userfs snapshot disk is the AHCI/SATA copy, proving
# the kernel AHCI driver's DMA read/write/flush round-trip.
AHCI_IMG=build/ahci.img
LOG3=build/serial3.log
cp "$IMG" "$AHCI_IMG"
rm -f "$LOG3"
qemu-system-x86_64 -machine pc -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -display none \
  -drive file="$IMG",format=raw,if=ide \
  -device ich9-ahci,id=ahci0 \
  -drive file="$AHCI_IMG",format=raw,if=none,id=ahcidisk \
  -device ide-hd,bus=ahci0.0,drive=ahcidisk \
  -boot c \
  -serial file:"$LOG3" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu3.out 2>&1 &
QPID=$!
sleep 5
send_cmd "cat /sysinfo.txt"
send_cmd "write /ahci.txt via-ahci"
send_cmd "savefs"
send_cmd "rm /ahci.txt"
send_cmd "loadfs"
send_cmd "cat /ahci.txt"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Fourth boot: same trick with an NVMe snapshot disk (priority over AHCI).
NVME_IMG=build/nvme.img
LOG4=build/serial4.log
cp "$IMG" "$NVME_IMG"
rm -f "$LOG4"
qemu-system-x86_64 -machine pc -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -display none \
  -drive file="$IMG",format=raw,if=ide \
  -drive file="$NVME_IMG",format=raw,if=none,id=nvmedisk \
  -device nvme,drive=nvmedisk,serial=nvme0 \
  -boot c \
  -serial file:"$LOG4" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu4.out 2>&1 &
QPID=$!
sleep 5
send_cmd "cat /sysinfo.txt"
send_cmd "write /nvme.txt via-nvme"
send_cmd "savefs"
send_cmd "rm /nvme.txt"
send_cmd "loadfs"
send_cmd "cat /nvme.txt"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Fifth boot (only with OVMF installed): kernel loads from the ESP
# image under UEFI; the BIOS image is the snapshot disk (via the q35
# built-in AHCI). Skipped, not failed, when no OVMF firmware exists.
LOG5=build/serial5.log
OVMF_CODE=/usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS=/usr/share/OVMF/OVMF_VARS_4M.fd
HAVE_UEFI=0
if [ -f "$OVMF_CODE" ] && [ -f "$OVMF_VARS" ] && [ -f build/poternx-uefi.img ]; then
  HAVE_UEFI=1
  cp "$OVMF_VARS" build/ovmf_vars.fd
  rm -f "$LOG5"
  qemu-system-x86_64 -machine q35 -m 256M -vga std -no-reboot -no-shutdown \
    -drive if=pflash,format=raw,readonly=on,file="$OVMF_CODE" \
    -drive if=pflash,format=raw,file=build/ovmf_vars.fd \
    -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
    -display none \
    -drive file=build/poternx-uefi.img,format=raw,if=virtio \
    -drive file="$IMG",format=raw,if=ide \
    -boot order=c \
    -serial file:"$LOG5" \
    -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu5.out 2>&1 &
  QPID=$!
  sleep 10
  send_cmd "cat /sysinfo.txt"
  send_cmd "write /uefi.txt via-uefi"
  send_cmd "savefs"
  send_cmd "rm /uefi.txt"
  send_cmd "loadfs"
  send_cmd "cat /uefi.txt"
  python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
  sleep 0.3
  kill $QPID 2>/dev/null
  wait $QPID 2>/dev/null
else
  echo "  info  OVMF not found, skipping UEFI boot"
fi

# Sixth boot: SATA-only. The image is attached solely via AHCI (no IDE
# disk at all), so reaching the kernel proves PotLoader stage2 loaded
# it with READ DMA EXT; the round-trip then proves the kernel driver.
SATAONLY_IMG=build/sataonly.img
LOG6=build/serial6.log
cp "$IMG" "$SATAONLY_IMG"
rm -f "$LOG6"
qemu-system-x86_64 -machine q35 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -display none \
  -device ich9-ahci,id=ahci0 \
  -drive file="$SATAONLY_IMG",format=raw,if=none,id=satadisk \
  -device ide-hd,bus=ahci0.0,drive=satadisk \
  -boot order=c \
  -serial file:"$LOG6" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu6.out 2>&1 &
QPID=$!
sleep 8
send_cmd "cat /sysinfo.txt"
send_cmd "write /sata.txt via-sata-boot"
send_cmd "savefs"
send_cmd "rm /sata.txt"
send_cmd "loadfs"
send_cmd "cat /sata.txt"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Seventh boot: SMP + AC97 sound. Four vCPUs; the MADT APs must come
# up through the LAPIC INIT/SIPI trampoline, answer the fixed IPI
# probe, and show up in the shell `smp` listing. Drivers/scheduler
# stay on the BSP. The AC97 device (headless "none" audiodev) must
# enumerate, report its codec, and complete a polled tone playback.
LOG7=build/serial7.log
rm -f "$LOG7"
qemu-system-x86_64 -machine pc -smp 4 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -audiodev none,id=snd0 -device AC97,audiodev=snd0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG7" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu7.out 2>&1 &
QPID=$!
sleep 6
send_cmd "smp"
send_cmd "sound"
send_cmd "sound 880 300"
send_cmd "runelf abi"
sleep 2
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Eighth boot: USB mass storage + HID tablet. A piix3 UHCI controller
# carries a usb-storage image (a copy of the boot disk) and a usb-tablet
# pinned to the explicit ports (QEMU otherwise puts a hub on port 2 and
# hides the tablet behind it). The kernel enumerates both, speaks BOT,
# and userfs picks the USB disk as the snapshot store (below NVMe/AHCI,
# above ATA PIO), so write/savefs/loadfs round-trips through USB sector
# transfers here; the tablet's absolute reports are injected over QMP
# (HMP mouse_move is relative-only and tablets ignore it). This boot's
# user-net also carries slirp's DHCP server, so `net dhcp` leases here.
LOG8=build/serial8.log
USBIMG=build/usb.img
QMP8=build/qmp8.sock
rm -f "$LOG8" "$QMP8"
cp "$IMG" "$USBIMG"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device piix3-usb-uhci,id=uhci0 \
  -drive file="$USBIMG",format=raw,if=none,id=usbd0 \
  -device usb-storage,drive=usbd0,bus=uhci0.0,port=1 \
  -device usb-tablet,bus=uhci0.0,port=2 \
  -qmp unix:"$QMP8",server,nowait \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG8" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu8.out 2>&1 &
QPID=$!
sleep 6
send_cmd "usb"
python3 tools/qmp_input.py "$QMP8" 16384 8192 >/dev/null 2>&1
sleep 1
send_cmd "usb"
send_cmd "net dhcp"
sleep 1
send_cmd "net"
send_cmd "write usbfile.txt from-usb"
send_cmd "savefs"
send_cmd "loadfs"
send_cmd "cat usbfile.txt"
send_cmd "fat"
send_cmd "fatcat hello.txt"
send_cmd "fatwrite test.txt hello-fat"
send_cmd "fatcat test.txt"
send_cmd "fatrm test.txt"
sleep 2
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Ninth boot: EHCI high-speed USB mass storage. A usb-ehci controller
# carries a usb-storage copy of the boot disk; the kernel's polled
# EHCI driver enumerates the high-speed device, speaks BOT over the
# async schedule, and userfs picks it as the snapshot store (below
# NVMe/AHCI, above UHCI-USB/ATA PIO), so write/savefs/loadfs and the
# FAT32 volume round-trip through high-speed bulk transfers here.
LOG9=build/serial9.log
EHCIIMG=build/ehci.img
rm -f "$LOG9"
cp "$IMG" "$EHCIIMG"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device usb-ehci,id=ehci0 \
  -drive file="$EHCIIMG",format=raw,if=none,id=ehcid0 \
  -device usb-storage,bus=ehci0.0,port=1,drive=ehcid0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG9" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu9.out 2>&1 &
QPID=$!
sleep 8
send_cmd "usb"
send_cmd "write ehfile.txt from-ehci"
send_cmd "savefs"
send_cmd "loadfs"
send_cmd "cat ehfile.txt"
send_cmd "fatwrite eftest.txt ehci-fat-data"
send_cmd "fatcat eftest.txt"
send_cmd "fatrm eftest.txt"
sleep 4
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Tenth boot: USB HID boot keyboard. A usb-kbd on the UHCI controller
# is enumerated and switched to the boot protocol; its interrupt-IN
# reports are translated press-edge by press-edge into the shared
# keyboard queue, so QMP-typed keys execute as shell commands here
# (`net`), and `usb` shows the consumed reports (last key = Enter).
LOG10=build/serial10.log
QMP10=build/qmp10.sock
rm -f "$LOG10" "$QMP10"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device piix3-usb-uhci,id=uhci0 \
  -device usb-kbd,bus=uhci0.0,port=1 \
  -qmp unix:"$QMP10",server,nowait \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG10" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu10.out 2>&1 &
QPID=$!
sleep 8
send_cmd "usb"
python3 tools/qmp_keys.py "$QMP10" $'net\n'
sleep 1
send_cmd "usb"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Eleventh boot: read-only ext2 volume. The standard image carries a
# baked ext2 filesystem (tools/mkext2.py) at EXT2FS_LBA; the kernel's
# read-only ext2 driver resolves paths through inode/directory walks
# and streams file bytes over direct + single-indirect blocks, so
# `ext2` lists / and /docs and `ext2cat` prints the baked files
# (big.txt exercises the single-indirect pointer).
LOG11=build/serial11.log
rm -f "$LOG11"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG11" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu11.out 2>&1 &
QPID=$!
sleep 8
send_cmd "ext2"
send_cmd "ext2 /docs"
send_cmd "ext2cat /hello.txt"
send_cmd "ext2cat /docs/readme.txt"
send_cmd "ext2cat /big.txt"
# big.txt is 12600 bytes; the VGA console writes per character, so
# give the cat ample time to stream out before quitting.
sleep 40
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Twelfth boot: EHCI HID keyboard + tablet. A usb-ehci controller
# carries usb-kbd and usb-tablet on explicit ports; both negotiate
# high speed (usb_version=2 descriptors) and are claimed at root
# ports. The kernel polls their interrupt endpoints off a periodic
# frame-list schedule and feeds the same shared queues as the UHCI
# devices, so QMP-typed keys execute shell commands and QMP tablet
# reports show up in `usb` status.
LOG12=build/serial12.log
QMP12=build/qmp12.sock
rm -f "$LOG12" "$QMP12"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device usb-ehci,id=ehci0 \
  -device usb-kbd,bus=ehci0.0,port=1 \
  -device usb-tablet,bus=ehci0.0,port=2 \
  -qmp unix:"$QMP12",server,nowait \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG12" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu12.out 2>&1 &
QPID=$!
sleep 8
send_cmd "usb"
python3 tools/qmp_keys.py "$QMP12" $'net\n'
sleep 1
python3 tools/qmp_input.py "$QMP12" 16384 8192 >/dev/null 2>&1
sleep 1
send_cmd "usb"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Thirteenth boot: xHCI HID keyboard + tablet. A qemu-xhci controller
# carries usb-kbd and usb-tablet on explicit ports; the kernel's
# polled xHCI driver resets the ports, runs Enable Slot / Address
# Device / Configure Endpoint commands, polls command and transfer
# events off the event ring, and harvests interrupt reports into
# the same shared queues, so QMP-typed keys execute shell commands
# and QMP tablet reports show up in `usb` status.
LOG13=build/serial13.log
QMP13=build/qmp13.sock
rm -f "$LOG13" "$QMP13"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device qemu-xhci,id=xhci0 \
  -device usb-kbd,bus=xhci0.0,port=1 \
  -device usb-tablet,bus=xhci0.0,port=2 \
  -qmp unix:"$QMP13",server,nowait \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG13" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu13.out 2>&1 &
QPID=$!
sleep 8
send_cmd "usb"
python3 tools/qmp_keys.py "$QMP13" $'net\n'
sleep 1
python3 tools/qmp_input.py "$QMP13" 16384 8192 >/dev/null 2>&1
sleep 1
send_cmd "usb"
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

# Fourteenth boot: xHCI mass storage. A qemu-xhci controller carries
# a usb-storage copy of the boot disk; the kernel's polled xHCI
# driver enumerates it, configures the bulk endpoint pair, speaks
# BOT over Normal TRBs, and userfs picks it as the snapshot store
# (below NVMe/AHCI/EHCI, above UHCI-USB/ATA PIO), so write/savefs/
# loadfs and the FAT32 volume round-trip through xHCI bulk here.
LOG14=build/serial14.log
XHCIIMG=build/xhci.img
rm -f "$LOG14"
cp "$IMG" "$XHCIIMG"
qemu-system-x86_64 -machine pc -smp 1 -m 256M -vga std -no-reboot -no-shutdown \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  -device qemu-xhci,id=xhci0 \
  -drive file="$XHCIIMG",format=raw,if=none,id=xhcid0 \
  -device usb-storage,bus=xhci0.0,port=1,drive=xhcid0 \
  -display none -drive file="$IMG",format=raw,if=ide -boot c \
  -serial file:"$LOG14" \
  -monitor tcp:127.0.0.1:$PORT,server,nowait >/tmp/poternx-qemu14.out 2>&1 &
QPID=$!
sleep 8
send_cmd "usb"
send_cmd "write xhfile.txt from-xhci"
send_cmd "savefs"
send_cmd "loadfs"
send_cmd "cat xhfile.txt"
send_cmd "fatwrite xftest.txt xhci-fat-data"
send_cmd "fatcat xftest.txt"
send_cmd "fatrm xftest.txt"
sleep 4
python3 tools/monitor.py $PORT "quit" >/dev/null 2>&1
sleep 0.3
kill $QPID 2>/dev/null
wait $QPID 2>/dev/null

cp "$TCPLOG" build/tcpserv.log 2>/dev/null || true

if [ ! -s "$LOG" ]; then
  echo "FAIL: no serial output"
  exit 1
fi
if [ ! -s "$LOG2" ]; then
  echo "FAIL: no serial output on second boot"
  exit 1
fi
if [ ! -s "$LOG3" ]; then
  echo "FAIL: no serial output on AHCI boot"
  exit 1
fi
if [ ! -s "$LOG4" ]; then
  echo "FAIL: no serial output on NVMe boot"
  exit 1
fi
if [ "$HAVE_UEFI" -eq 1 ] && [ ! -s "$LOG5" ]; then
  echo "FAIL: no serial output on UEFI boot"
  exit 1
fi
if [ ! -s "$LOG6" ]; then
  echo "FAIL: no serial output on SATA-only boot"
  exit 1
fi
if [ ! -s "$LOG7" ]; then
  echo "FAIL: no serial output on SMP boot"
  exit 1
fi
if [ ! -s "$LOG8" ]; then
  echo "FAIL: no serial output on USB boot"
  exit 1
fi
if [ ! -s "$LOG9" ]; then
  echo "FAIL: no serial output on EHCI boot"
  exit 1
fi
if [ ! -s "$LOG10" ]; then
  echo "FAIL: no serial output on HID keyboard boot"
  exit 1
fi
if [ ! -s "$LOG11" ]; then
  echo "FAIL: no serial output on ext2 boot"
  exit 1
fi
if [ ! -s "$LOG12" ]; then
  echo "FAIL: no serial output on EHCI HID boot"
  exit 1
fi
if [ ! -s "$LOG13" ]; then
  echo "FAIL: no serial output on xHCI HID boot"
  exit 1
fi
if [ ! -s "$LOG14" ]; then
  echo "FAIL: no serial output on xHCI storage boot"
  exit 1
fi

fail=0
expect() {
  local file="${3:-$LOG}"
  if grep -qF -- "$1" "$file"; then
    printf '  ok    %s\n' "$2"
  else
    printf '  FAIL  %s\n' "$2"
    fail=1
  fi
}

echo "PoternX boot test"
expect "video      : VGA text 80x25"  "VGA text 80x25 console (no framebuffer)" "$LOG"
expect "PoternX Kernel v"            "banner printed"
expect "magic 0x31544f50"            "boot info magic"
expect "version 2, boot drive 0x80"  "boot info version and drive"
expect "GDT + TSS loaded"            "GDT + TSS"
expect "IDT loaded"                  "IDT"
expect "interrupts enabled"          "interrupts"
expect "physical memory:"            "physical allocator"
expect "kernel heap:"                "kernel heap"
expect "self-test: 9 passed, 0 failed" "self-tests"
expect "poternx>"                    "shell prompt"
expect "Hello from PoternX userland!" "ELF userland loaded"
expect "userland: 2 PT_LOAD"         "ELF PT_LOAD loader"
expect "process exited"              "userland exit syscall"
expect "PoternX userland info"       "second ELF program started"
expect "uname: PoternX 0.1"          "uname syscall"
expect "random: "                    "getrandom syscall"
expect "winsize: "                   "ioctl TIOCGWINSZ"
expect "uptime:"                     "clock_gettime syscall"
expect "PoternX Kernel v"            "userfs read syscall"
expect "PoternX user window: 32..34 MiB" "userfs contents"
expect "PoternX userland heap"       "brk program started"
expect "heap ok: 4096 bytes"         "brk user heap"
expect "writefile: creating /notes.txt" "userfs create"
expect "writefile: wrote "           "userfs write"
expect "writefile: fsync ok"         "fsync syscall"
expect "PoternX userfs is writable." "cat reads userfs"
expect "cat and ls can read it back." "cat file contents"
expect "ls: /files"                  "ls program started"
expect "  sysinfo.txt"               "ls embedded file"
expect "  notes.txt"                 "ls created file"
expect "sysinfo size:"               "stat syscall"
expect "access ok"                   "access syscall"
expect "rm ok"                       "unlink syscall"
expect "cwd: /docs"                  "chdir/getcwd syscalls"
expect "dents ok"                    "getdents in dir"
expect "dirfs done"                  "mkdir/rmdir syscalls"
expect "PoternX ABI batch 4"         "ABI batch 4 program started"
expect "mmap: zero ok at "           "anonymous mmap"
expect "mmap: second page distinct, mprotect/munmap ok" "mprotect/munmap"
expect "dup2: shared offset ok"      "dup/dup2 shared offset"
expect "uid: 0/0 gid: 0/0 tid: 1"    "uid/gid/tid stubs"
expect "arch_prctl: fs ok"           "arch_prctl syscall"
expect "poll: ready"                 "poll syscall"
expect "select: ready"               "select syscall"
expect "fcntl: ok"                   "fcntl F_DUPFD/F_GETFD/F_GETFL"
expect "fcntl: O_CLOEXEC ok"         "open O_CLOEXEC"
expect "readv/writev: ok"            "readv/writev syscalls"
expect "pread/pwrite: ok"            "pread64/pwrite64 offset kept"
expect "fcntl: O_APPEND ok"          "F_SETFL O_APPEND append"
expect "abi4 ok"                     "ABI batch 4 self-test"
expect "pxal 0.1.0 (PoternX App Installer)" "guest pxal --version"
expect "target: poternx-x86_64"      "guest pxal target architecture"
expect "installed 2 package(s), 2 binary(ies) from demo/demoapp" "guest pxal install"
expect "name:      demoapp"          "guest pxal info (local DB)"
expect "all 2 installed file(s) match the release checksums" "guest pxal verify"
expect "DEMOAPP.DB"                  "pxal local DB landed on FAT"
expect "pxal fixture app_one"        "installed app executes from FAT"
expect "repo:      demo/demoapp (GitHub API)" "guest pxal info (GitHub API)"
expect "removed demoapp: 1 file(s), local database entry deleted" "guest pxal remove"
expect "PoternX process model"       "process model program started"
expect "pid: root 1"                 "root pid"
expect "pipe: created"               "pipe syscall"
expect "pipe: read from child"       "pipe read/write"
expect "wait: child status 42"       "fork/wait status"
expect "wait: reader child status 7" "pipe blocking write"
expect "exec: child ran hello"       "execve syscall"
expect "fork: private address window" "fork address-space copy"
expect "fork: socket inherited"      "fork socket inheritance"
expect "dup: socket shared"          "dup socket sharing"
expect "exec: failed exec keeps fds" "failed execve keeps fds"
expect "exec: cloexec closed on exec" "cloexec closed by execve"
expect "bind: udp + nonblock recv ok" "bind UDP + nonblock recv"
expect "listen: nonblock accept EAGAIN ok" "listen + nonblock accept"
expect "sockopt: ok"                  "setsockopt/getsockopt"
expect "nonblock: SOCK_NONBLOCK ok"   "SOCK_NONBLOCK + ENOTCONN"
expect "tcp server: listening 18081"  "TCP server listen"
expect "tcp server: accept answered"  "TCP server accept from host"
expect "mmap: file private ok"        "file-backed mmap private"
expect "mmap: file shared flush ok"   "file-backed mmap shared flush"
expect "pipe: writev/readv ok"        "pipe vector I/O"
expect "TCP_SERVE_OK"                 "guest TCP server over TAP" "$TCPLOG"
expect "pipe: vector blocking ok"     "blocking pipe readv/writev"
expect "legacy-ok"                     "legacy userfs v2 migration"
expect "userfs: 3 KiB file ok"         "userfs v3 4 KiB file cap"
expect "signals: handler + block ok"   "signal handler and blocking"
expect "signals: default kill ok"      "signal default termination"
expect "signals: blocked read EINTR ok" "blocked syscall EINTR"
expect "signals: segv death ok"        "ring-3 fault kills SIGSEGV"
expect "sched: timer preemption ok"    "timer preemption interleave"
expect "acpi: S5 shutdown ready"       "ACPI S5 tables found at boot"
expect "process model ok"            "process model self-test"
expect "/tmp"                        "shell pwd in dir"
expect "d tmp"                       "ls / shows dir"
expect "removed /tmp"                "shell rmdir"
expect "rmdir: failed"               "rmdir non-empty fails"
expect "removed /tmp/a"              "rmdir child"
expect "cat: /: Is a directory"      "cat dir error"
expect "virtio-net: 1af4:"            "virtio-net init"
expect "net     : PCI 1af4:"           "shell net command"
expect "net arp: reply from 10.0.2.2"  "virtio-net ARP reply"
expect "bytes from 10.0.2.2"           "ICMP echo reply"
expect "0% packet loss"               "ICMP ping statistics"
expect "dns: localhost -> 127.0.0.1"  "UDP DNS lookup"
expect "dns: decoy.test -> 127.0.0.1"  "DNS reply validation"
expect "user dns: localhost -> 127.0.0.1" "socket ABI DNS"
expect "http: first response line: HTTP/" "TCP HTTP response"
expect "http: received"                "TCP HTTP statistics"
expect "user http: local port "        "getsockname syscall"
expect "user http: peer 10.0.2.100:80" "getpeername syscall"
expect "user http: shutdown ok"        "shutdown syscall"
expect "user http: HTTP/"              "socket stream HTTP"
expect "video   : VGA text 80x25"      "video command reports text mode"
expect "mode switching is not available" "video mode switch refused (text mode)"
expect "-rw-r--r--"                  "shell ls -l mode"
expect "copied /sysinfo.txt -> /c.txt" "shell cp"
expect "removed /c.txt"              "shell rm copied file"
expect "userfs saved to disk"        "userfs save"
expect "userfs restored from previous snapshot" "userfs load (undo)"
expect "keepme"                      "userfs persisted contents"
expect "userfs restored from disk"   "userfs auto-load at boot" "$LOG2"
expect "keepme"                      "persisted file survives reboot" "$LOG2"
expect "later"                       "autosaved file survives reboot" "$LOG2"
expect "ahci: SATA disk ready"       "AHCI disk identified" "$LOG3"
expect "via-ahci"                    "AHCI write/save/loadfs round-trip" "$LOG3"
expect "nvme: namespace ready"       "NVMe namespace identified" "$LOG4"
expect "via-nvme"                    "NVMe write/save/loadfs round-trip" "$LOG4"
expect "PoternX Kernel v"            "SATA-only boot reaches kernel" "$LOG6"
expect "ahci: SATA disk ready"       "SATA-only boot disk via AHCI" "$LOG6"
expect "via-sata-boot"               "SATA-only write/save/loadfs round-trip" "$LOG6"
expect "smp: 4 CPU(s) online (3 AP(s) started, BSP APIC 0), IPI probe ok" "SMP APs started via INIT/SIPI" "$LOG7"
expect "smp: 4 CPU(s) known, 4 online, IPI probe ok" "shell smp re-probe" "$LOG7"
expect "cpu3: APIC 3, online"         "shell smp lists last AP" "$LOG7"
expect "abi4 ok"                      "ABI batch 4 under SMP" "$LOG7"
expect "ac97: Intel 82801AA ready"    "AC97 controller + codec enumerated" "$LOG7"
expect "sound: AC97 codec 0x8384:0x7600" "shell sound status" "$LOG7"
expect "sound: played 880 Hz for 300 ms via AC97" "AC97 polled tone playback" "$LOG7"
expect "usb: UHCI mass storage ready" "UHCI enumeration + BOT ready" "$LOG8"
expect "sectors x 512 B"              "shell usb status" "$LOG8"
expect "usb: HID pointer ready"       "USB HID tablet enumerated" "$LOG8"
expect "last x=16384 y=8192"          "HID absolute report" "$LOG8"
expect "dhcp: offer 10.0.2.15 from 10.0.2.2" "DHCP offer over user-net" "$LOG8"
expect "dhcp: bound: 10.0.2.15/24 via 10.0.2.2" "DHCP lease applied" "$LOG8"
expect "userfs restored from previous snapshot" "loadfs over USB" "$LOG8"
expect "from-usb"                     "USB write/save/loadfs round-trip" "$LOG8"
expect "HELLO.TXT"                    "FAT volume lists baked file" "$LOG8"
expect "hello from fat32"             "FAT cat baked file" "$LOG8"
expect "fatwrite: wrote 9 bytes to test.txt" "FAT write creates file" "$LOG8"
expect "hello-fatpoternx>"            "FAT cat written file" "$LOG8"
expect "fatrm: removed test.txt"      "FAT remove frees file" "$LOG8"
expect "ehci: EHCI mass storage ready" "EHCI enumeration + BOT ready" "$LOG9"
expect "ehci: mass storage"           "shell usb EHCI status" "$LOG9"
expect "userfs restored from previous snapshot" "loadfs over EHCI" "$LOG9"
expect "from-ehci"                    "EHCI write/save/loadfs round-trip" "$LOG9"
expect "fatwrite: wrote 13 bytes to eftest.txt" "FAT write over EHCI disk" "$LOG9"
expect "ehci-fat-datapoternx>"        "FAT cat over EHCI disk" "$LOG9"
expect "fatrm: removed eftest.txt"    "FAT remove over EHCI disk" "$LOG9"
expect "usb: HID keyboard ready (addr 1)" "HID keyboard enumeration" "$LOG10"
expect "last key=40"                  "HID keyboard reports consumed" "$LOG10"
expect "net     : PCI 1af4:"          "HID-typed shell command executes" "$LOG10"
expect "POTERNX EXT2"                 "ext2 volume label listed" "$LOG11"
expect "hello from ext2"              "ext2 cat baked file" "$LOG11"
expect "ext2 docs live here"          "ext2 cat subdirectory file" "$LOG11"
expect "00000000"                     "ext2 indirect file first line" "$LOG11"
expect "00001399"                     "ext2 indirect file last line" "$LOG11"
expect "ehci: HID keyboard ready"     "EHCI HID keyboard enumerated" "$LOG12"
expect "ehci: HID pointer ready"      "EHCI HID pointer enumerated" "$LOG12"
expect "last x=16384 y=8192"          "EHCI HID absolute report" "$LOG12"
expect "last key=40"                  "EHCI HID keyboard reports consumed" "$LOG12"
expect "net     : PCI 1af4:"          "EHCI HID-typed shell command executes" "$LOG12"
expect "usb: no UHCI controller"      "EHCI-only boot has no UHCI" "$LOG12"
expect "xhci: HID keyboard ready"     "xHCI HID keyboard enumerated" "$LOG13"
expect "xhci: HID pointer ready"      "xHCI HID pointer enumerated" "$LOG13"
expect "last x=16384 y=8192"          "xHCI HID absolute report" "$LOG13"
expect "last key=40"                  "xHCI HID keyboard reports consumed" "$LOG13"
expect "net     : PCI 1af4:"          "xHCI HID-typed shell command executes" "$LOG13"
expect "ehci: no EHCI controller"     "xHCI-only boot has no EHCI" "$LOG13"
expect "xhci: xHCI mass storage ready" "xHCI enumeration + BOT ready" "$LOG14"
expect "xhci: mass storage"           "shell usb xHCI status" "$LOG14"
expect "userfs restored from previous snapshot" "loadfs over xHCI" "$LOG14"
expect "from-xhci"                    "xHCI write/save/loadfs round-trip" "$LOG14"
expect "fatwrite: wrote 13 bytes to xftest.txt" "FAT write over xHCI disk" "$LOG14"
expect "xhci-fat-datapoternx>"        "FAT cat over xHCI disk" "$LOG14"
expect "fatrm: removed xftest.txt"    "FAT remove over xHCI disk" "$LOG14"
if [ "$HAVE_UEFI" -eq 1 ]; then
expect "firmware   : UEFI handoff"    "UEFI boot into kernel" "$LOG5"
expect "acpi: S5 shutdown ready"      "UEFI RSDP handed to kernel" "$LOG5"
expect "via-uefi"                     "UEFI write/save/loadfs round-trip" "$LOG5"
fi

# Text-mode invariants: the kernel must never bring up a framebuffer or
# graphics device, and the console must be the VGA text buffer.
echo "text mode"
grep -F "video      :" "$LOG" | head -1 | sed 's/^/  info  /'
if grep -qE "linear framebuffer|virtio-gpu|GOP framebuffer|VBE" "$LOG"; then
  echo "  FAIL  graphics device or framebuffer seen in serial log"
  fail=1
else
  echo "  ok    no framebuffer / virtio-gpu / VBE in boot log"
fi
for f in "$LOG" "$LOG2"; do
  [ -f "$f" ] || continue
  if grep -qwE "splash|bootanim|gui|logo_rle" "$f"; then
    echo "  FAIL  splash/GUI trace in $f"
    fail=1
  fi
done

if [ "$fail" -eq 0 ]; then
  echo "PASS"
else
  echo "FAIL: see $LOG"
fi
exit $fail
