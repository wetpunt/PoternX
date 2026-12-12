#pragma once

#include "types.h"

void cpu_init(void);
void cpu_print_info(void);
const char *cpu_vendor(void);
const char *cpu_brand(void);
u32 cpu_logical_count(void);
int cpu_has_feature(u32 bit);
