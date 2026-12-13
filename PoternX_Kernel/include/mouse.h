#pragma once

#include "types.h"

/* PS/2 mouse on IRQ12 (the i8042 auxiliary port). */

void mouse_init(u32 screen_w, u32 screen_h);
/* Clamp the cursor into a new screen size after a mode switch. */
void mouse_set_screen(u32 screen_w, u32 screen_h);
/* Absolute positioning (USB HID tablet): coordinates are in the
 * tablet's 0..32767 range and scaled to the current screen here.
 * buttons uses the usual bit0=left, bit1=right, bit2=middle layout;
 * wheel_delta follows the PS/2 sign convention (positive = up). */
void mouse_set_absolute(u32 raw_x, u32 raw_y, u32 buttons, i32 wheel_delta);
void mouse_irq(void);

int  mouse_present(void);
i32  mouse_x(void);
i32  mouse_y(void);
u32  mouse_buttons(void);

/* Edge events since the last call.  Button 0 = left, 1 = right, 2 = middle. */
int  mouse_take_press(int button);
int  mouse_take_release(int button);
int  mouse_take_wheel(void);
u32  mouse_move_count(void);
