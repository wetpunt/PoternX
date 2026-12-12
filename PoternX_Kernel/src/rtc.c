#include "rtc.h"
#include "io.h"
#include "console.h"

static u8 cmos_read(u8 reg)
{
    outb(0x70, (u8)(0x80 | reg));   /* keep NMI disabled while reading */
    return inb(0x71);
}

static int rtc_updating(void)
{
    return (cmos_read(0x0A) & 0x80) != 0;
}

static u8 bcd_to_bin(u8 value)
{
    return (u8)((value & 0x0F) + ((value >> 4) * 10));
}

void rtc_read(rtc_time_t *t)
{
    u8 sec, min, hour, day, month, year;
    u8 sec2, min2, hour2, day2, month2, year2;
    u8 reg_b;

    for (int tries = 0; tries < 100000; tries++) {
        if (!rtc_updating()) {
            break;
        }
    }

    do {
        sec   = cmos_read(0x00);
        min   = cmos_read(0x02);
        hour  = cmos_read(0x04);
        day   = cmos_read(0x07);
        month = cmos_read(0x08);
        year  = cmos_read(0x09);
        sec2   = cmos_read(0x00);
        min2   = cmos_read(0x02);
        hour2  = cmos_read(0x04);
        day2   = cmos_read(0x07);
        month2 = cmos_read(0x08);
        year2  = cmos_read(0x09);
    } while (sec != sec2 || min != min2 || hour != hour2 ||
             day != day2 || month != month2 || year != year2 || rtc_updating());

    reg_b = cmos_read(0x0B);
    int binary = (reg_b & 0x04) != 0;
    int mode24 = (reg_b & 0x02) != 0;
    int pm = (hour & 0x80) != 0;
    hour &= 0x7F;

    if (!binary) {
        sec   = bcd_to_bin(sec);
        min   = bcd_to_bin(min);
        hour  = bcd_to_bin(hour);
        day   = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year  = bcd_to_bin(year);
    }

    if (!mode24) {
        hour = (u8)(hour % 12);
        if (pm) {
            hour = (u8)(hour + 12);
        }
    }

    t->second = sec;
    t->minute = min;
    t->hour   = hour;
    t->day    = day;
    t->month  = month;
    t->year   = (u16)(2000 + year);
}

void rtc_print(void)
{
    rtc_time_t t;
    rtc_read(&t);
    kprintf("%04u-%02u-%02u %02u:%02u:%02u\n",
            t.year, t.month, t.day, t.hour, t.minute, t.second);
}
