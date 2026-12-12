#include "panic.h"
#include "acpi.h"
#include "console.h"
#include "vga.h"
#include "gfx.h"
#include "io.h"
#include "version.h"

typedef struct {
    u16 limit;
    u64 base;
} PACKED idtr_zero_t;

static void panic_begin(void)
{
    irq_disable();
    console_set_stream(NULL);
    if (gfx_available()) {
        gfx_fill_rgb(0x0000AA);         /* white on blue */
        console_set_color(0x1F);
        gfx_home();
        gfx_set_cursor_enabled(0);
    } else {
        vga_set_enabled(1);
        vga_fill(0x1F);                 /* white on blue */
        vga_set_color(0x1F);
        vga_set_cursor(0, 0);
    }
}

void kpanic(const char *fmt, ...)
{
    panic_begin();
    kputs("\n");
    kputs("  ==============================================\n");
    kputs("       P O T E R N X   K E R N E L   P A N I C\n");
    kputs("  ==============================================\n\n  ");

    va_list ap;
    va_start(ap, fmt);
    console_vprintf(fmt, ap);
    va_end(ap);

    kputs("\n\n  The system has been halted.\n");
    kputs("  PoternX Kernel v" POTERNX_VERSION "\n");
    for (;;) {
        halt();
    }
}

void kpanic_regs(regs_t *r, const char *what)
{
    panic_begin();
    kprintf("\n  *** POTERNX KERNEL PANIC ***\n");
    kprintf("  %s\n\n", what);
    kprintf("  vector=%llu  error=%#llx\n", r->vector, r->error);
    kprintf("  RAX=%016llx  RBX=%016llx\n", r->rax, r->rbx);
    kprintf("  RCX=%016llx  RDX=%016llx\n", r->rcx, r->rdx);
    kprintf("  RSI=%016llx  RDI=%016llx\n", r->rsi, r->rdi);
    kprintf("  RBP=%016llx  RSP=%016llx\n", r->rbp, r->rsp);
    kprintf("  R8 =%016llx  R9 =%016llx\n", r->r8, r->r9);
    kprintf("  R10=%016llx  R11=%016llx\n", r->r10, r->r11);
    kprintf("  R12=%016llx  R13=%016llx\n", r->r12, r->r13);
    kprintf("  R14=%016llx  R15=%016llx\n", r->r14, r->r15);
    kprintf("  RIP=%016llx  CS=%04llx  RFLAGS=%016llx\n", r->rip, r->cs, r->rflags);
    kprintf("  SS =%04llx\n", r->ss);
    kprintf("\n  System halted.\n");
    for (;;) {
        halt();
    }
}

void halt_forever(void)
{
    irq_disable();
    for (;;) {
        halt();
    }
}

void reboot(void)
{
    kputs("\nrebooting...\n");
    irq_disable();

    /* Firmware reset register (FADT) when the tables provide one. */
    if (acpi_reboot()) {
        for (volatile int i = 0; i < 1000000; i++) {
            cpu_relax();
        }
    }

    while (inb(0x64) & 0x02) {
        cpu_relax();
    }
    outb(0x64, 0xFE);

    /* fallback: triple fault */
    idtr_zero_t null_idt = { 0, 0 };
    __asm__ volatile("lidt %0" : : "m"(null_idt) : "memory");
    __asm__ volatile("int $0x03");
    halt_forever();
}

void poweroff(void)
{
    kputs("\npowering off (ACPI S5, QEMU isa-debug-exit fallback)...\n");
    irq_disable();
    acpi_shutdown();                /* real S5 on hardware, legacy ports otherwise */
    outw(0xF4, 0x10);               /* QEMU isa-debug-exit when present */
    for (volatile int i = 0; i < 1000000; i++) {
        cpu_relax();
    }
    halt_forever();
}
