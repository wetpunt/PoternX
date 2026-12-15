; PoternX Kernel entry point (64-bit long mode).
BITS 64

section .text.entry
global _start
extern kmain
extern __bss_start
extern __bss_end

_start:
    cli
    cld
    mov rsp, stack_top
    xor rbp, rbp

    ; keep the boot info pointer, then clear .bss
    mov rbx, rdi
    mov rdi, __bss_start
    mov rcx, __bss_end
    sub rcx, rdi
    xor eax, eax
    rep stosb

    mov rdi, rbx
    call kmain

.hang:
    cli
    hlt
    jmp .hang

section .bss
align 16
stack_bottom:
    ; 31 KiB instead of 32: keeps the boot splash inside the fixed
    ; 0x700-page OVMF allocation window at 0x100000.
    resb 31744
stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
