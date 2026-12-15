#include "types.h"
#include "acpi.h"
#include "ac97.h"
#include "usb.h"
#include "ehci.h"
#include "xhci.h"
#include "ahci.h"
#include "nvme.h"
#include "bootinfo.h"
#include "console.h"
#include "gfx.h"
#include "string.h"
#include "io.h"
#include "gdt.h"
#include "idt.h"
#include "pic.h"
#include "pit.h"
#include "keyboard.h"
#include "mouse.h"
#include "pmm.h"
#include "heap.h"
#include "cpu.h"
#include "smp.h"
#include "virtio_net.h"
#include "rtc.h"
#include "panic.h"
#include "shell.h"
#include "userland.h"
#include "selftest.h"
#include "version.h"
#include "bootanim.h"

pot_bootinfo_t *g_bootinfo;

static void ok(const char *what)
{
    bootanim_tick();                 /* advance the splash between stages */
    kprintf_colored(VGA_LIGHT_GREEN, "[  ok  ] ");
    kprintf("%s\n", what);
}

static void banner(void)
{
    kprintf_colored(VGA_LIGHT_CYAN,
        "\n"
        "   ____        _              _  __\n"
        "  |  _ \\ ___  | |_ ___ _ __ _| | \\ \\/ /\n"
        "  | |_) / _ \\ | __/ _ \\ '__| | |  \\  /\n"
        "  |  __/ (_) || ||  __/ |  | |_|  /  \\\n"
        "  |_|   \\___/  \\__\\___|_|   \\___| /_/\\_\\\n");
    kprintf_colored(VGA_WHITE, "  PoternX Kernel v%s \"%s\"", POTERNX_VERSION, POTERNX_CODENAME);
    kprintf("   |   PotLoader v%s\n", POTLOADER_VERSION);
    kputs("  x86-64 long mode  -  custom bootloader  -  100% freestanding\n");
    kputs("  ------------------------------------------------------------\n\n");
}

void kmain(pot_bootinfo_t *bi)
{
    g_bootinfo = bi;

    console_init();
    console_clear();

    /* splash first: boot messages still go to serial, never over the
     * black logo/indicator screen; VBE/GOP and VGA text skip it. */
    bootanim_begin();
    banner();

    if (!bi || bi->magic != POT_BOOT_MAGIC) {
        kpanic("invalid PotLoader boot info at %p (magic %#x)",
               (void *)bi, bi ? bi->magic : 0);
    }

    kprintf("boot info  : magic %#x, version %u, boot drive 0x%x\n",
            bi->magic, bi->version, bi->boot_drive);
    if (bi->boot_drive == POT_BOOT_DRIVE_UEFI) {
        kputs("firmware   : UEFI handoff (OVMF-style)\n");
    }
    kprintf("kernel     : %p .. %p (%llu KiB)\n",
            (void *)(uintptr_t)bi->kernel_phys,
            (void *)(uintptr_t)(bi->kernel_phys + bi->kernel_size),
            bi->kernel_size / 1024);
    kprintf("E820       : %u entries at %p\n", bi->memmap_count,
            (void *)(uintptr_t)bi->memmap_addr);
    if (gfx_available()) {
        kprintf("video      : %s %ux%u at %p, %u bpp, pitch %u\n",
                gfx_backend_name(), gfx_width(), gfx_height(),
                (void *)(uintptr_t)gfx_addr(), gfx_bpp(), gfx_pitch());
        kprintf("console    : %ux%u cells, %s font, serial mirror\n\n",
                gfx_cols(), gfx_rows(), gfx_font_name());
    } else {
        kprintf("video      : VGA text %ux%u at %p (no framebuffer)\n\n",
                bi->vga_width, bi->vga_height, (void *)(uintptr_t)bi->vga_base);
    }

    gdt_init();
    ok("GDT + TSS loaded");

    idt_init();
    ok("IDT loaded (32 exceptions, 16 IRQs)");

    /* CR0.WP: ring-0 writes must respect read-only user pages so the
     * copy-on-write fork fault path also covers kernel copy_to_user. */
    {
        u64 cr0;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        cr0 |= 1ULL << 16;
        __asm__ volatile("mov %0, %%cr0" ::"r"(cr0) : "memory");
    }

    acpi_init();

    pic_remap();
    pit_init();
    keyboard_init();
    if (gfx_available()) {
        mouse_init(gfx_width(), gfx_height());
    } else {
        mouse_init(bi->vga_width ? bi->vga_width : 80,
                   bi->vga_height ? bi->vga_height : 25);
    }
    pic_set_mask(0xEFF8);       /* IRQ0, IRQ1, IRQ2, IRQ12 */
    ok("PIC remapped, PIT at 100 Hz, PS/2 keyboard ready");
    if (mouse_present()) {
        ok("PS/2 mouse ready (IRQ12)");
    }

    irq_enable();
    ok("interrupts enabled");
    kputs("\n");

    pmm_init(bi);
    kprintf_colored(VGA_LIGHT_GREEN, "[  ok  ] ");
    kprintf("physical memory: %llu MiB usable, %llu pages free\n",
            pmm_total_bytes() / (1024 * 1024), pmm_free_pages_count());

    heap_init();
    kprintf_colored(VGA_LIGHT_GREEN, "[  ok  ] ");
    kprintf("kernel heap: %llu KiB at %p\n",
            heap_total_bytes() / 1024, (void *)(uintptr_t)heap_start());

    ahci_init();
    nvme_init();
    ac97_init();
    usb_init();                      /* before userfs_load: USB may be
                                        the snapshot disk (fallback) */

    ehci_init();                     /* high-speed USB, same place */
    xhci_init();                     /* xHCI HID endpoints, same place */

    {
        int rc = userfs_load();
        if (rc == 0) {
            ok("userfs restored from disk");
        } else if (rc == 1) {
            kputs("userfs: no saved snapshot, using embedded seed\n");
        } else {
            kputs("userfs: snapshot unreadable, using embedded seed\n");
        }
    }

    cpu_init();
    cpu_print_info();
    smp_init();
    bootanim_tick();

    if (vnet_init()) {
        ok("virtio-net ready");
    }

    kputs("RTC        : ");
    rtc_print();

    selftest_quick();
    kputs("\n");
    bootanim_tick();

    /* Keep the splash up for at least one full 1.2 s indicator cycle
     * even when the rest of boot is fast, then hand the framebuffer
     * back to the console/desktop. */
    {
        u64 start = pit_ticks();
        while (pit_ticks() - start < 120u) {
            bootanim_tick();
        }
    }
    bootanim_end();

    shell_run();
}
