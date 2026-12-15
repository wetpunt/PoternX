#include "bootanim.h"
#include "console.h"
#include "gfx.h"
#include "logo_rle.h"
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

/* sin(5-degree steps) * 256, for the indicator arc. */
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

/* One indicator frame: a white arc whose sweep length breathes
 * (in the spirit of the M3 expressive indicator) with a dot riding
 * its leading end, rotating about once per 1.2 s at PIT 100 Hz. */
static void draw_indicator(u64 tick)
{
    const i32 rad = 30;
    gfx_rect_fill((u32)(s_cx - rad - 14), (u32)(s_cy - rad - 14),
                  (u32)(2 * rad + 28), (u32)(2 * rad + 28), 0x000000u);

    u32 phase = (u32)(tick % 120u);                 /* 1.2 s cycle */
    /* One revolution per cycle; the trailing arc breathes between
     * 80 and 230 degrees (a triangle wave, in 5-degree steps). */
    u32 tri = phase < 60u ? phase : 120u - phase;
    int sweep = 16 + (int)(tri >> 1);               /* 16..46 steps */
    int start = (int)phase % 72;                    /* 72 steps / cycle */

    for (int i = 0; i < sweep; i++) {
        int idx = start + i;
        i32 sn = sin72(idx);
        i32 cs = sin72(idx + 18);                   /* cos = sin(x+90) */
        for (i32 rr = rad - 3; rr <= rad + 3; rr++) {
            i32 x = s_cx + (rr * cs) / 256;
            i32 y = s_cy + (rr * sn) / 256;
            gfx_pixel((u32)x, (u32)y, 0xFFFFFFu);
        }
    }
    int head = start + sweep;
    i32 hx = s_cx + (rad * sin72(head + 18)) / 256;
    i32 hy = s_cy + (rad * sin72(head)) / 256;
    gfx_circle_fill(hx, hy, 7, 0xFFFFFFu);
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
