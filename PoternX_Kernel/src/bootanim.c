#include "bootanim.h"
#include "console.h"
#include "gfx.h"
#include "logo_rle.h"
#include "indicator_data.h"
#include "pit.h"
#include "serial.h"

/* Serial-only console stream used while the splash is up: the
 * same bytes as default_putc's serial half, framebuffer skipped. */
static void splash_putc(char c, void *ctx)
{
    (void)ctx;
    if (c == '\n') {
        serial_putc('\r');
    }
    serial_putc(c);
}

static void splash_set_color(u8 color, void *ctx)
{
    (void)color;
    (void)ctx;
}

static void splash_clear(void *ctx) { (void)ctx; }

static console_stream_t s_splash_stream = {
    splash_putc, splash_set_color, splash_clear, NULL, 0
};

static int s_active;
static console_stream_t *s_saved_stream;
static u64 s_last_frame;
static i32 s_cx, s_cy;          /* indicator centre */
static i32 s_logo_dx, s_logo_dy;
static u32 s_scale;             /* logo pixel scale (1 or 2) */
static u32 s_w, s_h;            /* screen size, for clipping */
static i32 s_ind_num, s_ind_den; /* indicator radius scale (rational) */

/* sin(5-degree steps) * 256, for the indicator contour. */
static const i16 s_sin72[72] = {
    0, 22, 44, 66, 88, 108, 128, 147, 165, 181, 196, 210,
    222, 232, 241, 247, 252, 255, 256, 255, 252, 247, 241, 232,
    222, 210, 196, 181, 165, 147, 128, 108, 88, 66, 44, 22,
    0, -22, -44, -66, -88, -108, -128, -147, -165, -181, -196, -210,
    -222, -232, -241, -247, -252, -255, -256, -255, -252, -247, -241, -232,
    -222, -210, -196, -181, -165, -147, -128, -108, -88, -66, -44, -22,
};

static i32 sin72(int idx)
{
    idx %= 72;
    if (idx < 0) idx += 72;
    return s_sin72[idx];
}

/* s_logo_rle stores, per row, a run count followed by (gap, length)
 * pairs; gap is relative to the previous run's end. */
static void draw_logo(void)
{
    const u8 *p = s_logo_rle;
    for (i32 y = 0; y < LOGO_H; y++) {
        int nruns = *p++;
        u32 x = 0;
        for (int r = 0; r < nruns; r++) {
            x += *p++;
            u32 len = *p++;
            gfx_rect_fill((u32)(s_logo_dx + (i32)x * (i32)s_scale),
                          (u32)(s_logo_dy + y * (i32)s_scale),
                          len * s_scale, s_scale, 0xFFFFFFu);
            x += len;
        }
    }
}

/* One indicator frame: the white morphing blob traced from the
 * reference frames (see indicator_data.h).  Radii are interpolated
 * linearly between neighbouring traced phases; one full morph cycle
 * takes 240 PIT ticks (2.4 s at 100 Hz -- half the reference clip's
 * pace, so a normal boot shows the shape change).  The contour is
 * filled scanline by scanline: for each row, edge intersections
 * give the leftmost/rightmost white pixel. */
static void draw_indicator(u64 tick)
{
    const u32 cycle = 240u;
    u32 scaled = (u32)(tick % cycle) * IND_PHASES;
    int p0 = (int)(scaled / cycle);
    u32 rem = scaled % cycle;
    int p1 = (p0 + 1) % IND_PHASES;

    i32 vx[IND_ANGLES], vy[IND_ANGLES];
    i32 ymin = s_cy, ymax = s_cy;
    for (int i = 0; i < IND_ANGLES; i++) {
        i32 r0 = s_ind_radii[p0][i];
        i32 r1 = s_ind_radii[p1][i];
        i32 r = (r0 * (i32)(cycle - rem) + r1 * (i32)rem) / (i32)cycle;
        vx[i] = s_cx + (r * sin72(i + 18) * s_ind_num) / (256 * s_ind_den);
        vy[i] = s_cy + (r * sin72(i) * s_ind_num) / (256 * s_ind_den);
        if (vy[i] < ymin) ymin = vy[i];
        if (vy[i] > ymax) ymax = vy[i];
    }

    /* erase the previous frame (clipped to the screen) */
    i32 half = (IND_MASK_SIZE / 2) * s_ind_num / s_ind_den + 10;
    i32 x0 = s_cx - half < 0 ? 0 : s_cx - half;
    i32 y0 = s_cy - half < 0 ? 0 : s_cy - half;
    i32 x1 = s_cx + half >= (i32)s_w ? (i32)s_w : s_cx + half;
    i32 y1 = s_cy + half >= (i32)s_h ? (i32)s_h : s_cy + half;
    if (x1 > x0 && y1 > y0) {
        gfx_rect_fill((u32)x0, (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0),
                      0x000000u);
    }

    for (i32 y = ymin; y <= ymax; y++) {
        if (y < 0 || y >= (i32)s_h) continue;
        i32 minx = 0x7FFFFFFF, maxx = -0x7FFFFFFF;
        for (int i = 0; i < IND_ANGLES; i++) {
            int j = (i + 1) % IND_ANGLES;
            i32 ylo = vy[i] < vy[j] ? vy[i] : vy[j];
            i32 yhi = vy[i] < vy[j] ? vy[j] : vy[i];
            if (y < ylo || y >= yhi) continue;
            i32 xs = vx[i] + (y - vy[i]) * (vx[j] - vx[i]) / (vy[j] - vy[i]);
            if (xs < minx) minx = xs;
            if (xs > maxx) maxx = xs;
        }
        if (minx > maxx) continue;
        if (minx < 0) minx = 0;
        if (maxx >= (i32)s_w) maxx = (i32)s_w - 1;
        if (maxx >= minx) {
            gfx_rect_fill((u32)minx, (u32)y, (u32)(maxx - minx + 1), 1,
                          0xFFFFFFu);
        }
    }
}

void bootanim_begin(void)
{
    if (gfx_backend() != 2 || !gfx_available()) return;

    u32 w = gfx_width();
    u32 h = gfx_height();
    s_scale = w >= 1200u ? 3u : 2u;     /* 576 or 384 px wide logo */
    i32 logo_w = (i32)(LOGO_W * s_scale);
    i32 logo_h = (i32)(LOGO_H * s_scale);
    s_logo_dx = (i32)(w / 2u) - logo_w / 2;
    s_logo_dy = (i32)(h / 2u) - logo_h / 2 - 46;
    if (s_logo_dy < 8) s_logo_dy = 8;
    s_cx = (i32)(w / 2u);
    s_cy = s_logo_dy + logo_h + 78;
    if (s_cy > (i32)h - 48) s_cy = (i32)h - 48;
    s_w = w;
    s_h = h;
    s_ind_num = h >= 800u ? 9 : 2;       /* ~126 px or ~112 px across */
    s_ind_den = h >= 800u ? 4 : 1;

    s_saved_stream = console_set_stream(&s_splash_stream);
    gfx_clear_rgb(0x000000u);
    draw_logo();
    draw_indicator(pit_ticks());
    gfx_flush_all();
    s_last_frame = pit_ticks();
    s_active = 1;
    serial_write("bootanim: splash up (virtio-gpu)\r\n");
}

void bootanim_tick(void)
{
    if (!s_active) return;
    u64 now = pit_ticks();
    if (now - s_last_frame < 3u) return;            /* ~33 fps cap */
    s_last_frame = now;
    draw_indicator(now);
    gfx_flush_all();
}

void bootanim_end(void)
{
    if (!s_active) return;
    s_active = 0;
    console_set_stream(s_saved_stream);
    console_clear();
}
