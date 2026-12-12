/*
 * Minimal virtio-net driver for PoternX.
 *
 * Uses the modern virtio 1.0 PCI layout, split virtqueues and polling only
 * (no interrupts).  Queue 0 is RX and queue 1 is TX.  Each submission uses a
 * single descriptor and is drained synchronously before the buffer is reused,
 * which keeps the ring bookkeeping small.
 */

#include "virtio_net.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "serial.h"
#include "string.h"

/* Hardware ids */
#define VNET_VENDOR_ID      0x1AF4
#define VNET_DEVICE_ID      0x1000
#define VNET_DEVICE_ID_OLD  0x1041

/* PCI vendor capability */
#define PCI_CAP_ID_VENDOR   0x09
#define VIRTIO_CAP_COMMON   1
#define VIRTIO_CAP_NOTIFY   2
#define VIRTIO_CAP_ISR      3
#define VIRTIO_CAP_DEVICE   4

/* Status / features */
#define ST_ACK          0x01
#define ST_DRIVER       0x02
#define ST_DRIVER_OK    0x04
#define ST_FEATURES_OK  0x08
#define ST_FAILED       0x80

#define VIRTIO_F_VERSION_1  32
#define VNET_F_MAC          5
#define VNET_F_STATUS       16

/* Common configuration byte offsets */
#define C_DFSELECT      0x00
#define C_DF            0x04
#define C_GFSELECT      0x08
#define C_GF            0x0C
#define C_NUM_QUEUES    0x12
#define C_STATUS        0x14
#define C_Q_SELECT      0x16
#define C_Q_SIZE        0x18
#define C_Q_NOFF        0x1E
#define C_Q_ENABLE      0x1C
#define C_Q_DESC_LO     0x20
#define C_Q_DESC_HI     0x24
#define C_Q_AVAIL_LO    0x28
#define C_Q_AVAIL_HI    0x2C
#define C_Q_USED_LO     0x30
#define C_Q_USED_HI     0x34

/* Split virtqueue */
#define VRING_F_NEXT    0x01
#define VRING_F_WRITE   0x02

#define VNET_QUEUE_MAX  64
#define VNET_RING_BYTES 8192
#define VNET_BUF_SIZE   2048
#define VNET_HDR_SIZE   12
#define VNET_RX_SLOTS   8

typedef struct {
    u64 addr;
    u32 len;
    u16 flags;
    u16 next;
} PACKED vnet_desc_t;

typedef struct {
    u8 *ring;
    vnet_desc_t *desc;
    volatile u16 *avail;       /* [0] flags, [1] idx, [2..] ring */
    volatile u16 *used;        /* [0] flags, [1] idx */
    volatile u32 *used_ring;   /* used_elem pairs: id, len */
    u16 size;
    u16 mask;
    u16 notify_off;
    u16 avail_idx;
    u16 last_used;
} vnet_queue_t;

static pci_dev_t g_pci;
static u16 g_device_id;
static u64 g_common;
static u64 g_notify;
static u64 g_device_cfg;
static u32 g_notify_mult;
static u64 g_host_features;
static u8 g_mac[6];
static char g_pci_id[10];
static int g_up;

static u8 g_rx_ring[VNET_RING_BYTES] __attribute__((aligned(4096)));
static u8 g_tx_ring[VNET_RING_BYTES] __attribute__((aligned(4096)));
static u8 g_rx_buf[VNET_BUF_SIZE] __attribute__((aligned(16)));
static u8 g_tx_buf[VNET_BUF_SIZE] __attribute__((aligned(16)));

static vnet_queue_t g_rxq;
static vnet_queue_t g_txq;
static int g_rx_posted;
static u16 g_rx_slot;

static u8 g_rx_frames[VNET_RX_SLOTS][VNET_BUF_SIZE];
static u16 g_rx_lens[VNET_RX_SLOTS];
static int g_rx_head;
static int g_rx_tail;

static u32 g_rx_packets;
static u32 g_tx_packets;
static u32 g_rx_bytes;
static u32 g_tx_bytes;

/* ------------------------------------------------------------------ */
/* MMIO helpers                                                        */
/* ------------------------------------------------------------------ */

static inline u8 mmio_r8(u64 a)  { return *(volatile u8 *)(uintptr_t)a; }
static inline u16 mmio_r16(u64 a) { return *(volatile u16 *)(uintptr_t)a; }
static inline u32 mmio_r32(u64 a) { return *(volatile u32 *)(uintptr_t)a; }

static inline void mmio_w8(u64 a, u8 v)   { *(volatile u8 *)(uintptr_t)a = v; }
static inline void mmio_w16(u64 a, u16 v) { *(volatile u16 *)(uintptr_t)a = v; }
static inline void mmio_w32(u64 a, u32 v) { *(volatile u32 *)(uintptr_t)a = v; }

/* ------------------------------------------------------------------ */
/* Diagnostics                                                         */
/* ------------------------------------------------------------------ */

static void log_str(const char *s)
{
    serial_write("virtio-net: ");
    serial_write(s);
    serial_write("\n");
}

static void log_u32(u32 value)
{
    char buf[12];
    int n = 0;

    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value && n < (int)sizeof(buf)) {
        buf[n++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (n > 0) {
        serial_putc(buf[--n]);
    }
}

static void log_hex2(u8 value)
{
    static const char hex[] = "0123456789abcdef";
    serial_putc(hex[(value >> 4) & 0xF]);
    serial_putc(hex[value & 0xF]);
}

/* ------------------------------------------------------------------ */
/* PCI discovery                                                       */
/* ------------------------------------------------------------------ */

static int vnet_find(pci_dev_t *dev)
{
    if (pci_find(VNET_VENDOR_ID, VNET_DEVICE_ID, dev)) {
        g_device_id = VNET_DEVICE_ID;
        return 1;
    }
    if (pci_find(VNET_VENDOR_ID, VNET_DEVICE_ID_OLD, dev)) {
        g_device_id = VNET_DEVICE_ID_OLD;
        return 1;
    }
    return 0;
}

static int vnet_read_caps(const pci_dev_t *dev)
{
    u16 status = pci_cfg_read16(dev, 0x06);
    u8 ptr;
    int guard;

    if (!(status & 0x10)) {
        return 0;
    }
    ptr = (u8)(pci_cfg_read8(dev, 0x34) & 0xFC);

    for (guard = 0; ptr && guard < 48; guard++) {
        u8 id = pci_cfg_read8(dev, ptr);
        u8 next = (u8)(pci_cfg_read8(dev, (u8)(ptr + 1)) & 0xFC);

        if (id == PCI_CAP_ID_VENDOR) {
            u8 type = pci_cfg_read8(dev, (u8)(ptr + 3));
            u8 bar = pci_cfg_read8(dev, (u8)(ptr + 4));
            u32 off = pci_cfg_read32(dev, (u8)(ptr + 8));
            u64 base = pci_bar(dev, bar);

            if (base != 0) {
                switch (type) {
                case VIRTIO_CAP_COMMON:
                    g_common = base + off;
                    break;
                case VIRTIO_CAP_NOTIFY:
                    g_notify = base + off;
                    g_notify_mult = pci_cfg_read32(dev, (u8)(ptr + 16));
                    break;
                case VIRTIO_CAP_DEVICE:
                    g_device_cfg = base + off;
                    break;
                case VIRTIO_CAP_ISR:
                default:
                    break;
                }
            }
        }
        ptr = next;
    }
    return g_common != 0 && g_notify != 0 && g_device_cfg != 0;
}

/* ------------------------------------------------------------------ */
/* Virtqueues                                                          */
/* ------------------------------------------------------------------ */

static int vnet_setup_queue(vnet_queue_t *q, u8 *ring, u16 index)
{
    u32 avail_off, used_off;
    u16 size;

    mmio_w16(g_common + C_Q_SELECT, index);
    size = mmio_r16(g_common + C_Q_SIZE);
    if (size > VNET_QUEUE_MAX) {
        mmio_w16(g_common + C_Q_SIZE, VNET_QUEUE_MAX);
        size = mmio_r16(g_common + C_Q_SIZE);
    }
    if (size < 1 || size > VNET_QUEUE_MAX || (size & (u16)(size - 1)) != 0) {
        return 0;
    }

    q->ring = ring;
    q->size = size;
    q->mask = (u16)(size - 1);
    q->notify_off = mmio_r16(g_common + C_Q_NOFF);
    q->avail_idx = 0;
    q->last_used = 0;

    avail_off = (u32)size * 16u;
    used_off = (avail_off + 6u + 2u * (u32)size + 4095u) & ~4095u;
    if (used_off + 6u + 8u * (u32)size > VNET_RING_BYTES) {
        return 0;
    }
    memset(ring, 0, used_off + 6u + 8u * (u32)size);

    q->desc = (vnet_desc_t *)(void *)ring;
    q->avail = (volatile u16 *)(void *)(ring + avail_off);
    q->used = (volatile u16 *)(void *)(ring + used_off);
    q->used_ring = (volatile u32 *)(void *)(ring + used_off + 4);

    mmio_w32(g_common + C_Q_DESC_LO, (u32)(u64)(uintptr_t)ring);
    mmio_w32(g_common + C_Q_DESC_HI, (u32)((u64)(uintptr_t)ring >> 32));
    mmio_w32(g_common + C_Q_AVAIL_LO, (u32)(u64)(uintptr_t)q->avail);
    mmio_w32(g_common + C_Q_AVAIL_HI, (u32)((u64)(uintptr_t)q->avail >> 32));
    mmio_w32(g_common + C_Q_USED_LO, (u32)(u64)(uintptr_t)q->used);
    mmio_w32(g_common + C_Q_USED_HI, (u32)((u64)(uintptr_t)q->used >> 32));

    mmio_w16(g_common + C_Q_ENABLE, 1);
    return mmio_r16(g_common + C_Q_ENABLE) == 1;
}

static void vnet_notify(vnet_queue_t *q)
{
    volatile u16 *doorbell =
        (volatile u16 *)(uintptr_t)(g_notify + (u64)g_notify_mult * q->notify_off);
    *doorbell = 0;
}

static u16 vnet_queue_add(vnet_queue_t *q, u64 addr, u32 len, u16 flags)
{
    u16 slot = (u16)(q->avail_idx & q->mask);
    vnet_desc_t *d = &q->desc[slot];

    d->addr = addr;
    d->len = len;
    d->flags = flags;
    d->next = 0;

    q->avail[2 + slot] = slot;
    __sync_synchronize();
    q->avail_idx++;
    q->avail[1] = q->avail_idx;
    __sync_synchronize();
    vnet_notify(q);
    return slot;
}

static int vnet_wait_used(vnet_queue_t *q, u16 slot, u32 timeout_ms)
{
    u64 start = pit_uptime_ms();
    u16 pos;
    u32 id;
    u32 len;

    while (q->used[1] == q->last_used &&
           pit_uptime_ms() - start < timeout_ms) {
        cpu_relax();
    }
    if (q->used[1] == q->last_used) {
        return -1;
    }

    pos = (u16)(q->last_used & q->mask);
    id = q->used_ring[2 * pos];
    len = q->used_ring[2 * pos + 1];
    q->last_used = q->used[1];
    __sync_synchronize();

    if ((u16)id != slot) {
        return -1;
    }
    return (int)len;
}

static int vnet_post_rx(void)
{
    if (!g_up || g_rx_posted) {
        return 0;
    }
    g_rx_slot = vnet_queue_add(&g_rxq, (u64)(uintptr_t)g_rx_buf,
                               VNET_BUF_SIZE, VRING_F_WRITE);
    g_rx_posted = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

int vnet_init(void)
{
    pci_dev_t dev;
    u64 host, guest;
    u32 i;

    if (g_up) {
        return 1;
    }
    if (!vnet_find(&dev)) {
        return 0;
    }
    g_pci = dev;
    pci_enable(&dev);

    if (!vnet_read_caps(&dev)) {
        log_str("no modern virtio PCI capabilities found");
        return 0;
    }

    mmio_w8(g_common + C_STATUS, 0);
    for (i = 0; i < 10000 && mmio_r8(g_common + C_STATUS) != 0; i++) {
        cpu_relax();
    }
    mmio_w8(g_common + C_STATUS, ST_ACK);
    mmio_w8(g_common + C_STATUS, ST_ACK | ST_DRIVER);

    mmio_w32(g_common + C_DFSELECT, 0);
    host = mmio_r32(g_common + C_DF);
    mmio_w32(g_common + C_DFSELECT, 1);
    host |= (u64)mmio_r32(g_common + C_DF) << 32;
    g_host_features = host;

    guest = 1ULL << VIRTIO_F_VERSION_1;
    if (host & (1ULL << VNET_F_MAC)) {
        guest |= 1ULL << VNET_F_MAC;
    }
    if (host & (1ULL << VNET_F_STATUS)) {
        guest |= 1ULL << VNET_F_STATUS;
    }

    mmio_w32(g_common + C_GFSELECT, 0);
    mmio_w32(g_common + C_GF, (u32)guest);
    mmio_w32(g_common + C_GFSELECT, 1);
    mmio_w32(g_common + C_GF, (u32)(guest >> 32));

    mmio_w8(g_common + C_STATUS, ST_ACK | ST_DRIVER | ST_FEATURES_OK);
    if (!(mmio_r8(g_common + C_STATUS) & ST_FEATURES_OK)) {
        log_str("device rejected FEATURES_OK");
        mmio_w8(g_common + C_STATUS, 0);
        return 0;
    }

    if (!vnet_setup_queue(&g_rxq, g_rx_ring, 0) ||
        !vnet_setup_queue(&g_txq, g_tx_ring, 1)) {
        log_str("rx/tx queue setup failed");
        mmio_w8(g_common + C_STATUS, 0);
        return 0;
    }

    mmio_w8(g_common + C_STATUS,
            ST_ACK | ST_DRIVER | ST_FEATURES_OK | ST_DRIVER_OK);
    if (mmio_r8(g_common + C_STATUS) & ST_FAILED) {
        log_str("device reported FAILED");
        return 0;
    }

    if (guest & (1ULL << VNET_F_MAC)) {
        for (i = 0; i < 6; i++) {
            g_mac[i] = mmio_r8(g_device_cfg + i);
        }
    }

    {
        static const char hex[] = "0123456789abcdef";
        g_pci_id[0] = '1'; g_pci_id[1] = 'a'; g_pci_id[2] = 'f'; g_pci_id[3] = '4';
        g_pci_id[4] = ':';
        g_pci_id[5] = hex[(g_device_id >> 12) & 0xF];
        g_pci_id[6] = hex[(g_device_id >> 8) & 0xF];
        g_pci_id[7] = hex[(g_device_id >> 4) & 0xF];
        g_pci_id[8] = hex[g_device_id & 0xF];
        g_pci_id[9] = '\0';
    }

    g_up = 1;
    g_rx_posted = 0;
    vnet_post_rx();

    serial_write("virtio-net: ");
    serial_write(g_pci_id);
    serial_write(" PCI ");
    log_u32(g_pci.bus); serial_putc(':');
    log_u32(g_pci.dev); serial_putc('.');
    log_u32(g_pci.func);
    serial_write(", queues "); log_u32(g_rxq.size);
    serial_putc('/'); log_u32(g_txq.size);
    serial_write(", features "); serial_write_hex(host);
    serial_write(", mac ");
    for (i = 0; i < 6; i++) {
        if (i) serial_putc(':');
        log_hex2(g_mac[i]);
    }
    serial_write(", ready\n");
    return 1;
}

void vnet_shutdown(void)
{
    if (g_common) {
        mmio_w8(g_common + C_STATUS, 0);
    }
    g_up = 0;
    g_rx_posted = 0;
}

int vnet_active(void)    { return g_up; }
const char *vnet_name(void) { return "virtio-net"; }
const char *vnet_pci_id(void) { return g_pci_id[0] ? g_pci_id : "1af4:1000"; }
u32 vnet_queue_size(void) { return g_up ? g_rxq.size : 0; }
u64 vnet_host_features(void) { return g_host_features; }
const u8 *vnet_mac(void) { return g_mac; }

int vnet_link_up(void)
{
    if (!g_up) {
        return 0;
    }
    if (g_host_features & (1ULL << VNET_F_STATUS)) {
        return (mmio_r16(g_device_cfg + 6) & 1) != 0;
    }
    return 1;
}

int vnet_poll(void)
{
    u32 len;
    int next;

    if (!g_up || !g_rx_posted) {
        return 0;
    }
    if (g_rxq.used[1] == g_rxq.last_used) {
        return 0;
    }
    {
        int used = vnet_wait_used(&g_rxq, g_rx_slot, 0);
        g_rx_posted = 0;
        if (used <= VNET_HDR_SIZE) {
                    vnet_post_rx();
            return 0;
        }
        len = (u32)used;
    }
    {
        len -= VNET_HDR_SIZE;
        if (len > VNET_BUF_SIZE) {
            len = VNET_BUF_SIZE;
        }
        next = (g_rx_tail + 1) % VNET_RX_SLOTS;
        if (next == g_rx_head) {
            g_rx_head = (g_rx_head + 1) % VNET_RX_SLOTS;
        }
        memcpy(g_rx_frames[g_rx_tail], g_rx_buf + VNET_HDR_SIZE, len);
        g_rx_lens[g_rx_tail] = (u16)len;
        g_rx_tail = next;
        g_rx_packets++;
        g_rx_bytes += len;
    }
    vnet_post_rx();
    return 1;
}

int vnet_pending(void)
{
    if (!g_up) {
        return 0;
    }
    return (g_rx_tail - g_rx_head + VNET_RX_SLOTS) % VNET_RX_SLOTS;
}

int vnet_peek(u32 index, void *buf, u32 cap)
{
    int slot;
    int len;

    if (!g_up || !buf || index >= (u32)vnet_pending()) {
        return -1;
    }
    slot = (g_rx_head + (int)index) % VNET_RX_SLOTS;
    len = g_rx_lens[slot];
    if (len > (int)cap) {
        len = (int)cap;
    }
    memcpy(buf, g_rx_frames[slot], (size_t)len);
    return len;
}

int vnet_recv(void *buf, u32 cap)
{
    int len;

    if (!g_up || !buf || g_rx_head == g_rx_tail) {
        return -1;
    }
    len = g_rx_lens[g_rx_head];
    if (len > (int)cap) {
        len = (int)cap;
    }
    memcpy(buf, g_rx_frames[g_rx_head], (size_t)len);
    g_rx_head = (g_rx_head + 1) % VNET_RX_SLOTS;
    return len;
}

int vnet_send(const void *frame, u32 len)
{
    u16 slot;
    int used;

    if (!g_up || !frame || len == 0 || len > VNET_BUF_SIZE - VNET_HDR_SIZE) {
        return -1;
    }
    memset(g_tx_buf, 0, VNET_HDR_SIZE);
    memcpy(g_tx_buf + VNET_HDR_SIZE, frame, len);
    slot = vnet_queue_add(&g_txq, (u64)(uintptr_t)g_tx_buf,
                          VNET_HDR_SIZE + len, 0);
    used = vnet_wait_used(&g_txq, slot, 500);
    if (used < 0) {
        return -1;
    }
    g_tx_packets++;
    g_tx_bytes += len;
    return (int)len;
}

u32 vnet_rx_packets(void) { return g_rx_packets; }
u32 vnet_tx_packets(void) { return g_tx_packets; }
u32 vnet_rx_bytes(void)   { return g_rx_bytes; }
u32 vnet_tx_bytes(void)   { return g_tx_bytes; }
