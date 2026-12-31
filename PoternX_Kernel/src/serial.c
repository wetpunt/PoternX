#include "serial.h"
#include "io.h"

#define COM1 0x3F8

static int serial_present;

void serial_init(void)
{
    outb(COM1 + 1, 0x00);   /* disable interrupts */
    outb(COM1 + 3, 0x80);   /* enable DLAB */
    outb(COM1 + 0, 0x01);   /* divisor low: 115200 baud */
    outb(COM1 + 1, 0x00);   /* divisor high */
    outb(COM1 + 3, 0x03);   /* 8N1 */
    outb(COM1 + 2, 0xC7);   /* FIFO enable, clear, 14-byte threshold */
    outb(COM1 + 4, 0x0B);   /* IRQs enabled, RTS/DSR set */

    /* loopback test */
    outb(COM1 + 4, 0x1E);
    outb(COM1 + 0, 0xAE);
    if (inb(COM1 + 0) == 0xAE) {
        serial_present = 1;
    } else {
        serial_present = 0;   /* loopback test failed, disable serial */
    }
    outb(COM1 + 4, 0x0B);
}

void serial_putc(char c)
{
    if (!serial_present) {
        return;
    }
    while ((inb(COM1 + 5) & 0x20) == 0) {
        cpu_relax();
    }
    outb(COM1, (u8)c);
}

void serial_write(const char *s)
{
    while (*s) {
        serial_putc(*s++);
    }
}

int serial_poll(void)
{
    if (!serial_present || (inb(COM1 + 5) & 0x01) == 0) {
        return -1;
    }
    return (int)inb(COM1);
}

void serial_write_hex(u64 value)
{
    static const char digits[] = "0123456789abcdef";
    char buf[17];
    for (int i = 15; i >= 0; i--) {
        buf[i] = digits[value & 0xF];
        value >>= 4;
    }
    buf[16] = '\0';
    serial_write("0x");
    serial_write(buf);
}
