#pragma once

#include "types.h"
#include "vga.h"

typedef struct console_stream {
    void (*putc)(char c, void *ctx);
    void (*set_color)(u8 color, void *ctx);
    void (*clear)(void *ctx);
    void *ctx;
    u8 color;
} console_stream_t;

void console_init(void);
void console_clear(void);

void console_stream_init(console_stream_t *s,
                         void (*putc)(char c, void *ctx),
                         void (*set_color)(u8 color, void *ctx),
                         void (*clear)(void *ctx),
                         void *ctx);
console_stream_t *console_set_stream(console_stream_t *s);
console_stream_t *console_get_stream(void);

void console_stream_putc(console_stream_t *s, char c);
void console_stream_write(console_stream_t *s, const char *str);
void console_stream_set_color(console_stream_t *s, u8 color);
u8   console_stream_get_color(const console_stream_t *s);
void console_stream_reset_color(console_stream_t *s);
void console_stream_clear(console_stream_t *s);
void console_stream_puts_colored(console_stream_t *s, u8 color, const char *str);
void console_stream_vprintf(console_stream_t *s, const char *fmt, va_list ap);
void console_stream_printf(console_stream_t *s, const char *fmt, ...);
void console_stream_printf_colored(console_stream_t *s, u8 color,
                                   const char *fmt, ...);

void console_putc(char c);
void console_write(const char *s);
void console_set_color(u8 color);
u8   console_get_color(void);
void console_reset_color(void);
void console_puts_colored(u8 color, const char *s);
void console_vprintf(const char *fmt, va_list ap);

void kprintf(const char *fmt, ...);
void kputs(const char *s);
void kputc(char c);
void kprintf_colored(u8 color, const char *fmt, ...);
