#pragma once

#include "types.h"

typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 vector, error;
    u64 rip, cs, rflags, rsp, ss;
} PACKED regs_t;

void idt_init(void);
/* Reload IDTR from the table idt_init built (SMP APs). */
void idt_apply(void);
void isr_dispatch(regs_t *regs);

#define SMP_IPI_VECTOR 240
