#include "ui.h"
#include "gfx.h"
#include "string.h"

/* ------------------------------------------------------------------ */
/* Framebuffer state                                                   */
/* ------------------------------------------------------------------ */

static u8  *fb;
static u32  fw, fh, fpitch;
static u32  rpos, gpos, bpos;
static i32  cx0, cy0, cx1, cy1;
static const u8 *font;
static u32  fontw;
static u32  fonth;
static u32  fontstride;   /* bytes per glyph */
static u32  fontrowb;     /* bytes per scanline inside a glyph */
static int  ready;

static u32 isqrt32(u32 n)
{
    u32 x, y;
    if (!n) {
        return 0;
    }
    x = n;
    y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

int ui_init(void)
{
    if (ready) {
        return 1;
    }
    /* The canvas always follows the active display backend: the VBE
     * framebuffer from PotLoader or the virtio-gpu surface. */
    if (!gfx_available() || gfx_bpp() != 32) {
        return 0;
    }
    fb     = (u8 *)(uintptr_t)gfx_addr();
    fw     = gfx_width();
    fh     = gfx_height();
    fpitch = gfx_pitch() ? gfx_pitch() : fw * 4;
    rpos   = gfx_red_pos();
    gpos   = gfx_green_pos();
    bpos   = gfx_blue_pos();
    font      = gfx_font();
    fontw     = gfx_font_width() ? gfx_font_width() : 8;
    fonth     = gfx_font_height() ? gfx_font_height() : 16;
    fontstride = gfx_font_stride() ? gfx_font_stride() : fonth;
    fontrowb   = gfx_font_rowbytes() ? gfx_font_rowbytes() : 1;
    ui_clip_reset();
    ready = 1;
    return 1;
}

int ui_refresh(void)
{
    ready = 0;
    return ui_init();
}

u32 ui_width(void)  { return fw; }
u32 ui_height(void) { return fh; }

u32 ui_pack(u32 rgb)
{
    u32 r = (rgb >> 16) & 0xFF;
    u32 g = (rgb >> 8) & 0xFF;
    u32 b = rgb & 0xFF;
    return (r << rpos) | (g << gpos) | (b << bpos);
}

u32 ui_unpack(u32 p)
{
    u32 r = (p >> rpos) & 0xFF;
    u32 g = (p >> gpos) & 0xFF;
    u32 b = (p >> bpos) & 0xFF;
    return (r << 16) | (g << 8) | b;
}

u32 ui_blend(u32 dst, u32 src, u32 a)
{
    i32 dr, dg, db, sr, sg, sb;
    if (a == 0) {
        return dst;
    }
    if (a >= 255) {
        return src;
    }
    dr = (i32)((dst >> 16) & 0xFF);
    dg = (i32)((dst >> 8) & 0xFF);
    db = (i32)(dst & 0xFF);
    sr = (i32)((src >> 16) & 0xFF);
    sg = (i32)((src >> 8) & 0xFF);
    sb = (i32)(src & 0xFF);
    dr += ((sr - dr) * (i32)a) >> 8;
    dg += ((sg - dg) * (i32)a) >> 8;
    db += ((sb - db) * (i32)a) >> 8;
    return ((u32)dr << 16) | ((u32)dg << 8) | (u32)db;
}

u32 ui_lerp(u32 a, u32 b, u32 t)
{
    i32 ar, ag, ab, br, bg, bb;
    if (t >= 255) {
        return b;
    }
    ar = (i32)((a >> 16) & 0xFF);
    ag = (i32)((a >> 8) & 0xFF);
    ab = (i32)(a & 0xFF);
    br = (i32)((b >> 16) & 0xFF);
    bg = (i32)((b >> 8) & 0xFF);
    bb = (i32)(b & 0xFF);
    ar += ((br - ar) * (i32)t) >> 8;
    ag += ((bg - ag) * (i32)t) >> 8;
    ab += ((bb - ab) * (i32)t) >> 8;
    return ((u32)ar << 16) | ((u32)ag << 8) | (u32)ab;
}

u32 ui_shade(u32 c, u32 t)
{
    return ui_blend(0x000000, c, t);
}

/* ------------------------------------------------------------------ */
/* Clipping                                                            */
/* ------------------------------------------------------------------ */

void ui_clip_reset(void)
{
    cx0 = 0;
    cy0 = 0;
    cx1 = (i32)fw;
    cy1 = (i32)fh;
}

void ui_clip_set(i32 x, i32 y, i32 w, i32 h)
{
    i32 x1 = x + w;
    i32 y1 = y + h;
    if (x > cx0) cx0 = x;
    if (y > cy0) cy0 = y;
    if (x1 < cx1) cx1 = x1;
    if (y1 < cy1) cy1 = y1;
    if (cx1 < cx0) cx1 = cx0;
    if (cy1 < cy0) cy1 = cy0;
}

void ui_clip_get(ui_rect_t *out)
{
    out->x = cx0;
    out->y = cy0;
    out->w = cx1 - cx0;
    out->h = cy1 - cy0;
}

void ui_clip_restore(const ui_rect_t *r)
{
    cx0 = r->x;
    cy0 = r->y;
    cx1 = r->x + r->w;
    cy1 = r->y + r->h;
}

i32 ui_clip_ok(i32 x, i32 y)
{
    return x >= cx0 && y >= cy0 && x < cx1 && y < cy1;
}

static inline void put_raw(i32 x, i32 y, u32 packed)
{
    *(u32 *)(fb + (u32)y * fpitch + (u32)x * 4) = packed;
}

static inline u32 get_raw(i32 x, i32 y)
{
    return *(u32 *)(fb + (u32)y * fpitch + (u32)x * 4);
}

u32 ui_get(i32 x, i32 y)
{
    if (!ready || x < 0 || y < 0 || x >= (i32)fw || y >= (i32)fh) {
        return 0;
    }
    return ui_unpack(get_raw(x, y));
}

void ui_pixel(i32 x, i32 y, u32 c)
{
    if (x < cx0 || y < cy0 || x >= cx1 || y >= cy1) {
        return;
    }
    put_raw(x, y, ui_pack(c));
}

void ui_pixel_a(i32 x, i32 y, u32 c, u32 a)
{
    u32 dst;
    if (a == 0 || x < cx0 || y < cy0 || x >= cx1 || y >= cy1) {
        return;
    }
    dst = ui_unpack(get_raw(x, y));
    put_raw(x, y, ui_pack(ui_blend(dst, c, a)));
}

/* ------------------------------------------------------------------ */
/* Rectangles                                                          */
/* ------------------------------------------------------------------ */

void ui_fill(i32 x, i32 y, i32 w, i32 h, u32 c)
{
    i32 x0 = x, y0 = y, x1 = x + w, y1 = y + h, yy, xx;
    u32 pk;

    if (w <= 0 || h <= 0) {
        return;
    }
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    pk = ui_pack(c);
    for (yy = y0; yy < y1; yy++) {
        u32 *row = (u32 *)(fb + (u32)yy * fpitch) + x0;
        for (xx = x0; xx < x1; xx++) {
            row[xx - x0] = pk;
        }
    }
}

void ui_fill_a(i32 x, i32 y, i32 w, i32 h, u32 c, u32 a)
{
    i32 x0 = x, y0 = y, x1 = x + w, y1 = y + h, yy, xx;

    if (w <= 0 || h <= 0 || a == 0) {
        return;
    }
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (yy = y0; yy < y1; yy++) {
        u32 *row = (u32 *)(fb + (u32)yy * fpitch);
        for (xx = x0; xx < x1; xx++) {
            u32 dst = ui_unpack(row[xx]);
            row[xx] = ui_pack(ui_blend(dst, c, a));
        }
    }
}

void ui_vgrad(i32 x, i32 y, i32 w, i32 h, u32 c0, u32 c1)
{
    i32 j;
    if (w <= 0 || h <= 0) {
        return;
    }
    for (j = 0; j < h; j++) {
        u32 t = (h > 1) ? (u32)((i64)j * 255 / (h - 1)) : 0;
        ui_fill(x, y + j, w, 1, ui_lerp(c0, c1, t));
    }
}

/* Coverage of a corner pixel (i, j measured from the outer corner). */
static u32 corner_cov(i32 i, i32 j, i32 r)
{
    i32 dx = 2 * i + 1 - 2 * r;
    i32 dy = 2 * j + 1 - 2 * r;
    i32 d = (i32)isqrt32((u32)(dx * dx + dy * dy));
    i32 edge = 2 * r - d;                 /* half-pixels inside the arc */
    i32 cov = (edge * 255) / 2 + 127;
    if (cov < 0) cov = 0;
    if (cov > 255) cov = 255;
    return (u32)cov;
}

void ui_rrect_a(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c, u32 a)
{
    i32 i, j;

    if (w <= 0 || h <= 0 || a == 0) {
        return;
    }
    if (r <= 0) {
        ui_fill_a(x, y, w, h, c, a);
        return;
    }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    ui_fill_a(x + r, y, w - 2 * r, h, c, a);
    ui_fill_a(x, y + r, r, h - 2 * r, c, a);
    ui_fill_a(x + w - r, y + r, r, h - 2 * r, c, a);

    for (j = 0; j < r; j++) {
        for (i = 0; i < r; i++) {
            u32 cov = corner_cov(i, j, r);
            u32 aa = cov * a / 255;
            ui_pixel_a(x + i,             y + j,             c, aa);
            ui_pixel_a(x + w - 1 - i,     y + j,             c, aa);
            ui_pixel_a(x + i,             y + h - 1 - j,     c, aa);
            ui_pixel_a(x + w - 1 - i,     y + h - 1 - j,     c, aa);
        }
    }
}

void ui_rrect(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c)
{
    ui_rrect_a(x, y, w, h, r, c, 255);
}

void ui_rrect_vgrad(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c0, u32 c1)
{
    i32 j, i;

    if (w <= 0 || h <= 0) {
        return;
    }
    if (r <= 0) {
        ui_vgrad(x, y, w, h, c0, c1);
        return;
    }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    for (j = 0; j < h; j++) {
        u32 t = (h > 1) ? (u32)((i64)j * 255 / (h - 1)) : 0;
        u32 c = ui_lerp(c0, c1, t);
        if (j < r || j >= h - r) {
            i32 jj = (j < r) ? j : (h - 1 - j);
            ui_fill(x + r, y + j, w - 2 * r, 1, c);
            for (i = 0; i < r; i++) {
                u32 cov = corner_cov(i, jj, r);
                ui_pixel_a(x + i,         y + j, c, cov);
                ui_pixel_a(x + w - 1 - i, y + j, c, cov);
            }
        } else {
            ui_fill(x, y + j, w, 1, c);
        }
    }
}

void ui_rrect_top_vgrad(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c0, u32 c1)
{
    i32 j, i;

    if (w <= 0 || h <= 0) {
        return;
    }
    if (r <= 0) {
        ui_vgrad(x, y, w, h, c0, c1);
        return;
    }
    if (r > w / 2) r = w / 2;
    if (r > h) r = h;

    for (j = 0; j < h; j++) {
        u32 t = (h > 1) ? (u32)((i64)j * 255 / (h - 1)) : 0;
        u32 c = ui_lerp(c0, c1, t);
        if (j < r) {
            ui_fill(x + r, y + j, w - 2 * r, 1, c);
            for (i = 0; i < r; i++) {
                u32 cov = corner_cov(i, j, r);
                ui_pixel_a(x + i,         y + j, c, cov);
                ui_pixel_a(x + w - 1 - i, y + j, c, cov);
            }
        } else {
            ui_fill(x, y + j, w, 1, c);
        }
    }
}

void ui_rrect_border(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c, u32 a)
{
    i32 i, j;

    if (w <= 0 || h <= 0 || a == 0) {
        return;
    }
    if (r <= 0) {
        ui_fill_a(x, y, w, 1, c, a);
        ui_fill_a(x, y + h - 1, w, 1, c, a);
        ui_fill_a(x, y, 1, h, c, a);
        ui_fill_a(x + w - 1, y, 1, h, c, a);
        return;
    }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    ui_fill_a(x + r, y, w - 2 * r, 1, c, a);
    ui_fill_a(x + r, y + h - 1, w - 2 * r, 1, c, a);
    ui_fill_a(x, y + r, 1, h - 2 * r, c, a);
    ui_fill_a(x + w - 1, y + r, 1, h - 2 * r, c, a);

    for (j = 0; j < r; j++) {
        for (i = 0; i < r; i++) {
            i32 dx = 2 * i + 1 - 2 * r;
            i32 dy = 2 * j + 1 - 2 * r;
            i32 d = (i32)isqrt32((u32)(dx * dx + dy * dy));
            i32 edge = 2 * r - d;              /* half-pixels inside */
            i32 ad = edge < 0 ? -edge : edge;
            i32 cov = 255 - ad * 127;
            u32 aa;
            if (cov < 0) cov = 0;
            aa = (u32)cov * a / 255;
            ui_pixel_a(x + i,         y + j,             c, aa);
            ui_pixel_a(x + w - 1 - i, y + j,             c, aa);
            ui_pixel_a(x + i,         y + h - 1 - j,     c, aa);
            ui_pixel_a(x + w - 1 - i, y + h - 1 - j,     c, aa);
        }
    }
}

void ui_shadow(i32 x, i32 y, i32 w, i32 h, i32 r, i32 spread, u32 a)
{
    i32 k;
    i32 steps = spread < 1 ? 1 : spread;

    for (k = steps; k >= 1; k--) {
        i32 ix = x - k;
        i32 iy = y - k + 2;
        i32 iw = w + 2 * k;
        i32 ih = h + 2 * k;
        i32 rr = r + k;
        u32 aa = a / (u32)(steps / 2 + 1);

        if (iw <= 2 * rr || ih <= 2 * rr) {
            continue;
        }
        ui_fill_a(ix + rr, iy, iw - 2 * rr, 1, 0x000000, aa);
        ui_fill_a(ix + rr, iy + ih - 1, iw - 2 * rr, 1, 0x000000, aa);
        ui_fill_a(ix, iy + rr, 1, ih - 2 * rr, 0x000000, aa);
        ui_fill_a(ix + iw - 1, iy + rr, 1, ih - 2 * rr, 0x000000, aa);
    }
}

/* ------------------------------------------------------------------ */
/* Circles, lines, triangles                                           */
/* ------------------------------------------------------------------ */

void ui_circle_a(i32 cx, i32 cy, i32 radius, u32 c, u32 a)
{
    i32 dy;
    if (radius <= 0 || a == 0) {
        return;
    }
    for (dy = -radius; dy <= radius; dy++) {
        i32 yy = cy + dy;
        i32 dx = (i32)isqrt32((u32)(radius * radius - dy * dy));
        i32 x0 = cx - dx;
        i32 x1 = cx + dx;
        if (yy < cy0 || yy >= cy1) {
            continue;
        }
        /* coverage of the two edge pixels, roughly half each */
        if (x0 + 1 <= x1 - 1) {
            ui_fill_a(x0 + 1, yy, x1 - x0 - 1, 1, c, a);
        }
        ui_pixel_a(x0, yy, c, a / 2);
        ui_pixel_a(x1, yy, c, a / 2);
    }
}

void ui_circle(i32 cx, i32 cy, i32 radius, u32 c)
{
    ui_circle_a(cx, cy, radius, c, 255);
}

void ui_ring(i32 cx, i32 cy, i32 radius, i32 thick, u32 c, u32 a)
{
    i32 dy, dx;
    i32 outer = radius + thick / 2 + 1;

    if (radius <= 0 || thick <= 0) {
        return;
    }
    for (dy = -outer; dy <= outer; dy++) {
        for (dx = -outer; dx <= outer; dx++) {
            i32 d = (i32)isqrt32((u32)(dx * dx + dy * dy));
            i32 e = d - radius;
            i32 ad = e < 0 ? -e : e;
            i32 lim = thick / 2 + 1;
            if (ad <= lim) {
                i32 cov = 255 - (ad * 255) / (lim + 1);
                if (cov > 0) {
                    ui_pixel_a(cx + dx, cy + dy, c, (u32)cov * a / 255);
                }
            }
        }
    }
}

void ui_line_a(i32 x0, i32 y0, i32 x1, i32 y1, u32 c, u32 a)
{
    i32 dx = x1 > x0 ? x1 - x0 : x0 - x1;
    i32 dy = y1 > y0 ? y1 - y0 : y0 - y1;
    i32 sx = x0 < x1 ? 1 : -1;
    i32 sy = y0 < y1 ? 1 : -1;
    i32 err = dx - dy;

    for (;;) {
        ui_pixel_a(x0, y0, c, a);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        {
            i32 e2 = err * 2;
            if (e2 > -dy) { err -= dy; x0 += sx; }
            if (e2 < dx)  { err += dx; y0 += sy; }
        }
    }
}

void ui_line(i32 x0, i32 y0, i32 x1, i32 y1, u32 c)
{
    ui_line_a(x0, y0, x1, y1, c, 255);
}

void ui_triangle(i32 ax, i32 top, i32 half, i32 h, u32 c)
{
    i32 i;
    for (i = 0; i < h; i++) {
        i32 w = (half * (i + 1)) / (h > 0 ? h : 1);
        ui_fill(ax - w, top + i, w * 2 + 1, 1, c);
    }
}

void ui_triangle_down(i32 ax, i32 bot, i32 half, i32 h, u32 c)
{
    i32 i;
    for (i = 0; i < h; i++) {
        i32 w = (half * (h - i)) / (h > 0 ? h : 1);
        ui_fill(ax - w, bot - h + i, w * 2 + 1, 1, c);
    }
}

/* ------------------------------------------------------------------ */
/* Noto Sans bitmap font (BIOS fallback)                              */
/* ------------------------------------------------------------------ */

u32 ui_char_width(void)
{
    return fontw;
}

u32 ui_text_w(const char *s, i32 scale)
{
    return (u32)strlen(s) * fontw * (u32)(scale < 1 ? 1 : scale);
}

u32 ui_text_h(i32 scale)
{
    return fonth * (u32)(scale < 1 ? 1 : scale);
}

static int ui_glyph_bit(const u8 *g, u32 y, u32 x)
{
    return (g[y * fontrowb + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static void text_impl(i32 x, i32 y, const char *s, u32 c, i32 scale, u32 a, i32 bold)
{
    i32 px = x;
    i32 sc = scale < 1 ? 1 : scale;

    if (!font) {
        return;
    }
    for (; *s; s++) {
        u32 ch = (u8)*s;
        const u8 *glyph;
        u32 gy, gx;

        if (ch < 32 || ch >= 127) {
            ch = '?';
        }
        glyph = font + (ch - 32) * fontstride;
        for (gy = 0; gy < fonth; gy++) {
            for (gx = 0; gx < fontw; gx++) {
                if (!ui_glyph_bit(glyph, gy, gx)) {
                    continue;
                }
                i32 dx = px + (i32)gx * sc;
                i32 dy = y + (i32)gy * sc;
                if (a >= 255) {
                    ui_fill(dx, dy, sc, sc, c);
                } else {
                    ui_fill_a(dx, dy, sc, sc, c, a);
                }
                if (bold) {
                    if (a >= 255) {
                        ui_fill(dx + 1, dy, sc, sc, c);
                    } else {
                        ui_fill_a(dx + 1, dy, sc, sc, c, a);
                    }
                }
            }
        }
        px += (i32)fontw * sc;
    }
}

void ui_text(i32 x, i32 y, const char *s, u32 c, i32 scale)
{
    text_impl(x, y, s, c, scale, 255, 0);
}

void ui_text_a(i32 x, i32 y, const char *s, u32 c, i32 scale, u32 a)
{
    text_impl(x, y, s, c, scale, a, 0);
}

void ui_text_bold(i32 x, i32 y, const char *s, u32 c, i32 scale)
{
    text_impl(x, y, s, c, scale, 255, 1);
}

/* ------------------------------------------------------------------ */
/* Blits                                                               */
/* ------------------------------------------------------------------ */

void ui_blit_packed(const u32 *src, i32 sx, i32 sy, i32 w, i32 h,
                    i32 dx, i32 dy)
{
    i32 j, x0 = dx, y0 = dy, x1 = dx + w, y1 = dy + h;

    if (w <= 0 || h <= 0) {
        return;
    }
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (j = y0; j < y1; j++) {
        const u32 *s = src + (size_t)(sy + (j - dy)) * (size_t)w +
                       (size_t)(sx + (x0 - dx));
        u32 *d = (u32 *)(fb + (u32)j * fpitch) + x0;
        memcpy(d, s, (size_t)(x1 - x0) * 4);
    }
}

void ui_blit_argb(const u32 *src, i32 sx, i32 sy, i32 w, i32 h,
                  i32 dx, i32 dy)
{
    i32 j, i;
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            u32 p = src[(size_t)(sy + j) * (size_t)w + (size_t)(sx + i)];
            u32 a = p >> 24;
            if (a) {
                ui_pixel_a(dx + i, dy + j, p & 0x00FFFFFF, a);
            }
        }
    }
}
