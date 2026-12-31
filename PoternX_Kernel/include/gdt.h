#pragma once

#include "types.h"

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_CODE   0x28
#define GDT_USER_DATA   0x30
#define GDT_TSS         0x38

void gdt_init(void);
/* Reload GDTR/CS/segments (and TR when load_tss) from the tables
 * gdt_init built.  SMP application processors call this with
 * load_tss=0 to land on the kernel GDT without LTR-ing the BSP's
 * already-busy TSS descriptor. */
void gdt_apply(int load_tss);
