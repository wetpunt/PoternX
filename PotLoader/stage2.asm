; ============================================================
;  PotLoader - stage 2
;  - collects the BIOS E820 memory map
;  - grabs the 8x16 VGA font for the kernel's graphics console
;  - selects a VBE linear framebuffer mode (if available)
;  - enables A20, loads the kernel via AHCI DMA (SATA) or ATA PIO
;  - builds identity page tables (first GiB, the framebuffer GiB and the
;    0xC0000000..0xFFFFFFFF PCI MMIO window used by virtio-gpu)
;  - enters x86-64 long mode and passes a boot info block
; ============================================================
[BITS 16]
[ORG 0x8000]

%ifndef KERNEL_SECTORS
%define KERNEL_SECTORS 512
%endif

%ifndef KERNEL_SIZE
%define KERNEL_SIZE 0x200000
%endif

KERNEL_LBA      equ 33          ; stage 2 occupies LBA 1..32
KERNEL_PHYS     equ 0x100000
PML4_PHYS       equ 0x70000
PDPT_PHYS       equ 0x71000
PD_PHYS         equ 0x72000      ; first 1 GiB
FBPD_PHYS       equ 0x73000      ; the 1 GiB window holding the framebuffer
TOPPD_PHYS      equ 0x74000      ; 0xC0000000..0xFFFFFFFF (PCI MMIO, virtio)
BOOTINFO_PHYS   equ 0x4000
MEMMAP_PHYS     equ 0x5000
VBE_CTRL        equ 0x5800       ; VBE controller info (512 bytes)
FONT_PHYS       equ 0x6000       ; 96 glyphs x bytes-per-char
VBE_MODEINFO    equ 0x6C00       ; VBE mode info block (256 bytes)
STACK_TOP       equ 0x90000
; AHCI DMA work areas (free RAM below the page tables at 0x70000)
AHCI_CMDLIST    equ 0x10000
AHCI_FIS        equ 0x11000
AHCI_CMDTAB     equ 0x12000
AHCI_PROBE      equ 0x14000

; boot info offsets
BI_FB_ADDR      equ 80
BI_FB_WIDTH     equ 88
BI_FB_HEIGHT    equ 92
BI_FB_PITCH     equ 96
BI_FB_BPP       equ 100
BI_FB_RPOS      equ 104
BI_FB_RSIZE     equ 108
BI_FB_GPOS      equ 112
BI_FB_GSIZE     equ 116
BI_FB_BPOS      equ 120
BI_FB_BSIZE     equ 124
BI_FB_AVAIL     equ 128
BI_FONT_ADDR    equ 132
BI_FONT_WIDTH   equ 136
BI_FONT_HEIGHT  equ 140
BI_TEXT_MODE    equ 144

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7000
    sti
    mov [boot_drive], dl

%ifdef POT_DEBUG
    call dbg_init
    mov al, 'S'
    call dbg
%endif

    call clear_screen
    mov si, msg_stage2
    call print

    ; ---- enable A20 (fast A20 gate) ----
    in al, 0x92
    test al, 2
    jnz .a20_done
    or al, 2
    and al, 0xFE
    out 0x92, al
.a20_done:
    mov si, msg_a20
    call print

    ; ---- E820 memory map ----
    xor ebx, ebx
    xor bp, bp                  ; entry counter
    mov di, MEMMAP_PHYS
.e820_loop:
    xor ax, ax
    mov es, ax
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, 24
    mov dword [di + 20], 1      ; request ACPI 3.0 attributes
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    cmp ecx, 20
    jb .e820_done
    inc bp
    add di, 24
    cmp bp, 64
    jae .e820_done
    test ebx, ebx
    jnz .e820_loop
.e820_done:
    mov [mmap_count], bp
    mov si, msg_e820
    call print

    ; ---- font and framebuffer are optional extras ----
    call get_font
    call setup_vbe

    ; ---- enter 32-bit protected mode ----
    cli
    lgdt [gdtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm_start

; ------------------------------------------------------------
; Copy the 8x16 ROM font (glyphs 32..127) so the kernel can draw
; text into a linear framebuffer. INT 10h AX=1130h BH=06h.
; ------------------------------------------------------------
get_font:
    push ds
    push es
    xor ax, ax
    mov es, ax
    mov ax, 0x1130
    mov bh, 0x06
    int 0x10
    jc .bad
    mov ax, es
    test ax, ax
    jz .bad
    test bp, bp
    jz .bad
    mov [font_size], cx         ; bytes per glyph
    mov [font_rows], dl         ; glyph height in pixels
    test cx, cx
    jz .bad
    cmp cx, 32
    ja .bad

    mov ax, 96
    mul cx                      ; DX:AX = 96 * bytes_per_glyph
    test dx, dx
    jnz .bad
    mov [copy_len], ax

    mov si, bp
    mov ax, cx
    shl ax, 5                   ; skip glyphs 0..31
    add si, ax
    mov ax, es
    mov ds, ax
    xor ax, ax
    mov es, ax                  ; copy into segment 0
    mov di, FONT_PHYS
    mov cx, [cs:copy_len]
    cld
    rep movsb
    pop es
    pop ds

    mov byte [font_ok], 1
%ifdef POT_DEBUG
    mov al, 'F'
    call dbg
%endif
    ret
.bad:
    mov byte [font_ok], 0
%ifdef POT_DEBUG
    mov al, 'f'
    call dbg
%endif
    pop es
    pop ds
    ret

; ------------------------------------------------------------
; Pick the largest 32bpp direct-colour VBE mode up to 1280x1024
; that has a linear framebuffer, then switch to it.
; ------------------------------------------------------------
setup_vbe:
    mov word [vbe_mode], 0xFFFF
    mov dword [best_area], 0

    cmp byte [font_ok], 0
    je .none

    xor ax, ax
    mov es, ax
    mov ax, 0x4F00
    mov di, VBE_CTRL
    int 0x10
    cmp ax, 0x004F
    jne .vbe_fail
    cmp dword [VBE_CTRL], 0x41534556        ; 'VESA'
    jne .vbe_fail
%ifdef POT_DEBUG
    mov al, 'V'
    call dbg
%endif

    mov ax, [VBE_CTRL + 0x10]               ; mode list segment
    mov fs, ax
    mov si, [VBE_CTRL + 0x0E]               ; mode list offset
    mov word [scan_count], 0

.scan:
    inc word [scan_count]
    cmp word [scan_count], 512              ; never trust the terminator alone
    ja .scan_done
    mov cx, [fs:si]
    cmp cx, 0xFFFF
    je .scan_done
    add si, 2
    mov [cur_mode], cx
    push si

    xor ax, ax
    mov es, ax
    mov ax, 0x4F01
    mov cx, [cur_mode]
    mov di, VBE_MODEINFO
    int 0x10
    pop si
    cmp ax, 0x004F
    jne .scan

%ifdef POT_DEBUG
    mov al, ' '
    call dbg
    mov ax, [cur_mode]
    call dbg_hex16
    mov al, ':'
    call dbg
    mov al, [VBE_MODEINFO + 0x19]
    call dbg_byte
    mov al, ','
    call dbg
    mov al, [VBE_MODEINFO + 0x1B]
    call dbg_byte
%endif

    mov ax, [VBE_MODEINFO + 0x00]           ; attributes
    test ax, 0x0001                         ; mode supported
    jz .scan
    test ax, 0x0080                         ; linear framebuffer
    jz .scan

    cmp byte [VBE_MODEINFO + 0x1B], 6       ; direct colour
    jne .scan
    cmp byte [VBE_MODEINFO + 0x19], 32      ; 32 bpp
    jne .scan

    mov ax, [VBE_MODEINFO + 0x12]           ; width
    cmp ax, 640
    jb .scan
    cmp ax, 1280
    ja .scan
    mov bx, [VBE_MODEINFO + 0x14]           ; height
    cmp bx, 480
    jb .scan
    cmp bx, 1024
    ja .scan

    movzx eax, word [VBE_MODEINFO + 0x12]
    movzx ebx, word [VBE_MODEINFO + 0x14]
    imul eax, ebx
    cmp eax, [best_area]
    jbe .scan
    mov [best_area], eax
    mov ax, [cur_mode]
    mov [vbe_mode], ax
    jmp .scan

.scan_done:
    cmp word [vbe_mode], 0xFFFF
    je .vbe_fail
%ifdef POT_DEBUG
    mov al, 'M'
    call dbg
%endif

    mov bx, [vbe_mode]
    or bx, 0x4000                           ; request linear framebuffer
    mov ax, 0x4F02
    int 0x10
    cmp ax, 0x004F
    jne .vbe_fail
%ifdef POT_DEBUG
    mov al, 'S'
    call dbg
%endif

    ; re-read the block: the pitch and base are now authoritative
    xor ax, ax
    mov es, ax
    mov ax, 0x4F01
    mov cx, [vbe_mode]
    mov di, VBE_MODEINFO
    int 0x10
    cmp ax, 0x004F
    jne .vbe_fail

    mov eax, [VBE_MODEINFO + 0x28]          ; PhysBasePtr
    test eax, eax
    jz .vbe_fail

    mov [BOOTINFO_PHYS + BI_FB_ADDR], eax
    mov dword [BOOTINFO_PHYS + BI_FB_ADDR + 4], 0

    movzx eax, word [VBE_MODEINFO + 0x12]
    mov [BOOTINFO_PHYS + BI_FB_WIDTH], eax
    movzx eax, word [VBE_MODEINFO + 0x14]
    mov [BOOTINFO_PHYS + BI_FB_HEIGHT], eax
    movzx eax, word [VBE_MODEINFO + 0x10]
    mov [BOOTINFO_PHYS + BI_FB_PITCH], eax
    movzx eax, byte [VBE_MODEINFO + 0x19]
    mov [BOOTINFO_PHYS + BI_FB_BPP], eax

    movzx eax, byte [VBE_MODEINFO + 0x1F]
    mov [BOOTINFO_PHYS + BI_FB_RSIZE], eax
    movzx eax, byte [VBE_MODEINFO + 0x20]
    mov [BOOTINFO_PHYS + BI_FB_RPOS], eax
    movzx eax, byte [VBE_MODEINFO + 0x21]
    mov [BOOTINFO_PHYS + BI_FB_GSIZE], eax
    movzx eax, byte [VBE_MODEINFO + 0x22]
    mov [BOOTINFO_PHYS + BI_FB_GPOS], eax
    movzx eax, byte [VBE_MODEINFO + 0x23]
    mov [BOOTINFO_PHYS + BI_FB_BSIZE], eax
    movzx eax, byte [VBE_MODEINFO + 0x24]
    mov [BOOTINFO_PHYS + BI_FB_BPOS], eax

    mov dword [BOOTINFO_PHYS + BI_FB_AVAIL], 1
    mov dword [BOOTINFO_PHYS + BI_TEXT_MODE], 0
    ret

.none:
    mov dword [BOOTINFO_PHYS + BI_FB_ADDR], 0
    mov dword [BOOTINFO_PHYS + BI_FB_ADDR + 4], 0
    mov dword [BOOTINFO_PHYS + BI_FB_AVAIL], 0
    mov dword [BOOTINFO_PHYS + BI_TEXT_MODE], 1
    ret

.vbe_fail:
%ifdef POT_DEBUG
    mov al, 'X'
    call dbg
%endif
    jmp .none

%ifdef POT_DEBUG
dbg_init:
    mov dx, 0x3FB
    mov al, 0x80
    out dx, al
    mov dx, 0x3F8
    mov al, 1
    out dx, al
    mov dx, 0x3F9
    xor al, al
    out dx, al
    mov dx, 0x3FB
    mov al, 3
    out dx, al
    mov dx, 0x3FA
    mov al, 0xC7
    out dx, al
    ret

; AL = character
dbg:
    push ax
    push dx
    mov ah, al
.w:
    mov dx, 0x3FD
    in al, dx
    test al, 0x20
    jz .w
    mov al, ah
    mov dx, 0x3F8
    out dx, al
    pop dx
    pop ax
    ret

dbg_byte:                       ; AL = byte -> two hex digits
    push ax
    mov al, al
    shr al, 4
    call dbg_nibble
    pop ax
    push ax
    call dbg_nibble
    pop ax
    ret

dbg_nibble:
    push ax
    and al, 0x0F
    cmp al, 10
    jb .digit
    add al, 'a' - 10
    jmp .out
.digit:
    add al, '0'
.out:
    call dbg
    pop ax
    ret

dbg_hex16:                      ; AX -> four hex digits
    push ax
    mov al, ah
    call dbg_byte
    pop ax
    call dbg_byte
    ret
%endif

; ------------------------------------------------------------
[BITS 32]
pm_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7000

    ; progress marker in the top-right VGA cell
    mov byte [0xB8000 + 79*2], 'P'
    mov byte [0xB8000 + 79*2 + 1], 0x0A

    ; ---- load the kernel: AHCI DMA when a SATA controller and disk
    ; are present (SATA-only boots), otherwise the original ATA PIO.
    ; An AHCI read failure restarts the whole load over PIO. ----
%ifdef POT_DEBUG
    mov al, 'A'
    call dbg32
%endif
    call ahci_try_init
    cmp dword [ahci_ok], 1
    je .ahci_load
.pio_load:
    mov dword [load_lba], KERNEL_LBA
    mov dword [load_dest], KERNEL_PHYS
    mov ecx, KERNEL_SECTORS
.load_loop:
    mov ebx, [load_lba]
    mov edi, [load_dest]
    call ata_read_sector
    cmp dword [ata_error], 0
    jne .disk_error
    add dword [load_dest], 512
    inc dword [load_lba]
    dec ecx
    jnz .load_loop
    jmp .loaded
.ahci_load:
%ifdef POT_DEBUG
    mov al, 'L'
    call dbg32
%endif
    mov dword [load_lba], KERNEL_LBA
    mov dword [load_dest], KERNEL_PHYS
    mov ecx, KERNEL_SECTORS
.ahci_loop:
    mov ebx, [load_lba]
    mov edi, [load_dest]
    call ahci_read_sector
    cmp dword [ahci_error], 0
    jne .pio_load
    add dword [load_dest], 512
    inc dword [load_lba]
    dec ecx
    jnz .ahci_loop
.loaded:
%ifdef POT_DEBUG
    mov al, 'K'
    call dbg32
%endif

    ; ---- identity map the first 1 GiB with 2 MiB pages ----
    mov edi, PML4_PHYS
    xor eax, eax
    mov ecx, 5 * 1024           ; PML4, PDPT, PD, FB PD, top PD
    cld
    rep stosd

    mov dword [PML4_PHYS], PDPT_PHYS | 0x03
    mov dword [PDPT_PHYS], PD_PHYS   | 0x03

    mov edi, PD_PHYS
    mov eax, 0x00000083         ; present | rw | 2 MiB page
    mov ecx, 512
.pd_fill:
    mov [edi], eax
    mov dword [edi + 4], 0
    add eax, 0x200000
    add edi, 8
    dec ecx
    jnz .pd_fill

    ; ---- map the 1 GiB window that contains the framebuffer ----
    mov eax, [BOOTINFO_PHYS + BI_FB_ADDR]
    test eax, eax
    jz .no_fb_map
    shr eax, 30
    and eax, 3
    test eax, eax
    jz .no_fb_map               ; index 0 is already covered by PD_PHYS

    mov edx, eax
    shl edx, 30                 ; 1 GiB-aligned base
    or edx, 0x83
    mov edi, FBPD_PHYS
    mov ecx, 512
.fbpd_fill:
    mov [edi], edx
    mov dword [edi + 4], 0
    add edx, 0x200000
    add edi, 8
    dec ecx
    jnz .fbpd_fill

    ; PDPT[index] = FBPD_PHYS | present | rw
    shl eax, 3
    add eax, PDPT_PHYS
    mov dword [eax], FBPD_PHYS | 0x03
    mov dword [eax + 4], 0
.no_fb_map:

    ; ---- always map 0xC0000000..0xFFFFFFFF ----
    ; That is where QEMU puts the PCI MMIO window, so the kernel can reach
    ; the virtio-gpu registers even when there is no VBE framebuffer at all.
    cmp dword [PDPT_PHYS + 3 * 8], 0
    jne .top_mapped
    mov edx, 0xC0000000 | 0x83
    mov edi, TOPPD_PHYS
    mov ecx, 512
.top_fill:
    mov [edi], edx
    mov dword [edi + 4], 0
    add edx, 0x200000
    add edi, 8
    dec ecx
    jnz .top_fill
    mov dword [PDPT_PHYS + 3 * 8], TOPPD_PHYS | 0x03
    mov dword [PDPT_PHYS + 3 * 8 + 4], 0
.top_mapped:

    ; ---- boot info block ----
    mov dword [BOOTINFO_PHYS + 0],  0x31544F50   ; 'POT1'
    mov dword [BOOTINFO_PHYS + 4],  2
    mov dword [BOOTINFO_PHYS + 8],  MEMMAP_PHYS
    mov eax, [mmap_count]
    mov [BOOTINFO_PHYS + 12], eax
    mov dword [BOOTINFO_PHYS + 16], 24
    mov eax, [boot_drive]
    mov [BOOTINFO_PHYS + 20], eax

    mov dword [BOOTINFO_PHYS + 24], KERNEL_PHYS
    mov dword [BOOTINFO_PHYS + 28], 0
    mov dword [BOOTINFO_PHYS + 32], KERNEL_SIZE
    mov dword [BOOTINFO_PHYS + 36], 0
    mov dword [BOOTINFO_PHYS + 40], KERNEL_PHYS
    mov dword [BOOTINFO_PHYS + 44], 0
    mov dword [BOOTINFO_PHYS + 48], STACK_TOP
    mov dword [BOOTINFO_PHYS + 52], 0
    mov dword [BOOTINFO_PHYS + 56], 0xB8000
    mov dword [BOOTINFO_PHYS + 60], 0
    mov dword [BOOTINFO_PHYS + 64], 80
    mov dword [BOOTINFO_PHYS + 68], 25
    mov dword [BOOTINFO_PHYS + 72], 0
    mov dword [BOOTINFO_PHYS + 76], 0

    ; ---- font info ----
    mov dword [BOOTINFO_PHYS + BI_FONT_ADDR], FONT_PHYS
    mov dword [BOOTINFO_PHYS + BI_FONT_WIDTH], 8
    ; bytes per glyph == glyph height for an 8xN ROM font; DL is unreliable
    movzx eax, word [font_size]
    test eax, eax
    jnz .font_ok
    mov eax, 16
.font_ok:
    mov [BOOTINFO_PHYS + BI_FONT_HEIGHT], eax

    ; ---- enable long mode ----
    mov eax, cr4
    or eax, 0x20                ; PAE
    mov cr4, eax

    mov ecx, 0xC0000080         ; EFER
    rdmsr
    or eax, 0x100               ; LME
    wrmsr

    mov eax, PML4_PHYS
    mov cr3, eax

    mov eax, cr0
    or eax, 0x80000001          ; PG | PE
    mov cr0, eax

    jmp 0x18:long_mode

.disk_error:
    mov byte [0xB8000 + 79*2], 'E'
    mov byte [0xB8000 + 79*2 + 1], 0x0C
.hang32:
    cli
    hlt
    jmp .hang32

%ifdef POT_DEBUG
; AL = char -> serial.  32-bit twin of dbg (which lives in the
; 16-bit part); preserves eax/edx.
dbg32:
    push eax
    push edx
    mov ah, al
.w:
    mov dx, 0x3FD
    in al, dx
    test al, 0x20
    jz .w
    mov al, ah
    mov dx, 0x3F8
    out dx, al
    pop edx
    pop eax
    ret

; EAX = value -> 8 hex digits on serial, preserves eax/edx/ecx
dbg32_hex32:
    push eax
    push edx
    push ecx
    mov ecx, 8
.hx:
    rol eax, 4
    mov edx, eax
    and edx, 0x0F
    cmp edx, 10
    jb .hd
    add edx, 'a' - 10
    jmp .ho
.hd:
    add edx, '0'
.ho:
    push eax
    mov eax, edx
    call dbg32
    pop eax
    dec ecx
    jnz .hx
    pop ecx
    pop edx
    pop eax
    ret
%endif

; ------------------------------------------------------------
; AHCI (SATA DMA) kernel loader, polled, slot 0 only.  Mirrors the
; register sequence of the kernel driver (PoternX_Kernel/src/ahci.c)
; but with fixed work buffers in low RAM and no IDENTIFY: showing a
; SATA signature on a present port is enough to trust READ DMA EXT.
; ------------------------------------------------------------

; EAX = PCI config dword at [cfg_bus]:[cfg_dev].[cfg_func] + [cfg_reg]
pci_cfg_read32:
    push ebx
    push ecx
    push edx
    push esi
    push edi
    mov eax, [cfg_bus]
    shl eax, 16
    mov ebx, [cfg_dev]
    shl ebx, 11
    or eax, ebx
    mov ebx, [cfg_func]
    shl ebx, 8
    or eax, ebx
    or eax, [cfg_reg]
    or eax, 0x80000000
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    ret

; PCI config dword write: EDX = value, preserves all registers
pci_cfg_write32:
    push eax
    push ebx
    push ecx
    push edx
    push esi
    push edi
    mov eax, [cfg_bus]
    shl eax, 16
    mov ebx, [cfg_dev]
    shl ebx, 11
    or eax, ebx
    mov ebx, [cfg_func]
    shl ebx, 8
    or eax, ebx
    or eax, [cfg_reg]
    or eax, 0x80000000
    mov ebx, edx                          ; value survives the dx loads
    mov dx, 0xCF8
    out dx, eax
    mov eax, ebx
    mov dx, 0xCFC
    out dx, eax
    pop edi
    pop esi
    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

; Scan all bus/dev/func for PCI class 0x010601 (SATA AHCI).
; On success [ahci_found]=1, [ahci_abar]=BAR5, device enabled.
ahci_find:
    pushad
    pushfd
    mov dword [cfg_bus], 0
.bus_loop:
    mov dword [cfg_dev], 0
.dev_loop:
    mov dword [cfg_func], 0
.func_loop:
    mov dword [cfg_reg], 8
    call pci_cfg_read32
    shr eax, 16
    cmp eax, 0x0106
    je .found
    inc dword [cfg_func]
    cmp dword [cfg_func], 8
    jb .func_loop
    inc dword [cfg_dev]
    cmp dword [cfg_dev], 32
    jb .dev_loop
    inc dword [cfg_bus]
    cmp dword [cfg_bus], 256
    jb .bus_loop
    jmp .done
.found:
    mov dword [cfg_reg], 4
    call pci_cfg_read32
    or eax, 0x06                        ; memory space + bus master
    mov edx, eax
    call pci_cfg_write32
    mov dword [cfg_reg], 0x24           ; BAR5
    call pci_cfg_read32
    and eax, 0xFFFFF000
    mov [ahci_abar], eax
    test eax, eax
    jz .next_func
    mov dword [ahci_found], 1
    jmp .done
.next_func:
    inc dword [cfg_func]
    cmp dword [cfg_func], 8
    jb .func_loop
    inc dword [cfg_dev]
    cmp dword [cfg_dev], 32
    jb .dev_loop
    inc dword [cfg_bus]
    cmp dword [cfg_bus], 256
    jb .bus_loop
.done:
    popfd
    popad
    ret

; Bring up the first SATA port.  Sets [ahci_ok]=1 when slot 0 can issue.
ahci_try_init:
    pushad
    pushfd
    mov dword [ahci_ok], 0
    mov dword [ahci_found], 0
    call ahci_find
    cmp dword [ahci_found], 1
    jne .done
%ifdef POT_DEBUG
    mov al, 'a'
    call dbg32
    mov al, '<'
    call dbg32
    mov eax, [cfg_bus]
    call dbg32_hex32
    mov al, ':'
    call dbg32
    mov eax, [cfg_dev]
    call dbg32_hex32
    mov al, ':'
    call dbg32
    mov eax, [cfg_func]
    call dbg32_hex32
    mov al, ':'
    call dbg32
    mov eax, [ahci_abar]
    call dbg32_hex32
    mov al, '>'
    call dbg32
%endif
    mov esi, [ahci_abar]
    ; Just set AHCI enable.  No HBA reset (HR): the kernel driver
    ; does not do one either, and a reset drops every phy even when
    ; the firmware already linked the boot port up -- it would then
    ; stay DET=1 until a COMRESET pulse nobody issues here.
    mov eax, [esi + 4]
    or eax, 0x80000000
    mov [esi + 4], eax
%ifdef POT_DEBUG
    mov al, 'R'
    call dbg32
%endif
%ifdef POT_DEBUG
    mov al, '['
    call dbg32
    mov eax, [esi + 0x00]
    call dbg32_hex32
    mov al, ':'
    call dbg32
    mov eax, [esi + 0x0C]
    call dbg32_hex32
    mov al, ']'
    call dbg32
%endif
    mov eax, [esi + 0x0C]               ; PI: ports implemented
    mov [ahci_pi], eax
    mov dword [ahci_port], 0
.port_loop:
    mov eax, [ahci_port]
    cmp eax, 32
    jae .done
    mov ecx, [ahci_port]
    mov ebx, 1
    shl ebx, cl
    test [ahci_pi], ebx
    jnz .pi_ok
%ifdef POT_DEBUG
    mov al, 'x'
    call dbg32
%endif
    jmp .next_port
.pi_ok:
    mov eax, [ahci_port]
    shl eax, 7
    add eax, esi
    add eax, 0x100
    mov [ahci_portbase], eax
    mov edx, eax
    cmp dword [edx + 0x24], 0x00000101  ; PxSIG: SATA disk
    je .sig_ok
%ifdef POT_DEBUG
    mov al, 's'
    call dbg32
%endif
    jmp .next_port
.sig_ok:
    mov eax, [edx + 0x28]               ; PxSSTS
    and eax, 0x0F
    cmp eax, 3                          ; DET: present
    je .det_ok
%ifdef POT_DEBUG
    mov al, 'd'
    call dbg32
%endif
    jmp .next_port
.det_ok:
    cmp dword [edx + 0x20], 0xFF        ; PxTFD floating bus
    jne .init_port
%ifdef POT_DEBUG
    mov al, 'f'
    call dbg32
%endif
.next_port:
    inc dword [ahci_port]
    jmp .port_loop
.init_port:
%ifdef POT_DEBUG
    mov al, 'P'
    call dbg32
%endif
    mov edx, [ahci_portbase]
    ; stop the port: clear ST, wait for CR; clear FRE, wait for FR
    mov eax, [edx + 0x18]               ; PxCMD
    test eax, 1
    jz .stop_fre
    and eax, 0xFFFFFFFE
    mov [edx + 0x18], eax
    mov ecx, 0x100000
.wait_cr:
    mov eax, [edx + 0x18]
    test eax, 0x8000
    jz .stop_fre
    dec ecx
    jnz .wait_cr
.stop_fre:
    mov eax, [edx + 0x18]
    test eax, 0x10
    jz .zero
    and eax, 0xFFFFFFEF
    mov [edx + 0x18], eax
    mov ecx, 0x100000
.wait_fr:
    mov eax, [edx + 0x18]
    test eax, 0x4000
    jz .zero
    dec ecx
    jnz .wait_fr
.zero:
    cld
    xor eax, eax
    mov edi, AHCI_CMDLIST
    mov ecx, 1024
    rep stosd
    mov edi, AHCI_FIS
    mov ecx, 1024
    rep stosd
    mov edi, AHCI_CMDTAB
    mov ecx, 64
    rep stosd
    mov edx, [ahci_portbase]
    mov dword [edx + 0x00], AHCI_CMDLIST
    mov dword [edx + 0x04], 0
    mov dword [edx + 0x08], AHCI_FIS
    mov dword [edx + 0x0C], 0
    mov dword [edx + 0x30], 0xFFFFFFFF  ; PxSERR clear
    mov dword [edx + 0x10], 0xFFFFFFFF  ; PxIS clear
    mov dword [edx + 0x14], 0           ; PxIE: polled
    mov dword [edx + 0x18], 0x11        ; PxCMD: FRE | ST
    mov ecx, 0x100000
.wait_bsy:
    mov eax, [edx + 0x20]
    test eax, 0x80
    jz .ready
    dec ecx
    jnz .wait_bsy
    jmp .done
.ready:
%ifdef POT_DEBUG
    mov al, 'I'
    call dbg32
%endif
    ; Fingerprint the first kernel sector before trusting this disk:
    ; a SATA data disk in a machine that booted from IDE/USB must not
    ; supply a garbage kernel.  entry.asm _start begins
    ;   cli; cld; mov rsp, imm64; xor rbp, rbp
    ; (fa fc 48 bc <imm64> 48 31 ed) -- the stack immediate at +4 is
    ; excluded, the zero high half at +8 is checked.
    mov ebx, KERNEL_LBA
    mov edi, AHCI_PROBE
    call ahci_read_sector
    cmp dword [ahci_error], 0
    jne .done
    cmp dword [AHCI_PROBE], 0xBC48FCFA
    jne .done
    cmp dword [AHCI_PROBE + 8], 0
    jne .done
    mov dword [ahci_ok], 1
.done:
    popfd
    popad
    ret

; READ DMA EXT (0x25), one sector, slot 0.
;   EBX = LBA, EDI = destination linear address
ahci_read_sector:
    pushad
    pushfd
    mov dword [ahci_error], 0
    mov [ahci_dest], edi
    mov [ahci_lba_saved], ebx
    mov edx, [ahci_portbase]
    mov ecx, 0x100000
.wait_bsy:
    mov eax, [edx + 0x20]
    test eax, 0x80
    jz .wb_done
    dec ecx
    jnz .wait_bsy
    jmp .err
.wb_done:
    cld
    mov edi, AHCI_CMDTAB
    xor eax, eax
    mov ecx, 64
    rep stosd
    ; register FIS: type H2D, C=1, command 0x25, LBA + count=1
    mov byte [AHCI_CMDTAB + 0], 0x27
    mov byte [AHCI_CMDTAB + 1], 0x80
    mov byte [AHCI_CMDTAB + 2], 0x25
    mov eax, [ahci_lba_saved]
    mov [AHCI_CMDTAB + 4], al
    shr eax, 8
    mov [AHCI_CMDTAB + 5], al
    shr eax, 8
    mov [AHCI_CMDTAB + 6], al
    mov byte [AHCI_CMDTAB + 7], 0x40     ; device: LBA mode
    shr eax, 8
    mov [AHCI_CMDTAB + 8], al
    mov byte [AHCI_CMDTAB + 12], 1      ; sector count low
    ; PRDT entry 0 at table+128: addr=dest, 512 bytes - 1
    mov eax, [ahci_dest]
    mov [AHCI_CMDTAB + 128], eax
    mov dword [AHCI_CMDTAB + 132], 0
    mov dword [AHCI_CMDTAB + 136], 0
    mov dword [AHCI_CMDTAB + 140], 0x800001FF
    ; command header slot 0: CFL=5, PRDTL=1, read, 512 bytes
    mov esi, AHCI_CMDLIST
    xor eax, eax
    mov ecx, 8
.hdr_zero:
    mov [esi], eax
    add esi, 4
    dec ecx
    jnz .hdr_zero
    mov dword [AHCI_CMDLIST + 0], 0x10005
    mov dword [AHCI_CMDLIST + 4], 512
    mov dword [AHCI_CMDLIST + 8], AHCI_CMDTAB
    mov dword [AHCI_CMDLIST + 12], 0
    mov edx, [ahci_portbase]
    mov dword [edx + 0x30], 0xFFFFFFFF
    mov dword [edx + 0x10], 0xFFFFFFFF
    mfence
    mov dword [edx + 0x38], 1           ; PxCI slot 0
    mov ecx, 0x400000
.poll:
    mov eax, [edx + 0x38]
    test eax, 1
    jz .poll_done
    mov eax, [edx + 0x10]
    test eax, 0x40000000                ; PxIS TFES
    jnz .err
    mov eax, [edx + 0x20]
    test eax, 1                         ; PxTFD ERR
    jnz .err
    dec ecx
    jnz .poll
    jmp .err
.poll_done:
    mov eax, [edx + 0x10]
    test eax, 0x40000000
    jnz .err
    mov eax, [edx + 0x20]
    test eax, 1
    jnz .err
    popfd
    popad
    ret
.err:
    mov dword [ahci_error], 1
    popfd
    popad
    ret

; ------------------------------------------------------------
; ATA PIO: read one 512-byte sector
;   EBX = LBA, EDI = destination linear address
; ------------------------------------------------------------
ata_read_sector:
    pushad
    pushfd
    cli

    ; wait for BSY to clear
    mov dx, 0x1F7
    mov ecx, 0x400000
.wait_bsy:
    in al, dx
    test al, 0x80
    jz .ready
    loop .wait_bsy
    jmp .error
.ready:
    ; select master, LBA mode, high LBA bits
    mov eax, ebx
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, 0x1F6
    out dx, al
    ; 400 ns delay
    mov dx, 0x1F7
    in al, dx
    in al, dx
    in al, dx
    in al, dx

    mov dx, 0x1F2
    mov al, 1
    out dx, al
    mov eax, ebx
    mov dx, 0x1F3
    out dx, al
    shr eax, 8
    mov dx, 0x1F4
    out dx, al
    shr eax, 8
    mov dx, 0x1F5
    out dx, al

    mov dx, 0x1F7
    mov al, 0x20
    out dx, al

    mov ecx, 0x400000
.wait_drq:
    in al, dx
    test al, 0x80
    jnz .next
    test al, 0x01
    jnz .error
    test al, 0x08
    jnz .read
.next:
    loop .wait_drq
    jmp .error

.read:
    mov dx, 0x1F0
    mov ecx, 256                ; 32-bit address size -> REP uses ECX
    cld
    rep insw
    popfd
    popad
    ret

.error:
    mov dword [ata_error], 1
    popfd
    popad
    ret

; ------------------------------------------------------------
[BITS 64]
long_mode:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, STACK_TOP
    xor rbp, rbp
    mov rdi, BOOTINFO_PHYS
    mov rax, KERNEL_PHYS
    jmp rax

; ------------------------------------------------------------
[BITS 16]
; SI = zero terminated string
print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp print
.done:
    ret

clear_screen:
    mov ax, 0x0003
    int 0x10
    ret

; ------------------------------------------------------------
align 8
gdt:
    dq 0x0000000000000000       ; 0x00 null
    ; 0x08 32-bit code
    dw 0xFFFF, 0x0000
    db 0x00, 0x9A, 0xCF, 0x00
    ; 0x10 32-bit data
    dw 0xFFFF, 0x0000
    db 0x00, 0x92, 0xCF, 0x00
    ; 0x18 64-bit code
    dw 0xFFFF, 0x0000
    db 0x00, 0x9A, 0xAF, 0x00
    ; 0x20 64-bit data
    dw 0xFFFF, 0x0000
    db 0x00, 0x92, 0xCF, 0x00
gdt_end:

gdtr:
    dw gdt_end - gdt - 1
    dd gdt

boot_drive  dd 0
mmap_count  dw 0
ata_error   dd 0
load_lba    dd 0
load_dest   dd 0

cfg_bus     dd 0
cfg_dev     dd 0
cfg_func    dd 0
cfg_reg     dd 0
ahci_abar   dd 0
ahci_found  dd 0
ahci_ok     dd 0
ahci_error  dd 0
ahci_pi     dd 0
ahci_port   dd 0
ahci_portbase dd 0
ahci_dest   dd 0
ahci_lba_saved dd 0

font_ok     db 0
font_size   dw 0
font_rows   db 0
copy_len    dw 0

vbe_mode    dw 0xFFFF
cur_mode    dw 0
scan_count  dw 0
best_area   dd 0

msg_stage2  db 'PotLoader: stage2', 13, 10, 0
msg_a20     db 'A20 enabled', 13, 10, 0
msg_e820    db 'E820 collected', 13, 10, 0

times (32*512)-($-$$) db 0
