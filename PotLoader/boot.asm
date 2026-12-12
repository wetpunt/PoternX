; ============================================================
;  PotLoader - stage 1 (MBR boot sector)
;  Loads stage 2 from LBA 1 to 0x0000:0x8000 and jumps to it.
; ============================================================
[BITS 16]
[ORG 0x7C00]

STAGE2_LBA      equ 1
STAGE2_SECTORS  equ 32          ; 16 KiB reserved for stage 2

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [boot_drive], dl

    mov si, msg_loader
    call print

    ; INT 13h extensions available?
    mov ah, 0x41
    mov bx, 0x55AA
    mov dl, [boot_drive]
    int 0x13
    jc  .fail
    cmp bx, 0xAA55
    jne .fail

    ; read stage 2
    mov word [dap.count], STAGE2_SECTORS
    mov word [dap.offset], 0x8000
    mov word [dap.segment], 0x0000
    mov dword [dap.lba], STAGE2_LBA
    mov si, dap
    mov ah, 0x42
    mov dl, [boot_drive]
    int 0x13
    jc  .fail

    mov si, msg_ok
    call print
    jmp 0x0000:0x8000

.fail:
    mov si, msg_err
    call print
.hang:
    cli
    hlt
    jmp .hang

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

boot_drive  db 0
msg_loader  db 'PotLoader v0.1', 13, 10, 0
msg_ok      db 'stage2...', 13, 10, 0
msg_err     db 'PotLoader: disk read error!', 13, 10, 0

align 4
dap:
    db 16
    db 0
.count      dw STAGE2_SECTORS
.offset     dw 0x8000
.segment    dw 0x0000
.lba        dq STAGE2_LBA

times 510-($-$$) db 0
dw 0xAA55
