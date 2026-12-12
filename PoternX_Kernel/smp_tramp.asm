; ============================================================
;  PoternX SMP trampoline template (assembled flat, copied to
;  0x8000 by smp.c and entered via LAPIC SIPI vector 8).
;  The BSP patches the magic placeholders before each SIPI:
;    0x5354414B  per-AP stack top (both 32- and 64-bit movs)
;    0x43524333  AP startup CR3 (PAE/long-mode dual-purpose tables)
;    0x43524334  BSP CR3 value (loaded in the 64-bit stub)
;    0x41504943  this AP's APIC id (-> RDI for smp_ap_entry)
;    0xE57E00000000A917  smp_ap_entry address (qword)
;    0x47445054  GDT descriptor base field
;    0x47445442  GDT start marker (patched back to 0 = null desc)
;  Layout: selectors 0x08 code32, 0x10 data32, 0x18 code64, 0x20 data.
; ============================================================
[BITS 16]
[ORG 0x8000]

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7000              ; scratch 16-bit stack below 0x8000
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1                   ; PE
    mov cr0, eax
    jmp 0x08:pm_entry

[BITS 32]
pm_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x5354414B         ; patched: AP stack top
    mov eax, cr4
    or eax, 0x20                ; CR4.PAE
    mov cr4, eax
    mov ecx, 0xC0000080         ; EFER
    rdmsr
    or eax, 0x100               ; LME (EFER bit 8; bit 0 is SCE!)
    wrmsr
    mov eax, 0x43524333         ; patched: AP startup CR3 (ap_pt)
    mov cr3, eax
    mov eax, cr0
    and eax, 0x9FFFFFFF         ; clear CD|NW (set in the AP INIT state;
                                ; firmware clears them on the BSP)
    or eax, 0x80000001          ; PG | PE
    mov cr0, eax
    jmp 0x18:lm_entry

[BITS 64]
lm_entry:
    mov ax, 0x20                ; data64 selector, as in PotLoader
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, 0x5354414B         ; patched: AP stack top (sign-extended)
    mov rax, 0x43524334         ; patched: BSP CR3
    mov cr3, rax                ; now on the full BSP tables
    and rsp, -16
    sub rsp, 8                  ; rsp%16 == 8 at entry, as after a call
    mov edi, 0x41504943         ; patched: APIC id argument
    mov rax, 0xE57E00000000A917 ; patched: smp_ap_entry
    jmp rax

hang:
    cli
    hlt
    jmp hang

align 8
gdt_desc:
    dw 5 * 8 - 1                ; limit: 5 entries
    dd 0x47445054               ; patched: GDT linear base

gdt:
    dd 0x47445442               ; patched back to 0 (null descriptor)
    dd 0                        ; null descriptor is 8 bytes total
    dq 0x00CF9A000000FFFF       ; code32  (selector 0x08)
    dq 0x00CF92000000FFFF       ; data32  (selector 0x10)
    dq 0x00AF9A000000FFFF       ; code64  (selector 0x18, L=1, as in stage2)
    dq 0x00CF92000000FFFF       ; data64  (selector 0x20)
