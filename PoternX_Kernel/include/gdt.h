#pragma once

#include "types.h"

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_CODE   0x28
#define GDT_USER_DATA   0x30
#define GDT_TSS         0x38

void gdt_init(void);
