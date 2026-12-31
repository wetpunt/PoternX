#pragma once

#include "types.h"
#include "idt.h"

void kpanic(const char *fmt, ...) __attribute__((noreturn));
void kpanic_regs(regs_t *regs, const char *what) __attribute__((noreturn));
void reboot(void) __attribute__((noreturn));
void poweroff(void) __attribute__((noreturn));
void halt_forever(void) __attribute__((noreturn));
