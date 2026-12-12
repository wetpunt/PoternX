#pragma once

#include "types.h"

/* PS/2 mouse on IRQ12 (the i8042 auxiliary port). */

void mouse_init(u32 screen_w, u32 screen_h);
/* Clamp the cursor into a new screen size after a mode switch. */
void mouse_set_screen(u32 screen_w, u32 screen_h);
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
