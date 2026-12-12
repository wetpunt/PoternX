#include "apps.h"
#include "icons.h"
#include "theme.h"
#include "string.h"
#include "keyboard.h"
#include "rtc.h"
#include "heap.h"
#include "pmm.h"
#include "pit.h"
#include "gfx.h"
#include "bootinfo.h"
#include "panic.h"
#include "version.h"
#include "io.h"
#include "console.h"
#include "serial.h"
#include "shell.h"
#include "userland.h"

/* ------------------------------------------------------------------ */
/* Small utilities                                                     */
/* ------------------------------------------------------------------ */

#define SNOW_VERSION "1.3"

static u32 rng_state = 0x9E3779B9u;

static u32 rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static char *scat(char *p, const char *s)
{
    while (*s) {
        *p++ = *s++;
    }
    *p = '\0';
    return p;
}

static char *sdec(char *p, i64 v)
{
    char tmp[24];
    int n = 0;
    u64 u;
    if (v < 0) {
        *p++ = '-';
        u = (u64)(-v);
    } else {
        u = (u64)v;
    }
    do {
        tmp[n++] = (char)('0' + (int)(u % 10));
        u /= 10;
    } while (u);
    while (n) {
        *p++ = tmp[--n];
    }
    *p = '\0';
    return p;
}

static void fmt_milli(i64 v, char *out)
{
    char *p = out;
    u64 u, ip, fp;
    if (v < 0) {
        *p++ = '-';
        u = (u64)(-v);
    } else {
        u = (u64)v;
    }
    ip = u / 1000;
    fp = u % 1000;
    p = sdec(p, (i64)ip);
    if (fp) {
        *p++ = '.';
        *p++ = (char)('0' + (int)(fp / 100));
        if (fp % 100) {
            *p++ = (char)('0' + (int)((fp / 10) % 10));
            if (fp % 10) {
                *p++ = (char)('0' + (int)(fp % 10));
            }
        }
        *p = '\0';
    }
}

static void rtc_now(rtc_time_t *t)
{
    rtc_read(t);
}

static int weekday_of(int y, int m, int d)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) {
        y--;
    }
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static const char *weekday_name(int wd)
{
    static const char *names[7] = {
        "Sunday", "Monday", "Tuesday", "Wednesday",
        "Thursday", "Friday", "Saturday"
    };
    return names[wd % 7];
}

static void text_center(i32 x, i32 y, i32 w, const char *s, u32 c, i32 scale)
{
    i32 tw = (i32)ui_text_w(s, scale);
    ui_text(x + (w - tw) / 2, y, s, c, scale);
}

static void draw_button(i32 x, i32 y, i32 w, i32 h, const char *label,
                        int hover, int primary, u32 accent)
{
    u32 bg = primary ? accent : TH_BUTTON_BG;
    u32 fg = primary ? 0xFFFFFF : TH_TEXT;
    u32 border = primary ? ui_blend(accent, 0x000000, 55) : TH_BUTTON_BORDER;

    if (hover) {
        bg = primary ? ui_blend(accent, 0xFFFFFF, 22) : TH_BUTTON_HOVER;
    }
    ui_rrect(x, y, w, h, 5, bg);
    ui_rrect_border(x, y, w, h, 5, border, 220);
    text_center(x, y + (h - 16) / 2, w, label, fg, 1);
}

static void draw_field(i32 x, i32 y, i32 w, i32 h, const char *text,
                       const char *placeholder, u32 accent, int focused)
{
    ui_rrect(x, y, w, h, 6, TH_INPUT_BG);
    ui_rrect_border(x, y, w, h, 6, focused ? accent : TH_INPUT_BORDER, 200);
    if (text && text[0]) {
        ui_text(x + 9, y + (h - 16) / 2, text, TH_TEXT, 1);
    } else {
        ui_text(x + 9, y + (h - 16) / 2, placeholder, TH_TEXT_FAINT, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Initialisation                                                      */
/* ------------------------------------------------------------------ */

static u32 term_ui_color(u8 color)
{
    switch (color & 0x0F) {
    case 0:  return 0x7F8B99;
    case 1:  return 0x8AB4F8;
    case 2:  return 0x7FE3A1;
    case 3:  return 0x7FD8E3;
    case 4:  return 0xFF9A9A;
    case 5:  return 0x7FD8E3;  /* folded into the teal accent */
    case 6:  return 0x7FD8E3;
    case 7:  return 0xD8DEE6;
    case 8:  return 0x9AA4B2;
    case 9:  return 0xAECBFF;
    case 10: return 0x9BF5B8;
    case 11: return 0x9DE8F5;
    case 12: return 0xFFB4B4;
    case 13: return 0x9DE8F5;
    case 14: return 0x9DE8F5;
    default: return 0xFFFFFF;
    }
}

static void term_clear(app_state_t *st)
{
    st->term_n = 0;
    st->term_col = 0;
    st->term_scroll = 0;
    memset(st->term, 0, sizeof(st->term));
    memset(st->term_attr, 0, sizeof(st->term_attr));
}

static void term_shift_up(app_state_t *st)
{
    memmove(st->term[0], st->term[1],
            (size_t)(TERM_ROWS - 1) * sizeof(st->term[0]));
    memmove(st->term_attr[0], st->term_attr[1],
            (size_t)(TERM_ROWS - 1) * sizeof(st->term_attr[0]));
    st->term[TERM_ROWS - 1][0] = '\0';
    memset(st->term_attr[TERM_ROWS - 1], 0, sizeof(st->term_attr[0]));
    if (st->term_scroll > 0) {
        st->term_scroll++;
        int maxscroll = st->term_n > TERM_VISIBLE
                        ? st->term_n - TERM_VISIBLE : 0;
        if (st->term_scroll > maxscroll) {
            st->term_scroll = maxscroll;
        }
    }
}

static void term_newline(app_state_t *st)
{
    st->term_col = 0;
    if (st->term_n < TERM_ROWS) {
        st->term_n++;
        st->term[st->term_n - 1][0] = '\0';
        memset(st->term_attr[st->term_n - 1], 0,
               sizeof(st->term_attr[0]));
    } else {
        term_shift_up(st);
    }
}

static void term_ansi_final(app_state_t *st, char final)
{
    int arg = (int)st->term_arg;

    if (final == 'm') {
        if (arg == 0) {
            st->term_cur_color = VGA_LIGHT_GRAY;
        } else if (arg >= 30 && arg <= 37) {
            st->term_cur_color = (u8)(arg - 30);
        } else if (arg >= 90 && arg <= 97) {
            st->term_cur_color = (u8)(arg - 90 + 8);
        }
    } else if (final == 'c') {
        st->term_cur_color = VGA_LIGHT_GRAY;
    }
    st->term_esc = 0;
    st->term_csi = 0;
    st->term_arg = 0;
}

static void term_stream_set_color(u8 color, void *ctx)
{
    ((app_state_t *)ctx)->term_cur_color = color;
}

static void term_stream_clear(void *ctx)
{
    term_clear((app_state_t *)ctx);
}

static void term_stream_putc(char c, void *ctx)
{
    app_state_t *st = (app_state_t *)ctx;

    if (c == '\n') {
        serial_putc('\r');
    }
    serial_putc(c);

    if (st->term_esc) {
        if (st->term_esc == 1) {
            if (c == '[') {
                st->term_esc = 2;
                st->term_csi = 1;
                st->term_arg = 0;
                return;
            }
            term_ansi_final(st, c);
            return;
        }
        if (st->term_csi) {
            if (c >= '0' && c <= '9') {
                if (st->term_arg < 100000) {
                    st->term_arg = st->term_arg * 10u + (u32)(c - '0');
                }
                return;
            }
            if (c == ';' || c == '?') {
                return;
            }
            term_ansi_final(st, c);
            return;
        }
        st->term_esc = 0;
    }

    if (c == 27) {
        st->term_esc = 1;
        st->term_csi = 0;
        st->term_arg = 0;
        return;
    }
    if (c == '\r') {
        return;
    }
    if (c == '\f') {
        term_clear(st);
        return;
    }
    if (c == '\n') {
        term_newline(st);
        return;
    }
    if (c == '\b') {
        if (st->term_col > 0 && st->term_n > 0) {
            st->term_col--;
            st->term[st->term_n - 1][st->term_col] = '\0';
            st->term_attr[st->term_n - 1][st->term_col] = 0;
        }
        return;
    }
    if ((unsigned char)c < 32 || (unsigned char)c >= 127) {
        return;
    }

    if (st->term_n == 0) {
        st->term_n = 1;
        st->term[0][0] = '\0';
    }
    if (st->term_col >= TERM_COLS) {
        st->term_col = 0;
        if (st->term_n < TERM_ROWS) {
            st->term_n++;
            memset(st->term_attr[st->term_n - 1], 0,
                   sizeof(st->term_attr[0]));
        } else {
            term_shift_up(st);
        }
        st->term[st->term_n - 1][0] = '\0';
    }

    int row = st->term_n - 1;
    st->term[row][st->term_col] = c;
    st->term_attr[row][st->term_col] = st->term_cur_color;
    st->term_col++;
    st->term[row][st->term_col] = '\0';
}

static void term_puts(app_state_t *st, const char *str)
{
    console_stream_write(&st->term_stream, str);
}

static int term_gui_blocked(const char *cmd)
{
    return !strcmp(cmd, "gui") || !strcmp(cmd, "reboot") ||
           !strcmp(cmd, "halt") || !strcmp(cmd, "poweroff") ||
           !strcmp(cmd, "quit") || !strcmp(cmd, "exit") ||
           !strcmp(cmd, "panic") || !strcmp(cmd, "crash");
}

static void term_exec(app_state_t *st)
{
    char cmd[TERM_COLS + 1];
    char word[TERM_COLS + 1];
    int i = 0;

    strncpy(cmd, st->input, TERM_COLS);
    cmd[TERM_COLS] = '\0';
    while (cmd[i] == ' ') i++;
    if (!cmd[i]) {
        return;
    }

    if (st->hist_n < 8) {
        strcpy(st->hist[st->hist_n++], cmd);
    } else {
        memmove(st->hist[0], st->hist[1], 7 * sizeof(st->hist[0]));
        strcpy(st->hist[7], cmd);
    }
    st->hist_pos = st->hist_n;

    term_puts(st, "poternx:~$ ");
    term_puts(st, cmd);
    term_puts(st, "\n");

    {
        int j = 0;
        while (cmd[i] && cmd[i] != ' ' && j < TERM_COLS) {
            word[j++] = cmd[i++];
        }
        word[j] = 0;
    }
    if (term_gui_blocked(word)) {
        term_puts(st, "gui terminal: command disabled inside desktop\n");
        term_puts(st, "use the shell on VGA/serial for system control\n");
    } else {
        shell_execute_line_to(cmd, &st->term_stream);
    }

    st->input[0] = '\0';
    st->input_len = 0;
}

static void snake_reset(app_state_t *st)
{
    memset(st->snake, 0, sizeof(st->snake));
    st->snake_len = 3;
    st->snake_dir = 0;          /* right */
    st->snake_next = 0;
    st->snake_score = 0;
    st->snake_state = 1;
    st->snake_last = pit_uptime_ms();
    st->snake[8 * 24 + 5] = 1;
    st->snake[8 * 24 + 4] = 2;
    st->snake[8 * 24 + 3] = 3;
    do {
        st->snake_food = (int)(rnd() % (24 * 16));
    } while (st->snake[st->snake_food]);
}

void apps_init(app_state_t *st, int app)
{
    memset(st, 0, sizeof(*st));
    st->kind = app;
    st->accent_idx = 0;
    {
        int mi = gfx_current_mode_index();
        st->res_idx = mi >= 0 ? mi : gfx_mode_count() - 1;
    }
    st->last_tick = pit_uptime_ms();
    st->brush = 0xE74C3C;
    st->url_status = 0;

    console_stream_init(&st->term_stream,
                        term_stream_putc, term_stream_set_color,
                        term_stream_clear, st);
    st->term_cur_color = VGA_LIGHT_GRAY;

    switch (app) {
    case APP_TERMINAL:
        st->term_n = 0;
        st->term_col = 0;
        term_puts(st, "PoternX Snow 1.3 terminal\n");
        term_puts(st, "(c) 2026 wetpunt - type 'help'\n\n");
        break;

    case APP_CALC:
        strcpy(st->calc_disp, "0");
        st->calc_fresh = 1;
        break;

    case APP_NOTES:
        st->note_row = 0;
        st->note_col = 0;
        break;

    case APP_SNAKE:
        st->snake_state = 0;
        break;

    case APP_PAINT:
        st->paint_w = 640;
        st->paint_h = 400;
        st->canvas = (u32 *)kmalloc((size_t)st->paint_w * st->paint_h * 4);
        if (st->canvas) {
            u32 white = ui_pack(0xFFFFFF);
            for (i32 i = 0; i < st->paint_w * st->paint_h; i++) {
                st->canvas[i] = white;
            }
        }
        break;

    case APP_BROWSER:
        strcpy(st->url, "snow://home");
        st->url_len = (int)strlen(st->url);
        break;

    case APP_MUSIC:
        st->track = 0;
        st->playing = 1;
        break;

    case APP_SYSMON:
        st->mon_n = 0;
        break;

    case APP_RPS:
        st->rps_seed = 0xDEADBEEFu;
        st->rps_result = 2;
        break;

    case APP_HEX:
    case APP_INSTALLER:
    case APP_DEMO:
        break;

    default:
        break;
    }
}

void apps_free(app_state_t *st)
{
    if (st->canvas) {
        kfree(st->canvas);
        st->canvas = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Terminal                                                            */
/* ------------------------------------------------------------------ */

static void term_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    i32 y;
    int first;

    ui_fill(c.x, c.y, c.w, c.h, 0x1B1F25);
    ui_fill(c.x, c.y, c.w, 2, accent);

    {
        int maxscroll = st->term_n > TERM_VISIBLE ? st->term_n - TERM_VISIBLE : 0;
        if (st->term_scroll < 0) st->term_scroll = 0;
        if (st->term_scroll > maxscroll) st->term_scroll = maxscroll;
    }
    first = st->term_n - TERM_VISIBLE - st->term_scroll;
    if (first < 0) first = 0;
    y = c.y + 10;
    for (int i = first; i < st->term_n && y < c.y + c.h - 44; i++) {
        int len = (int)strlen(st->term[i]);
        int xoff = 0;
        while (xoff < len) {
            u8 attr = st->term_attr[i][xoff];
            int end = xoff + 1;
            while (end < len && st->term_attr[i][end] == attr) {
                end++;
            }
            char run[TERM_COLS + 1];
            int n = end - xoff;
            memcpy(run, st->term[i] + xoff, (size_t)n);
            run[n] = 0;
            ui_text(c.x + 12 + xoff * (i32)ui_char_width(), y, run,
                    term_ui_color(attr), 1);
            xoff = end;
        }
        y += 18;
    }
    if (st->term_scroll > 0) {
        char b[40]; char *q = b;
        q = scat(q, "scroll -"); q = sdec(q, st->term_scroll); q = scat(q, "  End=live");
        ui_text(c.x + c.w - 150, c.y + 10, b, 0x7FE3A1, 1);
    }

    /* prompt + input */
    y = c.y + c.h - 30;
    ui_fill(c.x + 8, y - 4, c.w - 16, 28, 0x232831);
    ui_text(c.x + 14, y, "poternx:~$", 0x7FE3A1, 1);
    ui_text(c.x + 14 + 11 * (i32)ui_char_width(), y, st->input, 0xFFFFFF, 1);
    if ((now / 500) & 1) {
        ui_fill(c.x + 14 + (11 + st->input_len) * (i32)ui_char_width(),
                y - 1, (i32)ui_char_width(), 17, 0xE8EAED);
    }
}

/* ------------------------------------------------------------------ */
/* Files                                                               */
/* ------------------------------------------------------------------ */

static int files_has_parent(void)
{
    const char *cwd = userfs_kernel_cwd();
    return cwd && strcmp(cwd, "/") != 0;
}

static int files_entry_count(app_state_t *st)
{
    (void)st;
    return userfs_kernel_count() + (files_has_parent() ? 1 : 0);
}

static int files_is_parent_entry(app_state_t *st, int idx)
{
    return files_has_parent() && idx == 0;
}

static int files_real_index(app_state_t *st, int idx)
{
    return files_has_parent() ? idx - 1 : idx;
}

static const char *files_sel_name(app_state_t *st)
{
    int idx = st->scroll;
    if (files_is_parent_entry(st, idx)) return "..";
    int ri = files_real_index(st, idx);
    return ri >= 0 ? userfs_kernel_name(ri) : NULL;
}

static void files_set_status(app_state_t *st, const char *msg)
{
    int i = 0;
    if (!msg) { st->files_status[0] = 0; return; }
    while (msg[i] && i < (int)sizeof(st->files_status) - 1) { st->files_status[i] = msg[i]; i++; }
    st->files_status[i] = 0;
}

static void files_draw(app_state_t *st, ui_rect_t c, u32 accent)
{
    i32 sw = 160;
    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_fill(c.x, c.y, sw, c.h, TH_SIDEBAR_BG);
    ui_fill(c.x + sw, c.y, 1, c.h, TH_SEPARATOR);
    ui_text(c.x + 14, c.y + 14, "Files", TH_TEXT_FAINT, 1);

    userfs_kernel_init();
    int count = files_entry_count(st);
    if (st->scroll >= count) st->scroll = count > 0 ? count - 1 : 0;
    if (st->scroll < 0) st->scroll = 0;
    int max_rows = 11;
    int view = 0;
    if (st->scroll >= max_rows) view = st->scroll - max_rows + 1;
    if (view > count - max_rows) view = count > max_rows ? count - max_rows : 0;
    if (view < 0) view = 0;

    ui_rrect(c.x + 8, c.y + 34, sw - 16, 26, 5, st->tab == 0 ? accent : TH_SIDEBAR_BG);
    ui_text(c.x + 20, c.y + 38, userfs_kernel_cwd(), st->tab == 0 ? 0xFFFFFF : TH_TEXT, 1);

    draw_button(c.x + 12, c.y + 76, sw - 24, 28, "New file", 0, 0, accent);
    draw_button(c.x + 12, c.y + 110, sw - 24, 28, "New dir", 0, 0, accent);
    draw_button(c.x + 12, c.y + 144, sw - 24, 28, "Rename", 0, 0, accent);
    draw_button(c.x + 12, c.y + 178, sw - 24, 28, "Delete", 0, 0, accent);
    ui_text(c.x + 14, c.y + c.h - 46, "userfs v2 + disk save", TH_TEXT_FAINT, 1);
    ui_text(c.x + 14, c.y + c.h - 28, st->files_status[0] ? st->files_status : "Ready", TH_TEXT_DIM, 1);

    i32 mx = c.x + sw + 1;
    i32 mw = c.w - sw - 1;
    const char *sel_name = files_sel_name(st);
    const char *cwd = userfs_kernel_cwd();
    ui_text(mx + 20, c.y + 16, st->tab == 1 && sel_name ? sel_name : cwd, TH_TEXT, 1);
    ui_fill(mx + 20, c.y + 40, mw - 40, 1, TH_SEPARATOR);

    if (st->files_mode >= 1 && st->files_mode <= 3) {
        i32 by = c.y + c.h - 44;
        const char *prompt = st->files_mode == 1 ? "New file:" : st->files_mode == 3 ? "New dir:" : "Rename to:";
        ui_rrect(mx + 12, by - 4, mw - 24, 34, 6, 0xFFFFFF);
        ui_rrect_border(mx + 12, by - 4, mw - 24, 34, 6, accent, 220);
        ui_text(mx + 20, by + 4, prompt, TH_TEXT_DIM, 1);
        ui_text(mx + 118, by + 4, st->files_name, TH_TEXT, 1);
        ui_text(mx + 118 + st->files_name_len * (i32)ui_char_width(), by + 4, "_", accent, 1);
    }

    if ((st->tab == 1 && sel_name && !files_is_parent_entry(st, st->scroll)) || st->files_mode == 4) {
        int ri = files_real_index(st, st->scroll);
        if (st->files_mode != 4 && ri >= 0 && userfs_kernel_isdir(ri)) {
            ui_text(mx + 20, c.y + 56, "Directory. Press Enter to open.", TH_TEXT_DIM, 1);
            return;
        }
        char buf[1024]; int n;
        if (st->files_mode == 4) {
            n = st->files_edit_len; if (n > 1023) n = 1023;
            memcpy(buf, st->files_edit_buf, (size_t)n); buf[n] = 0;
        } else {
            n = userfs_kernel_read(sel_name, buf, sizeof(buf));
            if (n >= 0) buf[n] = 0;
        }
        i32 y = c.y + 56;
        if (n < 0) {
            ui_text(mx + 20, y, "cannot read file", TH_TEXT_DIM, 1);
        } else {
            int cur_line = 0, cur_col = 0;
            if (st->files_mode == 4) {
                int cpos = st->files_edit_cursor;
                if (cpos < 0) cpos = 0;
                if (cpos > n) cpos = n;
                for (int i = 0; i < cpos; i++) {
                    if (buf[i] == '\n') { cur_line++; cur_col = 0; }
                    else cur_col++;
                }
            }
            int total = 0; int line_off[128]; int line_len[128];
            line_off[0] = 0;
            for (int i = 0; i <= n && total < 128; i++) {
                if (i == n || buf[i] == '\n') {
                    line_len[total] = i - line_off[total];
                    total++;
                    if (i < n && total < 128) line_off[total] = i + 1;
                }
            }
            if (total < 1) { total = 1; line_off[0] = 0; line_len[0] = 0; }
            int maxv = (c.y + c.h - 72 - y) / 20; if (maxv < 1) maxv = 1;
            if (st->files_mode == 4) {
                if (cur_line < st->files_view_scroll) st->files_view_scroll = cur_line;
                if (cur_line >= st->files_view_scroll + maxv) st->files_view_scroll = cur_line - maxv + 1;
            }
            if (st->files_view_scroll > total - maxv) st->files_view_scroll = total > maxv ? total - maxv : 0;
            if (st->files_view_scroll < 0) st->files_view_scroll = 0;
            int max_cols = (mw - 40) / (int)ui_char_width();
            if (max_cols < 8) max_cols = 8;
            if (max_cols > 120) max_cols = 120;
            for (int i = st->files_view_scroll; i < total && y < c.y + c.h - 60; i++, y += 20) {
                char vis[124];
                int ll = line_len[i];
                int copy_n = ll < max_cols ? ll : max_cols;
                for (int k = 0; k < copy_n; k++) {
                    unsigned char ch = (unsigned char)buf[line_off[i] + k];
                    vis[k] = (ch >= 32 && ch < 127) ? (char)ch : '.';
                }
                vis[copy_n] = 0;
                ui_text(mx + 20, y, vis, TH_TEXT, 1);
                if (st->files_mode == 4 && i == cur_line) {
                    int vcol = cur_col < max_cols ? cur_col : max_cols;
                    ui_fill(mx + 20 + vcol * (i32)ui_char_width(), y - 1, 2, 17, accent);
                }
            }
            char info[160]; char *ip = info;
            ip = scat(ip, st->files_mode == 4 ? (st->files_edit_dirty ? "EDIT* " : "EDIT ") : "VIEW ");
            if (st->files_mode == 4) {
                ip = scat(ip, st->files_view); ip = scat(ip, "  ");
                ip = scat(ip, "Ln "); ip = sdec(ip, cur_line + 1);
                ip = scat(ip, ", Col "); ip = sdec(ip, cur_col + 1);
                ip = scat(ip, "  "); ip = sdec(ip, n); ip = scat(ip, "B");
            } else {
                ip = scat(ip, "line "); ip = sdec(ip, st->files_view_scroll + 1);
                ip = scat(ip, "/"); ip = sdec(ip, total);
            }
            ui_text(mx + 20, c.y + c.h - 58, info, TH_TEXT_FAINT, 1);
            ui_text(mx + 240, c.y + c.h - 58,
                    st->files_mode == 4 ? "Ctrl+S save  Esc close" : "E edit  Esc back",
                    TH_TEXT_DIM, 1);
        }
        return;
    }

    for (int row = 0; row < max_rows; row++) {
        int i = view + row;
        if (i >= count) break;
        i32 y = c.y + 62 + row * 28;
        char line[96];
        char *p = line;
        int sel = (i == st->scroll);
        int is_parent = files_is_parent_entry(st, i);
        int ri = files_real_index(st, i);
        int isdir = is_parent ? 1 : (ri >= 0 && userfs_kernel_isdir(ri));
        const char *name = is_parent ? ".." : userfs_kernel_name(ri);
        u32 size = (!is_parent && ri >= 0) ? userfs_kernel_size(ri) : 0;
        p = scat(p, isdir ? "[d] " : "[f] ");
        p = scat(p, name ? name : "?");
        if (!isdir) { p = scat(p, "  ("); p = sdec(p, (i64)size); p = scat(p, " B)"); }
        ui_rrect(mx + 20, y - 2, mw - 40, 24, 4, sel ? 0xE8F3EE : TH_CONTENT_BG);
        ui_text(mx + 28, y + 2, line, TH_TEXT, 1);
    }

    i32 bx = mx + 20, by = c.y + c.h - 74;
    ui_rrect(bx, by, mw - 40, 48, 8, 0xEEF7F4);
    ui_rrect_border(bx, by, mw - 40, 48, 8, 0xC7DDD3, 220);
    char info[64]; char *ip=info; ip=scat(ip,"Items: "); ip=sdec(ip,count); ip=scat(ip,"  View: "); ip=sdec(ip,view+1); ip=scat(ip,"-"); ip=sdec(ip, view+max_rows < count ? view+max_rows : count);
    ui_text(bx + 14, by + 10, "Enter open, E edit, N file, M dir, R ren, X del", 0x2E5B4E, 1);
    ui_text(bx + 14, by + 28, info, TH_TEXT_DIM, 1);
}

/* ------------------------------------------------------------------ */
/* Browser                                                             */
/* ------------------------------------------------------------------ */

static void browser_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    i32 bx = c.x + 12, by = c.y + 10;
    i32 bw = c.w - 24;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_fill(c.x, c.y, c.w, 54, TH_SIDEBAR_BG);

    ui_circle(bx + 12, by + 17, 11, 0xFFFFFF);
    ui_text(bx + 6, by + 9, "<", TH_TEXT_DIM, 1);
    ui_circle(bx + 40, by + 17, 11, 0xFFFFFF);
    ui_text(bx + 34, by + 9, ">", TH_TEXT_DIM, 1);

    draw_field(bx + 62, by + 4, bw - 74, 28, st->url,
               "snow://home", accent, 1);

    /* page */
    i32 py = c.y + 62;
    i32 ph = c.h - 74;
    ui_vgrad(c.x + 12, py, c.w - 24, ph, 0xEAF4FC, 0xC9DEF0);
    ui_rrect(c.x + 12, py, c.w - 24, ph, 8, 0xEAF4FC);
    ui_vgrad(c.x + 13, py + 1, c.w - 26, ph - 2, 0xEAF4FC, 0xC9DEF0);

    icon_snowflake(c.x + c.w / 2, py + ph / 2 - 46, 46, 0x2F8FD8, 3, 220);

    text_center(c.x + 12, py + ph / 2 + 18, c.w - 24,
                "PoternX Snow", 0x1C5F9E, 2);
    text_center(c.x + 12, py + ph / 2 + 56, c.w - 24,
                "This page lives on your desktop.", 0x38546B, 1);
    text_center(c.x + 12, py + ph / 2 + 80, c.w - 24,
                "The network driver is not connected yet.", 0x62766A, 1);

    {
        i32 sy = c.y + c.h - 26;
        char b[64];
        char *p = b;
        p = scat(p, "HTTP ");
        p = scat(p, st->url_status ? "---" : "200 local");
        p = scat(p, "   |   ");
        p = sdec(p, (i64)((now / 1000) % 1000));
        p = scat(p, " ms");
        ui_text(c.x + 14, sy, b, TH_TEXT_FAINT, 1);
        ui_text(c.x + c.w - 150, sy, st->url_status ? "offline" : "cached",
                st->url_status ? 0xC0392B : 0x2E8B57, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Calculator                                                          */
/* ------------------------------------------------------------------ */

static i64 calc_parse(const char *s)
{
    i64 ip = 0, fp = 0;
    int neg = 0, frac = 0, digits = 0, exp = 100;

    if (*s == '-') {
        neg = 1;
        s++;
    }
    while (*s) {
        if (*s == '.') {
            frac = 1;
        } else if (*s >= '0' && *s <= '9') {
            if (frac) {
                if (digits < 3) {
                    fp += (i64)(*s - '0') * exp;
                    exp /= 10;
                    digits++;
                }
            } else {
                ip = ip * 10 + (*s - '0');
            }
        }
        s++;
    }
    ip = ip * 1000 + fp;
    return neg ? -ip : ip;
}

static void calc_apply(app_state_t *st, char op)
{
    i64 v = calc_parse(st->calc_disp);
    if (st->calc_op == 0) {
        st->calc_acc = v;
    } else if (st->calc_op == '+') {
        st->calc_acc += v;
    } else if (st->calc_op == '-') {
        st->calc_acc -= v;
    } else if (st->calc_op == '*') {
        st->calc_acc = (st->calc_acc * v) / 1000;
    } else if (st->calc_op == '/') {
        if (v == 0) {
            st->calc_err = 1;
            strcpy(st->calc_disp, "Error");
            st->calc_acc = 0;
            st->calc_op = 0;
            return;
        }
        st->calc_acc = (st->calc_acc * 1000) / v;
    }
    fmt_milli(st->calc_acc, st->calc_disp);
    st->calc_op = op;
    st->calc_fresh = 1;
}

static void calc_key(app_state_t *st, int key)
{
    if (st->calc_err) {
        st->calc_err = 0;
        strcpy(st->calc_disp, "0");
        st->calc_acc = 0;
        st->calc_op = 0;
        st->calc_fresh = 1;
        return;
    }
    if (key == 'c' || key == 'C') {
        strcpy(st->calc_disp, "0");
        st->calc_acc = 0;
        st->calc_op = 0;
        st->calc_fresh = 1;
        return;
    }
    if (key == '=' || key == '\n') {
        calc_apply(st, 0);
        st->calc_op = 0;
        return;
    }
    if (key == '+' || key == '-' || key == '*' || key == '/') {
        calc_apply(st, (char)key);
        return;
    }
    if (key == '.' || (key >= '0' && key <= '9')) {
        if (st->calc_fresh) {
            st->calc_disp[0] = '\0';
            st->calc_fresh = 0;
        }
        if (key == '.') {
            if (!strchr(st->calc_disp, '.')) {
                if (!st->calc_disp[0]) {
                    strcpy(st->calc_disp, "0");
                }
                scat(st->calc_disp + strlen(st->calc_disp), ".");
            }
            return;
        }
        if (strlen(st->calc_disp) < 12) {
            char b[2] = { (char)key, 0 };
            scat(st->calc_disp + strlen(st->calc_disp), b);
        }
    }
}

/* Calculator key grid geometry: 5 rows (display + 4), 4 columns. */
static ui_rect_t calc_cell(ui_rect_t c, int row, int col)
{
    i32 pad = 10;
    i32 top = 72;
    i32 cw = (c.w - pad * 2 - 8 * 3) / 4;
    i32 ch = (c.h - top - pad - 8 * 3) / 4;
    ui_rect_t r;
    r.x = c.x + pad + col * (cw + 8);
    r.y = c.y + top + row * (ch + 8);
    r.w = cw;
    r.h = ch;
    if (r.h > 54) r.h = 54;
    return r;
}

static void calc_draw(app_state_t *st, ui_rect_t c, u32 accent, i32 mx, i32 my)
{
    static const char *labels[4][4] = {
        { "7", "8", "9", "/" },
        { "4", "5", "6", "*" },
        { "1", "2", "3", "-" },
        { "C", "0", "=", "+" }
    };

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);

    ui_rrect(c.x + 10, c.y + 10, c.w - 20, 50, 6, 0xFFFFFF);
    ui_rrect_border(c.x + 10, c.y + 10, c.w - 20, 50, 6, TH_INPUT_BORDER, 220);
    {
        i32 tw = (i32)ui_text_w(st->calc_disp, 2);
        ui_text(c.x + c.w - 18 - tw, c.y + 22, st->calc_disp, TH_TEXT, 2);
    }

    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            ui_rect_t r = calc_cell(c, row, col);
            int hover = ui_inside(mx, my, r.x, r.y, r.w, r.h);
            int primary = !strcmp(labels[row][col], "=");
            u32 bg = primary ? accent : TH_BUTTON_BG;
            if (hover) {
                bg = primary ? ui_blend(accent, 0xFFFFFF, 25)
                             : TH_BUTTON_HOVER;
            }
            ui_rrect(r.x, r.y, r.w, r.h, 5, bg);
            ui_rrect_border(r.x, r.y, r.w, r.h, 5,
                            primary ? ui_blend(accent, 0, 60)
                                    : TH_BUTTON_BORDER, 220);
            text_center(r.x, r.y + (r.h - 16) / 2, r.w, labels[row][col],
                        primary ? 0xFFFFFF : TH_TEXT, 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */

static ui_rect_t accent_swatch(ui_rect_t c, int i)
{
    ui_rect_t r;
    r.x = c.x + 18 + i * 52;
    r.y = c.y + 52;
    r.w = 34;
    r.h = 34;
    return r;
}

/* Display section: three mode buttons per row.  The section's top is
 * fixed relative to the content rect so draw and hit-test agree. */
#define SETTINGS_DISPLAY_Y 200
#define SETTINGS_SYSTEM_Y  312

static ui_rect_t res_button(ui_rect_t c, int i)
{
    ui_rect_t r;
    r.x = c.x + 18 + (i % 3) * 168;
    r.y = c.y + SETTINGS_DISPLAY_Y + 32 + (i / 3) * 36;
    r.w = 158;
    r.h = 28;
    return r;
}

static void settings_draw(app_state_t *st, ui_rect_t c, u32 accent, i32 mx, i32 my)
{
    char b[80];
    char *p;
    i32 y;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_text(c.x + 18, c.y + 14, "Appearance", TH_TEXT, 1);
    ui_fill(c.x + 18, c.y + 36, c.w - 36, 1, TH_SEPARATOR);
    ui_text(c.x + 18, c.y + 34 + 8, "Accent colour", TH_TEXT_DIM, 1);

    for (int i = 0; i < 6; i++) {
        ui_rect_t s = accent_swatch(c, i);
        int hov = ui_inside(mx, my, s.x, s.y, s.w, s.h);
        if (st->accent_idx == i) {
            ui_ring(s.x + s.w / 2, s.y + s.h / 2, 20, 2, th_accents[i], 255);
        } else if (hov) {
            ui_ring(s.x + s.w / 2, s.y + s.h / 2, 20, 1, TH_TEXT_FAINT, 200);
        }
        ui_circle(s.x + s.w / 2, s.y + s.h / 2, 14, th_accents[i]);
        ui_circle(s.x + s.w / 2 - 4, s.y + s.h / 2 - 4, 4, 0xFFFFFF);
    }

    y = c.y + 104;
    ui_text(c.x + 18, y, "Desktop", TH_TEXT, 1);
    ui_fill(c.x + 18, y + 22, c.w - 36, 1, TH_SEPARATOR);
    ui_text(c.x + 18, y + 32, "Wallpaper      Snow gradient", TH_TEXT_DIM, 1);
    ui_text(c.x + 18, y + 52, "Panel          Dark, translucent", TH_TEXT_DIM, 1);
    ui_text(c.x + 18, y + 72, "Desktop icons  13 applications", TH_TEXT_DIM, 1);

    y = c.y + SETTINGS_DISPLAY_Y;
    ui_text(c.x + 18, y, "Display", TH_TEXT, 1);
    ui_fill(c.x + 18, y + 22, c.w - 36, 1, TH_SEPARATOR);
    {
        int cur = gfx_current_mode_index();
        int can_switch = gfx_backend() == 2;
        for (int i = 0; i < gfx_mode_count(); i++) {
            ui_rect_t r = res_button(c, i);
            u32 mw, mh;
            char label[24];
            int hov = can_switch && ui_inside(mx, my, r.x, r.y, r.w, r.h);
            gfx_mode_at(i, &mw, &mh);
            p = label;
            p = sdec(p, (i64)mw);
            p = scat(p, "x");
            p = sdec(p, (i64)mh);
            *p = '\0';
            if (!can_switch) {
                ui_rrect(r.x, r.y, r.w, r.h, 5, TH_BUTTON_BG);
                ui_rrect_border(r.x, r.y, r.w, r.h, 5, TH_BUTTON_BORDER, 140);
                text_center(r.x, r.y + (r.h - 16) / 2, r.w, label,
                            TH_TEXT_FAINT, 1);
            } else {
                draw_button(r.x, r.y, r.w, r.h, label, hov, i == cur, accent);
            }
            if (i == cur) {
                ui_rrect_border(r.x - 2, r.y - 2, r.w + 4, r.h + 4, 6,
                                accent, 255);
            }
        }
        if (can_switch) {
            ui_text(c.x + 18, y + 104,
                    st->res_error ? "Mode switch failed, previous mode kept"
                                  : "Resolution (virtio-gpu, applies instantly)",
                    st->res_error ? TH_ERROR : TH_TEXT_DIM, 1);
        } else {
            p = b;
            p = scat(p, "Fixed by bootloader/firmware: ");
            p = sdec(p, (i64)gfx_width());
            p = scat(p, "x");
            p = sdec(p, (i64)gfx_height());
            *p = '\0';
            ui_text(c.x + 18, y + 104, b, TH_TEXT_DIM, 1);
        }
    }

    y = c.y + SETTINGS_SYSTEM_Y;
    ui_text(c.x + 18, y, "System", TH_TEXT, 1);
    ui_fill(c.x + 18, y + 22, c.w - 36, 1, TH_SEPARATOR);
    p = b;
    p = scat(p, "Kernel         PoternX " POTERNX_VERSION " \"");
    p = scat(p, POTERNX_CODENAME);
    p = scat(p, "\"");
    ui_text(c.x + 18, y + 32, b, TH_TEXT_DIM, 1);
    p = b;
    p = scat(p, "Bootloader     PotLoader " POTLOADER_VERSION);
    ui_text(c.x + 18, y + 52, b, TH_TEXT_DIM, 1);
    p = b;
    p = scat(p, "Video          ");
    p = sdec(p, (i64)gfx_width());
    p = scat(p, "x");
    p = sdec(p, (i64)gfx_height());
    p = scat(p, "x");
    p = sdec(p, (i64)gfx_bpp());
    ui_text(c.x + 18, y + 72, b, TH_TEXT_DIM, 1);
    ui_text(c.x + 18, y + 92, "Input          PS/2 keyboard + mouse",
            TH_TEXT_DIM, 1);

    {
        i32 by = c.y + c.h - 48;
        int h1 = ui_inside(mx, my, c.x + 18, by, 130, 30);
        int h2 = ui_inside(mx, my, c.x + 158, by, 150, 30);
        draw_button(c.x + 18, by, 130, 30, "Restart", h1, 0, accent);
        draw_button(c.x + 158, by, 150, 30, "Exit to shell", h2, 1, accent);
    }
}

/* ------------------------------------------------------------------ */
/* Photo                                                               */
/* ------------------------------------------------------------------ */

static void photo_scene(ui_rect_t r, int which)
{
    ui_rect_t old;
    ui_clip_get(&old);
    ui_clip_set(r.x, r.y, r.w, r.h);

    if (which == 1) {
        ui_vgrad(r.x, r.y, r.w, r.h, 0x0B1A33, 0x1E3355);
        for (int i = 0; i < 70; i++) {
            i32 sx = r.x + (i32)(rnd() % (u32)r.w);
            i32 sy = r.y + (i32)(rnd() % (u32)(r.h * 2 / 3));
            ui_pixel_a(sx, sy, 0xFFFFFF, 180);
        }
        ui_circle(r.x + r.w * 3 / 4, r.y + r.h / 5, 22, 0xE8F0FF);
        ui_circle(r.x + r.w * 3 / 4 + 9, r.y + r.h / 5 - 5, 19, 0x16294A);
    } else if (which == 2) {
        ui_vgrad(r.x, r.y, r.w, r.h, 0x102040, 0x2E6E6A);
        for (int i = 0; i < 5; i++) {
            i32 yy = r.y + r.h / 5 + i * 14;
            ui_fill_a(r.x, yy, r.w, 22, (i & 1) ? 0x4FE0B0 : 0x6FA8FF, 30);
        }
    } else {
        ui_vgrad(r.x, r.y, r.w, r.h, 0xDCEBF8, 0x9FC3DF);
        ui_circle(r.x + r.w / 4, r.y + r.h / 5, 16, 0xFFF3C4);
    }

    /* mountain range */
    {
        i32 base = r.y + r.h * 3 / 4;
        ui_triangle(r.x + r.w / 4, base - r.h / 3, r.w / 4, r.h / 3,
                    which == 1 ? 0x2A3C5C : 0x5E7C9A);
        ui_triangle(r.x + r.w / 2, base - r.h / 2, r.w / 3, r.h / 2,
                    which == 1 ? 0x22314C : 0x4E6C8A);
        ui_triangle(r.x + r.w * 3 / 4, base - r.h / 3, r.w / 4, r.h / 3,
                    which == 1 ? 0x2A3C5C : 0x5E7C9A);
        /* snow caps */
        ui_triangle(r.x + r.w / 4, base - r.h / 3, r.w / 10, r.h / 10, 0xFFFFFF);
        ui_triangle(r.x + r.w / 2, base - r.h / 2, r.w / 9, r.h / 10, 0xFFFFFF);
        ui_triangle(r.x + r.w * 3 / 4, base - r.h / 3, r.w / 10, r.h / 10, 0xFFFFFF);
        ui_fill(r.x, base, r.w, r.h - (base - r.y), 0xF4FAFF);
    }

    /* flakes */
    for (int i = 0; i < 22; i++) {
        i32 sx = r.x + (i32)(rnd() % (u32)r.w);
        i32 sy = r.y + (i32)(rnd() % (u32)r.h);
        ui_pixel_a(sx, sy, 0xFFFFFF, 200);
    }
    ui_clip_restore(&old);
}

static void photo_draw(app_state_t *st, ui_rect_t c, u32 accent, i32 mx, i32 my)
{
    static const char *names[3] = { "Snowy peaks", "Night sky", "Aurora" };
    ui_rect_t view;
    i32 thumbs = 78;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    view.x = c.x + 14;
    view.y = c.y + 14;
    view.w = c.w - 28;
    view.h = c.h - 28 - thumbs;

    rng_state = 0x1234u + (u32)st->tab * 977u;
    photo_scene(view, st->tab);
    ui_rrect_border(view.x, view.y, view.w, view.h, 6, 0x8FA6BB, 200);

    for (int i = 0; i < 3; i++) {
        ui_rect_t t;
        t.x = c.x + 14 + i * 92;
        t.y = c.y + c.h - thumbs + 4;
        t.w = 82;
        t.h = 58;
        rng_state = 0x1234u + (u32)i * 977u;
        photo_scene(t, i);
        ui_rrect_border(t.x, t.y, t.w, t.h, 4,
                        st->tab == i ? accent : 0xB8C4CE,
                        st->tab == i ? 255 : 200);
        ui_text(t.x, t.y + t.h + 2, names[i],
                st->tab == i ? TH_TEXT : TH_TEXT_FAINT, 1);
        (void)mx; (void)my;
    }
}

/* ------------------------------------------------------------------ */
/* Paint                                                               */
/* ------------------------------------------------------------------ */

static const u32 paint_colors[8] = {
    0x191C1B, 0xB3261E, 0xB25B00, 0x8A6A00,
    0x2E7D52, 0x0061A4, 0x00897B, 0xFFFFFF
};

static void paint_canvas_rect(ui_rect_t c, ui_rect_t *out)
{
    out->x = c.x + 12;
    out->y = c.y + 52;
    out->w = c.w - 24;
    out->h = c.h - 64;
}

static void paint_plot(app_state_t *st, i32 cx, i32 cy, u32 color)
{
    i32 radius = 4;
    for (i32 dy = -radius; dy <= radius; dy++) {
        for (i32 dx = -radius; dx <= radius; dx++) {
            if (dx * dx + dy * dy <= radius * radius) {
                i32 x = cx + dx, y = cy + dy;
                if (x >= 0 && y >= 0 && x < st->paint_w && y < st->paint_h) {
                    st->canvas[(size_t)y * st->paint_w + x] = ui_pack(color);
                }
            }
        }
    }
}

static void paint_draw(app_state_t *st, ui_rect_t c, u32 accent, i32 mx, i32 my)
{
    ui_rect_t cv;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_text(c.x + 14, c.y + 14, "Paint", TH_TEXT, 1);

    for (int i = 0; i < 8; i++) {
        i32 bx = c.x + 90 + i * 30;
        i32 by = c.y + 10;
        ui_circle(bx + 12, by + 12, 10, paint_colors[i]);
        if (st->brush == paint_colors[i]) {
            ui_ring(bx + 12, by + 12, 13, 2, accent, 255);
        }
    }
    {
        i32 bx = c.x + c.w - 76, by = c.y + 10;
        int hov = ui_inside(mx, my, bx, by, 62, 26);
        draw_button(bx, by, 62, 26, "Clear", hov, 0, accent);
    }

    paint_canvas_rect(c, &cv);
    if (!st->canvas) {
        ui_text(cv.x + 10, cv.y + 10, "Canvas allocation failed.",
                TH_DANGER, 1);
        return;
    }
    ui_fill(cv.x - 1, cv.y - 1, cv.w + 2, cv.h + 2, 0xC9CCD0);
    ui_blit_packed(st->canvas, 0, 0,
                   MIN(cv.w, st->paint_w), MIN(cv.h, st->paint_h),
                   cv.x, cv.y);
    ui_rrect_border(cv.x - 1, cv.y - 1, cv.w + 2, cv.h + 2, 3,
                    0xB8BCC0, 220);
    (void)accent;
}

/* ------------------------------------------------------------------ */
/* Snake                                                               */
/* ------------------------------------------------------------------ */

static void snake_step(app_state_t *st)
{
    static const i32 dx[4] = { 1, 0, -1, 0 };
    static const i32 dy[4] = { 0, 1, 0, -1 };
    i32 hx = -1, hy = -1, nx, ny, ni;
    int eating;

    if (st->snake_state != 1) {
        return;
    }
    st->snake_dir = st->snake_next;

    /* Cell values age from 1 at the head up to snake_len at the tail. */
    for (i32 i = 0; i < 24 * 16; i++) {
        if (st->snake[i] == 1) {
            hx = i % 24;
            hy = i / 24;
            break;
        }
    }
    if (hx < 0) {
        snake_reset(st);
        return;
    }

    nx = hx + dx[st->snake_dir];
    ny = hy + dy[st->snake_dir];
    if (nx < 0 || ny < 0 || nx >= 24 || ny >= 16) {
        st->snake_state = 2;
        return;
    }
    ni = ny * 24 + nx;
    eating = (ni == st->snake_food);

    /* Running into the body is fatal, except for the tail that moves away. */
    if (st->snake[ni] && st->snake[ni] != st->snake_len) {
        st->snake_state = 2;
        return;
    }

    {
        int newlen = st->snake_len + (eating ? 1 : 0);
        for (i32 i = 0; i < 24 * 16; i++) {
            if (st->snake[i]) {
                st->snake[i]++;
                if (st->snake[i] > newlen) {
                    st->snake[i] = 0;
                }
            }
        }
        st->snake[ni] = 1;
        if (eating) {
            st->snake_len = newlen;
            st->snake_score += 10;
            do {
                st->snake_food = (int)(rnd() % (24 * 16));
            } while (st->snake[st->snake_food]);
        }
    }
}

static void snake_draw(app_state_t *st, ui_rect_t c, u32 accent)
{
    i32 cell = MIN((c.w - 40) / 24, (c.h - 84) / 16);
    i32 ox, oy;
    char b[32];
    char *p;

    if (cell < 5) {
        cell = 5;
    }
    ox = c.x + (c.w - cell * 24) / 2;
    oy = c.y + 62;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    p = b;
    p = scat(p, "Score ");
    p = sdec(p, st->snake_score);
    ui_text(c.x + 14, c.y + 14, b, TH_TEXT, 1);
    if (st->snake_state == 0) {
        text_center(c.x, c.y + 14, c.w, "Press Enter to start", TH_TEXT_DIM, 1);
    } else if (st->snake_state == 2) {
        text_center(c.x, c.y + 14, c.w, "Game over - Enter to restart",
                    TH_DANGER, 1);
    } else {
        p = b;
        p = scat(p, "Length ");
        p = sdec(p, st->snake_len);
        text_center(c.x, c.y + 14, c.w, b, TH_TEXT_DIM, 1);
    }

    ui_rrect(ox - 8, oy - 8, cell * 24 + 16, cell * 16 + 16, 8, 0x1E2A22);
    for (i32 yy = 0; yy < 16; yy++) {
        for (i32 xx = 0; xx < 24; xx++) {
            u8 v = st->snake[yy * 24 + xx];
            u32 col;
            if (!v) {
                col = ((xx + yy) & 1) ? 0x23332A : 0x1F2D25;
            } else if (v == 1) {
                col = 0xB8F4CF;
            } else if (v == 2) {
                col = 0x8FE8B0;
            } else {
                col = 0x5FBF84;
            }
            ui_fill(ox + xx * cell, oy + yy * cell, cell - 1, cell - 1, col);
        }
    }
    {
        i32 fx = ox + (st->snake_food % 24) * cell;
        i32 fy = oy + (st->snake_food / 24) * cell;
        ui_circle(fx + cell / 2, fy + cell / 2, cell / 2 - 1, 0xD98C3C);
        ui_circle(fx + cell / 2 - 1, fy + cell / 2 - 2, 1, 0xFFFFFF);
    }
    text_center(c.x, c.y + c.h - 18, c.w, "Arrows or WASD to steer",
                TH_TEXT_FAINT, 1);
    (void)accent;
}

/* ------------------------------------------------------------------ */
/* Clock                                                               */
/* ------------------------------------------------------------------ */

static void clock_draw(ui_rect_t c, u32 accent)
{
    rtc_time_t t;
    i32 cx = c.x + c.w / 2;
    i32 cy = c.y + c.h / 2 - 34;
    i32 rad = MIN(c.w, c.h - 90) / 2 - 16;
    char b[40];
    char *p;

    if (rad < 40) {
        rad = 40;
    }
    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_circle(cx + 2, cy + 3, rad + 6, 0xE3E7EA);
    ui_circle(cx, cy, rad + 5, 0xFFFFFF);
    ui_ring(cx, cy, rad + 2, 2, 0xC9CCD0, 220);

    for (int i = 0; i < 12; i++) {
        i32 a = i * 30;
        i32 len = (i % 3 == 0) ? 10 : 5;
        /* integer trigonometry: use a 12-entry table */
        static const i32 sx[12] = { 0, 50, 87, 100, 87, 50, 0, -50, -87, -100, -87, -50 };
        static const i32 sy[12] = { -100, -87, -50, 0, 50, 87, 100, 87, 50, 0, -50, -87 };
        i32 x0 = cx + sx[i] * (rad - len) / 100;
        i32 y0 = cy + sy[i] * (rad - len) / 100;
        i32 x1 = cx + sx[i] * rad / 100;
        i32 y1 = cy + sy[i] * rad / 100;
        ui_line(x0, y0, x1, y1, (i % 3 == 0) ? TH_TEXT : TH_TEXT_FAINT);
        (void)a;
    }

    rtc_now(&t);
    {
        /* 60 directions: (sin, cos) scaled by 1000. */
        static const i32 s60[60] = {
               0,  105,  208,  309,  407,  500,  588,  669,  743,  809,
             866,  914,  951,  978,  995, 1000,  995,  978,  951,  914,
             866,  809,  743,  669,  588,  500,  407,  309,  208,  105,
               0, -105, -208, -309, -407, -500, -588, -669, -743, -809,
            -866, -914, -951, -978, -995,-1000, -995, -978, -951, -914,
            -866, -809, -743, -669, -588, -500, -407, -309, -208, -105
        };
        i32 sec_i = (int)t.second % 60;
        i32 min_i = ((int)t.minute * 60 + (int)t.second) / 60 % 60;
        i32 hr_deg = (((int)t.hour % 12) * 60 + (int)t.minute);
        i32 hr_i = (hr_deg * 5) / 60 % 60;

        /* hour hand */
        ui_line(cx, cy,
                cx + s60[(hr_i + 15) % 60] * (rad - 34) / 1000,
                cy - s60[hr_i] * (rad - 34) / 1000, TH_TEXT);
        ui_line(cx, cy,
                cx + s60[(hr_i + 15) % 60] * (rad - 34) / 1000 + 1,
                cy - s60[hr_i] * (rad - 34) / 1000, TH_TEXT);

        /* minute hand */
        ui_line(cx, cy,
                cx + s60[(min_i + 15) % 60] * (rad - 16) / 1000,
                cy - s60[min_i] * (rad - 16) / 1000, TH_TEXT);

        /* second hand */
        ui_line(cx, cy,
                cx + s60[(sec_i + 15) % 60] * (rad - 10) / 1000,
                cy - s60[sec_i] * (rad - 10) / 1000, 0xDA4437);
    }
    ui_circle(cx, cy, 4, TH_TEXT);

    p = b;
    p = scat(p, (t.hour < 10) ? "0" : "");
    p = sdec(p, t.hour);
    p = scat(p, ":");
    p = scat(p, (t.minute < 10) ? "0" : "");
    p = sdec(p, t.minute);
    p = scat(p, ":");
    p = scat(p, (t.second < 10) ? "0" : "");
    p = sdec(p, t.second);
    text_center(c.x, c.y + c.h - 56, c.w, b, TH_TEXT, 2);

    p = b;
    p = scat(p, weekday_name(weekday_of(t.year, t.month, t.day)));
    p = scat(p, ", ");
    p = sdec(p, t.day);
    p = scat(p, ".");
    p = sdec(p, t.month);
    p = scat(p, ".");
    p = sdec(p, t.year);
    text_center(c.x, c.y + c.h - 22, c.w, b, TH_TEXT_DIM, 1);
}

/* ------------------------------------------------------------------ */
/* Music                                                               */
/* ------------------------------------------------------------------ */

static void music_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    static const char *tracks[3] = {
        "Snowfall", "Winter Drive", "Frozen Lake"
    };
    i32 art = 96;
    char b[32];
    char *p;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_rrect_vgrad(c.x + 16, c.y + 16, art, art, 10, accent,
                   ui_blend(accent, 0x000000, 80));
    icon_snowflake(c.x + 16 + art / 2, c.y + 16 + art / 2, art / 3,
                   0xFFFFFF, 2, 220);

    ui_text(c.x + 16 + art + 16, c.y + 26, tracks[st->track], TH_TEXT, 2);
    ui_text(c.x + 16 + art + 16, c.y + 62, "PoternX Snow - demo",
            TH_TEXT_DIM, 1);
    ui_text(c.x + 16 + art + 16, c.y + 86, st->playing ? "Playing" : "Paused",
            st->playing ? 0x2E8B57 : TH_TEXT_FAINT, 1);

    /* track list */
    for (int i = 0; i < 3; i++) {
        i32 y = c.y + 132 + i * 32;
        int sel = st->track == i;
        if (sel) {
            ui_rrect(c.x + 12, y - 4, c.w - 24, 28, 5,
                     ui_blend(TH_CONTENT_BG, accent, 40));
        }
        ui_text(c.x + 24, y, tracks[i], sel ? accent : TH_TEXT, 1);
        ui_text(c.x + c.w - 60, y, i == 0 ? "3:12" : (i == 1 ? "4:05" : "2:48"),
                TH_TEXT_FAINT, 1);
    }

    /* progress and visualiser */
    {
        i32 py = c.y + c.h - 62;
        u32 prog = (u32)((now / 12) % 1000);
        ui_rrect(c.x + 16, py, c.w - 32, 6, 3, 0xE3E7EA);
        ui_rrect(c.x + 16, py, (c.w - 32) * (i32)prog / 1000, 6, 3, accent);
        for (int i = 0; i < 24; i++) {
            i32 hgt = 4 + (i32)((now / 90 + (u64)i * 7 + (u64)i * i) % 26);
            ui_fill(c.x + 18 + i * 14, c.y + c.h - 34 - hgt, 8, hgt,
                    ui_blend(accent, 0xFFFFFF, 40));
        }
        p = b;
        p = scat(p, st->playing ? "||" : ">");
        p = scat(p, "   Audio driver: pending");
        ui_text(c.x + 16, c.y + c.h - 20, b, TH_TEXT_FAINT, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Notes                                                               */
/* ------------------------------------------------------------------ */

static void notes_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    rtc_time_t t;
    char b[32];
    char *p;
    i32 y;

    ui_fill(c.x, c.y, c.w, c.h, 0xFFFDF3);
    ui_fill(c.x, c.y, c.w, 34, 0xF7CD53);
    ui_text(c.x + 14, c.y + 9, "Notes", 0x5A4A0A, 1);

    rtc_now(&t);
    p = b;
    p = sdec(p, t.day);
    p = scat(p, ".");
    p = sdec(p, t.month);
    p = scat(p, ".");
    p = sdec(p, t.year);
    ui_text(c.x + c.w - 12 - (i32)ui_text_w(b, 1), c.y + 9, b,
            0x7A6A20, 1);

    for (int r = 0; r < NOTE_ROWS; r++) {
        y = c.y + 46 + r * 20;
        if (y + 16 > c.y + c.h) {
            break;
        }
        p = b;
        if (r < 9) p = scat(p, " ");
        p = sdec(p, r + 1);
        ui_text(c.x + 10, y, b, 0xC0A850, 1);
        ui_text(c.x + 38, y, st->notes[r], 0x3A3420, 1);
    }

    y = c.y + 46 + st->note_row * 20;
    if ((now / 450) & 1) {
        ui_fill(c.x + 38 + st->note_col * (i32)ui_char_width(), y - 1,
                2, 17, 0x8A7A20);
    }
    ui_fill(c.x + 38, c.y + 44 + st->note_row * 20 + 18, c.w - 50, 1,
            0xF0E8C0);
    (void)accent;
}

/* ------------------------------------------------------------------ */
/* System monitor                                                      */
/* ------------------------------------------------------------------ */

static void bar(i32 x, i32 y, i32 w, i32 h, u32 pct, u32 accent)
{
    if (pct > 100) pct = 100;
    ui_rrect(x, y, w, h, h / 2, 0xE3E7EA);
    if (pct > 0) {
        ui_rrect(x, y, w * (i32)pct / 100, h, h / 2, accent);
    }
}

static void sysmon_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    u64 total = heap_total_bytes();
    u64 used = heap_used_bytes();
    u64 ptotal = pmm_total_bytes();
    u64 pused = pmm_used_bytes();
    u32 hpct = total ? (u32)(used * 100 / total) : 0;
    u32 ppct = ptotal ? (u32)(pused * 100 / ptotal) : 0;
    char b[72];
    char *p;
    i32 y = c.y + 14;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_text(c.x + 16, y, "System Monitor", TH_TEXT, 1);
    y += 30;
    ui_fill(c.x + 16, y, c.w - 32, 1, TH_SEPARATOR);
    y += 12;

    p = b;
    p = scat(p, "Kernel heap  ");
    p = sdec(p, (i64)(used / 1024));
    p = scat(p, " / ");
    p = sdec(p, (i64)(total / 1024));
    p = scat(p, " KiB");
    ui_text(c.x + 16, y, b, TH_TEXT_DIM, 1);
    bar(c.x + 16, y + 22, c.w - 32, 10, hpct, accent);
    y += 46;

    p = b;
    p = scat(p, "Physical RAM ");
    p = sdec(p, (i64)(pused / (1024 * 1024)));
    p = scat(p, " / ");
    p = sdec(p, (i64)(ptotal / (1024 * 1024)));
    p = scat(p, " MiB");
    ui_text(c.x + 16, y, b, TH_TEXT_DIM, 1);
    bar(c.x + 16, y + 22, c.w - 32, 10, ppct, 0x27AE60);
    y += 50;

    /* history graph */
    ui_text(c.x + 16, y, "Heap use (last 64 samples)", TH_TEXT_DIM, 1);
    {
        i32 gx = c.x + 16, gy = y + 22, gw = c.w - 32, gh = 64;
        ui_rrect(gx, gy, gw, gh, 4, 0xF4F6F8);
        ui_rrect_border(gx, gy, gw, gh, 4, TH_SEPARATOR, 200);
        for (int i = 0; i < st->mon_n; i++) {
            i32 barh = (i32)st->mon_hist[i] * (gh - 6) / 100;
            ui_fill(gx + 2 + i * (gw - 4) / 64, gy + gh - 3 - barh,
                    (gw - 4) / 64 + 1, barh, ui_blend(accent, 0xFFFFFF, 30));
        }
    }
    y += 100;

    p = b;
    p = scat(p, "Uptime  ");
    p = sdec(p, (i64)(now / 1000));
    p = scat(p, " s      Ticks ");
    p = sdec(p, (i64)pit_ticks());
    ui_text(c.x + 16, y, b, TH_TEXT_DIM, 1);
    y += 22;

    p = b;
    p = scat(p, "Screen  ");
    p = sdec(p, (i64)gfx_width());
    p = scat(p, "x");
    p = sdec(p, (i64)gfx_height());
    p = scat(p, "x");
    p = sdec(p, (i64)gfx_bpp());
    p = scat(p, "    Mouse ");
    p = scat(p, "PS/2");
    ui_text(c.x + 16, y, b, TH_TEXT_DIM, 1);
}

/* ------------------------------------------------------------------ */
/* About                                                               */
/* ------------------------------------------------------------------ */

static void about_draw(ui_rect_t c, u32 accent)
{
    char b[80];
    char *p;
    i32 cx = c.x + 54;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    ui_rrect_vgrad(c.x, c.y, c.w, 90, 0, 0xEAF6FC, 0xD3E9F6);
    icon_snowflake(cx, c.y + 45, 26, accent, 3, 255);

    ui_text(c.x + 96, c.y + 24, "PoternX Snow", TH_TEXT, 2);
    ui_text(c.x + 98, c.y + 58, "Version " SNOW_VERSION, TH_TEXT_DIM, 1);

    p = b;
    p = scat(p, "Kernel " POTERNX_VERSION " \"" POTERNX_CODENAME "\"");
    ui_text(c.x + 18, c.y + 110, b, TH_TEXT_DIM, 1);
    ui_text(c.x + 18, c.y + 132, "Bootloader PotLoader " POTLOADER_VERSION,
            TH_TEXT_DIM, 1);
    ui_text(c.x + 18, c.y + 154, "Written in freestanding C and NASM",
            TH_TEXT_DIM, 1);
    ui_text(c.x + 18, c.y + 176, "VBE framebuffer, PS/2 input, own heap",
            TH_TEXT_DIM, 1);

    ui_fill(c.x + 18, c.y + 204, c.w - 36, 1, TH_SEPARATOR);

    ui_text(c.x + 18, c.y + 218, "PoternX Snow is a small desktop system",
            TH_TEXT, 1);
    ui_text(c.x + 18, c.y + 238, "for hardware that still has life in it.",
            TH_TEXT, 1);

    ui_text(c.x + 18, c.y + c.h - 34, "(c) 2026 wetpunt", TH_TEXT_FAINT, 1);
    ui_text(c.x + c.w - 110, c.y + c.h - 34, "MIT licence", TH_TEXT_FAINT, 1);
}

/* ------------------------------------------------------------------ */
/* Small shared helpers for the new apps                                */
/* ------------------------------------------------------------------ */

static void app_speaker_on(u32 hz)
{
    u32 divisor;
    u8 tmp;
    if (hz < 20) {
        hz = 20;
    }
    divisor = 1193182u / hz;
    outb(0x43, 0xB6);
    outb(0x42, (u8)(divisor & 0xFF));
    outb(0x42, (u8)((divisor >> 8) & 0xFF));
    tmp = inb(0x61);
    if ((tmp & 3) != 3) {
        outb(0x61, (u8)(tmp | 3));
    }
}

static void app_speaker_off(void)
{
    outb(0x61, (u8)(inb(0x61) & 0xFC));
}

static void app_beep(u32 hz, u32 ms)
{
    app_speaker_on(hz);
    pit_sleep_ms(ms);
    app_speaker_off();
}

/* Fixed-point sine: angle in Q16 radians, returns Q16 in [-1, 1].
 * Range reduction + Taylor series (ported from Snow's math.rs). */
#define Q16_ONE   65536
#define Q16_PI    205887
#define Q16_HPI   102944
#define Q16_TAU   411775

static i32 app_sin(i32 x)
{
    i64 a, s, x2, v;

    x %= Q16_TAU;
    if (x < 0) {
        x += Q16_TAU;
    }
    if (x <= Q16_HPI)              { a = x;             s = 1;  }
    else if (x <= Q16_PI)          { a = Q16_PI - x;    s = 1;  }
    else if (x <= Q16_PI + Q16_HPI){ a = x - Q16_PI;    s = -1; }
    else                           { a = Q16_TAU - x;   s = -1; }

    x2 = (a * a) >> 16;                       /* a^2 in Q16 */
    v = a * (Q16_ONE - x2 / 6 * (Q16_ONE - x2 / 20 *
        (Q16_ONE - x2 / 42 * (Q16_ONE - x2 / 72))));
    v >>= 16;
    return (i32)(v * s);
}

/* HSV (h in degrees 0..359, s and v 0..255) -> 0xRRGGBB. */
static u32 app_hsv(i32 h, u32 s, u32 v)
{
    u32 f, p, q, t;
    h %= 360;
    if (h < 0) {
        h += 360;
    }
    f = (u32)((h % 60) * 255) / 60;
    p = v * (255 - s) / 255;
    q = v * (255 - s * f / 255) / 255;
    t = v * (255 - s * (255 - f) / 255) / 255;
    switch (h / 60) {
    case 0: return ((u32)v << 16) | (t << 8) | p;
    case 1: return ((u32)q << 16) | (v << 8) | p;
    case 2: return ((u32)p << 16) | (v << 8) | t;
    case 3: return ((u32)p << 16) | (q << 8) | v;
    case 4: return ((u32)t << 16) | (p << 8) | v;
    default: return ((u32)v << 16) | (p << 8) | q;
    }
}

static void text_center_in(i32 x, i32 y, i32 w, const char *s, u32 c,
                           i32 scale)
{
    i32 tw = (i32)ui_text_w(s, scale);
    ui_text(x + (w - tw) / 2, y, s, c, scale);
}

static void draw_button_row(i32 x, i32 y, i32 w, const char *left,
                            const char *right, u32 accent)
{
    i32 bw = (w - 2 * 20 - 12) / 2;
    ui_rrect(x + 20, y, bw, 34, 6, TH_BUTTON_BG);
    ui_rrect_border(x + 20, y, bw, 34, 6, TH_BUTTON_BORDER, 255);
    text_center_in(x + 20, y + 10, bw, left, TH_TEXT_DIM, 1);
    ui_rrect(x + 20 + bw + 12, y, bw, 34, 6, accent);
    text_center_in(x + 20 + bw + 12, y + 10, bw, right, TH_TEXT_ON_ACCENT, 1);
}

/* ------------------------------------------------------------------ */
/* Rock Paper Scissors                                                  */
/* ------------------------------------------------------------------ */

static const char *rps_hand_name(int hand)
{
    static const char *names[3] = { "Rock", "Paper", "Scissors" };
    return names[hand & 3];
}

static int rps_beats(int a, int b)
{
    if (a == b) {
        return 0;
    }
    if ((a == 0 && b == 2) || (a == 1 && b == 0) || (a == 2 && b == 1)) {
        return 1;
    }
    return -1;
}

static void rps_buttons(i32 w, i32 *x0)
{
    *x0 = (w - (3 * 84 + 2 * 24)) / 2;
}

static void rps_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    i32 arena_y = c.y + 16;
    i32 arena_h = 150;
    i32 result_y, score_y, btn_y, bx0, i;
    u32 rc;
    const char *rtext;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);

    if (st->rps_reveal > 0) {
        st->rps_reveal--;
    }

    /* VS arena */
    ui_rrect(c.x + 16, arena_y, c.w - 32, arena_h, 10, 0xF2F4F6);
    ui_rrect_border(c.x + 16, arena_y, c.w - 32, arena_h, 10, 0xDFE3E7, 255);

    text_center_in(c.x, arena_y + 12, c.w / 2, "You", TH_TEXT_DIM, 1);
    text_center_in(c.x, arena_y + 52, c.w / 2,
                   rps_hand_name(st->rps_player), TH_TEXT, 2);
    text_center_in(c.x, arena_y + 96, c.w / 2,
                   "hand", TH_TEXT_FAINT, 1);

    text_center_in(c.x + c.w / 2, arena_y + 12, c.w / 2, "CPU",
                   TH_TEXT_DIM, 1);
    if (st->rps_result == 2) {
        text_center_in(c.x + c.w / 2, arena_y + 52, c.w / 2, "?",
                       TH_TEXT_FAINT, 2);
    } else {
        int show = st->rps_reveal == 0 || (now / 100) % 2 == 0;
        if (show) {
            text_center_in(c.x + c.w / 2, arena_y + 52, c.w / 2,
                           rps_hand_name(st->rps_cpu), TH_TEXT, 2);
            text_center_in(c.x + c.w / 2, arena_y + 96, c.w / 2,
                           "hand", TH_TEXT_FAINT, 1);
        }
    }

    ui_circle(c.x + c.w / 2, arena_y + arena_h / 2, 20, accent);
    text_center_in(c.x + c.w / 2 - 20, arena_y + arena_h / 2 - 9, 40,
                   "VS", 0xFFFFFF, 1);

    /* result line */
    result_y = arena_y + arena_h + 14;
    switch (st->rps_result) {
    case 2:  rtext = "Choose your hand!"; rc = accent;         break;
    case 0:  rtext = "Draw!";            rc = TH_TEXT_DIM;     break;
    case 1:  rtext = "You win!";         rc = 0x1E9B57;        break;
    default: rtext = "CPU wins";         rc = TH_DANGER;       break;
    }
    text_center_in(c.x, result_y, c.w, rtext, rc, 1);

    /* score chips */
    score_y = result_y + 30;
    {
        struct { i32 off; const char *label; int val; } chips[3] = {
            { -130, "Wins",   st->rps_wins },
            {  0,   "Draws",  st->rps_draws },
            { 130,  "Losses", st->rps_losses },
        };
        char vb[16];
        int n = 0, v = chips[0].val;
        for (i = 0; i < 3; i++) {
            text_center_in(c.x + c.w / 2 + chips[i].off - 60, score_y, 120,
                           chips[i].label, TH_TEXT_FAINT, 1);
            v = chips[i].val;
            n = 0;
            do {
                vb[n++] = (char)('0' + v % 10);
                v /= 10;
            } while (v);
            vb[n] = '\0';
            for (int k = 0; k < n / 2; k++) {
                char tch = vb[k];
                vb[k] = vb[n - 1 - k];
                vb[n - 1 - k] = tch;
            }
            text_center_in(c.x + c.w / 2 + chips[i].off - 60, score_y + 16,
                           120, vb, TH_TEXT, 1);
        }
    }

    /* choice buttons */
    btn_y = c.y + c.h - 96;
    rps_buttons(c.w, &bx0);
    for (i = 0; i < 3; i++) {
        i32 bx = c.x + bx0 + i * (84 + 24);
        int selected = st->rps_player == i && st->rps_result != 2;
        ui_rrect(bx, btn_y, 84, 76, 8,
                 selected ? ui_blend(accent, 0xFFFFFF, 30) : TH_BUTTON_BG);
        ui_rrect_border(bx, btn_y, 84, 76, 8,
                        selected ? accent : 0xB8BCC0, 255);
        text_center_in(bx, btn_y + 12, 84, rps_hand_name(i),
                       selected ? accent : TH_TEXT, 1);
        if (i == 0) {
            ui_circle(bx + 42, btn_y + 52, 12, 0x405063);
        } else if (i == 1) {
            ui_rrect(bx + 34, btn_y + 40, 16, 22, 3, 0xD7ECFA);
            ui_rrect_border(bx + 34, btn_y + 40, 16, 22, 3, 0x8FB8D4, 255);
        } else {
            ui_line(bx + 34, btn_y + 42, bx + 50, btn_y + 60, 0x505860);
            ui_line(bx + 50, btn_y + 42, bx + 34, btn_y + 60, 0x505860);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Hex Viewer                                                           */
/* ------------------------------------------------------------------ */

static const u8 *hex_source(u32 *len)
{
    /* The ROM font copied by PotLoader at 0x6000: 96 glyphs, 16 bytes each. */
    if (g_bootinfo && g_bootinfo->font_addr) {
        *len = 96 * 16;
        return (const u8 *)(uintptr_t)g_bootinfo->font_addr;
    }
    *len = 0;
    return NULL;
}

static void hex_draw(app_state_t *st, ui_rect_t c, u32 accent)
{
    const u8 *src;
    u32 total;
    i32 pad = 8, header_h = 24, row_h = 17, visible, row;
    u32 off;
    char line[80];

    ui_fill(c.x, c.y, c.w, c.h, 0x1E2227);
    src = hex_source(&total);

    /* header */
    ui_fill_a(c.x, c.y, c.w, header_h, 0x262B31, 255);
    ui_fill(c.x, c.y + header_h - 1, c.w, 1, 0x3A4046);
    {
        char hb[64];
        char *p = hb;
        const char *s = "firmware font  @  0x";
        while (*s) *p++ = *s++;
        p = sdec(p, (i64)(src ? (uintptr_t)src + st->hex_off : 0));
        *p = '\0';
        ui_text(c.x + pad, c.y + 6, hb, 0x9FB6CC, 1);
    }
    ui_text(c.x + pad, c.y + header_h + 4,
            "00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F",
            0x5F6B76, 1);

    visible = (c.h - header_h - 30) / row_h;
    if (visible < 1) {
        visible = 1;
    }
    ui_clip_set(c.x, c.y + header_h, c.w, c.h - header_h);
    off = st->hex_off & ~0x0Fu;
    for (row = 0; row < visible && src && off < total; row++) {
        i32 ry = c.y + header_h + 22 + row * row_h;
        char *p = line;
        static const char hexd[] = "0123456789ABCDEF";
        int i;
        u32 a = off;
        for (i = 0; i < 8; i++) {
            p[7 - i] = hexd[a & 0xF];
            a >>= 4;
        }
        p[8] = '\0';
        p += 8;
        *p++ = ' ';
        for (i = 0; i < 16; i++) {
            if (off + (u32)i < total) {
                u8 b = src[off + i];
                *p++ = hexd[b >> 4];
                *p++ = hexd[b & 0xF];
                *p++ = ' ';
            } else {
                *p++ = ' '; *p++ = ' '; *p++ = ' ';
            }
        }
        /* ascii column */
        *p++ = ' ';
        for (i = 0; i < 16; i++) {
            if (off + (u32)i < total) {
                u8 b = src[off + i];
                *p++ = (b >= 0x20 && b < 0x7F) ? (char)b : '.';
            } else {
                *p++ = ' ';
            }
        }
        *p = '\0';
        if ((u32)(off & ~0x0Fu) == (st->hex_off & ~0x0Fu)) {
            ui_fill_a(c.x, ry - 3, c.w, row_h, accent, 26);
        }
        ui_text(c.x + pad, ry, line, 0xD4D9DE, 1);
        off += 16;
    }
    ui_clip_reset();

    ui_fill_a(c.x, c.y + c.h - 24, c.w, 24, 0x262B31, 255);
    ui_text(c.x + pad, c.y + c.h - 18,
            "arrows / PgUp / PgDn - scroll", 0x6E7B86, 1);
}

/* ------------------------------------------------------------------ */
/* Demo (animated showcase)                                             */
/* ------------------------------------------------------------------ */

static void demo_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    const i32 PX = 4;
    i32 i, j, k;
    i32 t, cw, ch, cx, cy;

    st->demo_t += 1;
    t = (i32)st->demo_t * 1092;         /* ~0.0167 s/frame, Q16 radians */

    /* plasma background, quarter-res pixels for speed */
    for (j = 0; j < c.h; j += PX) {
        for (i = 0; i < c.w; i += PX) {
            i32 fx = (c.x + i) * 2294;              /* 0.035 rad/px, Q16 */
            i32 fy = (c.y + j) * 2949;              /* 0.045 rad/px */
            i32 v = app_sin(fx + t) +
                    app_sin(fy / 10 * 13 - t / 10 * 7) +
                    app_sin((fx + fy) / 10 * 7 + t / 10 * 13);
            i32 norm = (i32)(((i64)(v + 3 * Q16_ONE) * 255) /
                             (6 * Q16_ONE));        /* 0..255 */
            i32 hue = (norm * 360 / 255 + (i32)st->demo_t * 2 / 3) % 360;
            u32 col = app_hsv(hue, 140, 191);
            ui_fill(c.x + i, c.y + j, PX, PX, col);
        }
    }

    /* floating snowflakes */
    for (k = 0; k < 24; k++) {
        i32 s1 = app_sin(t / 10 * 7 + k * 137626);
        i32 s2 = app_sin(t / 10 * 9 + k * 85217);
        i32 sx = c.x + (i32)(((i64)(s1 + Q16_ONE) * (c.w - 40)) /
                             (2 * Q16_ONE)) + 20;
        i32 sy = c.y + (i32)(((i64)(s2 + Q16_ONE) * (c.h - 40)) /
                             (2 * Q16_ONE)) + 20;
        i32 r = 4 + (k % 3) * 3;
        ui_circle_a(sx, sy, r, 0xFFFFFF, 170);
    }

    /* center card */
    cw = c.w * 3 / 4;
    if (cw > 380) cw = 380;
    ch = 150;
    cx = c.x + (c.w - cw) / 2;
    cy = c.y + (c.h - ch) / 2;
    ui_shadow(cx, cy, cw, ch, 12, 20, 150);
    ui_rrect_a(cx, cy, cw, ch, 12, 0x14171A, 225);
    text_center_in(cx, cy + 22, cw, "PoternX Snow", 0xFFFFFF, 2);
    text_center_in(cx, cy + 58, cw, "Demo mode",
                   ui_blend(accent, 0xFFFFFF, 60), 1);
    text_center_in(cx, cy + 84, cw,
                   "pure software rendering on the PotLoader framebuffer",
                   0xC8CED4, 1);
    if ((now / 500) % 2 == 0) {
        text_center_in(cx, cy + 116, cw, "Click or press any key to close",
                       0x9AA2AB, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Installer                                                            */
/* ------------------------------------------------------------------ */

static const char *install_files[6] = {
    "/boot/potloader.bin",
    "/boot/kernel.bin",
    "/system/desktop",
    "/system/fonts",
    "/apps/all",
    "/wallpapers/snow.raw",
};

static void installer_draw(app_state_t *st, ui_rect_t c, u32 accent, u64 now)
{
    i32 pad = 20, row = c.y + 84, i;
    (void)now;

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);

    /* header strip */
    ui_vgrad(c.x, c.y, c.w, 64,
             ui_blend(accent, 0xFFFFFF, 30), ui_blend(accent, 0, 35));
    icon_snowflake(c.x + 34, c.y + 32, 13, 0xFFFFFF, 2, 255);
    ui_text(c.x + 58, c.y + 20, "PoternX Installer", 0xFFFFFF, 1);

    if (st->inst_step == 0) {
        static const char *lines[3] = {
            "This will copy the system files to disk0.",
            "Your settings and wallpapers are kept.",
            "The process takes a few seconds.",
        };
        ui_text_bold(c.x + pad, row, "Install PoternX Snow to disk",
                     TH_TEXT, 1);
        row += 30;
        for (i = 0; i < 3; i++) {
            ui_text(c.x + pad, row, lines[i], TH_TEXT_DIM, 1);
            row += 24;
        }
        row += 8;
        ui_rrect(c.x + pad, row, c.w - pad * 2, 54, 8, 0xFFFFFF);
        ui_rrect_border(c.x + pad, row, c.w - pad * 2, 54, 8, 0xDFE3E7, 255);
        ui_circle(c.x + pad + 22, row + 27, 6,
                  g_bootinfo ? 0x27AE60 : TH_DANGER);
        ui_text(c.x + pad + 38, row + 10,
                g_bootinfo ? "disk0: boot drive detected"
                           : "NO DISK DETECTED", TH_TEXT, 1);
        ui_text(c.x + pad + 38, row + 30, "target: MBR / BIOS boot",
                TH_TEXT_FAINT, 1);
        draw_button_row(c.x, c.y + c.h - 54, c.w, "Cancel", "Install",
                        accent);
    } else if (st->inst_step == 1) {
        char pct[8];
        i32 bar_w = c.w - pad * 2, fw;

        /* progress animation */
        st->inst_tick++;
        if (st->inst_tick % 3 == 0 && st->inst_progress < 100) {
            st->inst_progress++;
            st->inst_file = st->inst_progress * 6 / 100;
            if (st->inst_file > 5) st->inst_file = 5;
            if (st->inst_progress % 10 == 0) {
                app_beep(1600 + (u32)st->inst_progress * 4, 30);
            }
        }

        ui_text_bold(c.x + pad, row, "Copying system files...", TH_TEXT, 1);
        row += 34;
        ui_rrect(c.x + pad, row, bar_w, 20, 10, 0xE8EBEE);
        fw = bar_w * st->inst_progress / 100;
        if (fw < 10) fw = 10;
        ui_rrect(c.x + pad, row, fw, 20, 10, accent);
        {
            int v = st->inst_progress, n = 0;
            do {
                pct[n++] = (char)('0' + v % 10);
                v /= 10;
            } while (v);
            pct[n++] = '%';
            pct[n] = '\0';
            for (i = 0; i < n / 2; i++) {
                char t = pct[i];
                pct[i] = pct[n - 1 - i];
                pct[n - 1 - i] = t;
            }
        }
        ui_text(c.x + c.w - pad - (i32)ui_text_w(pct, 1), row + 2, pct,
                TH_TEXT_DIM, 1);
        row += 34;
        for (i = 0; i <= st->inst_file && i < 6; i++) {
            int done = i < st->inst_file || st->inst_progress >= 100;
            ui_text(c.x + pad, row, done ? "+" : ".",
                    done ? 0x27AE60 : TH_TEXT_DIM, 1);
            ui_text(c.x + pad + 22, row, install_files[i],
                    done ? TH_TEXT : TH_TEXT_DIM, 1);
            row += 22;
        }
        if (st->inst_progress >= 100) {
            row += 10;
            ui_text_bold(c.x + pad, row, "Installation complete!",
                         0x27AE60, 1);
            row += 30;
            ui_rrect(c.x + pad, c.y + c.h - 54, c.w - pad * 2, 34, 6,
                     accent);
            text_center_in(c.x + pad, c.y + c.h - 44, c.w - pad * 2,
                           "Finish", TH_TEXT_ON_ACCENT, 1);
        }
    } else {
        i32 big_y = c.y + 100;
        i32 bw = (c.w - pad * 2 - 12) / 2;
        ui_circle(c.x + c.w / 2, big_y, 34, 0x27AE60);
        text_center_in(c.x + c.w / 2 - 34, big_y - 20, 68, "+", 0xFFFFFF, 2);
        text_center_in(c.x, big_y + 52, c.w, "PoternX Snow installed",
                       TH_TEXT, 1);
        text_center_in(c.x, big_y + 80, c.w, "You will need to restart your PC",
                       TH_TEXT_DIM, 1);
        ui_rrect(c.x + pad, c.y + c.h - 54, bw, 34, 6, TH_BUTTON_BG);
        ui_rrect_border(c.x + pad, c.y + c.h - 54, bw, 34, 6,
                        TH_BUTTON_BORDER, 255);
        text_center_in(c.x + pad, c.y + c.h - 44, bw, "Close", TH_TEXT_DIM, 1);
        ui_rrect(c.x + pad + bw + 12, c.y + c.h - 54, bw, 34, 6, accent);
        text_center_in(c.x + pad + bw + 12, c.y + c.h - 44, bw, "Restart",
                       TH_TEXT_ON_ACCENT, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Summon BSOD dialog                                                   */
/* ------------------------------------------------------------------ */

static void bsod_draw(ui_rect_t c, u32 accent, i32 mx, i32 my)
{
    i32 bw = (c.w - 3 * 20 - 12) / 2;
    i32 by = c.y + c.h - 64;
    int hov1 = ui_inside(mx, my, c.x + 20, by, bw, 34);
    int hov2 = ui_inside(mx, my, c.x + 20 + bw + 12, by, bw, 34);

    ui_fill(c.x, c.y, c.w, c.h, TH_CONTENT_BG);
    icon_draw(c.x + 20, c.y + 18, 40, APP_BSOD, accent);
    ui_text_bold(c.x + 72, c.y + 20, "Summon BSOD", TH_TEXT, 1);
    ui_text(c.x + 72, c.y + 40, "Do you really want to summon BSOD?",
            TH_TEXT, 1);
    ui_text(c.x + 20, c.y + 84, "This will crash the system.",
            TH_TEXT_DIM, 1);
    ui_text(c.x + 20, c.y + 106,
            "You will need to restart / shut down your PC.",
            TH_TEXT_FAINT, 1);

    ui_rrect(c.x + 20, by, bw, 34, 6, hov1 ? TH_BUTTON_HOVER : TH_BUTTON_BG);
    ui_rrect_border(c.x + 20, by, bw, 34, 6, TH_BUTTON_BORDER, 255);
    text_center_in(c.x + 20, by + 10, bw, "Summon!", hov1 ? TH_DANGER : TH_TEXT,
                   1);
    ui_rrect(c.x + 20 + bw + 12, by, bw, 34, 6,
             hov2 ? TH_BUTTON_HOVER : TH_BUTTON_BG);
    ui_rrect_border(c.x + 20 + bw + 12, by, bw, 34, 6, TH_BUTTON_BORDER, 255);
    text_center_in(c.x + 20 + bw + 12, by + 10, bw, "Cancel", TH_TEXT_DIM, 1);
}



void apps_draw(int app, app_state_t *st, ui_rect_t c, int focused,
               u32 accent, i32 mx, i32 my, u64 now)
{
    ui_rect_t old;
    ui_clip_get(&old);
    ui_clip_set(c.x, c.y, c.w, c.h);

    switch (app) {
    case APP_TERMINAL: term_draw(st, c, accent, now); break;
    case APP_FILES:    files_draw(st, c, accent); break;
    case APP_BROWSER:  browser_draw(st, c, accent, now); break;
    case APP_CALC:     calc_draw(st, c, accent, mx, my); break;
    case APP_SETTINGS: settings_draw(st, c, accent, mx, my); break;
    case APP_PHOTO:    photo_draw(st, c, accent, mx, my); break;
    case APP_PAINT:    paint_draw(st, c, accent, mx, my); break;
    case APP_SNAKE:    snake_draw(st, c, accent); break;
    case APP_CLOCK:    clock_draw(c, accent); break;
    case APP_MUSIC:    music_draw(st, c, accent, now); break;
    case APP_NOTES:    notes_draw(st, c, accent, now); break;
    case APP_SYSMON:   sysmon_draw(st, c, accent, now); break;
    case APP_ABOUT:    about_draw(c, accent); break;
    case APP_RPS:      rps_draw(st, c, accent, now); break;
    case APP_HEX:      hex_draw(st, c, accent); break;
    case APP_DEMO:     demo_draw(st, c, accent, now); break;
    case APP_INSTALLER: installer_draw(st, c, accent, now); break;
    case APP_BSOD:     bsod_draw(c, accent, mx, my); break;
    default: break;
    }
    (void)focused;
    ui_clip_restore(&old);
}

/* ------------------------------------------------------------------ */
/* Keyboard                                                            */
/* ------------------------------------------------------------------ */

static void notes_key(app_state_t *st, int key)
{
    char *row = st->notes[st->note_row];

    if (key == '\n') {
        if (st->note_row + 1 < NOTE_ROWS) {
            st->note_row++;
            st->note_col = 0;
        }
        return;
    }
    if (key == '\b') {
        if (st->note_col > 0) {
            st->note_col--;
        } else if (st->note_row > 0) {
            st->note_row--;
            st->note_col = (int)strlen(st->notes[st->note_row]);
        }
        return;
    }
    if (key == KEY_LEFT) {
        if (st->note_col > 0) st->note_col--;
        return;
    }
    if (key == KEY_RIGHT) {
        if (st->note_col < NOTE_COLS && row[st->note_col]) st->note_col++;
        return;
    }
    if (key == KEY_UP) {
        if (st->note_row > 0) st->note_row--;
        if (st->note_col > (int)strlen(st->notes[st->note_row])) {
            st->note_col = (int)strlen(st->notes[st->note_row]);
        }
        return;
    }
    if (key == KEY_DOWN) {
        if (st->note_row + 1 < NOTE_ROWS) st->note_row++;
        if (st->note_col > (int)strlen(st->notes[st->note_row])) {
            st->note_col = (int)strlen(st->notes[st->note_row]);
        }
        return;
    }
    if (key == KEY_HOME) { st->note_col = 0; return; }
    if (key == KEY_END) { st->note_col = (int)strlen(row); return; }
    if (key >= 32 && key < 127) {
        int len = (int)strlen(row);
        if (len > NOTE_COLS) {
            len = NOTE_COLS;
            row[NOTE_COLS] = '\0';
        }
        if (st->note_col > len) {
            st->note_col = len;
        }
        if (len < NOTE_COLS) {
            memmove(row + st->note_col + 1, row + st->note_col,
                    (size_t)(len - st->note_col + 1));
            row[st->note_col] = (char)key;
            st->note_col++;
            row[st->note_col] = '\0';
        } else {
            if (st->note_col >= NOTE_COLS) {
                st->note_col = NOTE_COLS - 1;
            }
            row[st->note_col] = (char)key;
            if (st->note_col < NOTE_COLS) {
                st->note_col++;
            }
            row[NOTE_COLS] = '\0';
        }
    }
}

int apps_key(int app, app_state_t *st, int key, u32 accent)
{
    (void)accent;
    switch (app) {
    case APP_TERMINAL:
        if (key == KEY_PGUP) {
            int maxscroll = st->term_n > TERM_VISIBLE ? st->term_n - TERM_VISIBLE : 0;
            st->term_scroll += 10;
            if (st->term_scroll > maxscroll) st->term_scroll = maxscroll;
            return 0;
        } else if (key == KEY_PGDN) {
            st->term_scroll -= 10;
            if (st->term_scroll < 0) st->term_scroll = 0;
            return 0;
        } else if (key == KEY_HOME) {
            st->term_scroll = st->term_n > TERM_VISIBLE ? st->term_n - TERM_VISIBLE : 0;
            return 0;
        } else if (key == KEY_END) {
            st->term_scroll = 0;
            return 0;
        } else if (key == '\n') {
            st->term_scroll = 0;
            term_exec(st);
        } else if (key == '\b') {
            st->term_scroll = 0;
            if (st->input_len > 0) {
                st->input[--st->input_len] = '\0';
            }
        } else if (key == KEY_UP) {
            if (st->hist_n) {
                if (st->hist_pos > 0) st->hist_pos--;
                strcpy(st->input, st->hist[st->hist_pos]);
                st->input_len = (int)strlen(st->input);
            }
        } else if (key == KEY_DOWN) {
            if (st->hist_n) {
                if (st->hist_pos + 1 < st->hist_n) {
                    st->hist_pos++;
                    strcpy(st->input, st->hist[st->hist_pos]);
                } else {
                    st->hist_pos = st->hist_n;
                    st->input[0] = '\0';
                }
                st->input_len = (int)strlen(st->input);
            }
        } else if (key >= 32 && key < 127) {
            st->term_scroll = 0;
            if (st->input_len < TERM_COLS - 1) {
                st->input[st->input_len++] = (char)key;
                st->input[st->input_len] = '\0';
            }
        }
        return 0;

    case APP_CALC:
        calc_key(st, key);
        return 0;

    case APP_NOTES:
        notes_key(st, key);
        return 0;

    case APP_SNAKE:
        if (key == '\n' || key == ' ') {
            if (st->snake_state != 1) {
                snake_reset(st);
            }
            return 0;
        }
        if (key == KEY_UP || key == 'w' || key == 'W') {
            if (st->snake_dir != 1) st->snake_next = 3;
        } else if (key == KEY_DOWN || key == 's' || key == 'S') {
            if (st->snake_dir != 3) st->snake_next = 1;
        } else if (key == KEY_LEFT || key == 'a' || key == 'A') {
            if (st->snake_dir != 0) st->snake_next = 2;
        } else if (key == KEY_RIGHT || key == 'd' || key == 'D') {
            if (st->snake_dir != 2) st->snake_next = 0;
        }
        return 0;

    case APP_BROWSER:
        if (key == '\n') {
            st->url_status = 1;
        } else if (key == '\b') {
            if (st->url_len > 0) {
                st->url[--st->url_len] = '\0';
            }
        } else if (key >= 32 && key < 127) {
            if (st->url_len < 60) {
                st->url[st->url_len++] = (char)key;
                st->url[st->url_len] = '\0';
            }
        }
        return 0;

    case APP_MUSIC:
        if (key == ' ') {
            st->playing = !st->playing;
        } else if (key == KEY_DOWN) {
            st->track = (st->track + 1) % 3;
        } else if (key == KEY_UP) {
            st->track = (st->track + 2) % 3;
        }
        return 0;

    case APP_DEMO:
        return APP_EVENT_EXIT;

    case APP_FILES: {
        userfs_kernel_init();
        int count = files_entry_count(st);
        if (st->files_mode == 4) {
            if (key == 27) {
                st->files_mode = 0; st->tab = 0;
                files_set_status(st, st->files_edit_dirty ? "Edit discarded" : "Closed");
                return APP_EVENT_HANDLED;
            } else if ((keyboard_mods() & KMOD_CTRL) && (key == 's' || key == 'S')) {
                int rc = userfs_kernel_write(st->files_view, st->files_edit_buf, (u32)st->files_edit_len);
                if (rc >= 0) {
                    st->files_edit_dirty = 0;
                    files_set_status(st, userfs_save() == 0 ? "Saved to disk" : "Saved in RAM only");
                } else {
                    files_set_status(st, "Save failed");
                }
            } else if (key == '\b') {
                if (st->files_edit_cursor > 0) {
                    memmove(st->files_edit_buf + st->files_edit_cursor - 1, st->files_edit_buf + st->files_edit_cursor,
                            (size_t)(st->files_edit_len - st->files_edit_cursor));
                    st->files_edit_cursor--; st->files_edit_len--;
                    st->files_edit_buf[st->files_edit_len] = 0; st->files_edit_dirty = 1;
                }
            } else if (key == KEY_DELETE) {
                if (st->files_edit_cursor < st->files_edit_len) {
                    memmove(st->files_edit_buf + st->files_edit_cursor, st->files_edit_buf + st->files_edit_cursor + 1,
                            (size_t)(st->files_edit_len - st->files_edit_cursor - 1));
                    st->files_edit_len--; st->files_edit_buf[st->files_edit_len] = 0; st->files_edit_dirty = 1;
                }
            } else if (key == KEY_LEFT) {
                if (st->files_edit_cursor > 0) st->files_edit_cursor--;
            } else if (key == KEY_RIGHT) {
                if (st->files_edit_cursor < st->files_edit_len) st->files_edit_cursor++;
            } else if (key == KEY_HOME) {
                while (st->files_edit_cursor > 0 && st->files_edit_buf[st->files_edit_cursor - 1] != '\n')
                    st->files_edit_cursor--;
            } else if (key == KEY_END) {
                while (st->files_edit_cursor < st->files_edit_len && st->files_edit_buf[st->files_edit_cursor] != '\n')
                    st->files_edit_cursor++;
            } else if (key == KEY_UP) {
                int c = st->files_edit_cursor;
                int col = 0;
                while (c > 0 && st->files_edit_buf[c - 1] != '\n') { c--; col++; }
                if (c > 0) {
                    int prev_end = c - 1;
                    int prev_start = prev_end;
                    while (prev_start > 0 && st->files_edit_buf[prev_start - 1] != '\n') prev_start--;
                    int prev_len = prev_end - prev_start;
                    st->files_edit_cursor = prev_start + (col < prev_len ? col : prev_len);
                }
            } else if (key == KEY_DOWN) {
                int c = st->files_edit_cursor;
                int ls = c;
                while (ls > 0 && st->files_edit_buf[ls - 1] != '\n') ls--;
                int col = c - ls;
                int le = c;
                while (le < st->files_edit_len && st->files_edit_buf[le] != '\n') le++;
                if (le < st->files_edit_len) {
                    int ns = le + 1;
                    int ne = ns;
                    while (ne < st->files_edit_len && st->files_edit_buf[ne] != '\n') ne++;
                    int nlen = ne - ns;
                    st->files_edit_cursor = ns + (col < nlen ? col : nlen);
                }
            } else if (key == '\n' || (key >= 32 && key < 127)) {
                if (st->files_edit_len < (int)sizeof(st->files_edit_buf) - 1) {
                    char ch = key == '\n' ? '\n' : (char)key;
                    memmove(st->files_edit_buf + st->files_edit_cursor + 1, st->files_edit_buf + st->files_edit_cursor,
                            (size_t)(st->files_edit_len - st->files_edit_cursor));
                    st->files_edit_buf[st->files_edit_cursor++] = ch;
                    st->files_edit_len++; st->files_edit_buf[st->files_edit_len] = 0; st->files_edit_dirty = 1;
                }
            }
            return 0;
        }
        if (st->files_mode != 0) {
            if (key == 27) {
                st->files_mode = 0; st->files_name_len = 0; st->files_name[0] = 0; files_set_status(st, "Cancelled");
                return APP_EVENT_HANDLED;
            } else if (key == '\b') {
                if (st->files_name_len > 0) st->files_name[--st->files_name_len] = 0;
            } else if (key == '\n') {
                int rc = -1;
                if (st->files_name_len > 0) {
                    if (st->files_mode == 1) {
                        rc = userfs_kernel_write(st->files_name, "", 0);
                        files_set_status(st, rc >= 0 ? "File created" : "Create failed");
                    } else if (st->files_mode == 3) {
                        rc = userfs_kernel_mkdir(st->files_name);
                        files_set_status(st, rc >= 0 ? "Directory created" : "mkdir failed");
                    } else if (st->files_mode == 2 && count > 0 && !files_is_parent_entry(st, st->scroll)) {
                        const char *oldn = files_sel_name(st);
                        if (oldn) rc = userfs_kernel_rename(oldn, st->files_name);
                        files_set_status(st, rc >= 0 ? "Renamed" : "Rename failed");
                    }
                } else files_set_status(st, "Empty name");
                if (rc >= 0) userfs_save();
                st->files_mode = 0; st->files_name_len = 0; st->files_name[0] = 0;
                count = files_entry_count(st);
            } else if (key >= 32 && key < 127 && st->files_name_len < 31) {
                st->files_name[st->files_name_len++] = (char)key;
                st->files_name[st->files_name_len] = 0;
            }
            return 0;
        }
        if (count <= 0) {
            if (key == 'n' || key == 'N') { st->files_mode = 1; st->files_name_len = 0; st->files_name[0]=0; }
            else if (key == 'm' || key == 'M') { st->files_mode = 3; st->files_name_len = 0; st->files_name[0]=0; }
            return 0;
        }
        if (st->scroll >= count) st->scroll = count - 1;
        if (st->tab == 1) {
            if (key == KEY_UP) st->files_view_scroll--;
            else if (key == KEY_DOWN) st->files_view_scroll++;
            else if (key == KEY_PGUP) st->files_view_scroll -= 10;
            else if (key == KEY_PGDN) st->files_view_scroll += 10;
            else if (key == KEY_HOME) st->files_view_scroll = 0;
            else if (key == 'e' || key == 'E') {
                if (!files_is_parent_entry(st, st->scroll)) {
                    int ri = files_real_index(st, st->scroll);
                    if (ri >= 0 && !userfs_kernel_isdir(ri)) {
                        const char *name = userfs_kernel_name(ri);
                        if (name) {
                            strncpy(st->files_view, name, sizeof(st->files_view)-1); st->files_view[sizeof(st->files_view)-1]=0;
                            int n = userfs_kernel_read(name, st->files_edit_buf, sizeof(st->files_edit_buf));
                            if (n < 0) n = 0; st->files_edit_len = n; st->files_edit_buf[n]=0; st->files_edit_cursor=n; st->files_edit_dirty=0;
                            st->files_mode = 4; st->tab = 1; files_set_status(st, "Editing - Ctrl+S save, Esc close");
                        }
                    }
                }
            }
            else if (key == 27 || key == KEY_LEFT || key == '\n') { st->tab = 0; st->files_view_scroll = 0; if (key == 27) return APP_EVENT_HANDLED; }
            if (st->files_view_scroll < 0) st->files_view_scroll = 0;
            return 0;
        }
        if (key == KEY_UP) {
            if (st->scroll > 0) st->scroll--;
        } else if (key == KEY_DOWN) {
            if (st->scroll + 1 < count) st->scroll++;
        } else if (key == KEY_PGUP) {
            st->scroll -= 11; if (st->scroll < 0) st->scroll = 0;
        } else if (key == KEY_PGDN) {
            st->scroll += 11; if (st->scroll >= count) st->scroll = count - 1;
        } else if (key == KEY_HOME) {
            st->scroll = 0;
        } else if (key == KEY_END) {
            st->scroll = count > 0 ? count - 1 : 0;
        } else if (key == 'e' || key == 'E') {
            if (!files_is_parent_entry(st, st->scroll)) {
                int ri = files_real_index(st, st->scroll);
                if (ri >= 0 && !userfs_kernel_isdir(ri)) {
                    const char *name = userfs_kernel_name(ri);
                    if (name) {
                        strncpy(st->files_view, name, sizeof(st->files_view)-1); st->files_view[sizeof(st->files_view)-1]=0;
                        int n = userfs_kernel_read(name, st->files_edit_buf, sizeof(st->files_edit_buf));
                        if (n < 0) n = 0; st->files_edit_len = n; st->files_edit_buf[n]=0; st->files_edit_cursor=n; st->files_edit_dirty=0;
                        st->files_mode = 4; st->tab = 1; files_set_status(st, "Editing - Ctrl+S save, Esc close");
                    }
                }
            }
        } else if (key == '\n' || key == KEY_RIGHT) {
            if (files_is_parent_entry(st, st->scroll)) {
                files_set_status(st, userfs_kernel_chdir("..") == 0 ? "Moved up" : "chdir failed");
                st->scroll = 0; st->tab = 0; st->files_view_scroll = 0;
            } else {
                int ri = files_real_index(st, st->scroll);
                if (ri >= 0 && userfs_kernel_isdir(ri)) {
                    const char *name = userfs_kernel_name(ri);
                    files_set_status(st, (name && userfs_kernel_chdir(name) == 0) ? "Opened dir" : "chdir failed");
                    st->scroll = 0; st->tab = 0; st->files_view_scroll = 0;
                } else { st->tab = (st->tab == 1) ? 0 : 1; st->files_view_scroll = 0; }
            }
        } else if (key == 27 || key == KEY_LEFT) {
            if (st->tab == 1) { st->tab = 0; st->files_view_scroll = 0; }
            else if (files_has_parent()) { userfs_kernel_chdir(".."); st->scroll = 0; files_set_status(st, "Moved up"); st->files_view_scroll = 0; }
        } else if (key == KEY_DELETE || key == 'x' || key == 'X') {
            if (!files_is_parent_entry(st, st->scroll)) {
                int ri = files_real_index(st, st->scroll);
                const char *name = ri >= 0 ? userfs_kernel_name(ri) : NULL;
                int rc = name ? userfs_kernel_unlink(name) : -1;
                files_set_status(st, rc == 0 ? "Deleted" : "Delete failed");
                if (rc == 0) userfs_save();
                count = files_entry_count(st);
                if (st->scroll >= count && st->scroll > 0) st->scroll--;
                st->tab = 0;
            }
        } else if (key == 'n' || key == 'N') {
            st->files_mode = 1; st->files_name_len = 0; st->files_name[0] = 0;
        } else if (key == 'm' || key == 'M') {
            st->files_mode = 3; st->files_name_len = 0; st->files_name[0] = 0;
        } else if (key == 'r' || key == 'R') {
            if (!files_is_parent_entry(st, st->scroll)) {
                const char *name = files_sel_name(st);
                st->files_mode = 2; st->files_name_len = 0; st->files_name[0] = 0;
                if (name) while (*name && st->files_name_len < 31) { st->files_name[st->files_name_len++] = *name++; }
                st->files_name[st->files_name_len] = 0;
            }
        }
        return 0;
    }

    case APP_HEX: {
        u32 total = 0;
        if (hex_source(&total) && total) {
            u32 page = 16 * 16;
            if (key == KEY_UP) {
                st->hex_off = st->hex_off >= 16 ? st->hex_off - 16 : 0;
            } else if (key == KEY_DOWN) {
                if (st->hex_off + 16 < total) st->hex_off += 16;
            } else if (key == KEY_PGUP) {
                st->hex_off = st->hex_off >= page ? st->hex_off - page : 0;
            } else if (key == KEY_PGDN) {
                st->hex_off += page;
                if (st->hex_off >= total) st->hex_off = total - 1;
            } else if (key == KEY_HOME) {
                st->hex_off = 0;
            } else if (key == KEY_END) {
                st->hex_off = (total - 1) & ~0x0Fu;
            }
        }
        return 0;
    }

    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ */
/* Mouse                                                               */
/* ------------------------------------------------------------------ */

int apps_mouse(int app, app_state_t *st, ui_rect_t c,
               i32 mx, i32 my, int pressed, int released, int down,
               int wheel, u32 accent)
{
    switch (app) {
    case APP_TERMINAL:
        if (wheel && ui_inside(mx, my, c.x, c.y, c.w, c.h)) {
            int maxscroll = st->term_n > TERM_VISIBLE ? st->term_n - TERM_VISIBLE : 0;
            st->term_scroll += (wheel > 0 ? 3 : -3);
            if (st->term_scroll < 0) st->term_scroll = 0;
            if (st->term_scroll > maxscroll) st->term_scroll = maxscroll;
        }
        return 0;

    case APP_CALC:
        if (pressed) {
            static const int keys[4][4] = {
                { '7', '8', '9', '/' },
                { '4', '5', '6', '*' },
                { '1', '2', '3', '-' },
                { 'C', '0', '=', '+' }
            };
            for (int row = 0; row < 4; row++) {
                for (int col = 0; col < 4; col++) {
                    ui_rect_t r = calc_cell(c, row, col);
                    if (ui_inside(mx, my, r.x, r.y, r.w, r.h)) {
                        calc_key(st, keys[row][col]);
                        return 0;
                    }
                }
            }
        }
        return 0;

    case APP_SETTINGS:
        if (pressed) {
            for (int i = 0; i < 6; i++) {
                ui_rect_t s = accent_swatch(c, i);
                if (ui_inside(mx, my, s.x - 6, s.y - 6, s.w + 12, s.h + 12)) {
                    st->accent_idx = i;
                    return APP_EVENT_ACCENT;
                }
            }
            if (gfx_backend() == 2) {
                for (int i = 0; i < gfx_mode_count(); i++) {
                    ui_rect_t r = res_button(c, i);
                    if (ui_inside(mx, my, r.x, r.y, r.w, r.h)) {
                        st->res_idx = i;
                        st->res_error = 0;
                        return APP_EVENT_RESOLUTION;
                    }
                }
            }
            {
                i32 by = c.y + c.h - 48;
                if (ui_inside(mx, my, c.x + 18, by, 130, 30)) {
                    reboot();
                }
                if (ui_inside(mx, my, c.x + 158, by, 150, 30)) {
                    return APP_EVENT_EXIT;
                }
            }
        }
        return 0;

    case APP_PHOTO:
        if (pressed) {
            for (int i = 0; i < 3; i++) {
                i32 tx = c.x + 14 + i * 92;
                i32 ty = c.y + c.h - 78 + 4;
                if (ui_inside(mx, my, tx, ty, 82, 58)) {
                    st->tab = i;
                    return 0;
                }
            }
        }
        return 0;

    case APP_PAINT: {
        ui_rect_t cv;
        paint_canvas_rect(c, &cv);
        if (released) {
            st->painting = 0;
        }
        /* palette */
        if (pressed) {
            for (int i = 0; i < 8; i++) {
                i32 bx = c.x + 90 + i * 30;
                i32 by = c.y + 10;
                if (ui_inside(mx, my, bx, by, 26, 26)) {
                    st->brush = paint_colors[i];
                    return 0;
                }
            }
            if (ui_inside(mx, my, c.x + c.w - 76, c.y + 10, 62, 26)) {
                if (st->canvas) {
                    u32 white = ui_pack(0xFFFFFF);
                    for (i32 i = 0; i < st->paint_w * st->paint_h; i++) {
                        st->canvas[i] = white;
                    }
                }
                return 0;
            }
        }
        if ((pressed || down) && ui_inside(mx, my, cv.x, cv.y, cv.w, cv.h)) {
            st->painting = 1;
            paint_plot(st, mx - cv.x, my - cv.y, st->brush);
        }
        return 0;
    }

    case APP_RPS:
        if (pressed) {
            i32 bx0, btn_y = c.y + c.h - 96;
            rps_buttons(c.w, &bx0);
            if (my >= btn_y && my < btn_y + 76) {
                for (int i = 0; i < 3; i++) {
                    i32 bx = c.x + bx0 + i * (84 + 24);
                    if (mx >= bx && mx < bx + 84) {
                        int res;
                        st->rps_player = i;
                        st->rps_seed = st->rps_seed * 1664525u + 1013904223u;
                        st->rps_cpu = (int)((st->rps_seed >> 16) % 3u);
                        res = rps_beats(st->rps_player, st->rps_cpu);
                        st->rps_result = res;
                        if (res == 1)      st->rps_wins++;
                        else if (res == -1) st->rps_losses++;
                        else                st->rps_draws++;
                        st->rps_reveal = 30;
                        app_beep(res == 1 ? 1046u : res == 0 ? 660u : 220u, 90);
                        return 0;
                    }
                }
            }
        }
        return 0;

    case APP_INSTALLER: {
        i32 pad = 20;
        i32 bw = (c.w - pad * 2 - 12) / 2;
        int in_row = my >= c.y + c.h - 60 && my < c.y + c.h - 10;
        if (!pressed || !in_row) {
            return 0;
        }
        if (st->inst_step == 0) {
            if (mx >= c.x + pad && mx < c.x + pad + bw) {
                return APP_EVENT_EXIT;
            }
            if (mx >= c.x + pad + bw + 12 && mx < c.x + pad + 2 * bw + 12) {
                st->inst_step = 1;
                st->inst_progress = 0;
                st->inst_file = 0;
                st->inst_tick = 0;
                app_beep(880, 80);
            }
        } else if (st->inst_step == 1) {
            if (st->inst_progress >= 100 && mx >= c.x + pad &&
                mx < c.x + c.w - pad) {
                st->inst_step = 2;
                app_beep(1320, 120);
            }
        } else {
            if (mx >= c.x + pad && mx < c.x + pad + bw) {
                return APP_EVENT_EXIT;
            }
            if (mx >= c.x + pad + bw + 12 && mx < c.x + pad + 2 * bw + 12) {
                reboot();
            }
        }
        return 0;
    }

    case APP_BSOD: {
        i32 bw = (c.w - 3 * 20 - 12) / 2;
        i32 by = c.y + c.h - 64;
        if (!pressed) {
            return 0;
        }
        if (ui_inside(mx, my, c.x + 20, by, bw, 34)) {
            kpanic("user requested crash (BSOD app)");
        }
        if (ui_inside(mx, my, c.x + 20 + bw + 12, by, bw, 34)) {
            return APP_EVENT_EXIT;
        }
        return 0;
    }

    case APP_FILES:
        if (wheel && ui_inside(mx, my, c.x, c.y, c.w, c.h)) {
            if (st->files_mode == 4) {
                int dy = wheel > 0 ? -3 : 3;
                int target = st->files_edit_cursor;
                if (dy < 0) {
                    for (int k = 0; k < -dy && target > 0; k++) {
                        while (target > 0 && st->files_edit_buf[target - 1] != '\n') target--;
                        if (target > 0) { target--; while (target > 0 && st->files_edit_buf[target - 1] != '\n') target--; }
                    }
                } else {
                    for (int k = 0; k < dy && target < st->files_edit_len; k++) {
                        while (target < st->files_edit_len && st->files_edit_buf[target] != '\n') target++;
                        if (target < st->files_edit_len) target++;
                    }
                }
                st->files_edit_cursor = target;
            }
            else if (st->tab == 1) { st->files_view_scroll += (wheel > 0 ? -3 : 3); if (st->files_view_scroll < 0) st->files_view_scroll = 0; }
            else { int count = files_entry_count(st); if (wheel > 0 && st->scroll > 0) st->scroll--; if (wheel < 0 && st->scroll + 1 < count) st->scroll++; }
            return 0;
        }
        if (pressed) {
            i32 sw = 160;
            userfs_kernel_init();
            int count = files_entry_count(st);
            if (mx >= c.x && mx < c.x + sw) {
                if (ui_inside(mx, my, c.x + 8, c.y + 34, sw - 16, 26)) { st->tab = 0; return 0; }
                if (ui_inside(mx, my, c.x + 12, c.y + 76, sw - 24, 28)) { st->files_mode = 1; st->files_name_len = 0; st->files_name[0]=0; files_set_status(st, "New file"); return 0; }
                if (ui_inside(mx, my, c.x + 12, c.y + 110, sw - 24, 28)) { st->files_mode = 3; st->files_name_len = 0; st->files_name[0]=0; files_set_status(st, "New dir"); return 0; }
                if (ui_inside(mx, my, c.x + 12, c.y + 144, sw - 24, 28) && count > 0 && !files_is_parent_entry(st, st->scroll)) {
                    const char *name = files_sel_name(st);
                    st->files_mode = 2; st->files_name_len = 0; st->files_name[0] = 0;
                    if (name) while (*name && st->files_name_len < 31) { st->files_name[st->files_name_len++] = *name++; }
                    st->files_name[st->files_name_len] = 0; files_set_status(st, "Rename"); return 0;
                }
                if (ui_inside(mx, my, c.x + 12, c.y + 178, sw - 24, 28) && count > 0 && !files_is_parent_entry(st, st->scroll)) {
                    int ri = files_real_index(st, st->scroll);
                    const char *name = ri >= 0 ? userfs_kernel_name(ri) : NULL;
                    int rc = name ? userfs_kernel_unlink(name) : -1;
                    files_set_status(st, rc == 0 ? "Deleted" : "Delete failed");
                    if (st->scroll >= files_entry_count(st) && st->scroll > 0) st->scroll--;
                    st->tab = 0; return 0;
                }
                return 0;
            }
            if (st->files_mode == 4) {
                if (mx >= c.x + sw + 20 && my >= c.y + 48) {
                    int line = (my - (c.y + 56)) / 20;
                    if (line < 0) line = 0;
                    int target = 0;
                    for (int i = 0; i < st->files_edit_len && line > 0; i++) {
                        if (st->files_edit_buf[i] == '\n') { line--; target = i + 1; }
                    }
                    int col = (mx - (c.x + sw + 20)) / (int)ui_char_width();
                    if (col < 0) col = 0;
                    while (col > 0 && target < st->files_edit_len && st->files_edit_buf[target] != '\n') { target++; col--; }
                    st->files_edit_cursor = target;
                }
                return 0;
            }
            if (st->tab == 1) { if (mx >= c.x + sw) st->tab = 0; return 0; }
            int max_rows = 11;
            int view = 0;
            if (st->scroll >= max_rows) view = st->scroll - max_rows + 1;
            if (view > count - max_rows) view = count > max_rows ? count - max_rows : 0;
            if (view < 0) view = 0;
            int row = (my - (c.y + 62)) / 28;
            int idx = view + row;
            if (row >= 0 && row < max_rows && idx >= 0 && idx < count) {
                if (st->scroll == idx) {
                    if (files_is_parent_entry(st, idx)) { userfs_kernel_chdir(".."); st->scroll = 0; st->tab = 0; files_set_status(st, "Moved up"); }
                    else {
                        int ri = files_real_index(st, idx);
                        if (ri >= 0 && userfs_kernel_isdir(ri)) { const char *n = userfs_kernel_name(ri); if (n) userfs_kernel_chdir(n); st->scroll = 0; st->tab = 0; files_set_status(st, "Opened dir"); }
                        else st->tab = 1;
                    }
                } else st->scroll = idx;
            }
        }
        return 0;

    case APP_DEMO:
        if (pressed) {
            return APP_EVENT_EXIT;
        }
        return 0;

    default:
        (void)released;
        return 0;
    }
}

/* ------------------------------------------------------------------ */
/* Periodic work                                                       */
/* ------------------------------------------------------------------ */

int apps_tick(int app, app_state_t *st, u64 now)
{
    if (app == APP_SNAKE && st->snake_state == 1) {
        if (now - st->snake_last >= 140) {
            st->snake_last = now;
            snake_step(st);
            return 1;
        }
    }
    if (app == APP_SYSMON) {
        if (now - st->last_tick >= 500) {
            u64 total = heap_total_bytes();
            u64 used = heap_used_bytes();
            st->last_tick = now;
            if (st->mon_n < 64) {
                st->mon_hist[st->mon_n++] =
                    (u8)(total ? used * 100 / total : 0);
            } else {
                memmove(st->mon_hist, st->mon_hist + 1, 63);
                st->mon_hist[63] = (u8)(total ? used * 100 / total : 0);
            }
            return 1;
        }
    }
    if (app == APP_CLOCK) {
        if (now - st->last_tick >= 500) {
            st->last_tick = now;
            return 1;
        }
    }
    if (app == APP_MUSIC && st->playing) {
        return 1;
    }
    if (app == APP_NOTES) {
        if (now - st->last_tick >= 500) {
            st->last_tick = now;
            return 1;
        }
    }
    if (app == APP_DEMO) {
        return 1;
    }
    if (app == APP_RPS && st->rps_reveal > 0) {
        return 1;
    }
    if (app == APP_INSTALLER && st->inst_step == 1) {
        return 1;
    }
    return 0;
}
