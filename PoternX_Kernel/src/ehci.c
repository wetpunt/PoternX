#include "ehci.h"
#include "console.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "string.h"
#include "keyboard.h"
#include "mouse.h"

/* EHCI operational registers (BAR + CAPLENGTH). */
#define E_CMD       0x00u
#define E_STS       0x04u
#define E_INTR      0x08u
#define E_FRIDX     0x0Cu
#define E_SEG       0x10u
#define E_PERBASE   0x14u
#define E_ASYNC     0x18u
#define E_CFG       0x40u
#define E_PORTSC(n) (0x44u + 4u * (u32)((n) - 1))

#define CMD_RS      (1u << 0)
#define CMD_HCRESET (1u << 1)
#define CMD_PSE     (1u << 4)
#define CMD_ASE     (1u << 5)
#define CMD_IAAD    (1u << 6)

#define STS_INT     (1u << 0)
#define STS_IAA     (1u << 5)
#define STS_HALTED  (1u << 12)
#define STS_ASS     (1u << 15)

#define PORT_CCS    (1u << 0)
#define PORT_PE     (1u << 2)
#define PORT_RESET  (1u << 8)
/* EHCI PORTSC carries no speed bit (bit 9 is reserved): a full/low
 * speed device idles in J state (lines 11:10 == 01, "USB 1.1"), a
 * high-speed device idles in SE0 (00). Linux uses the same test. */
#define PORT_USB11(sc) ((((sc) >> 10) & 3u) == 1u)
#define PORT_OWNER  (1u << 13)

/* qTD token bits (EHCI 3.5.3, little-endian layout). */
#define QTD_TOGGLE      (1u << 31)
#define QTD_LENGTH(t)   (((t) >> 16) & 0x7FFFu)
#define QTD_IOC         (1u << 15)
#define QTD_CERR        (3u << 10)
#define QTD_PID(p)      ((u32)(p) << 8)
#define QTD_ACTIVE      (1u << 7)
#define QTD_ERR_MASK    ((1u << 6) | (1u << 5) | (1u << 4) | (1u << 3))
#define PID_OUT         0u
#define PID_IN          1u
#define PID_SETUP       2u

#define Q_TYPE_QH       (1u << 1)
#define LINK_T          1u

#define QH_SPEED_FS     (0u << 12)
#define QH_SPEED_LS     (1u << 12)
#define QH_SPEED_HS     (2u << 12)
#define QH_HEAD         (1u << 15)
#define QH_MAXPKT(m)    ((u32)(m) << 16)
#define QH_MULT(m)      ((u32)(m) << 30)
#define QH_SMASK        0x000000FFu
#define QH_CMASK        0x0000FF00u
#define QH_HUBADDR(a)   ((u32)(a) << 16)
#define QH_HUBPORT(p)   ((u32)(p) << 24)

#define BOT_CHUNK_SECTORS 4u
#define QTD_POOL        8

/* Queue element transfer descriptor (EHCI 3.5). The first 32 bytes
 * are the hardware-visible part; the remaining fields are the
 * 64-bit-addressing shadow (Appendix B), kept zeroed. */
typedef struct {
    u32 next;        /* +0  phys | T(bit0) */
    u32 alt;         /* +4 */
    u32 token;       /* +8 */
    u32 buf[5];      /* +12 buffer page pointers */
    u32 buf_hi[5];   /* unused, zero */
    /* Pad to a 64-byte stride: link pointers use the low 5 bits as
     * type/T flags, so every qTD address must stay 32-byte aligned. */
    u32 pad[3];
} ehci_qtd_t;

/* Queue head (EHCI 3.6): horizontal link, endpoint characteristics,
 * capabilities, current pointer, then the qTD overlay at +16. */
typedef struct {
    u32 next;        /* +0  phys | type(2) | T(bit0) */
    u32 info1;       /* +4  addr | ep<<7 | speed<<12 | dtc<<14 | head<<15 | maxpkt<<16 */
    u32 info2;       /* +8  caps (uframe masks, hub, MULT) */
    u32 current;     /* +12 current qTD, hardware-owned */
    u32 ov_next;     /* +16 overlay qTD copy */
    u32 ov_alt;      /* +20 */
    u32 ov_token;    /* +24 */
    u32 ov_buf[5];   /* +28 */
    u32 ov_buf_hi[5];
} ehci_qh_t;

static u32 s_mmio;
static u32 s_ops;
static int s_have_ctrl;
static int s_ready;

static u8 s_addr;
static u16 s_vid, s_pid;        /* last enumerated device (scratch) */
static u16 s_mvid, s_mpid;      /* claimed mass-storage device */
static u16 s_ep0max;
static u8 s_bulk_in_ep, s_bulk_out_ep;
static u16 s_bulk_in_max, s_bulk_out_max;
static int s_in_toggle, s_out_toggle;
static u32 s_tag;
static u64 s_sectors;
static u32 s_sectsize;
static char s_vendor[9];
static char s_product[17];

/* HID state (periodic interrupt QHs). High-speed devices are
 * claimed at root ports; full/low-speed ones sit behind a hub (the
 * QH then carries the hub address/port for split transactions).
 * The periodic frame list chains kbd -> pointer -> terminate. */
static u8 s_next_addr;
static u32 s_framelist[1024] __attribute__((aligned(4096)));
static ehci_qh_t s_kbd_qh __attribute__((aligned(128)));
static ehci_qh_t s_ptr_qh __attribute__((aligned(128)));
static int s_periodic_on;
static u8 s_kbd_addr, s_kbd_ep;
static u16 s_kbd_max, s_kbd_vid, s_kbd_pid;
static u32 s_kbd_reports;
static int s_kbd_ready;
static u8 s_ptr_addr, s_ptr_ep;
static u16 s_ptr_max, s_ptr_vid, s_ptr_pid;
static u32 s_ptr_reports;
static u32 s_ptr_x, s_ptr_y, s_ptr_buttons;
static int s_ptr_ready;
static u8 s_kbd_report[64] __attribute__((aligned(4096)));
static u8 s_ptr_report[64] __attribute__((aligned(4096)));

static ehci_qh_t s_head_qh __attribute__((aligned(128)));
static ehci_qh_t s_ctrl_qh __attribute__((aligned(128)));
static ehci_qh_t s_out_qh __attribute__((aligned(128)));
static ehci_qh_t s_in_qh __attribute__((aligned(128)));
static ehci_qtd_t s_qtd[QTD_POOL] __attribute__((aligned(64)));

#define SLOT_CTRL  0   /* control uses slots 0..2 */
#define SLOT_OUT   3
#define SLOT_IN    4
#define SLOT_KBD   5   /* periodic HID qTDs */
#define SLOT_PTR   6

/* Dma buffers on their own pages: a transfer never crosses a page
 * boundary the page-pointer walk did not plan for. */
static u8 s_setup[8] __attribute__((aligned(4096)));
static u8 s_data[4096] __attribute__((aligned(4096)));
static u8 s_bot[512] __attribute__((aligned(4096)));   /* CBW +0, CSW +64 */

static u32 phys(const void *p) { return (u32)(uintptr_t)p; }

static u16 rd16le(const u8 *p) { return (u16)p[0] | ((u16)p[1] << 8); }
static u32 rd32be(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static u32 reg_rd(u32 off) { return *(volatile u32 *)(uintptr_t)(s_ops + off); }
static void reg_wr(u32 off, u32 v) { *(volatile u32 *)(uintptr_t)(s_ops + off) = v; }
static u32 cap_rd(u32 off) { return *(volatile u32 *)(uintptr_t)(s_mmio + off); }

static void trim_copy(char *dst, const u8 *src, int n)
{
    int end = n;
    while (end > 0 && (src[end - 1] == ' ' || src[end - 1] == 0)) end--;
    int i = 0;
    for (; i < end; i++) dst[i] = (char)src[i];
    dst[i] = 0;
}

/* ---- qTD / QH plumbing ---- */

/* Fill one qTD: zero it, point at the buffer, set the token.
 * Returns the physical address to chain from. */
static u32 qtd_build(int slot, u32 pid, u32 bufphys, u32 len, int toggle)
{
    ehci_qtd_t *q = &s_qtd[slot];
    memset(q, 0, sizeof(*q));
    q->alt = LINK_T;
    q->token = (toggle ? QTD_TOGGLE : 0u) | QTD_CERR | QTD_PID(pid) |
               ((len & 0x7FFFu) << 16) | QTD_ACTIVE;
    q->buf[0] = bufphys;
    for (int i = 1; i < 5; i++)
        q->buf[i] = (bufphys & ~0xFFFu) + (u32)i * 4096u;
    return phys(q);
}

/* Link slots [first .. first+n-1], prime the QH overlay with the
 * first qTD, ring the doorbell, and wait for the overlay token to
 * retire. Data toggle is managed per qTD (QH data-toggle-control
 * bit clear), so the overlay token carries the running state.
 * Returns the final overlay token, or 0xFFFFFFFF on timeout. */
static u32 run_chain(volatile ehci_qh_t *qh, int first, int n)
{
    for (int i = 0; i < n; i++) {
        s_qtd[first + i].next =
            (i + 1 < n) ? phys(&s_qtd[first + i + 1]) : LINK_T;
    }
    /* IOC on the last qTD: its completion raises the INT status bit,
     * which is the only reliable end-of-chain signal (the overlay
     * token also goes inactive transiently between packets of a
     * multi-packet qTD). */
    s_qtd[first + n - 1].token |= QTD_IOC;
    ehci_qtd_t *q0 = &s_qtd[first];
    /* Prime the idle QH: the overlay "next" field points at the first
     * qTD to execute (the controller advances through the chain from
     * there), and the current-pointer field is cleared so a stale
     * pointer from the previous transfer is not fetched first. */
    qh->current = 0;
    qh->ov_next = phys(q0);
    qh->ov_alt = LINK_T;
    qh->ov_token = q0->token;
    for (int i = 0; i < 5; i++) {
        qh->ov_buf[i] = q0->buf[i];
        qh->ov_buf_hi[i] = 0;
    }
    __asm__ volatile("" ::: "memory");
    /* Acknowledge the previous doorbell and completion first: the
     * controller stays parked at the list head while IAA is set in
     * USBSTS, and a stale INT would fake completion of this chain. */
    reg_wr(E_STS, STS_IAA | STS_INT);
    reg_wr(E_CMD, reg_rd(E_CMD) | CMD_IAAD);

    /* Completion has three signals, because no single one is
     * trustworthy on its own (QEMU occasionally parks the async
     * engine at the list head with IAA set and the IOC interrupt
     * never delivered, even though the transfer finished):
     *   1. the INT status bit (IOC qTD finished) -- fast path;
     *   2. the overlay token inactive with a terminal error (a
     *      stalled intermediate qTD raises no INT);
     *   3. the overlay token inactive with the byte count drained
     *      and the overlay next pointer at the terminate pointer --
     *      the last qTD retired. This is confirmed by two identical
     *      reads, since the overlay is rewritten between packets of
     *      a multi-packet qTD (where the count is still non-zero).
     * On a timeout the doorbell is re-rung (un-parking a parked
     * engine) a couple of times before giving up on the device: a
     * single missed advance must not disable EHCI for the rest of
     * the boot, which the caller would silently mask by falling
     * back to another disk. The per-attempt deadline is short
     * (200 ticks = 2 s; healthy transfers take milliseconds) so a
     * wedged schedule fails over in seconds, not tens of seconds. */
    for (int attempt = 0; attempt < 3; attempt++) {
        u64 deadline = pit_ticks() + 200;
        u32 prev_tok = 0xFFFFFFFFu;
        for (;;) {
            if (reg_rd(E_STS) & STS_INT) {
                /* Let the final writeback settle before reading it. */
                for (int i = 0; i < 100000 && (qh->ov_token & QTD_ACTIVE); i++)
                    cpu_relax();
                return qh->ov_token;
            }
            u32 tok = qh->ov_token;
            if (!(tok & QTD_ACTIVE)) {
                if (tok & QTD_ERR_MASK)
                    return tok;
                if (QTD_LENGTH(tok) == 0 && (qh->ov_next & LINK_T)) {
                    if (tok == prev_tok)
                        return tok;
                    prev_tok = tok;
                    cpu_relax();
                    continue;
                }
            }
            if (pit_ticks() >= deadline)
                break;
            cpu_relax();
        }
        /* Completed but the INT bit was somehow missed? */
        u32 tok = qh->ov_token;
        if (!(tok & QTD_ACTIVE))
            return tok;
        reg_wr(E_STS, STS_IAA | STS_INT);
        reg_wr(E_CMD, reg_rd(E_CMD) | CMD_IAAD);
    }
    s_ready = 0;    /* wedged schedule: stop trusting the device */
    return 0xFFFFFFFFu;
}

static void qh_setup(volatile ehci_qh_t *qh, u8 addr, u8 ep, u16 maxpkt)
{
    memset((void *)(uintptr_t)qh, 0, sizeof(ehci_qh_t));
    qh->next = LINK_T;
    /* Endpoint number lives at bits 11:8 (bit 7 is inactivate). */
    qh->info1 = (u32)addr | ((u32)ep << 8) | QH_SPEED_HS | QH_MAXPKT(maxpkt);
    qh->ov_next = LINK_T;
    qh->ov_alt = LINK_T;
}

static void qh_set_addr(volatile ehci_qh_t *qh, u8 addr)
{
    qh->info1 = (qh->info1 & ~0x7Fu) | addr;
}
static void qh_set_maxpkt(volatile ehci_qh_t *qh, u16 maxpkt)
{
    qh->info1 = (qh->info1 & ~QH_MAXPKT(0xFFFFu)) | QH_MAXPKT(maxpkt);
}

/* ---- periodic HID (interrupt endpoints) ---- */

/* Periodic QHs poll their endpoint once per frame-list visit. The
 * device speed and (for full-speed devices behind a hub) the hub
 * address/port go into the QH so real hardware issues split
 * transactions through the hub TT; the data-toggle-control bit
 * stays clear, leaving the toggle with the host controller. */
static void periodic_qh_setup(volatile ehci_qh_t *qh, u8 addr, u8 ep,
                              u16 maxpkt, u32 speed,
                              u8 hubaddr, u8 hubport)
{
    qh_setup(qh, addr, ep, maxpkt);
    qh->info1 = (qh->info1 & ~(3u << 12)) | speed;
    qh->info2 = QH_MULT(1) | QH_SMASK | QH_CMASK |
                QH_HUBADDR(hubaddr) | QH_HUBPORT(hubport);
}

/* (Re-)prime a periodic QH with one IN qTD against `report`. */
static void hid_rearm(volatile ehci_qh_t *qh, int slot, u8 *report,
                      u16 maxlen)
{
    u32 qphys = qtd_build(slot, PID_IN, phys(report), maxlen, 0);
    s_qtd[slot].next = LINK_T;
    qh->current = 0;
    qh->ov_next = qphys;
    qh->ov_alt = LINK_T;
    qh->ov_token = s_qtd[slot].token;
    for (int i = 0; i < 5; i++) {
        qh->ov_buf[i] = s_qtd[slot].buf[i];
        qh->ov_buf_hi[i] = 0;
    }
    __asm__ volatile("" ::: "memory");
}

/* Chain the claimed periodic QHs into every frame-list entry and
 * start the periodic schedule. Called once per HID claim. */
static void periodic_link(void)
{
    u32 first = LINK_T;

    if (s_kbd_ready) {
        s_kbd_qh.next = s_ptr_ready ? (phys(&s_ptr_qh) | Q_TYPE_QH)
                                    : LINK_T;
        first = phys(&s_kbd_qh) | Q_TYPE_QH;
    }
    if (s_ptr_ready) {
        s_ptr_qh.next = LINK_T;
        if (!s_kbd_ready) first = phys(&s_ptr_qh) | Q_TYPE_QH;
    }
    for (int i = 0; i < 1024; i++) s_framelist[i] = first;
    __asm__ volatile("" ::: "memory");
    if (!s_periodic_on) {
        reg_wr(E_CMD, reg_rd(E_CMD) | CMD_PSE);
        s_periodic_on = 1;
    }
}

int ehci_hid_poll(void)
{
    int consumed = 0;

    if (s_kbd_ready) {
        u32 tok = s_kbd_qh.ov_token;
        if (!(tok & QTD_ACTIVE)) {       /* a report landed (or error) */
            u32 len = (u32)s_kbd_max - QTD_LENGTH(tok);
            if (!(tok & QTD_ERR_MASK) && len >= 8) {
                keyboard_usb_report(s_kbd_report);
                s_kbd_reports++;
                consumed = 1;
            }
            hid_rearm(&s_kbd_qh, SLOT_KBD, s_kbd_report, s_kbd_max);
        }
    }
    if (s_ptr_ready) {
        u32 tok = s_ptr_qh.ov_token;
        if (!(tok & QTD_ACTIVE)) {
            u32 len = (u32)s_ptr_max - QTD_LENGTH(tok);
            if (!(tok & QTD_ERR_MASK) && len >= 5) {
                s_ptr_x = rd16le(s_ptr_report + 1);
                s_ptr_y = rd16le(s_ptr_report + 3);
                s_ptr_buttons = s_ptr_report[0] & 7u;
                i32 wheel = len >= 6 ? (i32)(i8)s_ptr_report[5] : 0;
                s_ptr_reports++;
                mouse_set_absolute(s_ptr_x, s_ptr_y, s_ptr_buttons, wheel);
                consumed = 1;
            }
            hid_rearm(&s_ptr_qh, SLOT_PTR, s_ptr_report, s_ptr_max);
        }
    }
    return consumed;
}

/* ---- control transfers ---- */

static int ctrl_xfer(u8 reqtype, u8 req, u16 value, u16 index,
                     void *data, u16 len)
{
    int dir_in = (reqtype & 0x80) != 0;
    s_setup[0] = reqtype;
    s_setup[1] = req;
    s_setup[2] = (u8)value;
    s_setup[3] = (u8)(value >> 8);
    s_setup[4] = (u8)index;
    s_setup[5] = (u8)(index >> 8);
    s_setup[6] = (u8)len;
    s_setup[7] = (u8)(len >> 8);

    qtd_build(SLOT_CTRL, PID_SETUP, phys(s_setup), 8, 0);
    int n = 1;
    if (len) {
        qtd_build(SLOT_CTRL + 1, dir_in ? PID_IN : PID_OUT,
                  phys(data), len, 1);
        n = 2;
    }
    /* Status stage runs opposite to the data stage, toggle DATA1. */
    qtd_build(SLOT_CTRL + n, dir_in ? PID_OUT : PID_IN, phys(s_data), 0, 1);
    n++;

    u32 tok = run_chain(&s_ctrl_qh, SLOT_CTRL, n);
    if (tok == 0xFFFFFFFFu || (tok & QTD_ERR_MASK))
        return -1;
    return 0;
}

static int get_desc(u8 addr, u16 ep0max, u8 type, u8 idx, u8 *buf, u16 len)
{
    (void)addr;
    (void)ep0max;
    return ctrl_xfer(0x80, 6, (u16)(((u16)type << 8) | idx), 0, buf, len);
}

/* ---- BOT mass storage ---- */

typedef struct {
    u32 sig;
    u32 tag;
    u32 data_len;
    u8 flags;
    u8 lun;
    u8 cmd_len;
    u8 cmd[16];
} PACKED cbw_t;

typedef struct {
    u32 sig;
    u32 tag;
    u32 residue;
    u8 status;
} PACKED csw_t;

static void clear_halt(u8 epaddr)
{
    ctrl_xfer(0x02, 1, 0, epaddr, NULL, 0);   /* CLEAR_FEATURE(ENDPOINT_HALT) */
}

/* One bulk stage through a QH. On success returns 0 and (when
 * done_out is set) the byte count actually moved. */
static int bulk_stage(volatile ehci_qh_t *qh, int slot, int dir_in,
                      u32 bufphys, u32 len, int *toggle, u16 maxpkt,
                      u32 *done_out)
{
    qtd_build(slot, dir_in ? PID_IN : PID_OUT, bufphys, len, *toggle);
    u32 tok = run_chain(qh, slot, 1);
    if (tok == 0xFFFFFFFFu || (tok & QTD_ERR_MASK)) {
        clear_halt((u8)((dir_in ? 0x80u : 0u) | (u8)(slot == SLOT_IN ? s_bulk_in_ep : s_bulk_out_ep)));
        *toggle = 0;
        return -1;
    }
    u32 done = len - QTD_LENGTH(tok);
    if (done_out) *done_out = done;
    if (done && maxpkt) {
        u32 packets = (done + maxpkt - 1u) / maxpkt;
        if (packets & 1u) *toggle ^= 1;
    }
    return 0;
}

/* Run one SCSI command. Returns the CSW status (0 = ok) or <0. */
static int scsi_cmd(const u8 *cdb, u8 cdb_len, void *data, u32 data_len,
                    int dir_in)
{
    volatile cbw_t *cbw = (volatile cbw_t *)(uintptr_t)s_bot;
    volatile csw_t *csw = (volatile csw_t *)(uintptr_t)(s_bot + 64);
    memset(s_bot, 0, 128);

    cbw->sig = 0x43425355u;                 /* USBC */
    cbw->tag = ++s_tag;
    cbw->data_len = data_len;
    cbw->flags = dir_in ? 0x80 : 0x00;
    cbw->lun = 0;
    cbw->cmd_len = cdb_len;
    for (u8 i = 0; i < cdb_len && i < 16; i++) cbw->cmd[i] = cdb[i];

    int rc = bulk_stage(&s_out_qh, SLOT_OUT, 0, phys(s_bot), sizeof(cbw_t),
                        &s_out_toggle, s_bulk_out_max, NULL);
    if (rc != 0) return rc;
    if (data_len) {
        rc = bulk_stage(dir_in ? &s_in_qh : &s_out_qh,
                        dir_in ? SLOT_IN : SLOT_OUT, dir_in,
                        phys(data), data_len,
                        dir_in ? &s_in_toggle : &s_out_toggle,
                        dir_in ? s_bulk_in_max : s_bulk_out_max, NULL);
        if (rc != 0) return rc;
    }
    rc = bulk_stage(&s_in_qh, SLOT_IN, 1, phys(s_bot + 64), sizeof(csw_t),
                    &s_in_toggle, s_bulk_in_max, NULL);
    if (rc != 0) return rc;
    if (csw->sig != 0x53425355u || csw->tag != s_tag) return -3;
    if (csw->status != 0) {
        clear_halt((u8)(0x80u | s_bulk_in_ep));
        clear_halt(s_bulk_out_ep);
        s_in_toggle = 0;
        s_out_toggle = 0;
    }
    return (int)csw->status;
}

static void scsi_wait_ready(void)
{
    u8 cdb[6] = { 0x00, 0, 0, 0, 0, 0 };    /* TEST UNIT READY */
    for (int i = 0; i < 30; i++) {
        if (scsi_cmd(cdb, 6, NULL, 0, 1) == 0) return;
        pit_sleep_ms(100);
    }
}

static int bot_setup(void)
{
    scsi_wait_ready();

    u8 cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x12;                          /* INQUIRY */
    cdb[4] = 36;
    if (scsi_cmd(cdb, 6, s_data, 36, 1) != 0) return -1;
    trim_copy(s_vendor, s_data + 8, 8);
    trim_copy(s_product, s_data + 16, 16);

    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x25;                          /* READ CAPACITY(10) */
    if (scsi_cmd(cdb, 10, s_data, 8, 1) != 0) return -1;
    s_sectors = (u64)rd32be(s_data) + 1;
    s_sectsize = rd32be(s_data + 4);
    if (s_sectsize != 512) return -1;
    return 0;
}

static int bot_rw(u32 lba, u16 count, void *buf, int is_write)
{
    if (!s_ready) return -1;
    if ((u64)lba + count > s_sectors) return -1;
    while (count) {
        u16 chunk = count > BOT_CHUNK_SECTORS ? BOT_CHUNK_SECTORS : count;
        u8 cdb[10];
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = is_write ? 0x2A : 0x28;    /* WRITE(10) / READ(10) */
        cdb[2] = (u8)(lba >> 24);
        cdb[3] = (u8)(lba >> 16);
        cdb[4] = (u8)(lba >> 8);
        cdb[5] = (u8)lba;
        cdb[7] = (u8)(chunk >> 8);
        cdb[8] = (u8)chunk;
        int rc = scsi_cmd(cdb, 10, buf, (u32)chunk * 512u, !is_write);
        if (rc != 0) return -1;
        lba += chunk;
        count = (u16)(count - chunk);
        buf = (void *)((u8 *)buf + (uintptr_t)chunk * 512u);
    }
    return 0;
}

int ehci_available(void) { return s_ready; }

int ehci_read_sectors(u32 lba, u16 count, void *buf)
{
    return bot_rw(lba, count, buf, 0);
}

int ehci_write_sectors(u32 lba, u16 count, const void *buf)
{
    return bot_rw(lba, count, (void *)buf, 1);
}

void ehci_print_status(void)
{
    if (!s_have_ctrl) {
        kputs("ehci: no EHCI controller\n");
        return;
    }
    if (!s_ready && !s_kbd_ready && !s_ptr_ready) {
        kputs("ehci: EHCI controller present, no device\n");
        return;
    }
    if (s_ready) {
        kprintf("ehci: mass storage %#x:%04x \"%s %s\", %llu sectors x %u B\n",
                (unsigned)s_mvid, (unsigned)s_mpid, s_vendor, s_product,
                (unsigned long long)s_sectors, (unsigned)s_sectsize);
    }
    if (s_ptr_ready) {
        ehci_hid_poll();
        kprintf("ehci: HID pointer %#x:%04x addr %u, %u report(s), "
                "last x=%u y=%u buttons=%u\n",
                (unsigned)s_ptr_vid, (unsigned)s_ptr_pid, s_ptr_addr,
                (unsigned)s_ptr_reports, (unsigned)s_ptr_x,
                (unsigned)s_ptr_y, (unsigned)s_ptr_buttons);
    }
    if (s_kbd_ready) {
        ehci_hid_poll();
        kprintf("ehci: HID keyboard %#x:%04x addr %u, %u report(s), "
                "last key=%u\n",
                (unsigned)s_kbd_vid, (unsigned)s_kbd_pid, s_kbd_addr,
                (unsigned)s_kbd_reports,
                (unsigned)keyboard_usb_last_key());
    }
}

/* ---- enumeration ----------------------------------------------------- */

/* Reset one root port. Returns nonzero when a high-speed device is
 * present and enabled afterwards. */
static int port_reset_hs(int n)
{
    u32 sc = reg_rd(E_PORTSC(n));
    if (!(sc & PORT_CCS)) return 0;
    if (sc & PORT_OWNER) return 0;          /* companion owns it */

    /* Assert reset, hold it, then deassert in software: EHCI leaves
     * the bit set until SW clears it, at which point the controller
     * enables the port and advertises its speed. */
    reg_wr(E_PORTSC(n), sc | PORT_RESET);
    pit_sleep_ms(60);
    sc = reg_rd(E_PORTSC(n));
    reg_wr(E_PORTSC(n), sc & ~PORT_RESET);
    pit_sleep_ms(10);

    /* A full/low-speed device idles in J state. QEMU never sets the
     * port-enable bit for those on an EHCI root port (and its device
     * lookup requires it), so claim them only behind a hub; do not
     * burn the full enable timeout here. */
    if (PORT_USB11(reg_rd(E_PORTSC(n)))) return 0;

    u64 deadline = pit_ticks() + 500;
    do {
        sc = reg_rd(E_PORTSC(n));
    } while (!(sc & PORT_PE) && pit_ticks() < deadline);
    if (!(sc & PORT_PE)) return 0;
    return !PORT_USB11(sc);                  /* HS device enabled */
}

static u8 s_hub_addr;
static u32 s_hub_speed;

/* Point a QH at a device speed (and TT hub location when behind a
 * hub; root-port devices pass hubaddr 0). */
static void qh_set_speed_hub(volatile ehci_qh_t *qh, u32 speed,
                             u8 hubaddr, u8 hubport)
{
    qh->info1 = (qh->info1 & ~(3u << 12)) | speed;
    qh->info2 = QH_HUBADDR(hubaddr) | QH_HUBPORT(hubport);
}

/* Enumerate the device sitting at the default address (its port has
 * just been reset), assign it the next bus address, and claim it by
 * class: mass storage (1), HID pointer (2), HID keyboard (4), hub
 * (8, downstream ports handled by the caller). `speed`/`hubaddr`/
 * `hubport` describe the QH programming for this device. */
static int enumerate_device(u32 speed, u8 hubaddr, u8 hubport)
{
    /* Default-address probe: learn the control endpoint packet size. */
    qh_setup(&s_ctrl_qh, 0, 0, 8);
    qh_set_speed_hub(&s_ctrl_qh, speed, hubaddr, hubport);
    s_ctrl_qh.next = phys(&s_out_qh) | Q_TYPE_QH;
    if (get_desc(0, 8, 1, 0, s_data, 8) != 0) return 0;
    u16 ep0max = s_data[7];
    if (ep0max == 0 || ep0max > 64) ep0max = 8;
    s_ep0max = ep0max;
    qh_set_maxpkt(&s_ctrl_qh, ep0max);

    /* Assign our address, then read the full descriptors. */
    u8 addr = ++s_next_addr;
    if (!addr || addr == 0x7F) return 0;
    if (ctrl_xfer(0x00, 5, addr, 0, NULL, 0) != 0) return 0;
    qh_set_addr(&s_ctrl_qh, addr);
    pit_sleep_ms(20);
    if (get_desc(addr, ep0max, 1, 0, s_data, 18) != 0) return 0;
    if (s_data[0] != 18 || s_data[1] != 1) return 0;
    s_vid = rd16le(s_data + 8);
    s_pid = rd16le(s_data + 10);
    u16 vid = s_vid, pid = s_pid;
    u8 devclass = s_data[4];

    if (get_desc(addr, ep0max, 2, 0, s_data, 9) != 0) return 0;
    u32 total = rd16le(s_data + 2);
    if (total < 9 || total > 4000) return 0;
    if (get_desc(addr, ep0max, 2, 0, s_data, (u16)total) != 0) return 0;

    int is_mass = 0, is_hub = (devclass == 0x09), is_ptr = 0, is_kbd = 0;
    u8 m_in = 0, m_out = 0, p_ep = 0, k_ep = 0, kbd_iface = 0;
    u16 m_inmax = 0, m_outmax = 0, p_max = 0, k_max = 0;
    int cur_ptr = 0, cur_kbd = 0;   /* endpoints belong to the last
                                       interface descriptor seen */
    u32 off = s_data[0];                    /* skip the config header */
    while (off + 2 <= total) {
        u8 dlen = s_data[off];
        u8 dtype = s_data[off + 1];
        if (dlen < 2) break;
        if (dtype == 4 && dlen >= 9) {          /* interface */
            u8 ifnum = s_data[off + 2];
            u8 cls = s_data[off + 5];
            u8 sub = s_data[off + 6];
            u8 proto = s_data[off + 7];
            if (cls == 0x08 && sub == 0x06) is_mass = 1;
            if (cls == 0x09) is_hub = 1;
            /* Report-protocol HID pointer (class 03, protocol 0) and
             * boot-protocol HID keyboard (03/01/01), as in usb.c. */
            cur_ptr = (cls == 0x03 && proto == 0);
            cur_kbd = (cls == 0x03 && sub == 0x01 && proto == 0x01);
            if (cur_ptr) is_ptr = 1;
            if (cur_kbd) { is_kbd = 1; kbd_iface = ifnum; }
        } else if (dtype == 5 && dlen >= 7) {   /* endpoint */
            u8 eaddr = s_data[off + 2];
            u8 attr = s_data[off + 3] & 3;
            u16 maxp = rd16le(s_data + off + 4) & 0x7FF;
            if (!maxp) continue;
            if (attr == 2) {                    /* bulk */
                if (eaddr & 0x80) {
                    m_in = eaddr & 0x0F;
                    m_inmax = maxp;
                } else {
                    m_out = eaddr & 0x0F;
                    m_outmax = maxp;
                }
            } else if (attr == 3 && (eaddr & 0x80)) {   /* interrupt IN */
                if (cur_ptr && !p_ep) {
                    p_ep = eaddr & 0x0F;
                    p_max = maxp;
                } else if (cur_kbd && !k_ep) {
                    k_ep = eaddr & 0x0F;
                    k_max = maxp;
                }
            }
        }
        off += dlen;
    }
    if ((!is_mass || !m_in || !m_out) && !is_hub &&
        (!is_ptr || !p_ep) && (!is_kbd || !k_ep))
        return 0;

    if (ctrl_xfer(0x00, 9, s_data[5], 0, NULL, 0) != 0) return 0;

    int found = 0;
    if (is_mass && m_in && m_out && !s_ready) {
        s_addr = addr;
        s_mvid = vid;
        s_mpid = pid;
        s_bulk_in_ep = m_in;
        s_bulk_out_ep = m_out;
        s_bulk_in_max = m_inmax;
        s_bulk_out_max = m_outmax;
        s_in_toggle = 0;
        s_out_toggle = 0;
        qh_setup(&s_out_qh, addr, m_out, m_outmax);
        qh_set_speed_hub(&s_out_qh, speed, hubaddr, hubport);
        s_out_qh.next = phys(&s_in_qh) | Q_TYPE_QH;
        qh_setup(&s_in_qh, addr, m_in, m_inmax);
        qh_set_speed_hub(&s_in_qh, speed, hubaddr, hubport);
        s_in_qh.next = phys(&s_head_qh) | Q_TYPE_QH;

        if (bot_setup() == 0) {
            s_ready = 1;
            kprintf("ehci: EHCI mass storage ready (MMIO %#x, %s %s, %llu sectors)\n",
                    (unsigned)s_mmio, s_vendor, s_product,
                    (unsigned long long)s_sectors);
            found |= 1;
        }
    }
    if (is_hub && !s_hub_addr) {
        s_hub_addr = addr;
        s_hub_speed = speed;
        found |= 8;
    }
    if (is_ptr && p_ep && !s_ptr_ready) {
        s_ptr_addr = addr;
        s_ptr_ep = p_ep;
        s_ptr_max = p_max > 64 ? 64 : p_max;
        if (!s_ptr_max) s_ptr_max = 8;
        s_ptr_vid = vid;
        s_ptr_pid = pid;
        periodic_qh_setup(&s_ptr_qh, addr, p_ep, s_ptr_max, speed,
                          hubaddr, hubport);
        s_ptr_ready = 1;
        hid_rearm(&s_ptr_qh, SLOT_PTR, s_ptr_report, s_ptr_max);
        periodic_link();
        kprintf("ehci: HID pointer ready (addr %u)\n", addr);
        found |= 2;
    }
    if (is_kbd && k_ep && !s_kbd_ready) {
        /* Ask for the boot protocol (8-byte reports), as in usb.c. */
        ctrl_xfer(0x21, 0x0B, 0, kbd_iface, NULL, 0);
        s_kbd_addr = addr;
        s_kbd_ep = k_ep;
        s_kbd_max = k_max > 64 ? 64 : k_max;
        if (s_kbd_max < 8) s_kbd_max = 8;
        s_kbd_vid = vid;
        s_kbd_pid = pid;
        periodic_qh_setup(&s_kbd_qh, addr, k_ep, s_kbd_max, speed,
                          hubaddr, hubport);
        s_kbd_ready = 1;
        hid_rearm(&s_kbd_qh, SLOT_KBD, s_kbd_report, s_kbd_max);
        periodic_link();
        kprintf("ehci: HID keyboard ready (addr %u)\n", addr);
        found |= 4;
    }
    return found;
}

/* Point the control QH at the hub (its own address/speed) so hub
 * class requests reach it after a downstream enumeration moved
 * the control QH to another device. */
static void ctrl_to_hub(void)
{
    qh_set_addr(&s_ctrl_qh, s_hub_addr);
    qh_set_speed_hub(&s_ctrl_qh, s_hub_speed, 0, 0);
    s_ctrl_qh.next = phys(&s_out_qh) | Q_TYPE_QH;
}

/* Enumerate whatever sits behind the claimed hub: power and reset
 * each downstream port, then enumerate the device on it (usually
 * full-speed; its QHs carry the hub address/port). */
static int enumerate_hub_ports(void)
{
    int found = 0;

    ctrl_to_hub();
    if (ctrl_xfer(0xA0, 6, (0x29 << 8), 0, s_data, 64) != 0) return 0;
    u32 nports = s_data[2];
    if (!nports || nports > 15) nports = 4;

    for (u32 port = 1; port <= nports; port++) {
        ctrl_to_hub();
        if (ctrl_xfer(0xA0, 0, 0, (u16)port, s_data, 4) != 0) continue;
        u32 status = rd16le(s_data);
        if (!(status & 0x0001u)) continue;          /* not connected */
        /* Power the port, reset the device, wait for enable. */
        ctrl_xfer(0x23, 1, 8, (u16)port, NULL, 0); /* PORT_POWER */
        ctrl_xfer(0x23, 1, 4, (u16)port, NULL, 0); /* PORT_RESET */
        pit_sleep_ms(60);
        u32 speed = QH_SPEED_FS;
        int enabled = 0;
        for (int i = 0; i < 20; i++) {
            ctrl_to_hub();
            if (ctrl_xfer(0xA0, 0, 0, (u16)port, s_data, 4) != 0) break;
            status = rd16le(s_data);
            if (status & 0x0002u) {                 /* PORT_ENABLE */
                enabled = 1;
                if (status & 0x0200u) speed = QH_SPEED_LS;
                else if (status & 0x0400u) speed = QH_SPEED_HS;
                break;
            }
            pit_sleep_ms(10);
        }
        if (!enabled) continue;
        ctrl_xfer(0x23, 1, 20, (u16)port, NULL, 0); /* C_PORT_RESET */
        pit_sleep_ms(20);
        found |= enumerate_device(speed, s_hub_addr, (u8)port);
    }
    return found;
}

/* Enumerate the (high-speed) device on one root port; a hub there
 * fans out to its downstream ports. Returns the claim bitmask. */
static int enumerate_port(int n)
{
    if (!port_reset_hs(n)) return 0;
    pit_sleep_ms(20);

    int found = enumerate_device(QH_SPEED_HS, 0, 0);
    if (found & 8) found |= enumerate_hub_ports();
    return found;
}

void ehci_init(void)
{
    pci_dev_t dev;
    if (!pci_find_class(0x0C0320, &dev)) return;

    u64 bar = pci_bar(&dev, 0);
    s_mmio = (u32)(bar & ~0xFull);              /* BAR0 is MMIO by spec */
    if (!s_mmio) return;
    pci_enable(&dev);

    u32 cap0 = cap_rd(0);
    u8 caplen = (u8)cap0;
    u16 version = (u16)(cap0 >> 16);
    if ((version >> 8) == 0) return;
    s_ops = s_mmio + caplen;
    u32 nports = cap_rd(4) & 0xFu;
    if (!nports) nports = 1;
    if (nports > 15) nports = 15;

    /* Reset, then program the static schedule. Keep the firmware
     * interrupt-threshold setting (bits 22:16) across the reset. */
    u32 itc = reg_rd(E_CMD) & (0x7Fu << 16);
    if (!itc) itc = 8u << 16;
    reg_wr(E_CMD, CMD_HCRESET);
    u64 deadline = pit_ticks() + 1000;
    while ((reg_rd(E_CMD) & CMD_HCRESET) && pit_ticks() < deadline)
        cpu_relax();
    if (reg_rd(E_CMD) & CMD_HCRESET) return;

    /* Any high-speed-capable port not already handed to a companion? */
    int claimable = 0;
    for (u32 p = 1; p <= nports; p++) {
        u32 sc = reg_rd(E_PORTSC((int)p));
        if ((sc & PORT_CCS) && !(sc & PORT_OWNER)) claimable = 1;
    }

    reg_wr(E_STS, 0xFFFFFFFFu);
    reg_wr(E_INTR, 0);
    reg_wr(E_FRIDX, 0);
    reg_wr(E_SEG, 0);                           /* all DMA below 4 GiB */
    for (int i = 0; i < 1024; i++) s_framelist[i] = LINK_T;
    reg_wr(E_PERBASE, phys(s_framelist));       /* periodic schedule off
                                                   until a HID claim */

    memset(&s_head_qh, 0, sizeof(s_head_qh));
    s_head_qh.info1 = QH_HEAD | QH_SPEED_HS;
    s_head_qh.next = phys(&s_ctrl_qh) | Q_TYPE_QH;
    s_head_qh.ov_next = LINK_T;
    s_head_qh.ov_alt = LINK_T;
    qh_setup(&s_ctrl_qh, 0, 0, 8);
    s_ctrl_qh.next = phys(&s_out_qh) | Q_TYPE_QH;
    qh_setup(&s_out_qh, 0, 1, 512);
    s_out_qh.next = phys(&s_in_qh) | Q_TYPE_QH;
    qh_setup(&s_in_qh, 0, 1, 512);
    s_in_qh.next = phys(&s_head_qh) | Q_TYPE_QH;

    reg_wr(E_ASYNC, phys(&s_head_qh));
    /* Route the root ports to EHCI only when it owns a connected
     * high-speed-capable port; otherwise leave routing to the
     * companion controllers (UHCI keeps its full/low-speed device). */
    if (claimable) reg_wr(E_CFG, 1);
    s_have_ctrl = 1;
    reg_wr(E_CMD, itc | CMD_RS | CMD_ASE);

    deadline = pit_ticks() + 500;
    while (!(reg_rd(E_STS) & STS_ASS) && pit_ticks() < deadline)
        cpu_relax();

    kprintf("ehci: EHCI controller at %02x:%02x.%x, %u port(s)\n",
            dev.bus, dev.dev, dev.func, (unsigned)nports);

    int found_any = 0;
    for (u32 p = 1; p <= nports; p++) {
        if (enumerate_port((int)p)) found_any = 1;
    }
    if (!found_any)
        kputs("ehci: EHCI controller ready, no supported device\n");
}
