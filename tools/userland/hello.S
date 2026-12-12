# Minimal static Linux-ABI test program for PoternX userland.
# It uses only write(1, ...) and exit(0), so no libc is involved.
    .text
    .global _start
_start:
    movq $1, %rax              # SYS_write
    movq $1, %rdi              # stdout
    leaq message(%rip), %rsi
    movq $message_len, %rdx
    syscall

    movq $60, %rax             # SYS_exit
    xorl %edi, %edi
    syscall

    hlt
    jmp .

    .section .rodata
message:
    .ascii "Hello from PoternX userland!\n"
    .set message_len, . - message

    .section .note.GNU-stack,"",@progbits
