#pragma once

#include "types.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA    0xA1

void pic_remap(void);
void pic_set_mask(u16 mask);
void pic_mask_irq(u8 irq);
void pic_unmask_irq(u8 irq);
void pic_eoi(u8 irq);
