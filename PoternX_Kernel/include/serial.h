#pragma once

#include "types.h"

void serial_init(void);
void serial_putc(char c);
void serial_write(const char *s);
/* Non-blocking COM1 receive: returns one byte, or -1 when input is empty. */
int serial_poll(void);
void serial_write_hex(u64 value);
