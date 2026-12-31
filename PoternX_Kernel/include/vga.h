#pragma once

#include "types.h"

/* VGA text mode colours (foreground | background << 4) */
#define VGA_BLACK        0x00
#define VGA_BLUE         0x01
#define VGA_GREEN        0x02
#define VGA_CYAN         0x03
#define VGA_RED          0x04
#define VGA_BROWN        0x06
#define VGA_LIGHT_GRAY   0x07
#define VGA_DARK_GRAY    0x08
#define VGA_LIGHT_BLUE   0x09
#define VGA_LIGHT_GREEN  0x0A
#define VGA_LIGHT_CYAN   0x0B
#define VGA_LIGHT_RED    0x0C
#define VGA_YELLOW       0x0E
#define VGA_WHITE        0x0F

void vga_init(u64 base, u32 width, u32 height);
void vga_clear(void);
void vga_fill(u8 attr);
void vga_putc(char c);
void vga_write(const char *s);
void vga_set_color(u8 color);
u8   vga_get_color(void);
void vga_set_cursor(u32 x, u32 y);
u32  vga_x(void);
u32  vga_y(void);
void vga_set_enabled(int enabled);
void vga_set_text_mode(void);
