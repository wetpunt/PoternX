/*
 * virtio-gpu 2D driver for PoternX.
 *
 * QEMU (10.x) exposes virtio-gpu-pci and virtio-vga as PCI vendor 1af4
 * device 0x1050 with the modern virtio 1.0 capability layout: no legacy
 * I/O BAR, only a memory BAR holding the common, notify, ISR and device
 * configuration structures.  Older QEMU releases used device id 0x1010
 * for exactly the same memory layout, so both ids are accepted.
 *
 * Only the control virtqueue (queue 0) is used and only the 2D command
 * set: GET_DISPLAY_INFO, RESOURCE_CREATE_2D, RESOURCE_ATTACH_BACKING,
 * SET_SCANOUT, TRANSFER_TO_HOST_2D, RESOURCE_FLUSH, RESOURCE_UNREF.
 * The queue is polled, so the driver needs no interrupts, no MSI-X and no
 * heap: every buffer it needs lives in .bss, which lets it run before the
 * physical allocator and the heap exist.
 */

#include "virtio_gpu.h"

#include "io.h"
#include "pci.h"
#include "serial.h"
#include "string.h"

/* ------------------------------------------------------------------ */
/* Hardware ids                                                        */
/* ------------------------------------------------------------------ */

#define VGPU_VENDOR_ID      0x1AF4
#define VGPU_DEVICE_ID      0x1050
#define VGPU_DEVICE_ID_OLD  0x1010

/* ------------------------------------------------------------------ */
/* PCI vendor specific capability                                      */
/* ------------------------------------------------------------------ */

#define PCI_CAP_ID_VENDOR   0x09
#define VIRTIO_CAP_COMMON   1
#define VIRTIO_CAP_NOTIFY   2
#define VIRTIO_CAP_ISR      3
#define VIRTIO_CAP_DEVICE   4

/* ------------------------------------------------------------------ */
/* virtio status and features                                          */
/* ------------------------------------------------------------------ */

#define ST_ACK          0x01
#define ST_DRIVER       0x02
#define ST_DRIVER_OK    0x04
#define ST_FEATURES_OK  0x08
#define ST_FAILED       0x80

#define VIRTIO_F_VERSION_1  32

/* ------------------------------------------------------------------ */
/* Modern virtio-pci common configuration (byte offsets)               */
/* ------------------------------------------------------------------ */

#define C_DFSELECT      0x00
#define C_DF            0x04
#define C_GFSELECT      0x08
#define C_GF            0x0C
#define C_MSIX_CONFIG   0x10
#define C_NUM_QUEUES    0x12
#define C_STATUS        0x14
#define C_Q_SELECT      0x16
#define C_Q_SIZE        0x18
#define C_Q_MSIX        0x1A
#define C_Q_ENABLE      0x1C
#define C_Q_NOFF        0x1E
#define C_Q_DESC_LO     0x20
#define C_Q_DESC_HI     0x24
#define C_Q_AVAIL_LO    0x28
#define C_Q_AVAIL_HI    0x2C
#define C_Q_USED_LO     0x30
#define C_Q_USED_HI     0x34

/* ------------------------------------------------------------------ */
/* Split virtqueue                                                     */
/* ------------------------------------------------------------------ */

#define VRING_F_NEXT    0x01
#define VRING_F_WRITE   0x02

#define VGPU_QUEUE_MAX  256
#define VGPU_RING_BYTES 16384

typedef struct {
    u64 addr;
    u32 len;
    u16 flags;
    u16 next;
} PACKED vring_desc_t;

/* ------------------------------------------------------------------ */
/* virtio-gpu protocol                                                 */
/* ------------------------------------------------------------------ */

#define GPU_CMD_GET_DISPLAY_INFO        0x0100
#define GPU_CMD_RESOURCE_CREATE_2D      0x0101
#define GPU_CMD_RESOURCE_UNREF          0x0102
#define GPU_CMD_SET_SCANOUT             0x0103
#define GPU_CMD_RESOURCE_FLUSH          0x0104
#define GPU_CMD_TRANSFER_TO_HOST_2D     0x0105
#define GPU_CMD_RESOURCE_ATTACH_BACKING 0x0106
#define GPU_CMD_RESOURCE_DETACH_BACKING 0x0107

#define GPU_RESP_OK_NODATA      0x1100
#define GPU_RESP_OK_DISPLAY_INFO 0x1101
#define GPU_RESP_ERR_BASE       0x1200

#define GPU_FORMAT_B8G8R8X8     2

#define GPU_MAX_SCANOUTS        16

typedef struct {
    u32 type;
    u32 flags;
    u64 fence_id;
    u32 ctx_id;
    u32 padding;
} PACKED gpu_hdr_t;

typedef struct {
    u32 x, y, width, height;
} PACKED gpu_rect_t;

typedef struct {
    gpu_hdr_t hdr;
    u32 resource_id;
    u32 format;
    u32 width;
    u32 height;
} PACKED gpu_create_2d_t;

typedef struct {
    gpu_hdr_t hdr;
    u32 resource_id;
    u32 nr_entries;
} PACKED gpu_attach_t;

typedef struct {
    u64 addr;
    u32 length;
    u32 padding;
} PACKED gpu_mem_entry_t;

typedef struct {
    gpu_hdr_t hdr;
    gpu_rect_t r;
    u32 scanout_id;
    u32 resource_id;
} PACKED gpu_set_scanout_t;

typedef struct {
    gpu_hdr_t hdr;
    gpu_rect_t r;
    u32 resource_id;
    u32 padding;
} PACKED gpu_flush_t;

typedef struct {
    gpu_hdr_t hdr;
    gpu_rect_t r;
    u64 offset;
    u32 resource_id;
    u32 padding;
} PACKED gpu_transfer_t;

typedef struct {
    gpu_hdr_t hdr;
    u32 resource_id;
    u32 padding;
} PACKED gpu_unref_t;

typedef struct {
    gpu_rect_t r;
    u32 enabled;
    u32 flags;
} PACKED gpu_display_one_t;

typedef struct {
    gpu_hdr_t hdr;
    gpu_display_one_t pmodes[GPU_MAX_SCANOUTS];
} PACKED gpu_display_info_t;

/* ------------------------------------------------------------------ */
/* Driver state and buffers                                            */
/* ------------------------------------------------------------------ */

#define VGPU_RESOURCE_ID 1

static u32 g_surface[VGPU_MAX_WIDTH * VGPU_MAX_HEIGHT]
    __attribute__((aligned(4096)));

static u8 g_ring[VGPU_RING_BYTES] __attribute__((aligned(4096)));
static u8 g_cmd[4096] __attribute__((aligned(64)));
static u8 g_resp[4096] __attribute__((aligned(64)));

static int   g_up;
static u64   g_common;
static u64   g_notify;
static u32   g_notify_mult;
static u16   g_notify_off;
static u16   g_qsize;
static u16   g_qmask;
static u16   g_last_used;
static u32   g_width;
static u32   g_height;
static u32   g_pitch;
static u32   g_host_features;
static u32   g_commands;
static u16   g_device_id;
static pci_dev_t g_pci;

static vring_desc_t *g_desc;
static volatile u16 *g_avail;      /* [0] flags, [1] idx, [2..] ring */
static volatile u16 *g_used;       /* [0] flags, [1] idx */
static volatile u32 *g_used_ring;  /* used_elem pairs: id, len */

static char g_pci_id[10];

/* ------------------------------------------------------------------ */
/* MMIO helpers                                                        */
/* ------------------------------------------------------------------ */

static inline u8  mmio_r8(u64 a)  { return *(volatile u8 *)(uintptr_t)a; }
static inline u16 mmio_r16(u64 a) { return *(volatile u16 *)(uintptr_t)a; }
static inline u32 mmio_r32(u64 a) { return *(volatile u32 *)(uintptr_t)a; }

static inline void mmio_w8(u64 a, u8 v)   { *(volatile u8 *)(uintptr_t)a = v; }
static inline void mmio_w16(u64 a, u16 v) { *(volatile u16 *)(uintptr_t)a = v; }
static inline void mmio_w32(u64 a, u32 v) { *(volatile u32 *)(uintptr_t)a = v; }

/* ------------------------------------------------------------------ */
/* Serial diagnostics                                                  */
/* ------------------------------------------------------------------ */

static void log_str(const char *s)
{
    serial_write("virtio-gpu: ");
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

static void log_hex(u32 value)
{
    serial_write_hex(value);
}

/* ------------------------------------------------------------------ */
/* PCI discovery                                                       */
/* ------------------------------------------------------------------ */

static int vgpu_find(pci_dev_t *dev)
{
    if (pci_find(VGPU_VENDOR_ID, VGPU_DEVICE_ID, dev)) {
        g_device_id = VGPU_DEVICE_ID;
        return 1;
    }
    if (pci_find(VGPU_VENDOR_ID, VGPU_DEVICE_ID_OLD, dev)) {
        g_device_id = VGPU_DEVICE_ID_OLD;
        return 1;
    }
    return 0;
}

static int vgpu_read_caps(const pci_dev_t *dev)
{
    u16 status = pci_cfg_read16(dev, 0x06);
    u8 ptr;
    int guard;

    if (!(status & 0x10)) {
        return 0;                       /* no capability list */
    }
    ptr = (u8)(pci_cfg_read8(dev, 0x34) & 0xFC);

    for (guard = 0; ptr && guard < 48; guard++) {
        u8 id = pci_cfg_read8(dev, ptr);
        u8 next = (u8)(pci_cfg_read8(dev, (u8)(ptr + 1)) & 0xFC);

        if (id == PCI_CAP_ID_VENDOR) {
            u8 type = pci_cfg_read8(dev, (u8)(ptr + 3));
            u8 bar  = pci_cfg_read8(dev, (u8)(ptr + 4));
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
                case VIRTIO_CAP_ISR:
                case VIRTIO_CAP_DEVICE:
                default:
                    break;
                }
            }
        }
        ptr = next;
    }
    return g_common != 0 && g_notify != 0;
}

/* ------------------------------------------------------------------ */
/* Virtqueue                                                           */
/* ------------------------------------------------------------------ */

static int vgpu_setup_queue(void)
{
    u32 avail_off, used_off;
    u16 size;

    mmio_w16(g_common + C_Q_SELECT, 0);
    size = mmio_r16(g_common + C_Q_SIZE);
    /* vgpu_cmd() uses two descriptors, so a one-entry queue is useless
     * and would overlap descriptor 1 with the available ring. */
    if (size < 2) {
        return 0;
    }
    if (size > VGPU_QUEUE_MAX) {
        mmio_w16(g_common + C_Q_SIZE, VGPU_QUEUE_MAX);
        size = mmio_r16(g_common + C_Q_SIZE);
    }
    if (size == 0 || size > VGPU_QUEUE_MAX || (size & (u16)(size - 1)) != 0) {
        return 0;
    }

    g_qsize = size;
    g_qmask = (u16)(size - 1);
    g_notify_off = mmio_r16(g_common + C_Q_NOFF);

    avail_off = (u32)size * 16u;
    used_off = (avail_off + 6u + 2u * (u32)size + 4095u) & ~4095u;
    if (used_off + 6u + 8u * (u32)size > VGPU_RING_BYTES) {
        return 0;
    }
    memset(g_ring, 0, used_off + 6u + 8u * (u32)size);

    g_desc = (vring_desc_t *)(void *)g_ring;
    g_avail = (volatile u16 *)(void *)(g_ring + avail_off);
    g_used = (volatile u16 *)(void *)(g_ring + used_off);
    g_used_ring = (volatile u32 *)(void *)(g_ring + used_off + 4);
    g_last_used = 0;

    mmio_w32(g_common + C_Q_DESC_LO, (u32)(u64)(uintptr_t)g_ring);
    mmio_w32(g_common + C_Q_DESC_HI, (u32)((u64)(uintptr_t)g_ring >> 32));
    mmio_w32(g_common + C_Q_AVAIL_LO, (u32)(u64)(uintptr_t)g_avail);
    mmio_w32(g_common + C_Q_AVAIL_HI, (u32)((u64)(uintptr_t)g_avail >> 32));
    mmio_w32(g_common + C_Q_USED_LO, (u32)(u64)(uintptr_t)g_used);
    mmio_w32(g_common + C_Q_USED_HI, (u32)((u64)(uintptr_t)g_used >> 32));

    mmio_w16(g_common + C_Q_ENABLE, 1);
    if (mmio_r16(g_common + C_Q_ENABLE) != 1) {
        return 0;
    }
    return 1;
}

static void vgpu_notify(void)
{
    volatile u16 *doorbell =
        (volatile u16 *)(uintptr_t)(g_notify + (u64)g_notify_mult * g_notify_off);

    *doorbell = 0;
}

/*
 * Send one control-queue command and wait for the device to consume it.
 * The command is a chain of two descriptors: the request (device reads) and
 * a response buffer (device writes).  Returns the response length or -1.
 */
static int vgpu_cmd(const void *req, u32 req_len)
{
    volatile u16 *avail = g_avail;
    volatile u16 *used = g_used;
    u16 slot;
    u32 spins;
    u32 resp_len;
    const gpu_hdr_t *hdr;

    if (!g_up || req_len > sizeof(g_cmd)) {
        return -1;
    }
    memcpy(g_cmd, req, req_len);
    memset(g_resp, 0, sizeof(g_resp));

    g_desc[0].addr  = (u64)(uintptr_t)g_cmd;
    g_desc[0].len   = req_len;
    g_desc[0].flags = VRING_F_NEXT;
    g_desc[0].next  = 1;

    g_desc[1].addr  = (u64)(uintptr_t)g_resp;
    g_desc[1].len   = (u32)sizeof(g_resp);
    g_desc[1].flags = VRING_F_WRITE;
    g_desc[1].next  = 0;

    slot = (u16)(avail[1] & g_qmask);
    avail[2 + slot] = 0;
    __sync_synchronize();
    avail[1] = (u16)(avail[1] + 1);
    __sync_synchronize();
    vgpu_notify();

    for (spins = 0; used[1] == g_last_used; spins++) {
        if (spins > 200000000u) {
            g_up = 0;
            log_str("control queue timed out");
            return -1;
        }
        cpu_relax();
    }

    resp_len = g_used_ring[2 * (u32)(g_last_used & g_qmask) + 1];
    g_last_used++;
    __sync_synchronize();

    if (resp_len < sizeof(gpu_hdr_t)) {
        return -1;
    }
    hdr = (const gpu_hdr_t *)(const void *)g_resp;
    if (hdr->type >= GPU_RESP_ERR_BASE) {
        serial_write("virtio-gpu: command ");
        serial_write_hex(((const gpu_hdr_t *)(const void *)req)->type);
        serial_write(" failed with ");
        serial_write_hex(hdr->type);
        serial_write("\n");
        return -1;
    }
    g_commands++;
    return (int)resp_len;
}

/* ------------------------------------------------------------------ */
/* 2D setup                                                            */
/* ------------------------------------------------------------------ */

static int vgpu_create_2d(void)
{
    gpu_create_2d_t c;

    memset(&c, 0, sizeof(c));
    c.hdr.type = GPU_CMD_RESOURCE_CREATE_2D;
    c.resource_id = VGPU_RESOURCE_ID;
    c.format = GPU_FORMAT_B8G8R8X8;
    c.width = g_width;
    c.height = g_height;
    return vgpu_cmd(&c, sizeof(c)) < 0 ? -1 : 0;
}

static int vgpu_attach_backing(void)
{
    struct {
        gpu_attach_t req;
        gpu_mem_entry_t entry;
    } PACKED ab;

    memset(&ab, 0, sizeof(ab));
    ab.req.hdr.type = GPU_CMD_RESOURCE_ATTACH_BACKING;
    ab.req.resource_id = VGPU_RESOURCE_ID;
    ab.req.nr_entries = 1;
    /* The kernel is identity mapped, so the virtual address of the surface
     * is also its guest physical address. */
    ab.entry.addr = (u64)(uintptr_t)g_surface;
    ab.entry.length = g_pitch * g_height;
    return vgpu_cmd(&ab, sizeof(ab)) < 0 ? -1 : 0;
}

static int vgpu_set_scanout(void)
{
    gpu_set_scanout_t s;

    memset(&s, 0, sizeof(s));
    s.hdr.type = GPU_CMD_SET_SCANOUT;
    s.r.x = 0;
    s.r.y = 0;
    s.r.width = g_width;
    s.r.height = g_height;
    s.scanout_id = 0;
    s.resource_id = VGPU_RESOURCE_ID;
    return vgpu_cmd(&s, sizeof(s)) < 0 ? -1 : 0;
}

static int vgpu_detach_backing(void)
{
    gpu_unref_t d;

    memset(&d, 0, sizeof(d));
    d.hdr.type = GPU_CMD_RESOURCE_DETACH_BACKING;
    d.resource_id = VGPU_RESOURCE_ID;
    return vgpu_cmd(&d, sizeof(d)) < 0 ? -1 : 0;
}

static int vgpu_unref(void)
{
    gpu_unref_t u;

    memset(&u, 0, sizeof(u));
    u.hdr.type = GPU_CMD_RESOURCE_UNREF;
    u.resource_id = VGPU_RESOURCE_ID;
    return vgpu_cmd(&u, sizeof(u)) < 0 ? -1 : 0;
}

/* (Re)create the scanout resource at the current g_width/g_height. */
static int vgpu_build_surface(void)
{
    if (vgpu_create_2d() < 0 || vgpu_attach_backing() < 0 ||
        vgpu_set_scanout() < 0) {
        return -1;
    }
    return 0;
}

int vgpu_set_resolution(u32 width, u32 height)
{
    u32 old_w, old_h, old_pitch;

    if (!g_up) {
        return -1;
    }
    if (width < 640 || width > VGPU_MAX_WIDTH ||
        height < 480 || height > VGPU_MAX_HEIGHT) {
        return -1;
    }
    if (width == g_width && height == g_height) {
        return 0;
    }

    old_w = g_width;
    old_h = g_height;
    old_pitch = g_pitch;

    /* Detach + unref the old resource, then build the new one.  If the
     * host rejects any step, rebuild the old mode so the desktop is
     * never left without a scanout. */
    if (vgpu_detach_backing() < 0 || vgpu_unref() < 0) {
        goto restore;
    }
    g_width = width;
    g_height = height;
    g_pitch = width * 4;
    if (vgpu_build_surface() < 0) {
        goto restore;
    }
    serial_write("virtio-gpu: surface resized to ");
    log_u32(g_width);
    serial_putc('x');
    log_u32(g_height);
    serial_write("\n");
    vgpu_flush(0, 0, (i32)g_width, (i32)g_height);
    return 0;

restore:
    g_width = old_w;
    g_height = old_h;
    g_pitch = old_pitch;
    if (vgpu_build_surface() < 0) {
        log_str("surface restore after failed resize failed");
        g_up = 0;
        return -1;
    }
    vgpu_flush(0, 0, (i32)g_width, (i32)g_height);
    return -1;
}

static void vgpu_query_display(void)
{
    static gpu_display_info_t info;
    gpu_hdr_t req;

    memset(&req, 0, sizeof(req));
    req.type = GPU_CMD_GET_DISPLAY_INFO;
    if (vgpu_cmd(&req, sizeof(req)) < 0) {
        return;
    }
    memcpy(&info, g_resp, sizeof(info));

    for (u32 i = 0; i < GPU_MAX_SCANOUTS; i++) {
        if (info.pmodes[i].enabled && info.pmodes[i].r.width) {
            serial_write("virtio-gpu: host scanout ");
            log_u32(i);
            serial_write(" reports ");
            log_u32(info.pmodes[i].r.width);
            serial_putc('x');
            log_u32(info.pmodes[i].r.height);
            serial_write("\n");
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

int vgpu_init(void)
{
    pci_dev_t dev;
    u32 i;

    if (g_up) {
        return 1;
    }
    if (!vgpu_find(&dev)) {
        return 0;
    }
    g_pci = dev;

    pci_enable(&dev);
    if (!vgpu_read_caps(&dev)) {
        log_str("no modern virtio PCI capabilities found");
        return 0;
    }

    /* Reset the device, then the standard 1.0 handshake. */
    mmio_w8(g_common + C_STATUS, 0);
    for (i = 0; i < 10000 && mmio_r8(g_common + C_STATUS) != 0; i++) {
        cpu_relax();
    }
    mmio_w8(g_common + C_STATUS, ST_ACK);
    mmio_w8(g_common + C_STATUS, ST_ACK | ST_DRIVER);

    mmio_w32(g_common + C_DFSELECT, 0);
    (void)mmio_r32(g_common + C_DF);
    mmio_w32(g_common + C_DFSELECT, 1);
    g_host_features = mmio_r32(g_common + C_DF);

    mmio_w32(g_common + C_GFSELECT, 0);
    mmio_w32(g_common + C_GF, 0);
    mmio_w32(g_common + C_GFSELECT, 1);
    if (g_host_features & (1u << (VIRTIO_F_VERSION_1 - 32))) {
        mmio_w32(g_common + C_GF, 1u << (VIRTIO_F_VERSION_1 - 32));
    } else {
        mmio_w32(g_common + C_GF, 0);
    }

    mmio_w8(g_common + C_STATUS, ST_ACK | ST_DRIVER | ST_FEATURES_OK);
    if (!(mmio_r8(g_common + C_STATUS) & ST_FEATURES_OK)) {
        log_str("device rejected FEATURES_OK");
        mmio_w8(g_common + C_STATUS, 0);
        return 0;
    }

    if (!vgpu_setup_queue()) {
        log_str("control queue setup failed");
        mmio_w8(g_common + C_STATUS, 0);
        return 0;
    }

    mmio_w8(g_common + C_STATUS,
            ST_ACK | ST_DRIVER | ST_FEATURES_OK | ST_DRIVER_OK);
    if (mmio_r8(g_common + C_STATUS) & ST_FAILED) {
        log_str("device reported FAILED");
        return 0;
    }

    g_up = 1;
    g_width  = VGPU_MAX_WIDTH;
    g_height = VGPU_MAX_HEIGHT;
    g_pitch  = g_width * 4;

    vgpu_query_display();

    if (vgpu_create_2d() < 0 || vgpu_attach_backing() < 0 ||
        vgpu_set_scanout() < 0) {
        log_str("2D resource setup failed");
        vgpu_shutdown();
        return 0;
    }

    vgpu_flush(0, 0, (i32)g_width, (i32)g_height);

    /* "1af4:1050" for the shell. */
    {
        static const char hex[] = "0123456789abcdef";
        g_pci_id[0] = '1';
        g_pci_id[1] = 'a';
        g_pci_id[2] = 'f';
        g_pci_id[3] = '4';
        g_pci_id[4] = ':';
        g_pci_id[5] = hex[(g_device_id >> 12) & 0xF];
        g_pci_id[6] = hex[(g_device_id >> 8) & 0xF];
        g_pci_id[7] = hex[(g_device_id >> 4) & 0xF];
        g_pci_id[8] = hex[g_device_id & 0xF];
        g_pci_id[9] = '\0';
    }

    serial_write("virtio-gpu: ");
    serial_write(g_pci_id);
    serial_write(" PCI ");
    log_u32(g_pci.bus);
    serial_putc(':');
    log_u32(g_pci.dev);
    serial_putc('.');
    log_u32(g_pci.func);
    serial_write(", queue ");
    log_u32(g_qsize);
    serial_write(", surface ");
    log_u32(g_width);
    serial_putc('x');
    log_u32(g_height);
    serial_write(", features ");
    log_hex(g_host_features);
    serial_write(", ready\n");
    return 1;
}

void vgpu_shutdown(void)
{
    if (g_up) {
        gpu_unref_t u;

        memset(&u, 0, sizeof(u));
        u.hdr.type = GPU_CMD_RESOURCE_UNREF;
        u.resource_id = VGPU_RESOURCE_ID;
        vgpu_cmd(&u, sizeof(u));
        g_up = 0;
    }
    if (g_common) {
        mmio_w8(g_common + C_STATUS, 0);
    }
}

int vgpu_active(void)
{
    return g_up;
}

u8 *vgpu_framebuffer(void)
{
    return (u8 *)(void *)g_surface;
}

u32 vgpu_width(void)  { return g_width; }
u32 vgpu_height(void) { return g_height; }
u32 vgpu_pitch(void)  { return g_pitch; }
u32 vgpu_bpp(void)    { return 32; }

void vgpu_flush(i32 x, i32 y, i32 w, i32 h)
{
    gpu_transfer_t t;
    gpu_flush_t f;

    if (!g_up || w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (w <= 0 || h <= 0 || (u32)x >= g_width || (u32)y >= g_height) {
        return;
    }
    if ((u32)(x + w) > g_width) {
        w = (i32)g_width - x;
    }
    if ((u32)(y + h) > g_height) {
        h = (i32)g_height - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }

    memset(&t, 0, sizeof(t));
    t.hdr.type = GPU_CMD_TRANSFER_TO_HOST_2D;
    t.r.x = (u32)x;
    t.r.y = (u32)y;
    t.r.width = (u32)w;
    t.r.height = (u32)h;
    /* QEMU reads each row of the rectangle from offset + row * pitch. */
    t.offset = (u64)(u32)y * g_pitch + (u64)(u32)x * 4u;
    t.resource_id = VGPU_RESOURCE_ID;
    if (vgpu_cmd(&t, sizeof(t)) < 0) {
        return;
    }

    memset(&f, 0, sizeof(f));
    f.hdr.type = GPU_CMD_RESOURCE_FLUSH;
    f.r = t.r;
    f.resource_id = VGPU_RESOURCE_ID;
    (void)vgpu_cmd(&f, sizeof(f));
}

const char *vgpu_name(void)
{
    return "virtio-gpu 2D";
}

const char *vgpu_pci_id(void)
{
    return g_pci_id[0] ? g_pci_id : "1af4:1050";
}

u32 vgpu_queue_size(void)     { return g_qsize; }
u32 vgpu_commands(void)       { return g_commands; }
u32 vgpu_host_features(void)  { return g_host_features; }
