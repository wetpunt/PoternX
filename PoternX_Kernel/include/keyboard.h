#pragma once

#include "types.h"

/* Special keys returned by keyboard_poll_event() (ASCII stays 0..255). */
enum {
    KEY_UP     = 0x100,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_DELETE,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_INSERT
};

/* Modifier bits returned by keyboard_mods(). */
#define KMOD_SHIFT 1u
#define KMOD_CTRL  2u
#define KMOD_ALT   4u

void keyboard_init(void);
void keyboard_irq(void);
int  keyboard_getchar(void);
int  keyboard_poll(void);

/* One event, ASCII or a KEY_* code.  -1 when the queue is empty. */
int  keyboard_poll_event(void);
u32  keyboard_mods(void);
void keyboard_flush(void);

/* Feed one 8-byte USB HID boot-keyboard report (modifier byte,
 * reserved byte, six keycodes): press edges are translated into the
 * shared input queue alongside PS/2 keys, and the report's modifier
 * bits join keyboard_mods(). */
void keyboard_usb_report(const u8 report[8]);

/* HID usage of the most recent USB press edge (0 = none yet). */
int  keyboard_usb_last_key(void);
