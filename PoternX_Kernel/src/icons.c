#include "icons.h"
#include "ui.h"

const char *app_name(int app)
{
    switch (app) {
    case APP_TERMINAL: return "Terminal";
    case APP_FILES:    return "Files";
    case APP_BROWSER:  return "Browser";
    case APP_CALC:     return "Calculator";
    case APP_SETTINGS: return "Settings";
    case APP_PHOTO:    return "Photo";
    case APP_PAINT:    return "Paint";
    case APP_SNAKE:    return "Snake";
    case APP_CLOCK:    return "Clock";
    case APP_MUSIC:    return "Music";
    case APP_NOTES:    return "Notes";
    case APP_SYSMON:   return "System Monitor";
    case APP_ABOUT:    return "About PoternX";
    case APP_RPS:      return "Rock Paper Scissors";
    case APP_HEX:      return "Hex Viewer";
    case APP_DEMO:     return "Demo";
    case APP_INSTALLER:return "Installer";
    case APP_BSOD:     return "Summon BSOD";
    default:           return "Application";
    }
}

const char *app_title(int app)
{
    switch (app) {
    case APP_ABOUT: return "About PoternX Snow";
    case APP_SYSMON: return "System Monitor";
    case APP_RPS: return "Rock Paper Scissors";
    case APP_HEX: return "Hex Viewer";
    case APP_DEMO: return "Demo mode";
    case APP_INSTALLER: return "PoternX Installer";
    case APP_BSOD: return "Summon BSOD";
    default: return app_name(app);
    }
}

static void palette(int app, u32 *c0, u32 *c1, int *use_accent)
{
    *use_accent = 0;
    switch (app) {
    case APP_TERMINAL: *c0 = 0x52605E; *c1 = 0x2D3735; break;
    case APP_FILES:    *c0 = 0x55B8C8; *c1 = 0x25808F; break;
    case APP_BROWSER:  *c0 = 0x5B9BD5; *c1 = 0x1C6098; break;
    case APP_CALC:     *c0 = 0x4CB89A; *c1 = 0x1F8A70; break;
    case APP_SETTINGS: *c0 = 0x7C8A88; *c1 = 0x4C5A58; break;
    case APP_PHOTO:    *c0 = 0xE0A96D; *c1 = 0xB47A3C; break;
    case APP_PAINT:    *c0 = 0xE8A85C; *c1 = 0xB8731F; break;
    case APP_SNAKE:    *c0 = 0x5FBF88; *c1 = 0x2E8B5E; break;
    case APP_CLOCK:    *c0 = 0x5AC3D1; *c1 = 0x2694A6; break;
    case APP_MUSIC:    *c0 = 0xD97A6A; *c1 = 0xA8463C; break;
    case APP_NOTES:    *c0 = 0xE8C766; *c1 = 0xB99536; break;
    case APP_SYSMON:   *c0 = 0x63A9D8; *c1 = 0x2F74A8; break;
    case APP_ABOUT:    *c0 = 0x4FBBF0; *c1 = 0x2580C2; *use_accent = 1; break;
    case APP_RPS:      *c0 = 0x6BA58F; *c1 = 0x397364; break;
    case APP_HEX:      *c0 = 0x4A5553; *c1 = 0x252E2C; break;
    case APP_DEMO:     *c0 = 0xD98C6A; *c1 = 0xA95A3D; break;
    case APP_INSTALLER:*c0 = 0x4CB87C; *c1 = 0x228A55; break;
    case APP_BSOD:     *c0 = 0x4F7FA8; *c1 = 0x24537A; break;
    default:           *c0 = 0x7C8785; *c1 = 0x4C5755; break;
    }
}

/* Percent of a tile size, relative to an origin. */
static inline i32 q(i32 v, i32 s, i32 o)
{
    return o + (v * s) / 100;
}

static void tline(i32 x0, i32 y0, i32 x1, i32 y1, i32 t, u32 c)
{
    for (i32 d = 0; d < t; d++) {
        ui_line(x0, y0 + d, x1, y1 + d, c);
    }
}

void icon_snowflake(i32 cx, i32 cy, i32 r, u32 color, i32 thick, u32 alpha)
{
    static const i32 dirs[6][2] = {
        { 100,   0 }, { 50,  87 }, { -50,  87 },
        { -100,  0 }, { -50, -87 }, { 50, -87 }
    };
    i32 i, t, step;

    for (i = 0; i < 6; i++) {
        i32 dx = dirs[i][0];
        i32 dy = dirs[i][1];
        i32 x1 = cx + dx * r / 100;
        i32 y1 = cy + dy * r / 100;
        i32 px = -dy;
        i32 py = dx;

        for (t = 0; t < thick; t++) {
            i32 off = t * 2 - (thick - 1);
            ui_line_a(cx + px * off / 200, cy + py * off / 200,
                      x1 + px * off / 200, y1 + py * off / 200,
                      color, alpha);
        }
        for (step = 1; step <= 2; step++) {
            i32 bx = dirs[(i + (step == 1 ? 1 : 5)) % 6][0];
            i32 by = dirs[(i + (step == 1 ? 1 : 5)) % 6][1];
            i32 sx = cx + dx * r * 62 / 10000;
            i32 sy = cy + dy * r * 62 / 10000;
            i32 ex = sx + bx * r * 30 / 10000;
            i32 ey = sy + by * r * 30 / 10000;
            ui_line_a(sx, sy, ex, ey, color, alpha);
        }
    }
    ui_circle_a(cx, cy, r * 14 / 100 + 1, color, alpha);
}

void icon_draw(i32 x, i32 y, i32 s, int app, u32 accent)
{
    u32 c0, c1, white = 0xFFFFFF, mid;
    int use_accent;
    i32 r, cx, cy;
    i32 i;

    if (s < 8) {
        s = 8;
    }
    palette(app, &c0, &c1, &use_accent);
    if (use_accent) {
        c0 = accent;
        c1 = ui_blend(accent, 0x000000, 70);
    }
    mid = ui_lerp(c0, c1, 140);
    r = s * 24 / 100;
    cx = x + s / 2;
    cy = y + s / 2;

    ui_rrect_vgrad(x, y, s, s, r, c0, c1);
    if (s > 12) {
        ui_fill_a(x + r / 2, y + 1, s - r, 1, 0xFFFFFF, 90);
    }

    switch (app) {
    case APP_TERMINAL:
        tline(q(24, s, x), q(40, s, y), q(38, s, x), q(53, s, y), s / 18 + 1, white);
        tline(q(38, s, x), q(53, s, y), q(24, s, x), q(66, s, y), s / 18 + 1, white);
        ui_fill(q(46, s, x), q(64, s, y), s * 10 / 100 + 1, s / 16 + 1, white);
        break;

    case APP_FILES:
        ui_rrect(q(14, s, x), q(26, s, y), s * 40 / 100, s * 16 / 100,
                 s / 20 + 1, 0xD7ECFA);
        ui_rrect(q(14, s, x), q(38, s, y), s * 72 / 100, s * 34 / 100,
                 s / 16 + 1, white);
        ui_fill(q(14, s, x), q(46, s, y), s * 72 / 100, s / 40 + 1, 0xCFE3F2);
        break;

    case APP_BROWSER: {
        i32 rad = s * 30 / 100;
        i32 t = s / 16;
        if (t < 2) t = 2;
        i32 ih = rad - t;
        i32 hw = ih * 87 / 100;
        ui_circle(cx, cy, rad, white);
        ui_circle(cx, cy, ih, mid);
        ui_fill(cx - ih + 1, cy - 1, ih * 2 - 2, 2, white);
        ui_fill(cx - hw, cy - rad / 2 - 1, hw * 2, 2, white);
        ui_fill(cx - hw, cy + rad / 2 - 1, hw * 2, 2, white);
        ui_fill(cx - 1, cy - ih + 1, 2, ih * 2 - 2, white);
        break;
    }

    case APP_CALC:
        ui_rrect(q(22, s, x), q(15, s, y), s * 56 / 100, s * 70 / 100,
                 s / 14 + 1, 0xF8FAFB);
        ui_fill(q(29, s, x), q(22, s, y), s * 42 / 100, s * 13 / 100 + 1, 0x2F3B47);
        ui_fill(q(33, s, x), q(25, s, y), s * 30 / 100, s / 24 + 1, 0x7FD4C2);
        for (i32 row = 0; row < 3; row++) {
            for (i32 col = 0; col < 3; col++) {
                i32 bx = q(30, s, x) + col * s / 7;
                i32 by = q(44, s, y) + row * s / 7;
                ui_fill(bx, by, s / 10 + 1, s / 10 + 1,
                        (row == 2 && col == 2) ? 0x3FA9E0 : 0x9AA7B2);
            }
        }
        break;

    case APP_SETTINGS: {
        static const i32 dirs[8][2] = {
            { 100, 0 }, { 71, 71 }, { 0, 100 }, { -71, 71 },
            { -100, 0 }, { -71, -71 }, { 0, -100 }, { 71, -71 }
        };
        i32 rr = s * 30 / 100;
        for (i = 0; i < 8; i++) {
            i32 tx = cx + dirs[i][0] * (rr + s * 5 / 100) / 100 - s / 14;
            i32 ty = cy + dirs[i][1] * (rr + s * 5 / 100) / 100 - s / 14;
            ui_rrect(tx, ty, s / 7 + 1, s / 7 + 1, s / 30 + 1, white);
        }
        ui_circle(cx, cy, rr, white);
        ui_circle(cx, cy, rr / 3 + 1, mid);
        break;
    }

    case APP_PHOTO:
        ui_rrect(q(16, s, x), q(18, s, y), s * 68 / 100, s * 66 / 100,
                 s / 18 + 1, white);
        {
            i32 ix = q(22, s, x), iy = q(24, s, y);
            i32 iw = s * 56 / 100, ihh = s * 40 / 100;
            ui_vgrad(ix, iy, iw, ihh, 0x8CC4EC, 0xCDE6F7);
            ui_circle(ix + iw * 3 / 10, iy + ihh * 3 / 10, s / 14 + 1, 0xFFD257);
            ui_triangle(ix + iw * 38 / 100, iy + ihh, s / 5, ihh * 3 / 5, 0x3F7D55);
            ui_triangle(ix + iw * 74 / 100, iy + ihh, s / 7, ihh * 2 / 5, 0x2F6344);
        }
        break;

    case APP_PAINT:
        ui_circle(cx - s / 14, cy, s * 30 / 100, white);
        ui_circle(cx + s / 5, cy + s / 4, s / 10 + 1, mid);
        ui_circle(cx - s * 22 / 100, cy - s / 8, s / 16 + 1, 0xE74C3C);
        ui_circle(cx + s / 12, cy - s * 20 / 100, s / 16 + 1, 0xF1C40F);
        ui_circle(cx + s * 20 / 100, cy + s / 20, s / 16 + 1, 0x2ECC71);
        ui_circle(cx - s / 6, cy + s / 10, s / 16 + 1, 0x3498DB);
        break;

    case APP_SNAKE: {
        static const i32 pts[6][3] = {
            { 22, 70, 8 }, { 33, 60, 8 }, { 45, 55, 7 },
            { 57, 46, 7 }, { 66, 34, 7 }, { 72, 24, 6 }
        };
        for (i = 0; i < 6; i++) {
            i32 px = q(pts[i][0], s, x);
            i32 py = q(pts[i][1], s, y);
            i32 pr = pts[i][2] * s / 100 + 1;
            ui_circle(px, py, pr, 0xF3FFF7);
            if (i == 5) {
                ui_circle(px + pr / 3, py - pr / 3, pr / 3 + 1, 0x1B4D2E);
            }
        }
        ui_circle(q(80, s, x), q(66, s, y), s / 12 + 1, 0xE74C3C);
        ui_fill(q(80, s, x), q(56, s, y), s / 30 + 1, s / 14 + 1, 0x7A4A1E);
        break;
    }

    case APP_CLOCK:
        ui_circle(cx, cy, s * 32 / 100, white);
        ui_circle(cx, cy, s * 26 / 100, c1);
        tline(cx, cy, cx - s / 6, cy - s / 5, s / 20 + 1, white);
        tline(cx, cy, cx + s / 5, cy - s / 6, s / 24 + 1, white);
        ui_circle(cx, cy, s / 24 + 1, white);
        break;

    case APP_MUSIC: {
        i32 hx = q(36, s, x), hy = q(64, s, y);
        ui_circle(hx, hy, s / 8, white);
        ui_circle(hx + s / 3, hy + s / 16, s / 8, white);
        ui_fill(hx + s / 9, hy - s * 28 / 100, s / 16 + 1, s * 30 / 100, white);
        ui_fill(hx + s / 3 + s / 9, hy - s * 24 / 100, s / 16 + 1, s * 26 / 100, white);
        tline(hx + s / 9, hy - s * 28 / 100,
              hx + s / 3 + s / 9, hy - s * 24 / 100, s / 16 + 1, white);
        break;
    }

    case APP_NOTES:
        ui_rrect(q(24, s, x), q(17, s, y), s * 52 / 100, s * 66 / 100,
                 s / 20 + 1, white);
        ui_fill(q(30, s, x), q(26, s, y), s * 40 / 100, s / 34 + 1, 0xE05A4E);
        for (i = 0; i < 4; i++) {
            ui_fill(q(30, s, x), q(38, s, y) + i * s / 8,
                    s * 40 / 100, s / 40 + 1, 0xB9C0C7);
        }
        break;

    case APP_SYSMON: {
        static const i32 pts[6][2] = {
            { 14, 72 }, { 30, 48 }, { 44, 60 },
            { 58, 32 }, { 72, 46 }, { 87, 24 }
        };
        i32 px = q(pts[0][0], s, x), py = q(pts[0][1], s, y);
        for (i = 1; i < 6; i++) {
            i32 nx = q(pts[i][0], s, x), ny = q(pts[i][1], s, y);
            tline(px, py, nx, ny, s / 16 + 1, white);
            px = nx; py = ny;
        }
        ui_fill(q(14, s, x), q(80, s, y), s * 73 / 100, s / 24 + 1, white);
        break;
    }

    case APP_ABOUT:
        ui_circle(cx, cy, s * 32 / 100, white);
        ui_circle(cx, cy, s * 26 / 100, c1);
        ui_fill(cx - s / 28, cy - s / 20, s / 14 + 1, s / 8 + 1, white);
        ui_circle(cx, cy - s / 5, s / 22 + 1, white);
        break;

    case APP_RPS: {
        /* three hand discs in a row */
        i32 rr = s * 17 / 100;
        i32 hx[3] = { q(28, s, x), q(50, s, x), q(72, s, x) };
        i32 hy[3] = { q(64, s, y), q(42, s, y), q(62, s, y) };
        for (i = 0; i < 3; i++) {
            ui_circle(hx[i], hy[i], rr, white);
            ui_circle(hx[i], hy[i], rr - s / 14, c1);
        }
        /* rock: fist blob, paper: sheet, scissors: two blades */
        ui_circle(hx[0], hy[0] + s / 40, rr / 2, white);
        ui_rrect(hx[1] - rr / 2, hy[1] - rr / 2, rr, rr - rr / 4,
                 s / 30 + 1, white);
        tline(hx[2] - rr / 3, hy[2] - rr / 3,
              hx[2] + rr / 3, hy[2] + rr / 3, s / 20 + 1, white);
        tline(hx[2] + rr / 3, hy[2] - rr / 3,
              hx[2] - rr / 3, hy[2] + rr / 3, s / 20 + 1, white);
        break;
    }

    case APP_HEX: {
        /* a "0x" glyph over data rows */
        i32 rows = 3;
        for (i = 0; i < rows; i++) {
            ui_fill(q(20, s, x), q(62, s, y) + i * s / 7,
                    s * 60 / 100, s / 30 + 1,
                    i ? 0x7EE787 : 0x9FB6CC);
        }
        ui_text(cx - s / 5, cy - s / 3 + 2, "0x", white, 1);
        break;
    }

    case APP_DEMO: {
        /* play triangle over colour bars */
        static const u32 bars[5] = {
            0xB3261E, 0xE8C766, 0x2E7D52, 0x3498DB, 0x00897B
        };
        i32 bw = s * 70 / 100 / 5;
        for (i = 0; i < 5; i++) {
            ui_fill(q(15, s, x) + i * bw, q(58, s, y),
                    bw, s / 10 + 1, bars[i]);
        }
        ui_triangle(cx + s / 12, cy - s / 5, s / 5, s * 40 / 100, white);
        break;
    }

    case APP_INSTALLER:
        /* snowflake over a down-arrow tray */
        icon_snowflake(cx, cy - s / 10, s * 22 / 100, white, s / 24 + 1, 255);
        tline(q(35, s, x), q(76, s, y), q(65, s, x), q(76, s, y),
              s / 18 + 1, white);
        break;

    case APP_BSOD: {
        /* mini sad-screen */
        i32 sw = s * 62 / 100, sh = s * 46 / 100;
        i32 sx0 = q(19, s, x), sy0 = q(27, s, y);
        ui_rrect(sx0, sy0, sw, sh, s / 20 + 1, 0x1B4E9B);
        ui_fill(sx0, sy0 + sh - s / 14, sw, s / 14, 0x123A6E);
        ui_circle(sx0 + sw * 30 / 100, sy0 + sh * 35 / 100, s / 16 + 1, white);
        ui_circle(sx0 + sw * 70 / 100, sy0 + sh * 35 / 100, s / 16 + 1, white);
        ui_fill(sx0 + sw * 28 / 100, sy0 + sh * 66 / 100, sw * 44 / 100,
                s / 22 + 1, white);
        break;
    }

    default:
        ui_circle(cx, cy, s / 4, white);
        break;
    }
}
