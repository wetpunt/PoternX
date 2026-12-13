#include "mouse.h"
#include "io.h"

/*
 * Minimal PS/2 mouse driver.  Packets are collected in the IRQ12 handler;
 * the GUI polls position/buttons once per frame, so no packet queue is
 * needed.  Button edges are counted so a fast click between two frames is
 * still delivered exactly once.
 */

#define MOUSE_TIMEOUT 100000

static int  present;
static int  packet_size = 3;
static u8   packet[4];
static int  packet_index;
static u8   flags;

static i32  cur_x, cur_y;
static u32  screen_w, screen_h;
static u32  buttons;
static u32  presses[3];
static u32  releases[3];
static int  wheel;
static u32  moves;

static int wait_write(void)
{
    for (int i = 0; i < MOUSE_TIMEOUT; i++) {
        if (!(inb(0x64) & 0x02)) {
            return 1;
        }
    }
    return 0;
}

static int wait_read(void)
{
    for (int i = 0; i < MOUSE_TIMEOUT; i++) {
        if (inb(0x64) & 0x01) {
            return 1;
        }
    }
    return 0;
}

static int aux_write(u8 value)
{
    if (!wait_write()) {
        return 0;
    }
    outb(0x64, 0xD4);
    if (!wait_write()) {
        return 0;
    }
    outb(0x60, value);
    return 1;
}

static int aux_read(void)
{
    if (!wait_read()) {
        return -1;
    }
    return inb(0x60);
}

static int aux_cmd(u8 cmd)
{
    int reply;
    if (!aux_write(cmd)) {
        return 0;
    }
    reply = aux_read();
    return reply == 0xFA || reply == 0xFE;
}

static int aux_cmd_arg(u8 cmd, u8 arg)
{
    if (!aux_cmd(cmd)) {
        return 0;
    }
    /* the parameter goes through the same 0xD4 path, without a command echo */
    if (!wait_write()) {
        return 0;
    }
    outb(0x64, 0xD4);
    if (!wait_write()) {
        return 0;
    }
    outb(0x60, arg);
    return aux_read() == 0xFA;
}

static void flush_output(void)
{
    for (int i = 0; i < 64; i++) {
        if (!(inb(0x64) & 0x01)) {
            break;
        }
        (void)inb(0x60);
    }
}

void mouse_set_screen(u32 w, u32 h)
{
    if (w == 0 || h == 0) {
        return;
    }
    screen_w = w;
    screen_h = h;
    if (cur_x < 0) {
        cur_x = 0;
    }
    if (cur_y < 0) {
        cur_y = 0;
    }
    if (cur_x >= (i32)w) {
        cur_x = (i32)w - 1;
    }
    if (cur_y >= (i32)h) {
        cur_y = (i32)h - 1;
    }
}

void mouse_init(u32 w, u32 h)
{
    u8 status;

    present = 0;
    packet_index = 0;
    buttons = 0;
    presses[0] = presses[1] = presses[2] = 0;
    releases[0] = releases[1] = releases[2] = 0;
    wheel = 0;
    moves = 0;
    screen_w = w;
    screen_h = h;
    cur_x = (i32)(w / 2);
    cur_y = (i32)(h / 2);

    /* No i8042 at all (some QEMU configurations): 0xFF on every read. */
    if (inb(0x64) == 0xFF) {
        return;
    }

    flush_output();

    outb(0x64, 0x20);
    if (!wait_read()) {
        return;
    }
    status = inb(0x60);
    status |= 0x02;             /* enable IRQ12 */
    status &= (u8)~0x20;        /* enable the auxiliary clock */
    if (!wait_write()) {
        return;
    }
    outb(0x64, 0x60);
    if (!wait_write()) {
        return;
    }
    outb(0x60, status);

    outb(0x64, 0xA8);           /* enable the auxiliary port */
    flush_output();

    if (!aux_cmd(0xFF)) {       /* reset */
        return;
    }
    /* reset answers with 0xFA, self-test 0xAA, then the device id */
    (void)aux_read();
    (void)aux_read();
    flush_output();

    if (!aux_cmd(0xF6)) {       /* defaults: 100 Hz, 1:1 */
        return;
    }

    /* IntelliMouse magic: sample rates 200, 100, 80, then read the id. */
    if (aux_cmd_arg(0xF3, 200) && aux_cmd_arg(0xF3, 100) &&
        aux_cmd_arg(0xF3, 80)) {
        if (aux_cmd(0xF2)) {
            int id = aux_read();
            if (id == 3 || id == 4) {
                packet_size = 4;
            }
        }
    }
    /* restore a sane sample rate and enable reporting */
    (void)aux_cmd_arg(0xF3, 100);
    if (!aux_cmd(0xF4)) {
        return;
    }
    flush_output();
    present = 1;
}

void mouse_irq(void)
{
    u8 status;
    u8 b;
    i32 dx, dy;

    status = inb(0x64);
    if (!(status & 0x01)) {
        return;
    }
    b = inb(0x60);

    if (!present) {
        return;
    }
    if (packet_index == 0) {
        if (!(b & 0x08)) {
            return;             /* out of sync */
        }
        flags = b;
        packet[0] = b;
        packet_index = 1;
        return;
    }
    packet[packet_index++] = b;
    if (packet_index < packet_size) {
        return;
    }
    packet_index = 0;

    if (flags & 0xC0) {
        return;                 /* X/Y overflow */
    }

    dx = (i32)packet[1];
    dy = (i32)packet[2];
    if (flags & 0x10) dx -= 256;
    if (flags & 0x20) dy -= 256;
    dy = -dy;

    cur_x += dx * 2;
    cur_y += dy * 2;
    if (cur_x < 0) cur_x = 0;
    if (cur_y < 0) cur_y = 0;
    if (cur_x >= (i32)screen_w) cur_x = (i32)screen_w - 1;
    if (cur_y >= (i32)screen_h) cur_y = (i32)screen_h - 1;

    if (dx || dy) {
        moves++;
    }

    if (packet_size == 4) {
        i32 dz = (i32)(i8)packet[3];
        wheel -= dz;
    }

    {
        u32 nb = (u32)(flags & 0x07);
        u32 changed = nb ^ buttons;
        for (int i = 0; i < 3; i++) {
            u32 bit = 1u << i;
            if (changed & bit) {
                if (nb & bit) {
                    presses[i]++;
                } else {
                    releases[i]++;
                }
            }
        }
        buttons = nb;
    }
}

void mouse_set_absolute(u32 raw_x, u32 raw_y, u32 nb, i32 wheel_delta)
{
    if (raw_x > 32767u) raw_x = 32767u;
    if (raw_y > 32767u) raw_y = 32767u;
    i32 nx = screen_w > 1 ? (i32)((u64)raw_x * (screen_w - 1) / 32767u) : 0;
    i32 ny = screen_h > 1 ? (i32)((u64)raw_y * (screen_h - 1) / 32767u) : 0;
    if (nx != cur_x || ny != cur_y) {
        moves++;
    }
    cur_x = nx;
    cur_y = ny;

    nb &= 7u;
    u32 changed = nb ^ buttons;
    for (int i = 0; i < 3; i++) {
        u32 bit = 1u << i;
        if (changed & bit) {
            if (nb & bit) {
                presses[i]++;
            } else {
                releases[i]++;
            }
        }
    }
    buttons = nb;
    wheel -= wheel_delta;
}

int mouse_present(void)   { return present; }
i32 mouse_x(void)         { return cur_x; }
i32 mouse_y(void)         { return cur_y; }
u32 mouse_buttons(void)   { return buttons; }
u32 mouse_move_count(void) { return moves; }

int mouse_take_press(int button)
{
    int got = 0;
    if (button < 0 || button > 2) {
        return 0;
    }
    irq_disable();
    if (presses[button]) {
        presses[button]--;
        got = 1;
    }
    irq_enable();
    return got;
}

int mouse_take_release(int button)
{
    int got = 0;
    if (button < 0 || button > 2) {
        return 0;
    }
    irq_disable();
    if (releases[button]) {
        releases[button]--;
        got = 1;
    }
    irq_enable();
    return got;
}

int mouse_take_wheel(void)
{
    int value;
    irq_disable();
    value = wheel;
    wheel = 0;
    irq_enable();
    return value;
}
