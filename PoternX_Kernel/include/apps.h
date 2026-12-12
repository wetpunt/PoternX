#pragma once

#include "types.h"
#include "ui.h"

#include "console.h"

#define TERM_ROWS 64
#define TERM_VISIBLE 22
#define TERM_COLS 50
#define NOTE_ROWS 14
#define NOTE_COLS 40

/* Event flags returned by the input handlers. */
#define APP_EVENT_ACCENT 1
#define APP_EVENT_EXIT    2
#define APP_EVENT_HANDLED 4
#define APP_EVENT_RESOLUTION 8

typedef struct app_state {
    int kind;

    /* Terminal */
    char term[TERM_ROWS][TERM_COLS + 1];
    int  term_n;
    int  term_col;
    char input[TERM_COLS + 1];
    int  input_len;
    char hist[8][TERM_COLS + 1];
    int  hist_n;
    int  hist_pos;
    int  term_scroll;
    u8   term_attr[TERM_ROWS][TERM_COLS];
    u8   term_cur_color;
    int  term_esc;
    int  term_csi;
    u32  term_arg;
    console_stream_t term_stream;

    /* Calculator */
    char calc_disp[24];
    i64  calc_acc;
    char calc_op;
    int  calc_fresh;
    int  calc_err;

    /* Notes */
    char notes[NOTE_ROWS][NOTE_COLS + 1];
    int  note_row;
    int  note_col;

    /* Snake */
    u8   snake[24 * 16];
    int  snake_len;
    int  snake_dir;
    int  snake_next;
    int  snake_food;
    u32  snake_score;
    u64  snake_last;
    int  snake_state;      /* 0 ready, 1 running, 2 game over */

    /* Paint */
    u32 *canvas;
    int  paint_w;
    int  paint_h;
    u32  brush;
    int  painting;

    /* Browser */
    char url[64];
    int  url_len;
    int  url_status;       /* 0 idle, 1 failed */

    /* Settings */
    int  accent_idx;
    int  res_idx;      /* selected entry in the gfx mode table */
    int  res_error;    /* last mode switch failed (shown in Settings) */

    /* Rock Paper Scissors */
    int  rps_player;       /* 0 rock, 1 paper, 2 scissors */
    int  rps_cpu;
    int  rps_wins;
    int  rps_losses;
    int  rps_draws;
    int  rps_result;       /* 1 win, -1 loss, 0 draw, 2 = nothing yet */
    int  rps_reveal;
    u32  rps_seed;

    /* Hex Viewer */
    u32  hex_off;

    /* Installer */
    int  inst_step;        /* 0 welcome, 1 installing, 2 done */
    int  inst_progress;
    int  inst_file;
    u32  inst_tick;

    /* Demo */
    u32  demo_t;

    /* Music */
    int  track;
    int  playing;

    /* Shared */
    int  tab;
    int  scroll;
    u8   mon_hist[64];
    int  mon_n;
    u64  last_tick;

    /* Files app */
    int  files_mode; /* 0 browse, 1 new file, 2 rename, 3 new dir, 4 view */
    char files_name[32];
    int  files_name_len;
    char files_status[64];
    char files_view[64];
    int  files_view_scroll;
    char files_edit_buf[1024];
    int  files_edit_len;
    int  files_edit_cursor;
    int  files_edit_dirty;
} app_state_t;

void apps_init(app_state_t *st, int app);
void apps_free(app_state_t *st);

void apps_draw(int app, app_state_t *st, ui_rect_t content, int focused,
               u32 accent, i32 mx, i32 my, u64 now);

int  apps_key(int app, app_state_t *st, int key, u32 accent);
int  apps_mouse(int app, app_state_t *st, ui_rect_t content,
                i32 mx, i32 my, int pressed, int released, int down,
                int wheel, u32 accent);
int  apps_tick(int app, app_state_t *st, u64 now);
