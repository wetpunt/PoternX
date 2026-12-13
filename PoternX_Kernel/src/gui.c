#include "gui.h"
#include "bootinfo.h"
#include "ui.h"
#include "icons.h"
#include "theme.h"
#include "apps.h"
#include "mouse.h"
#include "usb.h"
#include "keyboard.h"
#include "heap.h"
#include "pit.h"
#include "rtc.h"
#include "gfx.h"
#include "console.h"
#include "vga.h"
#include "string.h"

/*
 * PoternX Snow desktop.
 *
 * The scene is rasterised into the active display surface (virtio-gpu or
 * VBE) and handed to the host with one flush per repaint: procedural tonal
 * wallpaper, desktop icons, elevated windows, a dark panel and a
 * bottom-sheet launcher.  Input comes from the PS/2 keyboard queue and the
 * mouse driver's edge counters, so the desktop never polls controllers.
 */

#define MAX_WIN        16
#define PANEL_H        TH_PANEL_H
#define ICON_S         58
#define ICON_CELL_W    112
#define ICON_CELL_H    102
#define ICON_COLS      1
/* Icons are laid out in columns of icon_rows entries; the row count is
 * derived from the panel height at startup so the desktop fits both the
 * 1280x1024 VBE mode and the wider 1600x900 virtio-gpu panel. */
static int  icon_rows = 9;
#define LAUNCH_W       360
#define LAUNCH_H       784
#define LAUNCH_ROW_H   34
#define LAUNCH_ROW_STEP 38
#define LAUNCH_ROW_Y   88
#define TASK_W         168
#define TASK_STEP      172
#define ANIM_MS        260

/* Teal-first accent set.  The default accent is teal. */
const u32 th_accents[6] = {
    0x00695C,  /* teal   */
    0x0061A4,  /* blue   */
    0x2E7D52,  /* green  */
    0xB25B00,  /* orange */
    0xB3261E,  /* red    */
    0x8A6A00   /* yellow */
};

typedef struct {
    int  used;
    int  app;
    i32  x, y, w, h;
    i32  min_w, min_h;
    int  minimized;
    int  maximized;
    i32  rx, ry, rw, rh;
    u64  anim_start;
    int  anim_kind;   /* 0 none, 1 open, 2 close, 3 move/resize */
    int  closing;
    i32  gx0, gy0, gw0, gh0;
    app_state_t st;
} window_t;

static window_t wins[MAX_WIN];
static int  zorder[MAX_WIN];
static int  zcount;
static int  focus = -1;
static int  drag_idx = -1;
static i32  drag_dx, drag_dy;

static i32  scr_w, scr_h;

/*
 * The wallpaper is generated straight into the framebuffer on demand.
 * Only two one-dimensional lookup tables (a few KiB) are kept, never a
 * full-screen copy of the pixels.
 */
static u32 *wp_row;
static u8  *wp_vig;

static int  launcher_open;
static char launcher_q[24];
static int  launcher_qlen;
static int  accent_idx;

static int  running;
static int  dirty = 1;

static rtc_time_t now_time;
static u64  now_time_sec = ~(u64)0;

/* Transitions are only worth their extra repaints when virtio-gpu is
 * pushing the surface.  The VBE path stays immediate. */
static u64 launcher_anim_start;
static int launcher_anim;   /* 0 none, 1 opening, 2 closing */

static int anim_on(void)
{
    return gfx_backend() == 2;
}

static int anim_progress(u64 now, u64 start)
{
    u64 dt;

    if (!anim_on() || !start) {
        return 256;
    }
    dt = now > start ? now - start : 0;
    if (dt >= ANIM_MS) {
        return 256;
    }
    return (i32)(dt * 256 / ANIM_MS);
}

static int anim_ease(int p)
{
    /* Smoothstep: no velocity jump at either end of the transition. */
    return (p * p * (768 - 2 * p)) >> 16;
}

static void launcher_set(int open)
{
    if (!anim_on()) {
        launcher_open = open;
        launcher_anim = 0;
        dirty = 1;
        return;
    }
    if (open) {
        launcher_q[0] = '\0';
        launcher_qlen = 0;
    }
    launcher_open = open;
    launcher_anim = open ? 1 : 2;
    launcher_anim_start = pit_uptime_ms();
    dirty = 1;
}

static void launcher_close(void)
{
    launcher_set(0);
}

static const int app_list[APP_COUNT] = {
    APP_TERMINAL, APP_FILES, APP_BROWSER, APP_CALC,
    APP_SETTINGS, APP_PHOTO, APP_PAINT, APP_SNAKE,
    APP_CLOCK, APP_MUSIC, APP_NOTES, APP_SYSMON, APP_ABOUT,
    APP_RPS, APP_HEX, APP_DEMO, APP_INSTALLER, APP_BSOD
};

static u32 accent_color(void)
{
    return th_accents[accent_idx % 6];
}

static i32 clampi(i32 v, i32 lo, i32 hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static char lower_ch(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int contains_ci(const char *hay, const char *needle)
{
    if (!needle[0]) {
        return 1;
    }
    for (; *hay; hay++) {
        const char *h = hay;
        const char *n = needle;
        while (*h && *n && lower_ch(*h) == lower_ch(*n)) {
            h++;
            n++;
        }
        if (!*n) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Wallpaper - tonal shapes                                           */
/* ------------------------------------------------------------------ */

static u32 wp_seed = 0x9E3779B9u;

static u32 wp_rand(void)
{
    wp_seed ^= wp_seed << 13;
    wp_seed ^= wp_seed >> 17;
    wp_seed ^= wp_seed << 5;
    return wp_seed;
}

#define WP_BLOCK 4
#define WP_BLOBS 4

typedef struct {
    i32 x, y;
    i32 r2;
    u32 color;
    u8  alpha;
} wp_blob_t;

static wp_blob_t wp_blobs[WP_BLOBS];

/* One row LUT and one vignette LUT: the wallpaper still costs only a few
 * KiB and is painted straight into the active surface, never cached. */
static void wallpaper_init(void)
{
    i32 i;
    i32 md = scr_w < scr_h ? scr_w : scr_h;

    wp_row = (u32 *)kmalloc((size_t)scr_h * sizeof(u32));
    wp_vig = (u8 *)kmalloc((size_t)scr_w);

    if (wp_row) {
        for (i = 0; i < scr_h; i++) {
            u32 t = (u32)((i64)i * 255 / (scr_h > 1 ? scr_h - 1 : 1));
            wp_row[i] = (t < 128)
                      ? ui_lerp(0xDDEAE6, 0xEDF1EB, t * 2)
                      : ui_lerp(0xEDF1EB, 0xF7F4EC, (t - 128) * 2);
        }
    }
    if (wp_vig) {
        for (i = 0; i < scr_w; i++) {
            i32 vx = i < scr_w / 2 ? scr_w / 2 - i : i - scr_w / 2;
            u32 v = (u32)((i64)vx * 44 / (scr_w / 2 ? scr_w / 2 : 1));
            wp_vig[i] = (u8)(v * v / 128);
        }
    }

    /* Large, soft tonal washes.  Deliberately teal/blue/sand/green,
     * matching the teal accent set. */
    wp_blobs[0].x = scr_w * 20 / 100;
    wp_blobs[0].y = scr_h * 24 / 100;
    wp_blobs[0].r2 = (md * 44 / 100) * (md * 44 / 100);
    wp_blobs[0].color = 0x4FBFAA;
    wp_blobs[0].alpha = 72;

    wp_blobs[1].x = scr_w * 82 / 100;
    wp_blobs[1].y = scr_h * 16 / 100;
    wp_blobs[1].r2 = (md * 38 / 100) * (md * 38 / 100);
    wp_blobs[1].color = 0x6FA8DC;
    wp_blobs[1].alpha = 58;

    wp_blobs[2].x = scr_w * 70 / 100;
    wp_blobs[2].y = scr_h * 78 / 100;
    wp_blobs[2].r2 = (md * 46 / 100) * (md * 46 / 100);
    wp_blobs[2].color = 0xE8C58F;
    wp_blobs[2].alpha = 46;

    wp_blobs[3].x = scr_w * 10 / 100;
    wp_blobs[3].y = scr_h * 84 / 100;
    wp_blobs[3].r2 = (md * 36 / 100) * (md * 36 / 100);
    wp_blobs[3].color = 0x7FC99A;
    wp_blobs[3].alpha = 42;
}

static void wallpaper_free(void)
{
    if (wp_row) {
        kfree(wp_row);
        wp_row = NULL;
    }
    if (wp_vig) {
        kfree(wp_vig);
        wp_vig = NULL;
    }
}

/* One 4x4 block: base gradient, four radial tonal shapes, soft vignette.
 * No full-screen cache and no per-pixel state. */
static void wp_block(i32 x, i32 y, i32 w, i32 h, u32 base)
{
    u32 c = base;

    for (int b = 0; b < WP_BLOBS; b++) {
        const wp_blob_t *blob = &wp_blobs[b];
        i32 dx = x - blob->x;
        i32 dy = y - blob->y;
        i32 q = dx * dx + dy * dy;

        if (q < blob->r2) {
            u32 a = (u32)blob->alpha * (u32)(blob->r2 - q) /
                    (u32)blob->r2;
            if (a) {
                c = ui_blend(c, blob->color, a);
            }
        }
    }
    c = ui_blend(c, 0x24312E, wp_vig[x]);
    ui_fill(x, y, w, h, c);
}

/* Repaint the whole desktop background straight into the framebuffer. */
static void wallpaper_paint(void)
{
    i32 x, y;

    if (!wp_row || !wp_vig) {
        ui_vgrad(0, 0, scr_w, scr_h, 0xDDEAE6, 0xF7F4EC);
        return;
    }

    for (y = 0; y < scr_h; y += WP_BLOCK) {
        i32 bh = scr_h - y < WP_BLOCK ? scr_h - y : WP_BLOCK;
        for (x = 0; x < scr_w; x += WP_BLOCK) {
            i32 bw = scr_w - x < WP_BLOCK ? scr_w - x : WP_BLOCK;
            wp_block(x, y, bw, bh, wp_row[y]);
        }
    }

    /* Fine deterministic grain, like a soft translucency layer. */
    wp_seed = 0x9E3779B9u;
    for (i32 i = 0; i < 160; i++) {
        i32 sx = (i32)(wp_rand() % (u32)scr_w);
        i32 sy = (i32)(wp_rand() % (u32)scr_h);
        ui_pixel_a(sx, sy, 0xFFFFFF, 30 + wp_rand() % 45);
    }
}

/* ------------------------------------------------------------------ */
/* Small drawing helpers                                               */
/* ------------------------------------------------------------------ */

static void text_center(i32 x, i32 y, i32 w, const char *s, u32 c, i32 scale)
{
    i32 tw = (i32)ui_text_w(s, scale);
    ui_text(x + (w - tw) / 2, y, s, c, scale);
}

static void fit_label(char *dst, const char *src, int max)
{
    int n = 0;
    while (src[n] && n < max - 2) {
        dst[n] = src[n];
        n++;
    }
    if (src[n]) {
        dst[n++] = '.';
        dst[n++] = '.';
    }
    dst[n] = '\0';
}

static void icon_label(i32 cx, i32 y, const char *s, u32 c)
{
    int len = (int)strlen(s);
    int cw = (int)ui_char_width();
    int max = ICON_CELL_W / (cw > 0 ? cw : 8);
    char a[24], b[24];
    int sp = -1;

    if (max < 4) {
        max = 4;
    }
    if (len <= max) {
        ui_text(cx - len * cw / 2, y, s, c, 1);
        return;
    }
    for (int i = 0; i < len && i <= max; i++) {
        if (s[i] == ' ') {
            sp = i;
        }
    }
    if (sp <= 0) {
        fit_label(a, s, max);
        ui_text(cx - (i32)strlen(a) * cw / 2, y, a, c, 1);
        return;
    }
    fit_label(a, s, sp);
    fit_label(b, s + sp + 1, max);
    ui_text(cx - (i32)strlen(a) * cw / 2, y, a, c, 1);
    ui_text(cx - (i32)strlen(b) * cw / 2, y + 16, b, c, 1);
}

static void fill_poly(const i32 *xs, const i32 *ys, int n, i32 ox, i32 oy,
                      u32 c)
{
    i32 miny = ys[0], maxy = ys[0];
    for (int i = 1; i < n; i++) {
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
    }
    for (i32 y = miny; y <= maxy; y++) {
        i32 nodes[8];
        int cnt = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            i32 yi = ys[i], yj = ys[j];
            if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
                i32 xi = xs[i], xj = xs[j];
                nodes[cnt++] = xi + (i32)((i64)(y - yi) * (xj - xi) /
                                         (yj - yi));
            }
        }
        for (int a = 0; a < cnt; a++) {
            for (int b = a + 1; b < cnt; b++) {
                if (nodes[b] < nodes[a]) {
                    i32 t = nodes[a];
                    nodes[a] = nodes[b];
                    nodes[b] = t;
                }
            }
        }
        for (int a = 0; a + 1 < cnt; a += 2) {
            ui_fill(nodes[a] + ox, y + oy, nodes[a + 1] - nodes[a] + 1, 1, c);
        }
    }
}

static void cursor_draw(i32 mx, i32 my)
{
    static const i32 px[7] = { 0, 0, 4, 7, 9, 6, 11 };
    static const i32 py[7] = { 0, 17, 13, 19, 18, 12, 12 };

    fill_poly(px, py, 7, mx, my, 0xFFFFFF);
    for (int i = 0; i < 7; i++) {
        int j = (i + 1) % 7;
        ui_line(mx + px[i], my + py[i], mx + px[j], my + py[j], 0x101418);
    }
}

/* ------------------------------------------------------------------ */
/* Windows                                                             */
/* ------------------------------------------------------------------ */

static void z_remove(int idx)
{
    for (int k = 0; k < zcount; k++) {
        if (zorder[k] == idx) {
            for (int j = k; j + 1 < zcount; j++) {
                zorder[j] = zorder[j + 1];
            }
            zcount--;
            return;
        }
    }
}

static void z_push(int idx)
{
    z_remove(idx);
    if (zcount < MAX_WIN) {
        zorder[zcount++] = idx;
    }
}

static int win_top(void)
{
    for (int k = zcount - 1; k >= 0; k--) {
        int i = zorder[k];
        if (wins[i].used && !wins[i].minimized && !wins[i].closing) {
            return i;
        }
    }
    return -1;
}

static void anim_tick(u64 now)
{
    if (launcher_anim && now >= launcher_anim_start &&
        now - launcher_anim_start >= ANIM_MS) {
        launcher_anim = 0;
    }
    for (int i = 0; i < MAX_WIN; i++) {
        window_t *w = &wins[i];
        if (!w->used) {
            continue;
        }
        if (w->closing && now >= w->anim_start &&
            now - w->anim_start >= ANIM_MS) {
            int was_focus = (focus == i);
            apps_free(&w->st);
            z_remove(i);
            memset(w, 0, sizeof(*w));
            if (drag_idx == i) {
                drag_idx = -1;
            }
            if (was_focus) {
                focus = win_top();
            }
            dirty = 1;
            continue;
        }
        if (w->anim_kind && now >= w->anim_start &&
            now - w->anim_start >= ANIM_MS) {
            w->anim_kind = 0;
        }
    }
}

static void win_restore(int idx)
{
    window_t *w = &wins[idx];

    w->closing = 0;
    w->minimized = 0;
    w->anim_kind = anim_on() ? 1 : 0;
    w->anim_start = pit_uptime_ms();
    focus = idx;
    z_push(idx);
    dirty = 1;
}

static int anim_busy(void)
{
    if (launcher_anim) {
        return 1;
    }
    for (int i = 0; i < MAX_WIN; i++) {
        if (wins[i].used && wins[i].anim_kind) {
            return 1;
        }
    }
    return 0;
}

static void app_default_geom(int app, i32 *w, i32 *h)
{
    switch (app) {
    case APP_TERMINAL: *w = 760; *h = 480; break;
    case APP_FILES:    *w = 780; *h = 520; break;
    case APP_BROWSER:  *w = 820; *h = 560; break;
    case APP_CALC:     *w = 320; *h = 430; break;
    case APP_SETTINGS: *w = 540; *h = 560; break;
    case APP_PHOTO:    *w = 720; *h = 540; break;
    case APP_PAINT:    *w = 700; *h = 520; break;
    case APP_SNAKE:    *w = 520; *h = 560; break;
    case APP_CLOCK:    *w = 380; *h = 440; break;
    case APP_MUSIC:    *w = 480; *h = 380; break;
    case APP_NOTES:    *w = 540; *h = 500; break;
    case APP_SYSMON:   *w = 500; *h = 540; break;
    case APP_ABOUT:    *w = 470; *h = 390; break;
    case APP_RPS:      *w = 460; *h = 520; break;
    case APP_HEX:      *w = 640; *h = 480; break;
    case APP_DEMO:     *w = 560; *h = 420; break;
    case APP_INSTALLER:*w = 520; *h = 440; break;
    case APP_BSOD:     *w = 440; *h = 260; break;
    default:           *w = 600; *h = 420; break;
    }
}

static int win_open(int app)
{
    int i;
    int n = 0;

    for (i = 0; i < MAX_WIN; i++) {
        if (wins[i].used && wins[i].app == app) {
            win_restore(i);
            return i;
        }
    }
    for (i = 0; i < MAX_WIN; i++) {
        if (!wins[i].used) {
            break;
        }
        n++;
    }
    if (i == MAX_WIN) {
        return -1;
    }

    {
        window_t *w = &wins[i];
        i32 ww, hh, x, y;

        memset(w, 0, sizeof(*w));
        w->used = 1;
        w->app = app;
        w->min_w = 260;
        w->min_h = 200;
        app_default_geom(app, &ww, &hh);
        if (ww > scr_w - 40) ww = scr_w - 40;
        if (hh > scr_h - PANEL_H - 40) hh = scr_h - PANEL_H - 40;
        w->w = ww;
        w->h = hh;

        x = 96 + ((n * 36) % 256);
        y = 48 + ((n * 30) % 240);
        x = clampi(x, 8, scr_w - ww - 16);
        y = clampi(y, 8, scr_h - PANEL_H - hh - 16);
        w->x = x;
        w->y = y;

        apps_init(&w->st, app);
        w->st.accent_idx = accent_idx;
        w->anim_kind = anim_on() ? 1 : 0;
        w->anim_start = pit_uptime_ms();
    }

    focus = i;
    z_push(i);
    dirty = 1;
    return i;
}

static void win_close(int idx)
{
    window_t *w = &wins[idx];

    if (!w->used || w->closing) {
        return;
    }
    if (anim_on()) {
        w->closing = 1;
        w->anim_kind = 2;
        w->anim_start = pit_uptime_ms();
        if (drag_idx == idx) {
            drag_idx = -1;
        }
        focus = win_top();
        dirty = 1;
        return;
    }
    apps_free(&w->st);
    memset(w, 0, sizeof(*w));
    z_remove(idx);
    if (drag_idx == idx) {
        drag_idx = -1;
    }
    focus = win_top();
    dirty = 1;
}

static ui_rect_t win_content(const window_t *w)
{
    ui_rect_t r;
    r.x = w->x + 1;
    r.y = w->y + TH_TITLE_H;
    r.w = w->w - 2;
    r.h = w->h - TH_TITLE_H - 1;
    return r;
}

static void title_button_rect(const window_t *w, int which,
                              i32 *rx, i32 *ry, i32 *rs)
{
    *rs = 16;
    *rx = w->x + w->w - 24 - which * 20;
    *ry = w->y + (TH_TITLE_H - 16) / 2;
}

static void win_draw(int idx, int focused, i32 mx, i32 my, u64 now)
{
    window_t *w = &wins[idx];
    ui_rect_t cr;
    const char *title = app_title(w->app);
    char buf[48];
    i32 maxc, n;

    ui_shadow(w->x, w->y, w->w, w->h, TH_CORNER_L, 10, 48);
    ui_rrect(w->x, w->y, w->w, w->h, TH_WIN_RADIUS, TH_WINDOW_BG);

    ui_rrect_top_vgrad(w->x, w->y, w->w, TH_TITLE_H, TH_WIN_RADIUS,
                       focused ? TH_TITLE_BG_0 : TH_TITLE_BG_OFF_0,
                       focused ? TH_TITLE_BG_1 : TH_TITLE_BG_OFF_1);
    ui_fill(w->x + 1, w->y + TH_TITLE_H - 1, w->w - 2, 1, TH_TITLE_SEP);
    if (focused) {
        ui_fill(w->x + 12, w->y + TH_TITLE_H - 2, 36, 2, accent_color());
    }

    maxc = (w->w - 100) / (i32)ui_char_width();
    maxc = clampi(maxc, 3, (i32)sizeof(buf) - 1);
    n = 0;
    while (title[n] && n < maxc) {
        buf[n] = title[n];
        n++;
    }
    buf[n] = '\0';
    ui_text(w->x + 12, w->y + (TH_TITLE_H - 16) / 2, buf,
            focused ? TH_TITLE_TEXT : TH_TITLE_TEXT_DIM, 1);

    for (int b = 0; b < 3; b++) {
        i32 bx, by, bs, cx, cy;
        int hover;
        u32 fg;

        title_button_rect(w, b, &bx, &by, &bs);
        hover = ui_inside(mx, my, bx, by, bs, bs);
        cx = bx + bs / 2;
        cy = by + bs / 2;
        if (hover) {
            ui_circle(cx, cy, bs / 2,
                      b == 0 ? TH_ERROR_CONTAINER : TH_SURFACE_HIGH);
        }
        fg = b == 0 ? TH_ERROR
                    : (hover ? TH_TITLE_TEXT : TH_TITLE_TEXT_DIM);
        if (b == 0) {
            ui_line(cx - 3, cy - 3, cx + 3, cy + 3, fg);
            ui_line(cx + 3, cy - 3, cx - 3, cy + 3, fg);
        } else if (b == 1) {
            ui_rrect_border(cx - 4, cy - 4, 8, 8, 2, fg, 255);
        } else {
            ui_fill(cx - 4, cy, 8, 1, fg);
        }
    }

    cr = win_content(w);
    apps_draw(w->app, &w->st, cr, focused, accent_color(), mx, my, now);

    ui_rrect_border(w->x, w->y, w->w, w->h, TH_WIN_RADIUS,
                    TH_WINDOW_BORDER, 255);
}

static void win_draw_anim(int idx, int focused, i32 mx, i32 my, u64 now)
{
    window_t *w = &wins[idx];
    i32 ox = w->x, oy = w->y, ow = w->w, oh = w->h;
    int p = anim_progress(now, w->anim_start);
    int t = anim_ease(p);

    if (w->anim_kind && p < 256) {
        if (w->anim_kind == 1 || w->anim_kind == 2) {
            int scale = w->anim_kind == 1
                      ? 192 + ((256 - 192) * t >> 8)
                      : 256 - ((256 - 176) * t >> 8);
            i32 nw = ow * scale / 256;
            i32 nh = oh * scale / 256;
            if (nw < 80) nw = 80;
            if (nh < 48) nh = 48;
            w->x = ox + (ow - nw) / 2;
            w->y = oy + (oh - nh) / 2;
            w->w = nw;
            w->h = nh;
            if (w->anim_kind == 1) {
                w->y -= 20 * (256 - t) / 256;
            } else {
                w->y += 20 * t / 256;
            }
        } else if (w->anim_kind == 3) {
            w->x = w->gx0 + (ox - w->gx0) * t / 256;
            w->y = w->gy0 + (oy - w->gy0) * t / 256;
            w->w = w->gw0 + (ow - w->gw0) * t / 256;
            w->h = w->gh0 + (oh - w->gh0) * t / 256;
        }
    }
    win_draw(idx, focused, mx, my, now);
    if (w->anim_kind == 1 && p < 256) {
        u32 a = (u32)(140 * (256 - t) / 256);
        ui_rrect_border(w->x, w->y, w->w, w->h, TH_WIN_RADIUS,
                        accent_color(), a);
    }
    w->x = ox;
    w->y = oy;
    w->w = ow;
    w->h = oh;
}

/* ------------------------------------------------------------------ */
/* Panel                                                               */
/* ------------------------------------------------------------------ */

#define PANEL_ITEM_H 36
#define PANEL_ITEM_Y(py) ((py) + (PANEL_H - PANEL_ITEM_H) / 2)

static void panel_launcher_rect(i32 *x, i32 *y, i32 *w, i32 *h)
{
    *w = 36;
    *h = PANEL_ITEM_H;
    *x = 12;
    *y = PANEL_ITEM_Y(scr_h - PANEL_H);
}

static void panel_task_rect(int k, i32 *x, i32 *y, i32 *w, i32 *h)
{
    *w = TASK_W;
    *h = PANEL_ITEM_H;
    *x = 56 + k * TASK_STEP;
    *y = PANEL_ITEM_Y(scr_h - PANEL_H);
}

static void panel_showdesk_rect(i32 *x, i32 *y, i32 *w, i32 *h)
{
    *w = 36;
    *h = PANEL_ITEM_H;
    *x = scr_w - 52;
    *y = PANEL_ITEM_Y(scr_h - PANEL_H);
}

static void panel_clock_rect(i32 *x, i32 *y, i32 *w, i32 *h)
{
    /* Noto Sans is wider than the old 8px font; leave room for the date. */
    *w = 156;
    *h = PANEL_ITEM_H;
    *x = scr_w - 216;
    *y = PANEL_ITEM_Y(scr_h - PANEL_H);
}

static void panel_net_rect(i32 *x, i32 *y, i32 *w, i32 *h)
{
    *w = 40;
    *h = PANEL_ITEM_H;
    *x = scr_w - 264;
    *y = PANEL_ITEM_Y(scr_h - PANEL_H);
}

static void clock_refresh(u64 now)
{
    u64 s = now / 1000;
    if (s != now_time_sec) {
        now_time_sec = s;
        rtc_read(&now_time);
    }
}

static void draw_clock(i32 x, i32 y, i32 w)
{
    static const char *wd[7] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    char t[8], d[16];
    char *p;
    int day;
    i32 tw;

    t[0] = (char)('0' + (now_time.hour / 10) % 10);
    t[1] = (char)('0' + now_time.hour % 10);
    t[2] = ':';
    t[3] = (char)('0' + (now_time.minute / 10) % 10);
    t[4] = (char)('0' + now_time.minute % 10);
    t[5] = '\0';

    day = (int)now_time.day;
    p = d;
    {
        int y = now_time.year;
        int m = now_time.month;
        static const int tab[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        int wday;
        if (m < 3) y--;
        wday = (y + y / 4 - y / 100 + y / 400 + tab[(m + 11) % 12] + day) % 7;
        if (wday < 0) wday += 7;
        p += 0;
        memcpy(p, wd[wday], 3);
        p += 3;
    }
    *p++ = ' ';
    *p++ = (char)('0' + (day / 10) % 10);
    *p++ = (char)('0' + day % 10);
    *p++ = ' ';
    {
        static const char *mon[12] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
        };
        int m = (int)now_time.month;
        if (m < 1 || m > 12) m = 1;
        memcpy(p, mon[m - 1], 3);
        p += 3;
    }
    *p = '\0';

    tw = (i32)ui_text_w(t, 1);
    ui_text(x + w - tw, y + 2, t, TH_PANEL_TEXT, 1);
    tw = (i32)ui_text_w(d, 1);
    ui_text(x + w - tw, y + 18, d, TH_PANEL_TEXT_DIM, 1);
}

static void draw_panel(i32 mx, i32 my)
{
    i32 py = scr_h - PANEL_H;
    i32 tx, ty, tw, th;
    int k = 0;

    /* Dark panel surface with a hairline separator. */
    ui_vgrad(0, py, scr_w, PANEL_H, TH_PANEL_BG_0, TH_PANEL_BG_1);
    ui_fill(0, py, scr_w, 1, TH_PANEL_HAIRLINE);

    panel_launcher_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th) || launcher_open) {
        ui_rrect(tx, ty, tw, th, TH_CORNER_L, TH_PANEL_RAISED);
    }
    icon_snowflake(tx + tw / 2, ty + th / 2, 11,
                   launcher_open ? accent_color() : TH_PANEL_INK, 2, 255);

    ui_clip_reset();
    ui_clip_set(56, py, scr_w - 56 - 272, PANEL_H);
    for (int z = 0; z < zcount; z++) {
        int idx = zorder[z];
        window_t *w = &wins[idx];
        i32 x, y, ww, hh;
        int active;

        if (!w->used || w->closing) {
            continue;
        }
        panel_task_rect(k, &x, &y, &ww, &hh);
        if (x + ww > scr_w - 272) {
            break;
        }
        active = (focus == idx && !w->minimized);
        if (active) {
            ui_rrect(x, y, ww, hh, TH_CORNER_L, TH_PANEL_ACTIVE);
            ui_fill(x + 8, y + hh - 2, ww - 16, 2, accent_color());
        } else if (ui_inside(mx, my, x, y, ww, hh)) {
            ui_rrect(x, y, ww, hh, TH_CORNER_L, TH_PANEL_RAISED);
        }
        icon_draw(x + 8, y + 8, 20, w->app, accent_color());

        {
            char buf[24];
            const char *t = app_title(w->app);
            int maxc = (ww - 48) / (i32)ui_char_width();
            int n = 0;
            while (t[n] && n < maxc && n < 23) {
                buf[n] = t[n];
                n++;
            }
            if (t[n]) {
                if (n > 1) {
                    buf[n - 1] = '.';
                    buf[n - 2] = '.';
                }
            }
            buf[n] = '\0';
            ui_text(x + 36, y + 10, buf,
                    active ? TH_PANEL_INK : TH_PANEL_INK_DIM, 1);
        }
        if (w->minimized) {
            ui_fill(x + 10, y + hh - 3, ww - 20, 2, TH_PANEL_INK_DIM);
        }
        k++;
    }
    ui_clip_reset();

    /* Network indicator: four tonal bars, grey while no NIC driver exists. */
    panel_net_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        ui_rrect(tx, ty, tw, th, TH_CORNER_L, TH_PANEL_RAISED);
    }
    for (int i = 0; i < 4; i++) {
        i32 hgt = 6 + i * 3;
        ui_rrect(tx + 8 + i * 6, ty + th - 8 - hgt, 3, hgt, 2,
                 TH_PANEL_INK_DIM);
    }

    panel_clock_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        ui_rrect(tx, ty, tw, th, TH_CORNER_L, TH_PANEL_RAISED);
    }
    draw_clock(tx + 6, ty, tw - 12);

    panel_showdesk_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        ui_rrect(tx, ty, tw, th, TH_CORNER_L, TH_PANEL_RAISED);
    }
    ui_rrect_border(tx + 11, ty + 10, 14, 16, 3, TH_PANEL_INK_DIM, 255);
    ui_fill(tx + 12, ty + 11, 12, 4, TH_PANEL_INK_DIM);
}

/* ------------------------------------------------------------------ */
/* Launcher                                                            */
/* ------------------------------------------------------------------ */

static i32 launch_x(void) { return 10; }
static i32 launch_h(void)
{
    i32 h = scr_h - PANEL_H - 16;
    return h < LAUNCH_H ? h : LAUNCH_H;
}
static i32 launch_y(void) { return scr_h - PANEL_H - launch_h() - 8; }

static int launcher_list(int *out, int max)
{
    int n = 0;
    for (int i = 0; i < APP_COUNT && n < max; i++) {
        if (contains_ci(app_name(app_list[i]), launcher_q)) {
            out[n++] = app_list[i];
        }
    }
    return n;
}

static void launcher_draw(i32 mx, i32 my, u64 now)
{
    i32 lx = launch_x();
    i32 ly = launch_y();
    int t = 256;
    int scrim = 48;
    int list[APP_COUNT];
    int n = launcher_list(list, APP_COUNT);
    i32 fx = lx + 16;
    i32 fy = ly + 16;
    i32 fw = LAUNCH_W - 32;

    if (launcher_anim) {
        int p = anim_progress(now, launcher_anim_start);
        int e = anim_ease(p);
        t = launcher_anim == 1 ? e : 256 - e;
        lx -= 24 * (256 - t) / 256;
        ly += (launch_h() / 3) * (256 - t) / 256;
        scrim = 64 * t / 256;
    }

    /* Dimmed scrim + elevated bottom sheet. */
    ui_fill_a(0, 0, scr_w, scr_h, 0x000000, scrim);
    ui_shadow(lx, ly, LAUNCH_W, launch_h(), TH_CORNER_XL, 12, 72);
    ui_rrect(lx, ly, LAUNCH_W, launch_h(), TH_CORNER_XL,
             TH_SURFACE_LOWEST);
    ui_rrect_border(lx, ly, LAUNCH_W, launch_h(), TH_CORNER_XL,
                    TH_OUTLINE_VARIANT, 255);

    /* Search field: a pill with an accent handle. */
    ui_rrect(fx, fy, fw, 40, TH_CORNER_L, TH_SURFACE_CONTAINER);
    ui_fill(fx + 8, fy + 12, 3, 16, accent_color());
    ui_text(fx + 18, fy + 12, launcher_qlen ? launcher_q
                                           : "Search applications...",
            launcher_qlen ? TH_ON_SURFACE : TH_ON_SURFACE_VARIANT, 1);
    if (launcher_qlen && ((pit_uptime_ms() / 500) & 1)) {
        i32 cw = (i32)ui_text_w(launcher_q, 1);
        ui_fill(fx + 18 + cw, fy + 11, 2, 18, accent_color());
    }

    ui_text(lx + 18, ly + 66, "Applications", TH_ON_SURFACE_VARIANT, 1);

    if (n == 0) {
        text_center(lx, ly + LAUNCH_ROW_Y + 8, LAUNCH_W,
                    "No matching applications", TH_ON_SURFACE_VARIANT, 1);
        return;
    }

    for (int k = 0; k < n; k++) {
        int app = list[k];
        i32 ry = ly + LAUNCH_ROW_Y + k * LAUNCH_ROW_STEP;
        int hover = ui_inside(mx, my, lx + 12, ry,
                              LAUNCH_W - 24, LAUNCH_ROW_H);

        if (hover) {
            ui_rrect(lx + 12, ry, LAUNCH_W - 24, LAUNCH_ROW_H,
                     TH_CORNER_M, TH_PRIMARY_CONTAINER);
        }
        icon_draw(lx + 22, ry + 7, 24, app, accent_color());
        ui_text(lx + 58, ry + 11, app_name(app), TH_ON_SURFACE, 1);
    }
}

static void launcher_click(i32 mx, i32 my)
{
    i32 lx = launch_x();
    i32 ly = launch_y();
    int list[APP_COUNT];
    int n = launcher_list(list, APP_COUNT);

    for (int k = 0; k < n; k++) {
        i32 ry = ly + LAUNCH_ROW_Y + k * LAUNCH_ROW_STEP;
        if (ui_inside(mx, my, lx + 12, ry,
                      LAUNCH_W - 24, LAUNCH_ROW_H)) {
            win_open(list[k]);
            launcher_close();
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Desktop                                                             */
/* ------------------------------------------------------------------ */

static void icon_rect(int index, i32 *cx, i32 *cy)
{
    int col = index / icon_rows;
    int row = index % icon_rows;
    *cx = 16 + col * ICON_CELL_W;
    *cy = 18 + row * ICON_CELL_H;
}

static void draw_desktop_icons(i32 mx, i32 my)
{
    for (int i = 0; i < APP_COUNT; i++) {
        i32 cx, cy;
        int hover;

        icon_rect(i, &cx, &cy);
        hover = ui_inside(mx, my, cx, cy, ICON_CELL_W, ICON_CELL_H - 6);
        if (hover) {
            ui_rrect_a(cx + 2, cy - 4, ICON_CELL_W - 4, ICON_CELL_H - 4,
                       TH_CORNER_M, TH_ON_SURFACE, 26);
        }
        icon_draw(cx + (ICON_CELL_W - ICON_S) / 2, cy, ICON_S,
                  app_list[i], accent_color());
        icon_label(cx + ICON_CELL_W / 2, cy + ICON_S + 6,
                   app_name(app_list[i]),
                   hover ? TH_PRIMARY : TH_ON_SURFACE);
    }

    {
        i32 py = scr_h - PANEL_H;
        ui_text_a(18, py - 24, "PoternX Snow 1.3  /  Desktop",
                  TH_ON_SURFACE_VARIANT, 1, 180);
    }
}

static void draw_scene(i32 mx, i32 my, u64 now)
{
    ui_clip_reset();
    wallpaper_paint();

    draw_desktop_icons(mx, my);

    for (int k = 0; k < zcount; k++) {
        int idx = zorder[k];
        if (!wins[idx].used || wins[idx].minimized) {
            continue;
        }
        win_draw_anim(idx, idx == focus, mx, my, now);
    }

    draw_panel(mx, my);
    if (launcher_open || launcher_anim == 2) {
        launcher_draw(mx, my, now);
    }
    cursor_draw(mx, my);
    ui_clip_reset();
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

static void panel_click(i32 mx, i32 my)
{
    i32 tx, ty, tw, th;
    int k = 0;

    panel_launcher_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        launcher_set(!launcher_open);
        return;
    }

    for (int z = 0; z < zcount; z++) {
        int idx = zorder[z];
        window_t *w = &wins[idx];
        i32 x, y, ww, hh;

        if (!w->used || w->closing) {
            continue;
        }
        panel_task_rect(k, &x, &y, &ww, &hh);
        if (x + ww > scr_w - 272) {
            break;
        }
        if (ui_inside(mx, my, x, y, ww, hh)) {
            if (w->closing || w->minimized) {
                win_restore(idx);
            } else if (focus == idx) {
                w->minimized = 1;
                focus = win_top();
            } else {
                focus = idx;
                z_push(idx);
            }
            dirty = 1;
            return;
        }
        k++;
    }

    panel_showdesk_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        int any = 0;
        for (int i = 0; i < MAX_WIN; i++) {
            if (wins[i].used && !wins[i].minimized &&
                !wins[i].closing) {
                any = 1;
            }
        }
        for (int i = 0; i < MAX_WIN; i++) {
            if (wins[i].used && !wins[i].closing) {
                wins[i].minimized = any;
            }
        }
        focus = any ? -1 : win_top();
        dirty = 1;
        return;
    }

    panel_net_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        return;
    }
    panel_clock_rect(&tx, &ty, &tw, &th);
    if (ui_inside(mx, my, tx, ty, tw, th)) {
        return;
    }
    if (launcher_open) {
        launcher_close();
    }
}

/* 0 = empty desktop, 1 = window content (pass to app),
 * 2 = shell chrome (do not pass the same press to an app). */
static int handle_press(i32 mx, i32 my)
{
    if (launcher_anim) {
        dirty = 1;
        return 2;
    }
    if (launcher_open) {
        if (ui_inside(mx, my, launch_x(), launch_y(), LAUNCH_W,
                      launch_h())) {
            launcher_click(mx, my);
            return 2;
        }
        launcher_close();
        return 2;
    }

    if (my >= scr_h - PANEL_H) {
        panel_click(mx, my);
        return 2;
    }

    for (int k = zcount - 1; k >= 0; k--) {
        int idx = zorder[k];
        window_t *w = &wins[idx];

        if (!w->used || w->minimized || w->closing || w->anim_kind) {
            continue;
        }
        if (!ui_inside(mx, my, w->x, w->y, w->w, w->h)) {
            continue;
        }

        focus = idx;
        z_push(idx);
        dirty = 1;

        for (int b = 0; b < 3; b++) {
            i32 bx, by, bs;
            title_button_rect(w, b, &bx, &by, &bs);
            if (!ui_inside(mx, my, bx, by, bs, bs)) {
                continue;
            }
            if (b == 0) {
                win_close(idx);
            } else if (b == 1) {
                w->gx0 = w->x;
                w->gy0 = w->y;
                w->gw0 = w->w;
                w->gh0 = w->h;
                w->anim_kind = anim_on() ? 3 : 0;
                w->anim_start = pit_uptime_ms();
                if (w->maximized) {
                    w->maximized = 0;
                    w->x = w->rx;
                    w->y = w->ry;
                    w->w = w->rw;
                    w->h = w->rh;
                } else {
                    w->rx = w->x;
                    w->ry = w->y;
                    w->rw = w->w;
                    w->rh = w->h;
                    w->maximized = 1;
                    w->x = 0;
                    w->y = 0;
                    w->w = scr_w;
                    w->h = scr_h - PANEL_H;
                }
            } else {
                w->minimized = 1;
                focus = win_top();
            }
            return 2;
        }

        if (my < w->y + TH_TITLE_H && !w->maximized) {
            w->anim_kind = 0;
            drag_idx = idx;
            drag_dx = mx - w->x;
            drag_dy = my - w->y;
            return 2;
        }
        return 1;
    }

    for (int i = 0; i < APP_COUNT; i++) {
        i32 cx, cy;
        icon_rect(i, &cx, &cy);
        if (ui_inside(mx, my, cx, cy, ICON_CELL_W, ICON_CELL_H - 6)) {
            win_open(app_list[i]);
            return 2;
        }
    }
    return 0;
}

static void handle_key(int key)
{
    if (key == 27) {
        if (launcher_anim) {
            dirty = 1;
            return;
        }
        if (launcher_open) {
            launcher_close();
            dirty = 1;
            return;
        }
        if (focus >= 0 && wins[focus].used && !wins[focus].anim_kind) {
            int r = apps_key(wins[focus].app, &wins[focus].st, key, accent_color());
            if (r & APP_EVENT_ACCENT) accent_idx = wins[focus].st.accent_idx % 6;
            if (r & APP_EVENT_EXIT) running = 0;
            if (r & APP_EVENT_HANDLED) {
                dirty = 1;
                return;
            }
        }
        running = 0;
        dirty = 1;
        return;
    }
    if ((keyboard_mods() & KMOD_CTRL) &&
        (key == 'q' || key == 'Q')) {
        running = 0;
        return;
    }
    if ((keyboard_mods() & KMOD_CTRL) &&
        (key == 'w' || key == 'W')) {
        if (focus >= 0 && wins[focus].used && !wins[focus].closing) {
            win_close(focus);
        }
        dirty = 1;
        return;
    }

    if (launcher_anim) {
        dirty = 1;
        return;
    }

    if (launcher_open) {
        if (key == '\b') {
            if (launcher_qlen > 0) {
                launcher_q[--launcher_qlen] = '\0';
            }
        } else if (key == '\n') {
            int list[APP_COUNT];
            int n = launcher_list(list, APP_COUNT);
            if (n > 0) {
                win_open(list[0]);
                launcher_close();
            }
        } else if (key >= 32 && key < 127 &&
                   launcher_qlen < (int)sizeof(launcher_q) - 1) {
            launcher_q[launcher_qlen++] = (char)key;
            launcher_q[launcher_qlen] = '\0';
        }
        dirty = 1;
        return;
    }

    if (focus >= 0 && wins[focus].used) {
        int r;
        if (wins[focus].anim_kind) {
            dirty = 1;
            return;
        }
        r = apps_key(wins[focus].app, &wins[focus].st, key,
                     accent_color());
        if (r & APP_EVENT_ACCENT) {
            accent_idx = wins[focus].st.accent_idx % 6;
        }
        if (r & APP_EVENT_EXIT) {
            running = 0;
        }
        dirty = 1;
    }
}

static void clamp_windows_to_screen(void)
{
    for (int i = 0; i < MAX_WIN; i++) {
        window_t *w = &wins[i];
        i32 max_w, max_h;

        if (!w->used) {
            continue;
        }
        w->anim_kind = 0;
        w->closing = 0;
        max_w = scr_w - 16;
        max_h = scr_h - PANEL_H - 16;
        if (max_w < w->min_w) {
            max_w = w->min_w;
        }
        if (max_h < w->min_h) {
            max_h = w->min_h;
        }
        if (w->maximized) {
            w->x = 0;
            w->y = 0;
            w->w = scr_w;
            w->h = scr_h - PANEL_H;
        } else {
            if (w->w > max_w) {
                w->w = max_w;
            }
            if (w->h > max_h) {
                w->h = max_h;
            }
            if (w->w < w->min_w) {
                w->w = w->min_w;
            }
            if (w->h < w->min_h) {
                w->h = w->min_h;
            }
            w->x = clampi(w->x, 8, scr_w - w->w - 16 >= 8 ? scr_w - w->w - 16 : 8);
            w->y = clampi(w->y, 8,
                          scr_h - PANEL_H - w->h - 16 >= 8
                              ? scr_h - PANEL_H - w->h - 16
                              : 8);
        }
        if (w->rw > 0 && w->rh > 0) {
            if (w->rw > max_w) {
                w->rw = max_w;
            }
            if (w->rh > max_h) {
                w->rh = max_h;
            }
            w->rx = clampi(w->rx, 8, scr_w - w->rw - 16 >= 8 ? scr_w - w->rw - 16 : 8);
            w->ry = clampi(w->ry, 8,
                           scr_h - PANEL_H - w->rh - 16 >= 8
                               ? scr_h - PANEL_H - w->rh - 16
                               : 8);
        }
    }
}

/* Settings asked for a new display mode: switch the backend first,
 * then re-derive every cached geometry (ui canvas, mouse bounds,
 * desktop icon grid, wallpaper LUTs) and pull all windows back
 * inside the new screen.  On failure the old mode stays in place. */
static void apply_resolution(int idx)
{
    window_t *w = &wins[idx];
    u32 mw, mh;
    int cur;

    if (gfx_mode_at(w->st.res_idx, &mw, &mh) < 0) {
        w->st.res_error = 1;
        dirty = 1;
        return;
    }
    if (gfx_set_resolution(mw, mh) < 0) {
        w->st.res_error = 1;
        cur = gfx_current_mode_index();
        if (cur >= 0) {
            w->st.res_idx = cur;
        }
        dirty = 1;
        return;
    }
    w->st.res_error = 0;
    if (!ui_refresh()) {
        w->st.res_error = 1;
        dirty = 1;
        return;
    }
    scr_w = (i32)ui_width();
    scr_h = (i32)ui_height();
    mouse_set_screen((u32)scr_w, (u32)scr_h);

    icon_rows = (scr_h - 18 - PANEL_H - 26) / ICON_CELL_H;
    if (icon_rows < 1) {
        icon_rows = 1;
    }
    wallpaper_free();
    wallpaper_init();

    cur = gfx_current_mode_index();
    for (int i = 0; i < MAX_WIN; i++) {
        if (wins[i].used && wins[i].app == APP_SETTINGS && cur >= 0) {
            wins[i].st.res_idx = cur;
            wins[i].st.res_error = 0;
        }
    }
    clamp_windows_to_screen();
    launcher_open = 0;
    launcher_anim = 0;
    launcher_anim_start = 0;
    drag_idx = -1;
    dirty = 1;
}

static void handle_mouse(int press, int release, int down, int wheel, i32 mx, i32 my)
{
    if (drag_idx >= 0) {
        if (down) {
            window_t *w = &wins[drag_idx];
            w->x = mx - drag_dx;
            w->y = my - drag_dy;
            w->x = clampi(w->x, -w->w + 80, scr_w - 80);
            w->y = clampi(w->y, 0, scr_h - PANEL_H - 24);
            dirty = 1;
        }
        if (release) {
            drag_idx = -1;
        }
    }

    {
        int consumed = 0;
        if (press) {
            consumed = handle_press(mx, my);
        }
        if (consumed == 2) {
            return;
        }
    }

    if (focus >= 0 && wins[focus].used && drag_idx < 0 && !launcher_open &&
        !wins[focus].anim_kind) {
        ui_rect_t cr = win_content(&wins[focus]);
        int r = apps_mouse(wins[focus].app, &wins[focus].st, cr,
                           mx, my, press, release, down, wheel, accent_color());
        if (r & APP_EVENT_RESOLUTION) {
            apply_resolution(focus);
        }
        if (r & APP_EVENT_ACCENT) {
            accent_idx = wins[focus].st.accent_idx % 6;
        }
        if (r & APP_EVENT_EXIT) {
            running = 0;
        }
        if (press || release) {
            dirty = 1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Entry point                                                         */
/* ------------------------------------------------------------------ */

void gui_run(void)
{
    u64 last_draw;
    u64 last_seen;
    u32 last_moves;
    u32 frames = 0;
    u8 saved_color = console_get_color();

    if (!gfx_available()) {
        kprintf_colored(VGA_LIGHT_RED,
                        "gui: no linear framebuffer available\n");
        kputs("gui: use -device virtio-vga (or -vga std) in QEMU\n");
        return;
    }
    if (!ui_init()) {
        kprintf_colored(VGA_LIGHT_RED,
                        "gui: 32-bit framebuffer required\n");
        return;
    }

    scr_w = (i32)ui_width();
    scr_h = (i32)ui_height();
    if (scr_w < 640 || scr_h < 480) {
        kprintf_colored(VGA_LIGHT_RED,
                        "gui: framebuffer too small (%dx%d)\n", scr_w, scr_h);
        return;
    }

    icon_rows = (scr_h - 18 - PANEL_H - 26) / ICON_CELL_H;
    if (icon_rows < 1) {
        icon_rows = 1;
    }

    memset(wins, 0, sizeof(wins));
    zcount = 0;
    focus = -1;
    drag_idx = -1;
    launcher_open = 0;
    launcher_anim = 0;
    launcher_anim_start = 0;
    launcher_q[0] = '\0';
    launcher_qlen = 0;
    accent_idx = 0;
    running = 1;
    dirty = 1;
    now_time_sec = ~(u64)0;

    keyboard_flush();
    gfx_set_cursor_enabled(0);

    wallpaper_init();

    last_seen = pit_uptime_ms();
    last_draw = 0;
    last_moves = mouse_move_count();

    while (running) {
        usb_hid_poll();             /* USB tablet reports feed the same
                                       mouse state as PS/2 */
        i32 mx = mouse_x();
        i32 my = mouse_y();
        int press = mouse_take_press(0);
        int release = mouse_take_release(0);
        int rpress = mouse_take_press(1);
        int down = (mouse_buttons() & 1u) != 0;
        int wheel = mouse_take_wheel();
        u32 moves = mouse_move_count();
        u64 now = pit_uptime_ms();
        int key;

        if (moves != last_moves) {
            last_moves = moves;
            dirty = 1;
        }
        if (wheel) dirty = 1;

        while ((key = keyboard_poll_event()) >= 0) {
            handle_key(key);
        }

        if (rpress) {
            launcher_set(!launcher_open);
        }

        handle_mouse(press, release, down, wheel, mx, my);

        clock_refresh(now);
        anim_tick(now);
        if (anim_busy()) {
            dirty = 1;
        }

        for (int i = 0; i < MAX_WIN; i++) {
            if (!wins[i].used) {
                continue;
            }
            if (apps_tick(wins[i].app, &wins[i].st, now)) {
                dirty = 1;
            }
        }

        if (dirty && (last_draw == 0 || now - last_draw >= 30)) {
            draw_scene(mx, my, now);
            /* ui.c writes straight into the surface, so hand the whole
             * frame to the host scanner at once. */
            gfx_flush_all();
            last_draw = now;
            frames++;
            dirty = 0;
        }

        if (now - last_seen > 100000) {
            last_seen = now;
        }
        pit_sleep_ms(4);
    }

    for (int i = 0; i < MAX_WIN; i++) {
        if (wins[i].used) {
            apps_free(&wins[i].st);
            wins[i].used = 0;
        }
    }
    wallpaper_free();

    gfx_set_color(saved_color);
    gfx_set_cursor_enabled(1);
    gfx_clear();
    /* Make the hand-back to the console explicit: the desktop painted
     * straight into the surface, so push the restored text-mode canvas
     * even when no further console write follows. */
    gfx_flush_all();
    kprintf("gui: back to shell after %u frames (%dx%d, %u bpp)\n",
            frames, scr_w, scr_h, gfx_bpp());
}
