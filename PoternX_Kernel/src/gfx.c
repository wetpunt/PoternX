#include "gfx.h"
#include "bootinfo.h"
#include "string.h"
#include "console.h"
#include "serial.h"
#include "virtio_gpu.h"
#include "notofont.h"

/* 0 = VGA text only, 1 = PotLoader VBE framebuffer, 2 = virtio-gpu. */
static int  backend;
static u8  *fb;
static u32  fb_w, fb_h, fb_pitch, fb_bpp;
static u32  rpos, gpos, bpos;
static u32  cols, rows;
static u32  cur_x, cur_y;
static u32  fg_rgb, bg_rgb;
static u32  fg_packed, bg_packed;
static const u8 *font;
static u32  font_w;
static u32  font_h;
static u32  font_stride;   /* bytes per glyph */
static u32  font_rowb;     /* bytes per scanline inside a glyph */
static const char *font_name = "BIOS 8x16";
static int  ready;
static int  cursor_drawn;
static int  cursor_enabled = 1;
static u32  cursor_x, cursor_y;

/* Pending area of the virtio-gpu surface; empty when x0 >= x1. */
static i32  dirty_x0, dirty_y0, dirty_x1, dirty_y1;

static const u32 vga_palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

u32 vga_to_rgb(u8 vga_color)
{
    return vga_palette[vga_color & 0x0F];
}

static u32 pack_rgb(u32 rgb)
{
    u32 r = (rgb >> 16) & 0xFF;
    u32 g = (rgb >> 8) & 0xFF;
    u32 b = rgb & 0xFF;
    return (r << rpos) | (g << gpos) | (b << bpos);
}

static void mark_rect(i32 x, i32 y, i32 w, i32 h)
{
    i32 x1, y1;

    if (backend != 2 || w <= 0 || h <= 0) {
        return;
    }
    x1 = x + w;
    y1 = y + h;
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x1 > (i32)fb_w) {
        x1 = (i32)fb_w;
    }
    if (y1 > (i32)fb_h) {
        y1 = (i32)fb_h;
    }
    if (x >= x1 || y >= y1) {
        return;
    }
    if (dirty_x0 >= dirty_x1) {
        dirty_x0 = x;
        dirty_y0 = y;
        dirty_x1 = x1;
        dirty_y1 = y1;
        return;
    }
    if (x < dirty_x0) {
        dirty_x0 = x;
    }
    if (y < dirty_y0) {
        dirty_y0 = y;
    }
    if (x1 > dirty_x1) {
        dirty_x1 = x1;
    }
    if (y1 > dirty_y1) {
        dirty_y1 = y1;
    }
}

static inline void putpixel(u32 x, u32 y, u32 color)
{
    u8 *p = fb + y * fb_pitch + x * (fb_bpp >> 3);
    if (fb_bpp == 32) {
        *(u32 *)p = color;
    } else {
        p[0] = (u8)(color & 0xFF);
        p[1] = (u8)((color >> 8) & 0xFF);
        p[2] = (u8)((color >> 16) & 0xFF);
    }
    mark_rect((i32)x, (i32)y, 1, 1);
}

static void fill_rect(u32 x, u32 y, u32 w, u32 h, u32 color)
{
    if (x >= fb_w || y >= fb_h) {
        return;
    }
    if (x + w > fb_w) {
        w = fb_w - x;
    }
    if (y + h > fb_h) {
        h = fb_h - y;
    }
    mark_rect((i32)x, (i32)y, (i32)w, (i32)h);
    for (u32 row = 0; row < h; row++) {
        u8 *p = fb + (y + row) * fb_pitch + x * (fb_bpp >> 3);
        if (fb_bpp == 32) {
            u32 *q = (u32 *)p;
            for (u32 col = 0; col < w; col++) {
                q[col] = color;
            }
        } else {
            for (u32 col = 0; col < w; col++) {
                u8 *q = p + col * 3;
                q[0] = (u8)(color & 0xFF);
                q[1] = (u8)((color >> 8) & 0xFF);
                q[2] = (u8)((color >> 16) & 0xFF);
            }
        }
    }
}

/* A glyph is one packed row per scanline: 1 byte for the BIOS font,
 * 2 bytes for the 10-wide Noto Sans font. */
static int glyph_bit_at(const u8 *g, u32 y, u32 x, u32 rowb)
{
    return (g[y * rowb + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static u32 glyph_index(unsigned char ch)
{
    if (ch < NOTO_FIRST_CHAR || ch >= NOTO_FIRST_CHAR + NOTO_CHAR_COUNT) {
        return (u32)('?' - NOTO_FIRST_CHAR);
    }
    return (u32)ch - NOTO_FIRST_CHAR;
}

static void draw_cell(u32 col, u32 row, char ch, int cursor)
{
    const u8 *glyph = font + glyph_index((unsigned char)ch) * font_stride;
    u32 px = col * font_w;
    u32 py = row * font_h;

    for (u32 y = 0; y < font_h; y++) {
        int underline = cursor && (y + 2 >= font_h);
        for (u32 x = 0; x < font_w; x++) {
            int on = underline || glyph_bit_at(glyph, y, x, font_rowb);
            u32 color = on ? fg_packed : bg_packed;
            if (px + x < fb_w && py + y < fb_h) {
                putpixel(px + x, py + y, color);
            }
        }
    }
}

static void hide_cursor(void)
{
    if (cursor_drawn) {
        draw_cell(cursor_x, cursor_y, ' ', 0);
        cursor_drawn = 0;
    }
}

static void show_cursor(void)
{
    if (!cursor_enabled) {
        return;
    }
    draw_cell(cur_x, cur_y, ' ', 1);
    cursor_x = cur_x;
    cursor_y = cur_y;
    cursor_drawn = 1;
}

static void scroll_up(void)
{
    u32 band = font_h;
    u32 move = (rows - 1) * band;

    memmove(fb, fb + band * fb_pitch, (size_t)move * fb_pitch);
    fill_rect(0, (rows - 1) * band, fb_w, band, bg_packed);
    /* Everything above the new bottom line moved by one text row. */
    mark_rect(0, 0, (i32)fb_w, (i32)fb_h);
}

static int font_usable(const u8 *f, u32 w, u32 h, u32 stride, u32 rowb)
{
    const u8 *glyph;
    u32 acc = 0;

    if (!f || w == 0 || w > 32 || h == 0 || h > 32 || !stride || !rowb) {
        return 0;
    }
    glyph = f + (u32)('A' - NOTO_FIRST_CHAR) * stride;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            acc |= (u32)glyph_bit_at(glyph, y, x, rowb);
        }
    }
    return acc != 0;
}

int gfx_init(void)
{
    pot_bootinfo_t *bi = g_bootinfo;
    const u8 *fnt = NULL;
    u32 fw = 0, fh = 0, stride = 0, rowb = 0;

    ready = 0;
    backend = 0;
    cursor_drawn = 0;
    dirty_x0 = dirty_y0 = dirty_x1 = dirty_y1 = 0;

    /* Graphics mode always prefers the embedded Noto Sans bitmap.  The
     * BIOS 8x16 font stays as a fallback for unusual firmware. */
    if (font_usable(noto_sans_font, NOTO_FONT_W, NOTO_FONT_H,
                    NOTO_FONT_STRIDE, 2)) {
        fnt = noto_sans_font;
        fw = NOTO_FONT_W;
        fh = NOTO_FONT_H;
        stride = NOTO_FONT_STRIDE;
        rowb = 2;
        font_name = "Noto Sans 10x16";
    } else if (bi && bi->font_addr && bi->font_height) {
        fnt = (const u8 *)(uintptr_t)bi->font_addr;
        fw = 8;
        fh = bi->font_height;
        stride = fh;
        rowb = 1;
        font_name = "BIOS 8x16";
    }
    if (!fnt) {
        serial_write("gfx: no usable font, keeping the VGA text console\n");
        return 0;
    }

    if (vgpu_init()) {
        fb       = vgpu_framebuffer();
        fb_w     = vgpu_width();
        fb_h     = vgpu_height();
        fb_pitch = vgpu_pitch();
        fb_bpp   = 32;
        rpos     = 16;
        gpos     = 8;
        bpos     = 0;
        backend  = 2;
    } else if (bi && bi->fb_available && bi->fb_addr && bi->fb_width &&
               (bi->fb_bpp == 32 || bi->fb_bpp == 24)) {
        fb       = (u8 *)(uintptr_t)bi->fb_addr;
        fb_w     = bi->fb_width;
        fb_h     = bi->fb_height;
        fb_pitch = bi->fb_pitch ? bi->fb_pitch : fb_w * (bi->fb_bpp >> 3);
        fb_bpp   = bi->fb_bpp;
        rpos     = bi->fb_red_pos;
        gpos     = bi->fb_green_pos;
        bpos     = bi->fb_blue_pos;
        backend  = 1;
    } else {
        serial_write("gfx: no linear framebuffer, keeping the VGA text console\n");
        return 0;
    }

    font        = fnt;
    font_w      = fw;
    font_h      = fh;
    font_stride = stride;
    font_rowb   = rowb;

    cols = fb_w / font_w;
    rows = fb_h / font_h;
    if (cols == 0 || rows == 0) {
        return 0;
    }

    cur_x = cur_y = 0;
    fg_rgb = vga_palette[VGA_LIGHT_GRAY];
    bg_rgb = vga_palette[VGA_BLACK];
    fg_packed = pack_rgb(fg_rgb);
    bg_packed = pack_rgb(bg_rgb);

    ready = 1;
    gfx_clear();
    return 1;
}

int gfx_available(void)
{
    return ready;
}

void gfx_clear(void)
{
    if (!ready) {
        return;
    }
    fill_rect(0, 0, fb_w, fb_h, bg_packed);
    cur_x = cur_y = 0;
    cursor_drawn = 0;
    show_cursor();
}

void gfx_home(void)
{
    if (!ready) {
        return;
    }
    hide_cursor();
    cur_x = cur_y = 0;
    show_cursor();
}

void gfx_set_cursor_enabled(int enabled)
{
    if (!ready) {
        return;
    }
    if (!enabled) {
        hide_cursor();
    }
    cursor_enabled = enabled ? 1 : 0;
    if (cursor_enabled) {
        show_cursor();
    }
}

void gfx_set_color(u8 vga_color)
{
    if (!ready) {
        return;
    }
    fg_rgb = vga_palette[vga_color & 0x0F];
    bg_rgb = vga_palette[(vga_color >> 4) & 0x0F];
    fg_packed = pack_rgb(fg_rgb);
    bg_packed = pack_rgb(bg_rgb);
    if (cursor_drawn) {
        cursor_drawn = 0;
        show_cursor();
    }
}

void gfx_fill_rgb(u32 rgb)
{
    if (!ready) {
        return;
    }
    bg_packed = pack_rgb(rgb);
    bg_rgb = rgb;
    fill_rect(0, 0, fb_w, fb_h, bg_packed);
    cur_x = cur_y = 0;
    cursor_drawn = 0;
}

void gfx_putc(char c)
{
    if (!ready) {
        return;
    }
    hide_cursor();

    switch (c) {
    case '\n':
        cur_x = 0;
        cur_y++;
        break;
    case '\r':
        cur_x = 0;
        break;
    case '\b':
        if (cur_x > 0) {
            cur_x--;
        } else if (cur_y > 0) {
            cur_y--;
            cur_x = cols - 1;
        }
        draw_cell(cur_x, cur_y, ' ', 0);
        break;
    case '\t':
        do {
            gfx_putc(' ');
        } while ((cur_x % 8) != 0);
        return;
    default:
        draw_cell(cur_x, cur_y, c, 0);
        cur_x++;
        break;
    }

    if (cur_x >= cols) {
        cur_x = 0;
        cur_y++;
    }
    while (cur_y >= rows) {
        scroll_up();
        cur_y--;
    }
    show_cursor();
}

void gfx_write(const char *s)
{
    while (*s) {
        gfx_putc(*s++);
    }
}

u32 gfx_width(void)  { return fb_w; }
u32 gfx_height(void) { return fb_h; }
u32 gfx_cols(void)   { return cols; }
u32 gfx_rows(void)   { return rows; }
u32 gfx_pitch(void)  { return fb_pitch; }
u32 gfx_bpp(void)    { return fb_bpp; }
u64 gfx_addr(void)   { return (u64)(uintptr_t)fb; }

const char *gfx_font_name(void)
{
    return font_name;
}

u32 gfx_font_width(void)    { return font_w; }
u32 gfx_font_stride(void)   { return font_stride; }
u32 gfx_font_rowbytes(void) { return font_rowb; }

u32 gfx_red_pos(void)   { return rpos; }
u32 gfx_green_pos(void) { return gpos; }
u32 gfx_blue_pos(void)  { return bpos; }

const u8 *gfx_font(void)  { return font; }
u32 gfx_font_height(void) { return font_h; }

int gfx_backend(void)
{
    return backend;
}

const char *gfx_backend_name(void)
{
    switch (backend) {
    case 2:  return "virtio-gpu 2D";
    case 1:  return "VBE linear framebuffer";
    default: return "VGA text";
    }
}

/* Push everything drawn since the last flush to the host scanout. */
void gfx_flush(void)
{
    if (backend != 2 || dirty_x0 >= dirty_x1) {
        return;
    }
    vgpu_flush(dirty_x0, dirty_y0, dirty_x1 - dirty_x0, dirty_y1 - dirty_y0);
    dirty_x0 = dirty_y0 = dirty_x1 = dirty_y1 = 0;
}

/* Repaint the whole panel; used by the desktop, which writes to the
 * surface directly through ui.c instead of the primitives above. */
void gfx_flush_all(void)
{
    if (backend != 2) {
        return;
    }
    dirty_x0 = dirty_y0 = dirty_x1 = dirty_y1 = 0;
    vgpu_flush(0, 0, (i32)fb_w, (i32)fb_h);
}

/* ------------------------------------------------------------------ */
/* Runtime mode switching (virtio-gpu only)                            */
/* ------------------------------------------------------------------ */

static const gfx_mode_t gfx_modes[] = {
    { 800,  600 },
    { 1024, 576 },
    { 1024, 768 },
    { 1280, 720 },
    { 1280, 800 },
    { 1600, 900 },
};

int gfx_mode_count(void)
{
    return (int)(sizeof(gfx_modes) / sizeof(gfx_modes[0]));
}

int gfx_mode_at(int index, u32 *width, u32 *height)
{
    if (index < 0 || index >= gfx_mode_count()) {
        return -1;
    }
    if (width) {
        *width = gfx_modes[index].width;
    }
    if (height) {
        *height = gfx_modes[index].height;
    }
    return 0;
}

int gfx_mode_index(u32 width, u32 height)
{
    for (int i = 0; i < gfx_mode_count(); i++) {
        if (gfx_modes[i].width == width && gfx_modes[i].height == height) {
            return i;
        }
    }
    return -1;
}

int gfx_current_mode_index(void)
{
    return gfx_mode_index(fb_w, fb_h);
}

int gfx_set_resolution(u32 width, u32 height)
{
    if (!ready || backend != 2) {
        return -1;
    }
    if (gfx_mode_index(width, height) < 0) {
        return -1;
    }
    if (width == fb_w && height == fb_h) {
        return 0;
    }
    if (vgpu_set_resolution(width, height) < 0) {
        return -1;
    }

    fb_w     = vgpu_width();
    fb_h     = vgpu_height();
    fb_pitch = vgpu_pitch();
    /* fb itself, bpp and channel positions do not change on switch. */
    cols = fb_w / font_w;
    rows = fb_h / font_h;
    if (cols == 0 || rows == 0) {
        return -1;
    }
    if (cur_x >= cols) {
        cur_x = cols - 1;
    }
    if (cur_y >= rows) {
        cur_y = rows - 1;
    }
    cursor_drawn = 0;
    dirty_x0 = dirty_y0 = dirty_x1 = dirty_y1 = 0;
    gfx_clear();
    return 0;
}

/* ------------------------------------------------------------------ */
/* Drawing primitives                                                  */
/* ------------------------------------------------------------------ */

u32 gfx_rgb(u32 r, u32 g, u32 b)
{
    return ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF);
}

void gfx_clear_rgb(u32 rgb)
{
    gfx_fill_rgb(rgb);
}

void gfx_pixel(u32 x, u32 y, u32 rgb)
{
    if (!ready || x >= fb_w || y >= fb_h) {
        return;
    }
    putpixel(x, y, pack_rgb(rgb));
}

void gfx_rect_fill(u32 x, u32 y, u32 w, u32 h, u32 rgb)
{
    if (!ready || w == 0 || h == 0) {
        return;
    }
    fill_rect(x, y, w, h, pack_rgb(rgb));
}

void gfx_rect(u32 x, u32 y, u32 w, u32 h, u32 rgb)
{
    if (w == 0 || h == 0) {
        return;
    }
    gfx_rect_fill(x, y, w, 1, rgb);
    gfx_rect_fill(x, y + h - 1, w, 1, rgb);
    gfx_rect_fill(x, y, 1, h, rgb);
    gfx_rect_fill(x + w - 1, y, 1, h, rgb);
}

void gfx_line(i32 x0, i32 y0, i32 x1, i32 y1, u32 rgb)
{
    if (!ready) {
        return;
    }
    i32 dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    i32 dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    i32 sx = (x0 < x1) ? 1 : -1;
    i32 sy = (y0 < y1) ? 1 : -1;
    i32 err = dx - dy;

    for (;;) {
        if (x0 >= 0 && y0 >= 0 && (u32)x0 < fb_w && (u32)y0 < fb_h) {
            putpixel((u32)x0, (u32)y0, pack_rgb(rgb));
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        i32 e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static u32 isqrt_u32(u32 n)
{
    u32 x = n;
    u32 y = (x + 1) / 2;

    if (n == 0) {
        return 0;
    }
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

void gfx_circle_fill(i32 cx, i32 cy, u32 radius, u32 rgb)
{
    if (!ready || radius == 0) {
        return;
    }
    u32 packed = pack_rgb(rgb);
    u32 r2 = radius * radius;

    for (i32 dy = -(i32)radius; dy <= (i32)radius; dy++) {
        i32 yy = cy + dy;
        if (yy < 0 || (u32)yy >= fb_h) {
            continue;
        }
        u32 dx = isqrt_u32(r2 - (u32)(dy * dy));
        i32 x0 = cx - (i32)dx;
        i32 x1 = cx + (i32)dx;
        if (x1 < 0 || x0 >= (i32)fb_w) {
            continue;
        }
        if (x0 < 0) {
            x0 = 0;
        }
        if (x1 >= (i32)fb_w) {
            x1 = (i32)fb_w - 1;
        }
        fill_rect((u32)x0, (u32)yy, (u32)(x1 - x0 + 1), 1, packed);
    }
}

u32 gfx_char_width(void)
{
    return font_w;
}

u32 gfx_text_height(void)
{
    return font_h;
}

u32 gfx_text_width(const char *s)
{
    return (u32)strlen(s) * font_w;
}

void gfx_text(u32 x, u32 y, const char *s, u32 rgb)
{
    if (!ready) {
        return;
    }
    u32 color = pack_rgb(rgb);
    u32 px = x;

    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        const u8 *glyph = font + glyph_index((unsigned char)ch) * font_stride;
        for (u32 gy = 0; gy < font_h; gy++) {
            u32 py = y + gy;
            if (py >= fb_h) {
                break;
            }
            for (u32 gx = 0; gx < font_w; gx++) {
                if (!glyph_bit_at(glyph, gy, gx, font_rowb)) {
                    continue;
                }
                u32 xx = px + gx;
                if (xx < fb_w) {
                    putpixel(xx, py, color);
                }
            }
        }
        px += font_w;
        if (px >= fb_w + font_w) {
            break;
        }
    }
}

