#include "pit.h"
#include "io.h"

static volatile u64 ticks;

void pit_init(void)
{
    u32 divisor = 1193182u / PIT_HZ;
    outb(0x43, 0x36);                  /* channel 0, lo/hi, mode 3, binary */
    outb(0x40, (u8)(divisor & 0xFF));
    outb(0x40, (u8)((divisor >> 8) & 0xFF));
    ticks = 0;
}

void pit_irq(void)
{
    ticks++;
}

u64 pit_ticks(void)
{
    return ticks;
}

u64 pit_uptime_ms(void)
{
    return ticks * (1000u / PIT_HZ);
}

void pit_sleep_ms(u32 ms)
{
    u64 target = ticks + (u64)(ms * PIT_HZ / 1000u) + 1;
    while (ticks < target) {
        cpu_relax();
    }
}
