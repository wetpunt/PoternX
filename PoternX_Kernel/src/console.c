#include "console.h"
#include "vga.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"

static void default_putc(char c, void *ctx)
{
    (void)ctx;
    if (gfx_available()) {
        gfx_putc(c);
        /* virtio-gpu only shows what has been transferred to the host;
         * on VBE this is a no-op. */
        gfx_flush();
    } else {
        vga_putc(c);
    }
    if (c == '\n') {
        serial_putc('\r');
    }
    serial_putc(c);
}

static void default_set_color(u8 color, void *ctx)
{
    (void)ctx;
    if (gfx_available()) {
        gfx_set_color(color);
    } else {
        vga_set_color(color);
    }
}

static void default_clear(void *ctx)
{
    (void)ctx;
    if (gfx_available()) {
        gfx_clear();
        gfx_flush();
    } else {
        vga_clear();
    }
}

static console_stream_t g_default_stream = {
    default_putc, default_set_color, default_clear, NULL, VGA_LIGHT_GRAY
};

static console_stream_t *g_stream = &g_default_stream;

void console_init(void)
{
    serial_init();
    vga_init(0xB8000, 80, 25);
    gfx_init();
    console_set_stream(NULL);
    console_stream_set_color(&g_default_stream, VGA_LIGHT_GRAY);
    console_stream_clear(&g_default_stream);
}

void console_stream_init(console_stream_t *s,
                         void (*putc)(char c, void *ctx),
                         void (*set_color)(u8 color, void *ctx),
                         void (*clear)(void *ctx),
                         void *ctx)
{
    s->putc = putc;
    s->set_color = set_color;
    s->clear = clear;
    s->ctx = ctx;
    s->color = VGA_LIGHT_GRAY;
}

console_stream_t *console_set_stream(console_stream_t *s)
{
    console_stream_t *old = g_stream;
    g_stream = s ? s : &g_default_stream;
    return old;
}

console_stream_t *console_get_stream(void)
{
    return g_stream;
}

void console_stream_putc(console_stream_t *s, char c)
{
    if (!s) {
        s = &g_default_stream;
    }
    if (s->putc) {
        s->putc(c, s->ctx);
    }
}

void console_stream_write(console_stream_t *s, const char *str)
{
    if (!str) {
        return;
    }
    while (*str) {
        console_stream_putc(s, *str++);
    }
}

void console_stream_set_color(console_stream_t *s, u8 color)
{
    if (!s) {
        s = &g_default_stream;
    }
    s->color = color;
    if (s->set_color) {
        s->set_color(color, s->ctx);
    }
}

u8 console_stream_get_color(const console_stream_t *s)
{
    return s ? s->color : g_default_stream.color;
}

void console_stream_reset_color(console_stream_t *s)
{
    console_stream_set_color(s, VGA_LIGHT_GRAY);
}

void console_stream_clear(console_stream_t *s)
{
    if (!s) {
        s = &g_default_stream;
    }
    if (s->clear) {
        s->clear(s->ctx);
    } else {
        console_stream_putc(s, '\f');
    }
}

void console_stream_puts_colored(console_stream_t *s, u8 color, const char *str)
{
    u8 old = console_stream_get_color(s);
    console_stream_set_color(s, color);
    console_stream_write(s, str);
    console_stream_set_color(s, old);
}

static void stream_pad(console_stream_t *s, int count, char c)
{
    while (count-- > 0) {
        console_stream_putc(s, c);
    }
}

static void stream_emit_uint(console_stream_t *s, u64 value, int base,
                             int upper, int width, char padc, int prefix,
                             int negative)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char buf[32];
    int n = 0;

    if (value == 0) {
        buf[n++] = '0';
    }
    while (value != 0) {
        buf[n++] = digits[value % (u64)base];
        value /= (u64)base;
    }

    int len = n + (negative ? 1 : 0);
    if (prefix) {
        console_stream_putc(s, '0');
        console_stream_putc(s, 'x');
    }
    if (negative) {
        console_stream_putc(s, '-');
    }
    if (width > len) {
        stream_pad(s, width - len, padc);
    }
    while (n > 0) {
        console_stream_putc(s, buf[--n]);
    }
}

void console_stream_vprintf(console_stream_t *s, const char *fmt, va_list ap)
{
    while (*fmt) {
        if (*fmt != '%') {
            console_stream_putc(s, *fmt++);
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            console_stream_putc(s, '%');
            fmt++;
            continue;
        }

        int width = 0;
        char padc = ' ';
        int left = 0;
        int prefix = 0;

        if (*fmt == '-') {
            left = 1;
            fmt++;
        }
        if (*fmt == '0') {
            padc = '0';
            fmt++;
        }
        if (*fmt == '#') {
            prefix = 1;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        int longs = 0;
        while (*fmt == 'l') {
            longs++;
            fmt++;
        }
        if (*fmt == 'z') {
            longs = 2;
            fmt++;
        }

        char conv = *fmt;
        if (!conv) {
            break;
        }
        fmt++;

        switch (conv) {
        case 's': {
            const char *str = va_arg(ap, const char *);
            if (!str) {
                str = "(null)";
            }
            int len = (int)strlen(str);
            if (!left && width > len) {
                stream_pad(s, width - len, ' ');
            }
            console_stream_write(s, str);
            if (left && width > len) {
                stream_pad(s, width - len, ' ');
            }
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            console_stream_putc(s, c);
            break;
        }
        case 'd':
        case 'i': {
            i64 v;
            if (longs >= 2) {
                v = va_arg(ap, long long);
            } else if (longs == 1) {
                v = va_arg(ap, long);
            } else {
                v = va_arg(ap, int);
            }
            int neg = v < 0;
            u64 mag = neg ? (~(u64)v + 1) : (u64)v;
            stream_emit_uint(s, mag, 10, 0, width, padc, 0, neg);
            break;
        }
        case 'u': {
            u64 v = (longs >= 2) ? va_arg(ap, unsigned long long)
                                 : (longs == 1) ? va_arg(ap, unsigned long)
                                                : va_arg(ap, unsigned int);
            stream_emit_uint(s, v, 10, 0, width, padc, 0, 0);
            break;
        }
        case 'x':
        case 'X': {
            u64 v = (longs >= 2) ? va_arg(ap, unsigned long long)
                                 : (longs == 1) ? va_arg(ap, unsigned long)
                                                : va_arg(ap, unsigned int);
            stream_emit_uint(s, v, 16, conv == 'X', width, padc, prefix, 0);
            break;
        }
        case 'p': {
            u64 v = (u64)(uintptr_t)va_arg(ap, void *);
            stream_emit_uint(s, v, 16, 0, 16, '0', 1, 0);
            break;
        }
        default:
            console_stream_putc(s, '%');
            console_stream_putc(s, conv);
            break;
        }
    }
}

void console_stream_printf(console_stream_t *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    console_stream_vprintf(s, fmt, ap);
    va_end(ap);
}

void console_stream_printf_colored(console_stream_t *s, u8 color,
                                   const char *fmt, ...)
{
    u8 old = console_stream_get_color(s);
    console_stream_set_color(s, color);
    va_list ap;
    va_start(ap, fmt);
    console_stream_vprintf(s, fmt, ap);
    va_end(ap);
    console_stream_set_color(s, old);
}

void console_clear(void)
{
    console_stream_clear(g_stream);
}

void console_putc(char c)
{
    console_stream_putc(g_stream, c);
}

void console_write(const char *s)
{
    console_stream_write(g_stream, s);
}

void console_set_color(u8 color)
{
    console_stream_set_color(g_stream, color);
}

u8 console_get_color(void)
{
    return console_stream_get_color(g_stream);
}

void console_reset_color(void)
{
    console_stream_reset_color(g_stream);
}

void console_puts_colored(u8 color, const char *s)
{
    console_stream_puts_colored(g_stream, color, s);
}

void console_vprintf(const char *fmt, va_list ap)
{
    console_stream_vprintf(g_stream, fmt, ap);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    console_stream_vprintf(g_stream, fmt, ap);
    va_end(ap);
}

void kputs(const char *s)
{
    console_stream_write(g_stream, s);
}

void kputc(char c)
{
    console_stream_putc(g_stream, c);
}

void kprintf_colored(u8 color, const char *fmt, ...)
{
    u8 old = console_stream_get_color(g_stream);
    console_stream_set_color(g_stream, color);
    va_list ap;
    va_start(ap, fmt);
    console_stream_vprintf(g_stream, fmt, ap);
    va_end(ap);
    console_stream_set_color(g_stream, old);
}
