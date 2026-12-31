#include "idt.h"
#include "gdt.h"
#include "io.h"
#include "console.h"
#include "vga.h"
#include "pic.h"
#include "pit.h"
#include "keyboard.h"
#include "mouse.h"
#include "panic.h"
#include "smp.h"

typedef struct {
    u16 offset_low;
    u16 selector;
    u8  ist;
    u8  type_attr;
    u16 offset_mid;
    u32 offset_high;
    u32 zero;
} PACKED idt_entry_t;

typedef struct {
    u16 limit;
    u64 base;
} PACKED idtr_t;

static idt_entry_t idt[256];
static idtr_t idtr;

extern void isr0(void);
extern void isr1(void);
extern void isr2(void);
extern void isr3(void);
extern void isr4(void);
extern void isr5(void);
extern void isr6(void);
extern void isr7(void);
extern void isr8(void);
extern void isr9(void);
extern void isr10(void);
extern void isr11(void);
extern void isr12(void);
extern void isr13(void);
extern void isr14(void);
extern void isr15(void);
extern void isr16(void);
extern void isr17(void);
extern void isr18(void);
extern void isr19(void);
extern void isr20(void);
extern void isr21(void);
extern void isr22(void);
extern void isr23(void);
extern void isr24(void);
extern void isr25(void);
extern void isr26(void);
extern void isr27(void);
extern void isr28(void);
extern void isr29(void);
extern void isr30(void);
extern void isr31(void);

extern void irq0(void);
extern void irq1(void);
extern void irq2(void);
extern void irq3(void);
extern void irq4(void);
extern void irq5(void);
extern void irq6(void);
extern void irq7(void);
extern void irq8(void);
extern void irq9(void);
extern void irq10(void);
extern void irq11(void);
extern void irq12(void);
extern void irq13(void);
extern void irq14(void);
extern void irq15(void);
extern void isr_smp_ipi(void);

static void idt_set_gate(u8 vector, void (*handler)(void), u8 type_attr)
{
    u64 addr = (u64)(uintptr_t)handler;
    idt[vector].offset_low  = (u16)(addr & 0xFFFF);
    idt[vector].selector    = GDT_KERNEL_CODE;
    idt[vector].ist         = 0;
    idt[vector].type_attr   = type_attr;
    idt[vector].offset_mid  = (u16)((addr >> 16) & 0xFFFF);
    idt[vector].offset_high = (u32)(addr >> 32);
    idt[vector].zero        = 0;
}

void idt_init(void)
{
    void (*exceptions[32])(void) = {
        isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
        isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };
    void (*irqs[16])(void) = {
        irq0,  irq1,  irq2,  irq3,  irq4,  irq5,  irq6,  irq7,
        irq8,  irq9,  irq10, irq11, irq12, irq13, irq14, irq15
    };

    for (int i = 0; i < 256; i++) {
        idt[i].offset_low  = 0;
        idt[i].selector    = 0;
        idt[i].ist         = 0;
        idt[i].type_attr   = 0;
        idt[i].offset_mid  = 0;
        idt[i].offset_high = 0;
        idt[i].zero        = 0;
    }

    for (int i = 0; i < 32; i++) {
        idt_set_gate((u8)i, exceptions[i], 0x8E);
    }
    for (int i = 0; i < 16; i++) {
        idt_set_gate((u8)(32 + i), irqs[i], 0x8E);
    }
    idt_set_gate(SMP_IPI_VECTOR, isr_smp_ipi, 0x8E);

    idtr.limit = (u16)(sizeof(idt) - 1);
    idtr.base  = (u64)(uintptr_t)idt;
    idt_apply();
}

void idt_apply(void)
{
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}

static const char *exception_name(u64 vector)
{
    static const char *names[32] = {
        "divide error (#DE)",
        "debug (#DB)",
        "non-maskable interrupt",
        "breakpoint (#BP)",
        "overflow (#OF)",
        "bound range exceeded (#BR)",
        "invalid opcode (#UD)",
        "device not available (#NM)",
        "double fault (#DF)",
        "coprocessor segment overrun",
        "invalid TSS (#TS)",
        "segment not present (#NP)",
        "stack-segment fault (#SS)",
        "general protection fault (#GP)",
        "page fault (#PF)",
        "reserved",
        "x87 floating-point exception (#MF)",
        "alignment check (#AC)",
        "machine check (#MC)",
        "SIMD floating-point exception (#XM)",
        "virtualization exception (#VE)",
        "control protection exception (#CP)",
        "reserved", "reserved", "reserved", "reserved",
        "reserved", "reserved", "reserved",
        "hypervisor injection exception",
        "VMM communication exception (#VC)",
        "security exception (#SX)"
    };
    return vector < 32 ? names[vector] : "unknown";
}

extern int poternx_user_fault(u64 cr2, u64 error, u64 rip);
extern void poternx_timer_preempt(regs_t *regs);

static void exception_handler(regs_t *regs)
{
    u64 cr2 = read_cr2();

    /* COW window faults (and ring-3 SIGSEGV delivery) are resolved by
     * userland.c; returning retries the faulting instruction. */
    if (regs->vector == 14 && poternx_user_fault(cr2, regs->error, regs->rip)) {
        return;
    }

    kprintf_colored(VGA_LIGHT_RED, "\n*** CPU EXCEPTION %llu: %s ***\n",
                    regs->vector, exception_name(regs->vector));
    if (regs->vector == 14) {
        kprintf("page fault address (CR2) = %p\n", (void *)(uintptr_t)cr2);
    }
    kpanic_regs(regs, exception_name(regs->vector));
}

void isr_dispatch(regs_t *regs)
{
    if (regs->vector < 32) {
        exception_handler(regs);
        return;
    }

    if (regs->vector >= 32 && regs->vector < 48) {
        u8 irq = (u8)(regs->vector - 32);
        switch (irq) {
        case 0:
            pit_irq();
            poternx_timer_preempt(regs);
            break;
        case 1:
            keyboard_irq();
            break;
        case 12:
            mouse_irq();
            break;
        default:
            break;
        }
        pic_eoi(irq);
        return;
    }

    if (regs->vector == SMP_IPI_VECTOR) {
        smp_handle_ipi();
        return;
    }

    kprintf("spurious interrupt vector %llu\n", regs->vector);
}
