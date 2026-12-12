#pragma once

#include "types.h"

/*
 * Tonal palette for the desktop; works with Noto Sans and BIOS glyphs.
 *
 * The scheme is a custom teal primary (deliberately distinct from the stock
 * baseline) with cool neutral surfaces.  All colours are 0x00RRGGBB;
 * ui_pack() converts them to the active framebuffer's channel order.
 */

/* Primary / roles --------------------------------------------------- */
#define TH_PRIMARY              0x00695C
#define TH_ON_PRIMARY           0xFFFFFF
#define TH_PRIMARY_CONTAINER    0xAEECE0
#define TH_ON_PRIMARY_CONTAINER 0x00201C
#define TH_SECONDARY            0x42635F
#define TH_SECONDARY_CONTAINER  0xC4E6E0
#define TH_TERTIARY             0x6A5E50
#define TH_TERTIARY_CONTAINER   0xD9C4A8
#define TH_ERROR                0xB3261E
#define TH_ERROR_CONTAINER      0xF9DED7

/* Surfaces ---------------------------------------------------------- */
#define TH_SURFACE              0xFBFDFC
#define TH_SURFACE_DIM          0xD9DEDC
#define TH_SURFACE_BRIGHT       0xFFFFFF
#define TH_SURFACE_LOWEST       0xFFFFFF
#define TH_SURFACE_LOW          0xF5F8F6
#define TH_SURFACE_CONTAINER    0xEFF3F1
#define TH_SURFACE_HIGH         0xE8EDEA
#define TH_SURFACE_HIGHEST      0xE1E6E3
#define TH_INVERSE_SURFACE      0x2D3130
#define TH_INVERSE_ON_SURFACE   0xECF1EE

/* Text and outlines ------------------------------------------------- */
#define TH_ON_SURFACE           0x191C1B
#define TH_ON_SURFACE_VARIANT   0x3F4947
#define TH_OUTLINE              0x707A77
#define TH_OUTLINE_VARIANT      0xC2CCC9

/* Panel (dark desktop surface) -------------------------------------- */
#define TH_PANEL_BG_0           0x2D3231
#define TH_PANEL_BG_1           0x1B201F
#define TH_PANEL_RAISED         0x3A4240
#define TH_PANEL_ACTIVE         0x00594F
#define TH_PANEL_INK            0xECF1EE
#define TH_PANEL_INK_DIM        0xB7C2BE
#define TH_PANEL_HAIRLINE       0x4B5653

/* Backwards-compatible names used by apps.c ------------------------- */
#define TH_WINDOW_BG        TH_SURFACE
#define TH_WINDOW_BORDER    TH_OUTLINE_VARIANT
#define TH_TITLE_BG_0       TH_SURFACE_LOW
#define TH_TITLE_BG_1       TH_SURFACE_CONTAINER
#define TH_TITLE_BG_OFF_0   TH_SURFACE_LOWEST
#define TH_TITLE_BG_OFF_1   TH_SURFACE_CONTAINER
#define TH_TITLE_TEXT       TH_ON_SURFACE
#define TH_TITLE_TEXT_DIM   TH_ON_SURFACE_VARIANT
#define TH_TITLE_SEP        TH_OUTLINE_VARIANT

#define TH_TEXT             TH_ON_SURFACE
#define TH_TEXT_DIM         TH_ON_SURFACE_VARIANT
#define TH_TEXT_FAINT       TH_OUTLINE
#define TH_TEXT_ON_ACCENT   TH_ON_PRIMARY

#define TH_INPUT_BG         TH_SURFACE_LOWEST
#define TH_INPUT_BORDER     TH_OUTLINE
#define TH_BUTTON_BG        TH_SURFACE_CONTAINER
#define TH_BUTTON_HOVER     TH_SURFACE_HIGH
#define TH_BUTTON_BORDER    TH_OUTLINE_VARIANT
#define TH_DANGER           TH_ERROR
#define TH_SEPARATOR        TH_OUTLINE_VARIANT
#define TH_CONTENT_BG       TH_SURFACE
#define TH_SIDEBAR_BG       TH_SURFACE_CONTAINER

#define TH_PANEL_TINT       TH_PANEL_BG_1
#define TH_PANEL_TEXT       TH_PANEL_INK
#define TH_PANEL_TEXT_DIM   TH_PANEL_INK_DIM

#define TH_MENU_BG          TH_SURFACE_LOWEST
#define TH_MENU_TINT        TH_SURFACE_CONTAINER

/* Shape scale: extra-large / large / medium / small ----------------- */
#define TH_CORNER_XL        28
#define TH_CORNER_L         16
#define TH_CORNER_M         12
#define TH_CORNER_S         8
#define TH_CORNER          TH_CORNER_M

#define TH_WIN_RADIUS      TH_CORNER_L
#define TH_TITLE_H         36
#define TH_PANEL_H         56

#define TH_ACCENT_DEFAULT  TH_PRIMARY

extern const u32 th_accents[6];
