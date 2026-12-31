#include "keyboard.h"
#include "io.h"
#include "usb.h"
#include "ehci.h"
#include "xhci.h"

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

/* USB HID keyboard state: modifier levels come from each report's
 * byte 0, caps is a toggle on the CapsLock press edge. */
static int usb_shift, usb_ctrl, usb_alt, usb_caps;
static u8  usb_prev[8];
static int usb_last_key;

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
    /* A USB HID keyboard shares this queue: harvest any pending
     * report first so the shell sees it even with no PS/2 activity
     * (and later, when the GUI is not running). */
    usb_hid_poll();
    ehci_hid_poll();
    xhci_hid_poll();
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
    if (shift_down || usb_shift) mods |= KMOD_SHIFT;
    if (ctrl_down || usb_ctrl)   mods |= KMOD_CTRL;
    if (alt_down || usb_alt)     mods |= KMOD_ALT;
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

/* ---- USB HID boot keyboard ---- */

static void usb_key_press(u8 u)
{
    usb_last_key = u;

    if (u == 0x39) {                    /* CapsLock toggles on press */
        usb_caps = !usb_caps;
        return;
    }

    /* Special keys share the PS/2 KEY_* codes. */
    switch (u) {
    case 0x49: kbd_push(KEY_INSERT); return;
    case 0x4A: kbd_push(KEY_HOME);   return;
    case 0x4B: kbd_push(KEY_PGUP);   return;
    case 0x4C: kbd_push(KEY_DELETE); return;
    case 0x4D: kbd_push(KEY_END);    return;
    case 0x4E: kbd_push(KEY_PGDN);   return;
    case 0x4F: kbd_push(KEY_RIGHT);  return;
    case 0x50: kbd_push(KEY_LEFT);   return;
    case 0x51: kbd_push(KEY_DOWN);   return;
    case 0x52: kbd_push(KEY_UP);     return;
    case 0x58: kbd_push('\n');       return;  /* keypad Enter */
    default: break;
    }

    /* Keypad block: digits/punctuation regardless of shift/numlock. */
    if (u >= 0x59 && u <= 0x62) {
        kbd_push(u == 0x62 ? '0' : (int)('1' + (u - 0x59)));
        return;
    }
    switch (u) {
    case 0x54: kbd_push('/'); return;
    case 0x55: kbd_push('*'); return;
    case 0x56: kbd_push('-'); return;
    case 0x57: kbd_push('+'); return;
    case 0x63: kbd_push('.'); return;
    default: break;
    }

    /* Letters: shift XOR caps decides the case. */
    if (u >= 0x04 && u <= 0x1D) {
        int c = 'a' + (u - 0x04);
        if (usb_shift ^ usb_caps)
            c = c - 'a' + 'A';
        kbd_push(c);
        return;
    }

    /* Digit row. */
    if (u >= 0x1E && u <= 0x27) {
        static const char lo[] = "1234567890";
        static const char hi[] = "!@#$%^&*()";
        kbd_push((int)(usb_shift ? hi[u - 0x1E] : lo[u - 0x1E]));
        return;
    }

    /* Punctuation and editing keys. */
    {
        char lo = 0, hi = 0;
        switch (u) {
        case 0x28: lo = '\n'; break;
        case 0x29: lo = 27;   break;
        case 0x2A: lo = '\b'; break;
        case 0x2B: lo = '\t'; break;
        case 0x2C: lo = ' ';  break;
        case 0x2D: lo = '-';  hi = '_'; break;
        case 0x2E: lo = '=';  hi = '+'; break;
        case 0x2F: lo = '[';  hi = '{'; break;
        case 0x30: lo = ']';  hi = '}'; break;
        case 0x31: lo = '\\'; hi = '|'; break;
        case 0x33: lo = ';';  hi = ':'; break;
        case 0x34: lo = '\''; hi = '"'; break;
        case 0x35: lo = '`';  hi = '~'; break;
        case 0x36: lo = ',';  hi = '<'; break;
        case 0x37: lo = '.';  hi = '>'; break;
        case 0x38: lo = '/';  hi = '?'; break;
        default:   return;      /* F1..F12, locks, etc.: no key code */
        }
        kbd_push((int)(usb_shift && hi ? hi : lo));
    }
}

void keyboard_usb_report(const u8 report[8])
{
    irq_disable();
    /* Modifier byte: LCtrl LShift LAlt LGui RCtrl RShift RAlt RGui. */
    usb_ctrl  = (report[0] & 0x01) != 0 || (report[0] & 0x10) != 0;
    usb_shift = (report[0] & 0x02) != 0 || (report[0] & 0x20) != 0;
    usb_alt   = (report[0] & 0x04) != 0 || (report[0] & 0x40) != 0;

    /* A key is a press edge when it appears in this report but was
     * absent from the previous one. */
    for (int i = 2; i < 8; i++) {
        u8 u = report[i];
        if (u == 0) continue;
        int was = 0;
        for (int j = 2; j < 8; j++) {
            if (usb_prev[j] == u) was = 1;
        }
        if (!was)
            usb_key_press(u);
    }
    for (int i = 0; i < 8; i++)
        usb_prev[i] = report[i];
    irq_enable();
}

int keyboard_usb_last_key(void)
{
    return usb_last_key;
}
