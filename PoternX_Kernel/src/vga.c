#include "vga.h"
#include "io.h"
#include "string.h"

static u16 *vga_cells;
static u32 vga_width = 80;
static u32 vga_height = 25;
static u32 vga_cx;
static u32 vga_cy;
static u8  vga_color = VGA_LIGHT_GRAY;
static int vga_enabled = 1;

static void vga_update_cursor(void)
{
    u16 pos = (u16)(vga_cy * vga_width + vga_cx);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (u8)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (u8)((pos >> 8) & 0xFF));
}

void vga_init(u64 base, u32 width, u32 height)
{
    vga_cells  = (u16 *)(uintptr_t)base;
    vga_width  = width ? width : 80;
    vga_height = height ? height : 25;
    vga_color  = VGA_LIGHT_GRAY;
    vga_enabled = 1;
    vga_clear();
}

void vga_clear(void)
{
    if (!vga_cells) {
        return;
    }
    for (u32 i = 0; i < vga_width * vga_height; i++) {
        vga_cells[i] = (u16)(' ' | ((u16)vga_color << 8));
    }
    vga_cx = 0;
    vga_cy = 0;
    vga_update_cursor();
}

void vga_fill(u8 attr)
{
    if (!vga_cells) {
        return;
    }
    for (u32 i = 0; i < vga_width * vga_height; i++) {
        vga_cells[i] = (u16)(' ' | ((u16)attr << 8));
    }
    vga_color = attr;
    vga_cx = 0;
    vga_cy = 0;
    vga_update_cursor();
}

static void vga_scroll(void)
{
    for (u32 y = 1; y < vga_height; y++) {
        for (u32 x = 0; x < vga_width; x++) {
            vga_cells[(y - 1) * vga_width + x] = vga_cells[y * vga_width + x];
        }
    }
    u32 last = (vga_height - 1) * vga_width;
    for (u32 x = 0; x < vga_width; x++) {
        vga_cells[last + x] = (u16)(' ' | ((u16)vga_color << 8));
    }
    vga_cy = vga_height - 1;
}

void vga_putc(char c)
{
    if (!vga_cells || !vga_enabled) {
        return;
    }

    switch (c) {
    case '\n':
        vga_cx = 0;
        vga_cy++;
        break;
    case '\r':
        vga_cx = 0;
        break;
    case '\b':
        if (vga_cx > 0) {
            vga_cx--;
        } else if (vga_cy > 0) {
            vga_cy--;
            vga_cx = vga_width - 1;
        }
        vga_cells[vga_cy * vga_width + vga_cx] =
            (u16)(' ' | ((u16)vga_color << 8));
        break;
    case '\t':
        do {
            vga_putc(' ');
        } while ((vga_cx & 7) != 0);
        return;
    default:
        vga_cells[vga_cy * vga_width + vga_cx] =
            (u16)((u8)c | ((u16)vga_color << 8));
        vga_cx++;
        break;
    }

    if (vga_cx >= vga_width) {
        vga_cx = 0;
        vga_cy++;
    }
    while (vga_cy >= vga_height) {
        vga_scroll();
    }
    vga_update_cursor();
}

void vga_write(const char *s)
{
    while (*s) {
        vga_putc(*s++);
    }
}

void vga_set_color(u8 color)
{
    vga_color = color;
}

u8 vga_get_color(void)
{
    return vga_color;
}

void vga_set_cursor(u32 x, u32 y)
{
    vga_cx = MIN(x, vga_width - 1);
    vga_cy = MIN(y, vga_height - 1);
    vga_update_cursor();
}

u32 vga_x(void)
{
    return vga_cx;
}

u32 vga_y(void)
{
    return vga_cy;
}

void vga_set_enabled(int enabled)
{
    vga_enabled = enabled;
}
