#include "pic.h"
#include "io.h"

void pic_remap(void)
{
    outb(PIC1_COMMAND, 0x11);
    io_wait();
    outb(PIC2_COMMAND, 0x11);
    io_wait();
    outb(PIC1_DATA, 0x20);      /* master vector offset 32 */
    io_wait();
    outb(PIC2_DATA, 0x28);      /* slave vector offset 40 */
    io_wait();
    outb(PIC1_DATA, 0x04);      /* master has slave on IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02);      /* slave identity */
    io_wait();
    outb(PIC1_DATA, 0x01);
    io_wait();
    outb(PIC2_DATA, 0x01);
    io_wait();

    outb(PIC1_DATA, 0x00);
    outb(PIC2_DATA, 0x00);
}

void pic_set_mask(u16 mask)
{
    outb(PIC1_DATA, (u8)(mask & 0xFF));
    outb(PIC2_DATA, (u8)((mask >> 8) & 0xFF));
}

void pic_mask_irq(u8 irq)
{
    u16 port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    u8 bit = (u8)(irq & 7);
    u8 value = inb(port);
    outb(port, (u8)(value | (1u << bit)));
}

void pic_unmask_irq(u8 irq)
{
    u16 port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    u8 bit = (u8)(irq & 7);
    u8 value = inb(port);
    outb(port, (u8)(value & ~(1u << bit)));
}

void pic_eoi(u8 irq)
{
    if (irq >= 8) {
        outb(PIC2_COMMAND, 0x20);
    }
    outb(PIC1_COMMAND, 0x20);
}
