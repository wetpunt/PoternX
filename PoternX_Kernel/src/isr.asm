; Low-level interrupt entry stubs for PoternX Kernel.
; Every stub builds the same stack frame:
;   [vector][error][rip][cs][rflags][rsp][ss]  (after the saved GPRs)
BITS 64

section .text
extern isr_dispatch

%macro ISR_NOERR 2
global isr%1
isr%1:
    push qword 0
    push qword %2
    jmp isr_common
%endmacro

%macro ISR_ERR 2
global isr%1
isr%1:
    push qword %2
    jmp isr_common
%endmacro

ISR_NOERR 0, 0
ISR_NOERR 1, 1
ISR_NOERR 2, 2
ISR_NOERR 3, 3
ISR_NOERR 4, 4
ISR_NOERR 5, 5
ISR_NOERR 6, 6
ISR_NOERR 7, 7
ISR_ERR   8, 8
ISR_NOERR 9, 9
ISR_ERR   10, 10
ISR_ERR   11, 11
ISR_ERR   12, 12
ISR_ERR   13, 13
ISR_ERR   14, 14
ISR_NOERR 15, 15
ISR_NOERR 16, 16
ISR_ERR   17, 17
ISR_NOERR 18, 18
ISR_NOERR 19, 19
ISR_NOERR 20, 20
ISR_ERR   21, 21
ISR_NOERR 22, 22
ISR_NOERR 23, 23
ISR_NOERR 24, 24
ISR_NOERR 25, 25
ISR_NOERR 26, 26
ISR_NOERR 27, 27
ISR_NOERR 28, 28
ISR_ERR   29, 29
ISR_ERR   30, 30
ISR_NOERR 31, 31

%macro IRQ_STUB 2
global irq%1
irq%1:
    push qword 0
    push qword %2
    jmp isr_common
%endmacro

IRQ_STUB 0, 32
IRQ_STUB 1, 33
IRQ_STUB 2, 34
IRQ_STUB 3, 35
IRQ_STUB 4, 36
IRQ_STUB 5, 37
IRQ_STUB 6, 38
IRQ_STUB 7, 39
IRQ_STUB 8, 40
IRQ_STUB 9, 41
IRQ_STUB 10, 42
IRQ_STUB 11, 43
IRQ_STUB 12, 44
IRQ_STUB 13, 45
IRQ_STUB 14, 46
IRQ_STUB 15, 47

; SMP diagnostic IPI (LAPIC vector 240, see smp.c)
global isr_smp_ipi
isr_smp_ipi:
    push qword 0
    push qword 240
    jmp isr_common

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    cld
    mov rdi, rsp
    mov rbp, rsp
    and rsp, -16
    call isr_dispatch
    mov rsp, rbp

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    iretq

section .note.GNU-stack noalloc noexec nowrite progbits
