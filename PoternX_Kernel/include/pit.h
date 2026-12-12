#pragma once

#include "types.h"

#define PIT_HZ 100

void pit_init(void);
void pit_irq(void);
u64  pit_ticks(void);
u64  pit_uptime_ms(void);
void pit_sleep_ms(u32 ms);
