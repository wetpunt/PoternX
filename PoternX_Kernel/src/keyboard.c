#include "keyboard.h"
#include "io.h"

#define KBD_BUF_SIZE 256

static volatile int  kbd_buf[KBD_BUF_SIZE];
static volatile u32 kbd_head;
static volatile u32 kbd_tail;
static volatile u32 kbd_count;

static int shift_down;
static int ctrl_down;
static int alt_down;
static int caps_lock;
static int extended;

static const char keymap[128] = {
    [0x01] = 27,  [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9',
    [0x0B] = '0', [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = ';',
    [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x37] = '*', [0x39] = ' ',
    [0x4A] = '-', [0x4C] = '5', [0x4E] = '+',
    [0x60] = '7', [0x61] = '8', [0x62] = '9', [0x63] = '-',
    [0x64] = '4', [0x65] = '5', [0x66] = '6', [0x67] = '+',
    [0x68] = '1', [0x69] = '2', [0x6A] = '3', [0x6B] = '0', [0x6C] = '.',
};

static const char shift_map[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = ':',
    [0x28] = '"', [0x29] = '~', [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
};

static int ext_code(u8 code)
{
    switch (code) {
    case 0x48: return KEY_UP;
    case 0x50: return KEY_DOWN;
    case 0x4B: return KEY_LEFT;
    case 0x4D: return KEY_RIGHT;
    case 0x53: return KEY_DELETE;
    case 0x47: return KEY_HOME;
    case 0x4F: return KEY_END;
    case 0x49: return KEY_PGUP;
    case 0x51: return KEY_PGDN;
    case 0x52: return KEY_INSERT;
    default:   return -1;
    }
}

static void kbd_push(int c)
{
    if (kbd_count >= KBD_BUF_SIZE) {
        return;
    }
    kbd_buf[kbd_tail] = c;
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
    kbd_count++;
}

void keyboard_init(void)
{
    kbd_head = kbd_tail = kbd_count = 0;
    shift_down = ctrl_down = alt_down = 0;
    caps_lock = extended = 0;
    while (inb(0x64) & 0x01) {
        (void)inb(0x60);
    }
}

static void modifier(u8 code, int down)
{
    switch (code) {
    case 0x2A: case 0x36: shift_down = down; break;
    case 0x1D: ctrl_down = down; break;
    case 0x38: alt_down = down; break;
    default: break;
    }
}

void keyboard_irq(void)
{
    u8 status = inb(0x64);
    u8 scancode;

    if (!(status & 0x01)) {
        return;
    }
    /* The auxiliary port belongs to the mouse. */
    if (status & 0x20) {
        return;
    }
    scancode = inb(0x60);

    if (scancode == 0xE0) {
        extended = 1;
        return;
    }
    if (extended) {
        extended = 0;
        if (!(scancode & 0x80)) {
            int k = ext_code(scancode);
            if (k >= 0) {
                kbd_push(k);
            }
        }
        return;
    }

    if (scancode & 0x80) {
        u8 released = (u8)(scancode & 0x7F);
        if (released == 0x2A || released == 0x36 ||
            released == 0x1D || released == 0x38) {
            modifier(released, 0);
        }
        return;
    }

    if (scancode == 0x2A || scancode == 0x36 ||
        scancode == 0x1D || scancode == 0x38) {
        modifier(scancode, 1);
        return;
    }
    if (scancode == 0x3A) {
        caps_lock = !caps_lock;
        return;
    }

    {
        char c = shift_down ? shift_map[scancode] : keymap[scancode];
        if (!c) {
            return;
        }
        if (caps_lock) {
            if (c >= 'a' && c <= 'z') {
                c = (char)(c - 'a' + 'A');
            } else if (c >= 'A' && c <= 'Z') {
                c = (char)(c - 'A' + 'a');
            }
        }
        kbd_push((int)(u8)c);
    }
}

int keyboard_poll_event(void)
{
    int c;
    irq_disable();
    if (kbd_count == 0) {
        irq_enable();
        return -1;
    }
    c = kbd_buf[kbd_head];
    kbd_head = (kbd_head + 1) % KBD_BUF_SIZE;
    kbd_count--;
    irq_enable();
    return c;
}

int keyboard_poll(void)
{
    for (;;) {
        int c = keyboard_poll_event();
        if (c < 0) {
            return -1;
        }
        if (c < 256) {
            return c;
        }
    }
}

void keyboard_flush(void)
{
    while (keyboard_poll_event() >= 0) {
    }
}

u32 keyboard_mods(void)
{
    u32 mods = 0;
    if (shift_down) mods |= KMOD_SHIFT;
    if (ctrl_down)  mods |= KMOD_CTRL;
    if (alt_down)   mods |= KMOD_ALT;
    return mods;
}

int keyboard_getchar(void)
{
    for (;;) {
        int c = keyboard_poll();
        if (c >= 0) {
            return c;
        }
        __asm__ volatile("sti; hlt" ::: "memory");
    }
}
