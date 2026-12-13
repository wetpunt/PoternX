#include "xhci.h"
#include "console.h"
#include "io.h"
#include "keyboard.h"
#include "heap.h"
#include "mouse.h"
#include "pci.h"
#include "pit.h"
#include "string.h"

/* Capability registers (BAR0 + 0). */
#define CAP_BASE        0x00u   /* CAPLENGTH[7:0] | HCIVERSION[31:16] */
#define CAP_PARAMS1     0x04u   /* MaxSlots[7:0] MaxPorts[31:24] */
#define CAP_DBOFF       0x14u
#define CAP_RTSOFF      0x18u

/* Operational registers (BAR0 + CAPLENGTH). */
#define OP_CMD          0x00u
#define OP_STS          0x04u
#define OP_CRCR         0x18u
#define OP_DCBAAP       0x30u
#define OP_CONFIG       0x38u
#define OP_PORTSC(p)    (0x400u + 0x10u * (u32)((p) - 1))

#define CMD_RUN         (1u << 0)
#define CMD_RESET       (1u << 1)

#define STS_HALT        (1u << 0)
#define STS_CNR         (1u << 11)      /* controller not ready */

/* PORTSC bits and the speed encoding in bits 13:10. */
#define PORT_CCS        (1u << 0)
#define PORT_PE         (1u << 1)
#define PORT_RESET      (1u << 4)
#define PORT_POWER      (1u << 9)
#define PORT_SPEED(sc)  (((sc) >> 10) & 0xFu)
#define SPEED_FS        1u
#define SPEED_LS        2u
#define SPEED_HS        3u
#define SPEED_SS        4u
#define PORT_CHANGE     ((1u << 17) | (1u << 18) | (1u << 19) | (1u << 20) | \
                         (1u << 21) | (1u << 22) | (1u << 23))

/* Runtime interrupter 0 registers (runtime base + 0x20). */
#define IR_IMAN         0x00u
#define IR_ERSTSZ       0x08u
#define IR_ERSTBA       0x10u
#define IR_ERDP         0x18u
#define ERDP_EHB        (1u << 3)       /* write 1 to clear "handler busy" */

/* TRB types (control dword bits 15:10). */
#define TT_NORMAL       1u
#define TT_SETUP        2u
#define TT_DATA         3u
#define TT_STATUS       4u
#define TT_LINK         6u
#define TT_ENABLE_SLOT  9u
#define TT_DISABLE_SLOT 10u
#define TT_ADDR_DEV     11u
#define TT_CONFIG_EP    12u
#define ET_TRANSFER     32u
#define ET_CMD_COMPLETE 33u

#define TRB_CYCLE       (1u << 0)
#define TRB_TC          (1u << 1)       /* Link TRB: toggle cycle */
#define TRB_IOC         (1u << 5)
#define TRB_IDT         (1u << 6)
#define TRB_DIR_IN      (1u << 16)
#define TRB_TRT_IN      (1u << 16)      /* Setup TRB transfer type */
#define TRB_TRT_NONE    (3u << 16)
#define TRB_TYPE(t)     ((u32)(t) << 10)
#define TRB_TD_SIZE(n)  (((u32)(n) & 0x1Fu) << 17)

#define EP_TYPE_CTRL    4u
#define EP_TYPE_INT_IN  7u
#define EP_TYPEF(t)     ((u32)(t) << 3)
#define TRB_ISP         (1u << 2)
#define MAX_SLOTS       32u
#define RING_N          64              /* TRBs per ring, last is Link */
#define ER_N            256             /* event ring TRBs (one segment) */
#define CTX_SIZE        2048
#define DCBAA_N         256

typedef struct {
    u64 ptr;
    u32 len;                            /* length/flags (events: residual|cc) */
    u32 ctrl;                           /* cycle/type/slot/epid */
} PACKED trb_t;

typedef struct {
    trb_t *base;
    int enq;                            /* next free index */
    int cycle;                          /* producer cycle state */
} ring_t;

static u32 s_mmio;
static u32 s_ops;
static u32 s_db;                        /* doorbell array base */
static u32 s_rt;                        /* runtime regs base */
static int s_have_ctrl;

/* DMA structures live on the heap (identity mapped, below 4 GiB):
 * as statics they inflated .bss past the free block OVMF offers
 * at the kernel link address 0x100000, breaking the UEFI boot.
 * Allocations are never freed; devices are zeroed on disable. */
static u64 *s_dcbaa;
static trb_t *s_cmdring;
static trb_t *s_evring;
static u64 *s_erst;                     /* base, size */

static ring_t s_cmd;
static int s_ev_deq, s_ev_cycle = 1;
static int s_cmd_slot;                  /* last command-completion slot */
static int s_cmd_ccode;
static unsigned s_cmd_seq;              /* bumped per completion event */

#define MAXDEV 4
typedef struct {
    int used;
    int slot;
    u32 speed;                          /* PORTSC speed code */
    u16 vid, pid;
    int is_kbd;
    u8 epnum;                           /* interrupt-IN endpoint number */
    u8 epid;                            /* xHCI endpoint ID (2*n+1) */
    u8 interval;
    u16 epmax;                          /* EP0 max packet (control TDs) */
    u16 imax;                           /* interrupt-IN max packet */
    ring_t ep0ring;
    ring_t intr_ring;
    int armed;                          /* interrupt TRB outstanding */
    int ep0_done;                       /* EP0 completion code, 0=pending */
    int intr_done;                      /* interrupt completion code, 0=pending */
    u32 intr_residual;
    u32 reports;
    u32 last_x, last_y, last_buttons;
    trb_t ep0_trbs[RING_N] __attribute__((aligned(64)));
    trb_t int_trbs[RING_N] __attribute__((aligned(64)));
    u8 dev_ctx[CTX_SIZE] __attribute__((aligned(64)));
    u8 in_ctx[CTX_SIZE] __attribute__((aligned(64)));
    u8 report[64] __attribute__((aligned(64)));
} xdev_t;

static xdev_t *s_dev;
static u8 *s_data;

static u32 phys(const void *p) { return (u32)(uintptr_t)p; }
static u16 rd16le(const u8 *p) { return (u16)p[0] | ((u16)p[1] << 8); }

/* Zeroed heap block aligned to 64 bytes (ring/context/DCBAA
 * alignment). The few slack bytes before the aligned pointer are
 * leaked with the block; nothing here is ever freed. */
static void *alloc64(size_t n)
{
    u8 *p = kzalloc(n + 63);
    if (!p) return NULL;
    return (void *)(((uintptr_t)p + 63u) & ~(uintptr_t)63u);
}

static u32 mmio_rd(u32 base, u32 off)
{
    return *(volatile u32 *)(uintptr_t)(base + off);
}
static void mmio_wr(u32 base, u32 off, u32 v)
{
    *(volatile u32 *)(uintptr_t)(base + off) = v;
}
static void wr64(u32 base, u32 off, u64 v)
{
    mmio_wr(base, off, (u32)v);
    mmio_wr(base, off + 4, (u32)(v >> 32));
}
static void op_wr(u32 off, u32 v) { mmio_wr(s_ops, off, v); }
static u32 op_rd(u32 off) { return mmio_rd(s_ops, off); }

static void db_ring(int target, u32 value)
{
    __asm__ volatile("" ::: "memory");
    mmio_wr(s_db, 4u * (u32)target, value);
}

/* Enqueue one TRB. `ctrl` carries type/flags without the cycle bit;
 * the ring helper inserts a Link TRB at the segment end and folds
 * the producer cycle state there (Link TRB carries the outgoing
 * cycle plus the toggle bit, per spec 6.4.4). */
static void ring_put(ring_t *r, u64 ptr, u32 len, u32 ctrl)
{
    if (r->enq == RING_N - 1) {
        trb_t *lt = &r->base[RING_N - 1];
        lt->ptr = phys(r->base);
        lt->len = 0;
        lt->ctrl = TRB_CYCLE * (u32)r->cycle | TRB_TC | TRB_TYPE(TT_LINK);
        r->enq = 0;
        r->cycle ^= 1;
        __asm__ volatile("" ::: "memory");
    }
    trb_t *t = &r->base[r->enq++];
    t->ptr = ptr;
    t->len = len;
    t->ctrl = ctrl | TRB_CYCLE * (u32)r->cycle;
    __asm__ volatile("" ::: "memory");
}

/* Harvest every pending event-ring entry. Command completions are
 * recorded (slot/ccode/sequence); transfer events mark the owning
 * device's endpoint done with its residual count. Port-status and
 * other events are drained and ignored (we poll ports ourselves). */
static void poll_events(void)
{
    for (;;) {
        trb_t *e = &s_evring[s_ev_deq];
        __asm__ volatile("" ::: "memory");
        if (!((int)(e->ctrl & 1u) == s_ev_cycle)) break;
        u32 type = (e->ctrl >> 10) & 0x3Fu;
        u32 slot = (e->ctrl >> 24) & 0xFFu;
        u32 epid = (e->ctrl >> 16) & 0x1Fu;
        u32 ccode = (e->len >> 24) & 0xFFu;

        if (type == ET_CMD_COMPLETE) {
            s_cmd_slot = (int)slot;
            s_cmd_ccode = (int)ccode;
            s_cmd_seq++;
        } else if (type == ET_TRANSFER) {
            for (int i = 0; i < MAXDEV; i++) {
                xdev_t *d = &s_dev[i];
                if (d->used && d->slot == (int)slot) {
                    if (epid == 1u) {
                        d->ep0_done = (int)ccode;
                        d->intr_residual = e->len & 0xFFFFFFu;
                    } else if (epid == d->epid) {
                        d->intr_done = (int)ccode;
                        d->intr_residual = e->len & 0xFFFFFFu;
                    }
                }
            }
        }

        s_ev_deq++;
        if (s_ev_deq == ER_N) {
            s_ev_deq = 0;
            s_ev_cycle ^= 1;
        }
        wr64(s_rt, 0x20u + IR_ERDP, (u64)phys(&s_evring[s_ev_deq]) | ERDP_EHB);
    }
}

/* Run one command-ring TRB and wait for its completion event.
 * Returns the completion code (1 = success) and, for Enable Slot,
 * the assigned slot id in *slot_out. */
static int run_cmd(u32 type, u64 ptr, u32 ctrl_extra, int want_slot,
                   int *slot_out)
{
    unsigned seq0 = s_cmd_seq;
    ring_put(&s_cmd, ptr, 0, TRB_TYPE(type) | ctrl_extra);
    db_ring(0, 0);

    u64 deadline = pit_ticks() + 300;
    for (;;) {
        poll_events();
        if (s_cmd_seq != seq0) {
            if (s_cmd_ccode == 1 && want_slot < 0)
                /* any slot completion for slot-less commands */;
            if (s_cmd_slot == want_slot || want_slot < 0 ||
                type == TT_ENABLE_SLOT) {
                if (slot_out) *slot_out = s_cmd_slot;
                return s_cmd_ccode;
            }
            seq0 = s_cmd_seq;           /* someone else's completion */
            continue;
        }
        if (pit_ticks() >= deadline) return -1;
        cpu_relax();
    }
}

static u32 td_size_for(u32 len, u32 maxpkt)
{
    u32 n = maxpkt ? (len + maxpkt - 1u) / maxpkt : 1u;
    if (n > 31u) n = 31u;
    if (!n) n = 1u;
    return TRB_TD_SIZE(n);
}

/* Synchronous EP0 control transfer against a slot. Returns 0 on
 * success (completion code 1). */
static int ctrl_xfer(xdev_t *d, u8 reqtype, u8 req, u16 value, u16 index,
                     void *data, u16 len)
{
    u8 setup[8];
    setup[0] = reqtype;
    setup[1] = req;
    setup[2] = (u8)value;
    setup[3] = (u8)(value >> 8);
    setup[4] = (u8)index;
    setup[5] = (u8)(index >> 8);
    setup[6] = (u8)len;
    setup[7] = (u8)(len >> 8);
    u64 setupv = 0;
    for (int i = 7; i >= 0; i--) setupv = (setupv << 8) | setup[i];

    int dir_in = (reqtype & 0x80) != 0;
    u32 trt = len == 0 ? TRB_TRT_NONE : (dir_in ? TRB_TRT_IN : 0u);

    d->ep0_done = 0;
    /* Setup stage: immediate data (whole setup packet in ptr). */
    ring_put(&d->ep0ring, setupv, 8, TRB_TYPE(TT_SETUP) | TRB_IDT | trt);
    if (len) {
        ring_put(&d->ep0ring, phys(data), len | td_size_for(len, d->epmax),
                 TRB_TYPE(TT_DATA) | (dir_in ? TRB_DIR_IN : 0u));
    }
    ring_put(&d->ep0ring, 0, 0,
             TRB_TYPE(TT_STATUS) | TRB_IOC | (dir_in ? 0u : TRB_DIR_IN));
    /* Note: status direction is opposite the data stage. */

    u64 deadline = pit_ticks() + 200;
    for (int attempt = 0; attempt < 3; attempt++) {
        db_ring(d->slot, 1);            /* EP0 doorbell */
        deadline = pit_ticks() + 200;
        for (;;) {
            poll_events();
            if (d->ep0_done) {
                return d->ep0_done == 1 ? 0 : -1;
            }
            if (pit_ticks() >= deadline) break;
            cpu_relax();
        }
        d->ep0_done = 0;
    }
    return -1;
}

static int get_desc(xdev_t *d, u8 type, u8 idx, u8 *buf, u16 len)
{
    return ctrl_xfer(d, 0x80, 6, (u16)(((u16)type << 8) | idx), 0, buf, len);
}

/* Field offsets inside 32-byte contexts. */
#define SLOT_DEV_INFO   0u
#define SLOT_DEV_INFO2  4u
#define SLOT_TT_INFO    8u
#define EP_INFO         0u
#define EP_INFO2        4u
#define EP_DEQ          8u
#define EP_TXINFO       16u

static void ctx_put32(u8 *ctx, u32 off, u32 v)
{
    memcpy(ctx + off, &v, 4);
}
static void ctx_put64(u8 *ctx, u32 off, u64 v)
{
    memcpy(ctx + off, &v, 8);
}

/* Address the enabled slot: input context carries slot + EP0
 * contexts; EP0 max packet follows the negotiated speed. */
static int address_device(xdev_t *d, int port)
{
    u16 ep0max = d->speed == SPEED_SS ? 512 : d->speed == SPEED_HS ? 64 : 8;
    d->epmax = ep0max;

    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    memset(d->dev_ctx, 0, sizeof(d->dev_ctx));
    u8 *ic = d->in_ctx;
    ctx_put32(ic, 4, 0x3u);             /* add: slot (bit0) + EP0 (bit1) */
    u8 *slot = ic + 32;
    ctx_put32(slot, SLOT_DEV_INFO,
              (d->speed << 20) | (1u << 27));      /* speed, last ctx = EP0 */
    ctx_put32(slot, SLOT_DEV_INFO2, (u32)port << 16);   /* root hub port */
    u8 *ep0 = ic + 64;
    ctx_put32(ep0, EP_INFO, 0);
    ctx_put32(ep0, EP_INFO2,
              EP_TYPEF(EP_TYPE_CTRL) | (3u << 1) | ((u32)ep0max << 16));
    ctx_put64(ep0, EP_DEQ, (u64)phys(d->ep0_trbs) | 1u);  /* DCS = 1 */
    ctx_put32(ep0, EP_TXINFO, 8);
    s_dcbaa[d->slot] = phys(d->dev_ctx);

    return run_cmd(TT_ADDR_DEV, phys(ic), (u32)d->slot << 24, d->slot, NULL) == 1
               ? 0
               : -1;
}

/* Configure one interrupt-IN endpoint on an addressed device. */
static int config_int_ep(xdev_t *d)
{
    u8 ep_interval = d->interval;
    if (d->speed == SPEED_FS || d->speed == SPEED_LS)
        ep_interval = (u8)(d->interval + 2u);   /* ms -> 125us units */

    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    u8 *ic = d->in_ctx;
    u32 epid = d->epid;
    /* Configure Endpoint requires the slot context (bit 0) present
     * with the new last-context-entries value, plus the endpoint
     * add bit (bit == EPID). */
    ctx_put32(ic, 4, 1u | (1u << epid));
    ctx_put32(ic + 32, SLOT_DEV_INFO,
              (d->speed << 20) | (epid << 27));
    /* Input context: ICD, slot, then EP contexts by endpoint index
     * (EPID 1=EP0 at +64, EP1 IN EPID 3 at +128). */
    u8 *ep = ic + 32u * (epid + 1u);
    ctx_put32(ep, EP_INFO, (u32)ep_interval << 16);
    ctx_put32(ep, EP_INFO2,
              EP_TYPEF(EP_TYPE_INT_IN) | (3u << 1) | ((u32)d->imax << 16));
    ctx_put64(ep, EP_DEQ, (u64)phys(d->int_trbs) | 1u);
    ctx_put32(ep, EP_TXINFO, d->imax);

    return run_cmd(TT_CONFIG_EP, phys(ic), (u32)d->slot << 24, d->slot,
                   NULL) == 1
               ? 0
               : -1;
}

/* (Re-)arm the interrupt-IN endpoint with one Normal TRB. */
static void hid_rearm(xdev_t *d)
{
    ring_put(&d->intr_ring, phys(d->report), d->imax | td_size_for(d->imax, d->imax),
             TRB_TYPE(TT_NORMAL) | TRB_IOC | TRB_DIR_IN | TRB_ISP);
    d->armed = 1;
    d->intr_done = 0;
    db_ring(d->slot, d->epid);
}

int xhci_hid_poll(void)
{
    int consumed = 0;

    if (!s_have_ctrl) return 0;
    poll_events();
    for (int i = 0; i < MAXDEV; i++) {
        xdev_t *d = &s_dev[i];
        if (!d->used || !d->armed || !d->intr_done) continue;
        u32 len = d->imax - d->intr_residual;
        int ok = d->intr_done == 1 || d->intr_done == 13; /* success/short */
        d->armed = 0;
        if (ok && d->is_kbd && len >= 8) {
            keyboard_usb_report(d->report);
            d->reports++;
            consumed = 1;
        } else if (ok && !d->is_kbd && len >= 5) {
            d->last_x = rd16le(d->report + 1);
            d->last_y = rd16le(d->report + 3);
            d->last_buttons = d->report[0] & 7u;
            i32 wheel = len >= 6 ? (i32)(i8)d->report[5] : 0;
            d->reports++;
            mouse_set_absolute(d->last_x, d->last_y, d->last_buttons, wheel);
            consumed = 1;
        }
        hid_rearm(d);
    }
    return consumed;
}

/* Reset one root port and learn the negotiated speed. Returns the
 * PORTSC speed code (1=FS 2=LS 3=HS 4=SS) or 0 when no device. */
static u32 port_reset(int port)
{
    u32 sc = op_rd(OP_PORTSC(port));
    if (!(sc & PORT_CCS)) return 0;

    /* Assert reset (and clear RW1C change bits by writing them). */
    op_wr(OP_PORTSC(port), PORT_RESET | PORT_CHANGE);
    pit_sleep_ms(60);
    u64 deadline = pit_ticks() + 200;
    do {
        sc = op_rd(OP_PORTSC(port));
    } while ((sc & PORT_RESET) && pit_ticks() < deadline);
    if (sc & PORT_RESET) return 0;

    deadline = pit_ticks() + 200;
    do {
        sc = op_rd(OP_PORTSC(port));
        if ((sc & PORT_CCS) && (sc & PORT_PE)) break;
    } while (pit_ticks() < deadline);
    if (!(sc & PORT_PE)) return 0;

    u32 speed = PORT_SPEED(sc);
    op_wr(OP_PORTSC(port), PORT_CHANGE);        /* clear change bits */
    return speed;
}

/* Enumerate the device after a port reset, claim HID pointers and
 * keyboards. Others are disabled again so their slot is recycled. */
static void enumerate_port(int port, u32 speed)
{
    if (!s_dev) return;
    xdev_t *d = NULL;
    for (int i = 0; i < MAXDEV; i++) {
        if (!s_dev[i].used) { d = &s_dev[i]; break; }
    }
    if (!d) return;

    memset(d, 0, sizeof(*d));
    d->slot = -1;
    d->speed = speed;
    d->ep0ring.base = d->ep0_trbs;
    d->ep0ring.cycle = 1;
    d->intr_ring.base = d->int_trbs;
    d->intr_ring.cycle = 1;

    int slot = -1;
    if (run_cmd(TT_ENABLE_SLOT, 0, 0, -1, &slot) != 1 || slot <= 0) return;
    d->slot = slot;
    d->used = 1;                        /* events may reference it now */

    pit_sleep_ms(10);
    if (address_device(d, port) != 0) goto out_disable;
    if (get_desc(d, 1, 0, s_data, 18) != 0) goto out_disable;
    if (s_data[0] != 18 || s_data[1] != 1) goto out_disable;
    d->vid = rd16le(s_data + 8);
    d->pid = rd16le(s_data + 10);

    if (get_desc(d, 2, 0, s_data, 9) != 0) goto out_disable;
    u32 total = rd16le(s_data + 2);
    if (total < 9 || total > 4000) goto out_disable;
    if (get_desc(d, 2, 0, s_data, (u16)total) != 0) goto out_disable;

    int is_ptr = 0, is_kbd = 0;
    u8 epnum = 0, interval = 0, kbd_iface = 0;
    u16 imax = 0;
    int cur_ptr = 0, cur_kbd = 0;
    u32 off = s_data[0];
    while (off + 2 <= total) {
        u8 dlen = s_data[off];
        u8 dtype = s_data[off + 1];
        if (dlen < 2) break;
        if (dtype == 4 && dlen >= 9) {          /* interface */
            u8 ifnum = s_data[off + 2];
            u8 cls = s_data[off + 5];
            u8 sub = s_data[off + 6];
            u8 proto = s_data[off + 7];
            cur_ptr = (cls == 0x03 && proto == 0);
            cur_kbd = (cls == 0x03 && sub == 0x01 && proto == 0x01);
            if (cur_ptr) is_ptr = 1;
            if (cur_kbd) { is_kbd = 1; kbd_iface = ifnum; }
        } else if (dtype == 5 && dlen >= 7) {   /* endpoint */
            u8 eaddr = s_data[off + 2];
            u8 attr = s_data[off + 3] & 3;
            u16 maxp = rd16le(s_data + off + 4) & 0x7FF;
            if (attr == 3 && (eaddr & 0x80) && maxp) {
                if (cur_ptr && !epnum) {
                    epnum = eaddr & 0x0F;
                    imax = maxp;
                    interval = s_data[off + 6];
                } else if (cur_kbd && !epnum) {
                    epnum = eaddr & 0x0F;
                    imax = maxp;
                    interval = s_data[off + 6];
                }
            }
        }
        off += dlen;
    }
    if ((!is_ptr && !is_kbd) || !epnum) goto out_disable;

    /* Only the first keyboard and first pointer are claimed. */
    for (int i = 0; i < MAXDEV; i++) {
        if (s_dev[i].used && &s_dev[i] != d &&
            s_dev[i].is_kbd == is_kbd && s_dev[i].epnum) {
            goto out_disable;
        }
    }

    if (ctrl_xfer(d, 0x00, 9, s_data[5], 0, NULL, 0) != 0) goto out_disable;

    d->is_kbd = is_kbd;
    d->epnum = epnum;
    d->epid = (u8)(2u * epnum + 1u);    /* IN endpoints: odd EPIDs >= 3 */
    d->interval = interval;
    d->imax = imax > 64 ? 64 : imax;
    if (d->is_kbd && d->imax < 8) d->imax = 8;
    if (!d->imax) d->imax = 8;

    if (config_int_ep(d) != 0) goto out_disable;
    if (d->is_kbd) ctrl_xfer(d, 0x21, 0x0B, 0, kbd_iface, NULL, 0);
    hid_rearm(d);
    kprintf("xhci: HID %s ready (slot %d)\n",
            d->is_kbd ? "keyboard" : "pointer", d->slot);
    return;

out_disable:
    run_cmd(TT_DISABLE_SLOT, 0, (u32)slot << 24, slot, NULL);
    s_dcbaa[slot] = 0;
    memset(d, 0, sizeof(*d));
}

void xhci_init(void)
{
    pci_dev_t dev;
    if (!pci_find_class(0x0C0330, &dev)) return;

    u64 bar = pci_bar(&dev, 0);
    s_mmio = (u32)bar;                  /* BAR0 is MMIO; phys < 4 GiB */
    if (!s_mmio) return;
    pci_enable(&dev);

    s_dcbaa = alloc64(DCBAA_N * sizeof(u64));
    s_cmdring = alloc64(RING_N * sizeof(trb_t));
    s_evring = alloc64(ER_N * sizeof(trb_t));
    s_erst = alloc64(2 * sizeof(u64));
    s_dev = alloc64(MAXDEV * sizeof(xdev_t));
    s_data = alloc64(4096);
    if (!s_dcbaa || !s_cmdring || !s_evring || !s_erst || !s_dev || !s_data)
        return;
    s_cmd.base = s_cmdring;
    s_cmd.enq = 0;
    s_cmd.cycle = 1;

    u32 caplen = mmio_rd(s_mmio, CAP_BASE) & 0xFFu;
    u32 params1 = mmio_rd(s_mmio, CAP_PARAMS1);
    u32 nports = (params1 >> 24) & 0xFFu;
    if (!nports) nports = 1;
    if (nports > 15) nports = 15;
    s_ops = s_mmio + caplen;
    s_db = s_mmio + (mmio_rd(s_mmio, CAP_DBOFF) & 0xFFFFFFE0u);
    s_rt = s_mmio + (mmio_rd(s_mmio, CAP_RTSOFF) & 0xFFFFFFE0u);

    /* Halt, then reset the controller. */
    op_wr(OP_CMD, op_rd(OP_CMD) & ~CMD_RUN);
    u64 deadline = pit_ticks() + 100;   /* 1 s */
    while (!(op_rd(OP_STS) & STS_HALT) && pit_ticks() < deadline)
        cpu_relax();

    op_wr(OP_CMD, CMD_RESET);
    deadline = pit_ticks() + 100;
    while ((op_rd(OP_CMD) & CMD_RESET) && pit_ticks() < deadline)
        cpu_relax();
    if (op_rd(OP_CMD) & CMD_RESET) return;
    deadline = pit_ticks() + 100;
    while ((op_rd(OP_STS) & STS_CNR) && pit_ticks() < deadline)
        cpu_relax();

    memset(s_dcbaa, 0, DCBAA_N * sizeof(u64));
    memset(s_cmdring, 0, RING_N * sizeof(trb_t));
    memset(s_evring, 0, ER_N * sizeof(trb_t));
    s_erst[0] = phys(s_evring);
    s_erst[1] = ER_N;
    __asm__ volatile("" ::: "memory");

    op_wr(OP_CONFIG, MAX_SLOTS);
    wr64(s_ops, OP_DCBAAP, phys(s_dcbaa));
    wr64(s_ops, OP_CRCR, (u64)phys(s_cmdring) | 1u);    /* RCS = 1 */

    /* Interrupter 0: one segment, interrupts off (we poll). */
    mmio_wr(s_rt, 0x20u + IR_ERSTSZ, 1);
    wr64(s_rt, 0x20u + IR_ERSTBA, phys(s_erst));
    wr64(s_rt, 0x20u + IR_ERDP, phys(s_evring));
    mmio_wr(s_rt, 0x20u + IR_IMAN, 0);

    s_have_ctrl = 1;
    op_wr(OP_CMD, CMD_RUN);
    deadline = pit_ticks() + 100;
    while ((op_rd(OP_STS) & STS_HALT) && pit_ticks() < deadline)
        cpu_relax();

    kprintf("xhci: xHCI controller at %02x:%02x.%x, %u port(s)\n",
            dev.bus, dev.dev, dev.func, (unsigned)nports);

    for (u32 p = 1; p <= nports; p++) {
        u32 speed = port_reset((int)p);
        if (speed) enumerate_port((int)p, speed);
    }
}

void xhci_print_status(void)
{
    if (!s_have_ctrl) {
        kputs("xhci: no xHCI controller\n");
        return;
    }
    int any = 0;
    for (int i = 0; i < MAXDEV; i++) {
        xdev_t *d = &s_dev[i];
        if (!d->used || !d->epnum) continue;
        any = 1;
        xhci_hid_poll();
        if (d->is_kbd) {
            kprintf("xhci: HID keyboard %#x:%04x slot %d, %u report(s), "
                    "last key=%u\n",
                    (unsigned)d->vid, (unsigned)d->pid, d->slot,
                    (unsigned)d->reports,
                    (unsigned)keyboard_usb_last_key());
        } else {
            kprintf("xhci: HID pointer %#x:%04x slot %d, %u report(s), "
                    "last x=%u y=%u buttons=%u\n",
                    (unsigned)d->vid, (unsigned)d->pid, d->slot,
                    (unsigned)d->reports, (unsigned)d->last_x,
                    (unsigned)d->last_y, (unsigned)d->last_buttons);
        }
    }
    if (!any) kputs("xhci: xHCI controller present, no HID device\n");
}
