#pragma once

#include "types.h"

/* Application identifiers, shared by the shell, the WM and the icon code. */
enum {
    APP_TERMINAL = 0,
    APP_FILES,
    APP_BROWSER,
    APP_CALC,
    APP_SETTINGS,
    APP_PHOTO,
    APP_PAINT,
    APP_SNAKE,
    APP_CLOCK,
    APP_MUSIC,
    APP_NOTES,
    APP_SYSMON,
    APP_ABOUT,
    APP_RPS,
    APP_HEX,
    APP_DEMO,
    APP_INSTALLER,
    APP_BSOD,
    APP_COUNT
};

const char *app_name(int app);
const char *app_title(int app);

/* Procedural Plasma-style icon tile. */
void icon_draw(i32 x, i32 y, i32 s, int app, u32 accent);

/* Six-armed snowflake used by the panel and the About window. */
void icon_snowflake(i32 cx, i32 cy, i32 r, u32 color, i32 thick, u32 alpha);
