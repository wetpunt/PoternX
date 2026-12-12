#pragma once

#include "types.h"

/*
 * ui - a small 2D canvas on top of the PotLoader VBE framebuffer.
 *
 * Everything the desktop draws goes through this module: clipped and
 * alpha-blended primitives, rounded rectangles, soft shadows and the
 * embedded Noto Sans 10x16 bitmap font with integer scaling.  Colours are
 * 0x00RRGGBB; the canvas converts them to the framebuffer's channel layout.
 */

typedef struct {
    i32 x, y, w, h;
} ui_rect_t;

int  ui_init(void);
/* Re-read the framebuffer geometry after a runtime mode switch. */
int  ui_refresh(void);
u32  ui_width(void);
u32  ui_height(void);

u32  ui_pack(u32 rgb);
u32  ui_unpack(u32 packed);
u32  ui_blend(u32 dst, u32 src, u32 a);
u32  ui_lerp(u32 a, u32 b, u32 t);
u32  ui_shade(u32 c, u32 t);

/* Clipping.  set() intersects the new rectangle with the current clip. */
void ui_clip_reset(void);
void ui_clip_set(i32 x, i32 y, i32 w, i32 h);
void ui_clip_get(ui_rect_t *out);
void ui_clip_restore(const ui_rect_t *r);
i32  ui_clip_ok(i32 x, i32 y);
static inline int ui_inside(i32 x, i32 y, i32 rx, i32 ry, i32 rw, i32 rh)
{
    return x >= rx && y >= ry && x < rx + rw && y < ry + rh;
}

u32  ui_get(i32 x, i32 y);
void ui_pixel(i32 x, i32 y, u32 c);
void ui_pixel_a(i32 x, i32 y, u32 c, u32 a);
void ui_fill(i32 x, i32 y, i32 w, i32 h, u32 c);
void ui_fill_a(i32 x, i32 y, i32 w, i32 h, u32 c, u32 a);
void ui_vgrad(i32 x, i32 y, i32 w, i32 h, u32 c0, u32 c1);
void ui_rrect(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c);
void ui_rrect_a(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c, u32 a);
void ui_rrect_vgrad(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c0, u32 c1);
/* Rounded top corners, square bottom (window title bars). */
void ui_rrect_top_vgrad(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c0, u32 c1);
void ui_rrect_border(i32 x, i32 y, i32 w, i32 h, i32 r, u32 c, u32 a);
void ui_shadow(i32 x, i32 y, i32 w, i32 h, i32 r, i32 spread, u32 a);
void ui_circle(i32 cx, i32 cy, i32 radius, u32 c);
void ui_circle_a(i32 cx, i32 cy, i32 radius, u32 c, u32 a);
void ui_ring(i32 cx, i32 cy, i32 radius, i32 thick, u32 c, u32 a);
void ui_line(i32 x0, i32 y0, i32 x1, i32 y1, u32 c);
void ui_line_a(i32 x0, i32 y0, i32 x1, i32 y1, u32 c, u32 a);
void ui_triangle(i32 ax, i32 top, i32 half, i32 h, u32 c);
void ui_triangle_down(i32 ax, i32 bot, i32 half, i32 h, u32 c);

/* Text: active 10x16 Noto Sans glyphs (BIOS fallback), integer scale
   (1..4), optional fake bold. */
void ui_text(i32 x, i32 y, const char *s, u32 c, i32 scale);
void ui_text_a(i32 x, i32 y, const char *s, u32 c, i32 scale, u32 a);
void ui_text_bold(i32 x, i32 y, const char *s, u32 c, i32 scale);
u32  ui_char_width(void);
u32  ui_text_w(const char *s, i32 scale);
u32  ui_text_h(i32 scale);

/* Blit a buffer of already-packed pixels (generic, no longer used by the
 * desktop: the wallpaper is generated on demand). */
void ui_blit_packed(const u32 *src, i32 sx, i32 sy, i32 w, i32 h,
                    i32 dx, i32 dy);
/* Blit 0xAARRGGBB straight-colour pixels (icon cache). */
void ui_blit_argb(const u32 *src, i32 sx, i32 sy, i32 w, i32 h,
                  i32 dx, i32 dy);
