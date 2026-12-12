#pragma once

#include "types.h"

/* Linear-framebuffer text console (VBE or virtio-gpu). */

int  gfx_init(void);
int  gfx_available(void);

/* Display backend: 0 = VGA text, 1 = PotLoader VBE framebuffer,
   2 = virtio-gpu 2D. */
int  gfx_backend(void);
const char *gfx_backend_name(void);

/* Push drawing to the host (virtio-gpu only, no-op otherwise). */
void gfx_flush(void);
void gfx_flush_all(void);

/* Runtime mode switching exists only on the virtio-gpu backend: the
 * VBE and GOP modes are fixed by PotLoader/firmware before the kernel
 * starts.  gfx_set_resolution() returns 0 on success and -1 when the
 * backend cannot switch or the mode is not in the table below. */
typedef struct { u32 width, height; } gfx_mode_t;
int  gfx_mode_count(void);
int  gfx_mode_at(int index, u32 *width, u32 *height);
int  gfx_mode_index(u32 width, u32 height);   /* -1 when not listed */
int  gfx_current_mode_index(void);            /* -1 when not listed */
int  gfx_set_resolution(u32 width, u32 height);

void gfx_clear(void);
void gfx_home(void);
void gfx_set_cursor_enabled(int enabled);
void gfx_putc(char c);
void gfx_write(const char *s);
void gfx_set_color(u8 vga_color);

/* Direct RGB helpers, used by the panic screen. */
void gfx_fill_rgb(u32 rgb);

/* Drawing primitives for the frame-oriented GUI demo.
   Colours are 0x00RRGGBB and are packed to the framebuffer format. */
u32  gfx_rgb(u32 r, u32 g, u32 b);
void gfx_clear_rgb(u32 rgb);
void gfx_pixel(u32 x, u32 y, u32 rgb);
void gfx_rect_fill(u32 x, u32 y, u32 w, u32 h, u32 rgb);
void gfx_rect(u32 x, u32 y, u32 w, u32 h, u32 rgb);
void gfx_line(i32 x0, i32 y0, i32 x1, i32 y1, u32 rgb);
void gfx_circle_fill(i32 cx, i32 cy, u32 radius, u32 rgb);
/* Text with a transparent background, using the active embedded
   Noto Sans 10x16 font (BIOS 8xN is only a fallback). */
void gfx_text(u32 x, u32 y, const char *s, u32 rgb);
u32  gfx_text_width(const char *s);
u32  gfx_text_height(void);
u32  gfx_char_width(void);

u32  gfx_width(void);
u32  gfx_height(void);
u32  gfx_cols(void);
u32  gfx_rows(void);
u32  gfx_pitch(void);
u32  gfx_bpp(void);
u64  gfx_addr(void);
const char *gfx_font_name(void);
const u8  *gfx_font(void);
u32  gfx_font_width(void);
u32  gfx_font_height(void);
u32  gfx_font_stride(void);
u32  gfx_font_rowbytes(void);
u32  gfx_red_pos(void);
u32  gfx_green_pos(void);
u32  gfx_blue_pos(void);

/* 0..15 VGA colour as 0x00RRGGBB. */
u32 vga_to_rgb(u8 vga_color);
