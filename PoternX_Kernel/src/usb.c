#include "usb.h"
#include "console.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "pmm.h"
#include "string.h"

/* UHCI I/O registers (BAR4). */
#define U_CMD        0x00u
#define U_STS        0x02u
#define U_INTR       0x04u
#define U_FRNUM      0x06u
#define U_FLBASE     0x08u
#define U_SOF        0x0Cu
#define U_PORTSC1    0x10u
#define U_PORTSC2    0x12u

#define CMD_RS       0x0001u
#define CMD_HCRESET  0x0002u
#define STS_HALTED   0x0020u

#define PORT_CCS     0x0001u
#define PORT_EN      0x0004u
#define PORT_RESET   0x0200u

/* TD control dword bits. */
#define TD_ACTIVE    (1u << 23)
#define TD_IOC       (1u << 24)
#define TD_ERRCNT    (3u << 27)
#define TD_ERR_MASK  ((1u << 22) | (1u << 20) | (1u << 18))  /* STALL|BABBLE|TIMEOUT */
#define TD_ACTLEN    0x7FFu

/* Frame-list / QH / TD link pointer bits. */
#define LINK_T       0x1u
#define LINK_QH      0x2u
#define LINK_VF      0x4u

#define PID_SETUP    0x2Du
#define PID_IN       0x69u
#define PID_OUT      0xE1u

#define TD_POOL      64u
#define BOT_CHUNK_SECTORS 4u

typedef struct {
    u32 link;
    u32 ctrl;
    u32 token;
    u32 buffer;
} td_t;

typedef struct {
    u32 hlink;
    u32 elink;
} qh_t;

static u16 s_io;
static int s_have_ctrl;
static int s_ready;

static u64 s_framelist;            /* 1024 entries, 1 page */
static u64 s_qh_page;              /* one QH at offset 0 */
static u64 s_td_page;              /* TD_POOL descriptors */
static u64 s_scratch;              /* descriptors, setup, CBW/CSW */

static volatile qh_t *s_qh;
static volatile td_t *s_td;

static u8  s_addr;
static u16 s_ep0max;
static u16 s_vid, s_pid;
static u8  s_devclass;
static u8  s_bulk_in_ep, s_bulk_out_ep;
static u16 s_bulk_in_max, s_bulk_out_max;
static int s_in_toggle, s_out_toggle;
static u32 s_tag;
static u64 s_sectors;
static u32 s_sectsize;
static char s_vendor[9];
static char s_product[17];

static u16 reg_rd(u32 off) { return inw((u16)(s_io + off)); }
static void reg_wr(u32 off, u16 v) { outw((u16)(s_io + off), v); }

static u16 rd16le(const u8 *p) { return (u16)(p[0] | ((u16)p[1] << 8)); }
static u32 rd32be(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}
static u32 rd32le(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* ---- transfer engine ------------------------------------------------- */

static void td_build(u32 idx, u8 pid, u8 addr, u8 ep, int toggle,
                     u32 maxlen, u64 bufphys)
{
    volatile td_t *td = &s_td[idx];
    td->token = (u32)pid
              | ((u32)addr << 8)
              | ((u32)ep << 15)
              | ((toggle ? 1u : 0u) << 19)
              | (((maxlen - 1u) & 0x7FFu) << 21);
    td->buffer = (u32)bufphys;
    td->ctrl = TD_ERRCNT | TD_ACTIVE;
    td->link = LINK_T;
}

/* Link TDs 0..n-1 into a chain, hang it off the QH, and poll the last
 * TD for completion. Returns 0 ok, -1 timeout, -2 TD error. */
static int submit_chain(u32 n, u32 timeout_ticks)
{
    if (n == 0 || n > TD_POOL) return -2;
    for (u32 i = 0; i + 1 < n; i++) {
        s_td[i].link = (u32)(s_td_page + i * sizeof(td_t)) + sizeof(td_t)
                     | LINK_VF;
    }
    s_td[n - 1].ctrl |= TD_IOC;
    s_td[n - 1].link = LINK_T;
    __asm__ volatile("" ::: "memory");
    s_qh->elink = (u32)s_td_page | LINK_VF;

    u64 deadline = pit_ticks() + timeout_ticks;
    while (s_td[n - 1].ctrl & TD_ACTIVE) {
        if (pit_ticks() >= deadline) {
            s_qh->elink = LINK_T;
            return -1;
        }
        cpu_relax();
    }
    s_qh->elink = LINK_T;
    for (u32 i = 0; i < n; i++) {
        if (s_td[i].ctrl & TD_ERR_MASK) return -2;
    }
    return 0;
}

/* One control transfer. data is a phys==virt scratch buffer. */
static int usb_control(u8 addr, u16 ep0max, u8 reqtype, u8 request,
                       u16 value, u16 index, void *data, u16 len)
{
    u8 *setup = (u8 *)(uintptr_t)(s_scratch + 0xF00);
    setup[0] = reqtype;
    setup[1] = request;
    setup[2] = (u8)value;
    setup[3] = (u8)(value >> 8);
    setup[4] = (u8)index;
    setup[5] = (u8)(index >> 8);
    setup[6] = (u8)len;
    setup[7] = (u8)(len >> 8);

    u32 n = 0;
    td_build(n++, PID_SETUP, addr, 0, 0, 8, s_scratch + 0xF00);
    int toggle = 1;
    int dir_in = (reqtype & 0x80) != 0;
    u16 off = 0;
    while (off < len) {
        u16 chunk = len - off;
        if (chunk > ep0max) chunk = ep0max;
        if (n >= TD_POOL - 1) return -2;
        td_build(n++, dir_in ? PID_IN : PID_OUT, addr, 0, toggle,
                 chunk, (u64)(uintptr_t)data + off);
        toggle ^= 1;
        off = (u16)(off + chunk);
    }
    td_build(n++, dir_in ? PID_OUT : PID_IN, addr, 0, toggle, 0,
             s_scratch + 0xF00);
    int rc = submit_chain(n, 200);
    return rc;
}

static int get_desc(u8 addr, u16 ep0max, u8 type, u8 idx, void *buf, u16 len)
{
    return usb_control(addr, ep0max, 0x80, 6,
                       (u16)(((u16)type << 8) | idx), 0, buf, len);
}

/* ---- BOT mass storage ------------------------------------------------ */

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

static int bulk_xfer(u8 ep, u16 maxpkt, int dir_in, u64 bufphys, u32 len,
                     int *toggle)
{
    u32 n = 0;
    u32 off = 0;
    while (off < len) {
        u32 chunk = len - off;
        if (chunk > maxpkt) chunk = maxpkt;
        if (n >= TD_POOL) return -2;
        td_build(n++, dir_in ? PID_IN : PID_OUT, s_addr, ep, *toggle,
                 chunk, bufphys + off);
        *toggle ^= 1;
        off += chunk;
    }
    if (n == 0) return 0;
    return submit_chain(n, 300);
}

/* Run one SCSI command. Returns the CSW status (0 = ok) or <0. */
static int scsi_cmd(const u8 *cdb, u8 cdb_len, void *data, u32 data_len,
                    int dir_in)
{
    volatile cbw_t *cbw = (volatile cbw_t *)(uintptr_t)(s_scratch + 0xF20);
    volatile csw_t *csw = (volatile csw_t *)(uintptr_t)(s_scratch + 0xF60);
    memset((void *)(uintptr_t)(s_scratch + 0xF20), 0, 96);

    cbw->sig = 0x43425355u;                 /* USBC */
    cbw->tag = ++s_tag;
    cbw->data_len = data_len;
    cbw->flags = dir_in ? 0x80 : 0x00;
    cbw->lun = 0;
    cbw->cmd_len = cdb_len;
    for (u8 i = 0; i < cdb_len && i < 16; i++) cbw->cmd[i] = cdb[i];

    int rc = bulk_xfer(s_bulk_out_ep, s_bulk_out_max, 0,
                       s_scratch + 0xF20, sizeof(cbw_t), &s_out_toggle);
    if (rc != 0) return rc;
    if (data_len) {
        rc = bulk_xfer(dir_in ? s_bulk_in_ep : s_bulk_out_ep,
                       dir_in ? s_bulk_in_max : s_bulk_out_max,
                       dir_in, (u64)(uintptr_t)data, data_len,
                       dir_in ? &s_in_toggle : &s_out_toggle);
        if (rc != 0) return rc;
    }
    rc = bulk_xfer(s_bulk_in_ep, s_bulk_in_max, 1,
                   s_scratch + 0xF60, sizeof(csw_t), &s_in_toggle);
    if (rc != 0) return rc;
    if (csw->sig != 0x53425355u || csw->tag != s_tag) return -3;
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

static void trim_copy(char *dst, const u8 *src, int n)
{
    int end = n;
    while (end > 0 && (src[end - 1] == ' ' || src[end - 1] == 0)) end--;
    int i = 0;
    for (; i < end; i++) dst[i] = (char)src[i];
    dst[i] = 0;
}

static int bot_setup(void)
{
    u8 *buf = (u8 *)(uintptr_t)s_scratch;

    scsi_wait_ready();

    u8 cdb[10];
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x12;                          /* INQUIRY */
    cdb[4] = 36;
    if (scsi_cmd(cdb, 6, buf, 36, 1) != 0) return -1;
    trim_copy(s_vendor, buf + 8, 8);
    trim_copy(s_product, buf + 16, 16);

    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x25;                          /* READ CAPACITY(10) */
    if (scsi_cmd(cdb, 10, buf, 8, 1) != 0) return -1;
    s_sectors = (u64)rd32be(buf) + 1;
    s_sectsize = rd32be(buf + 4);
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

int usb_available(void) { return s_ready; }

int usb_read_sectors(u32 lba, u16 count, void *buf)
{
    return bot_rw(lba, count, buf, 0);
}

int usb_write_sectors(u32 lba, u16 count, const void *buf)
{
    return bot_rw(lba, count, (void *)buf, 1);
}

void usb_print_status(void)
{
    if (!s_have_ctrl) {
        kputs("usb: no UHCI controller\n");
        return;
    }
    if (!s_ready) {
        kputs("usb: UHCI controller present, no mass-storage device\n");
        return;
    }
    kprintf("usb: mass storage %#x:%04x \"%s %s\", %llu sectors x %u B\n",
            s_vid, s_pid, s_vendor, s_product,
            (unsigned long long)s_sectors, (unsigned)s_sectsize);
}

/* ---- enumeration ----------------------------------------------------- */

static int enumerate_port(u32 port_off)
{
    u8 *buf = (u8 *)(uintptr_t)s_scratch;
    u16 sc = reg_rd(port_off);
    if (!(sc & PORT_CCS)) return 0;

    /* Port reset: assert, hold, deassert, wait for enable. */
    reg_wr(port_off, PORT_RESET);
    pit_sleep_ms(60);
    reg_wr(port_off, 0);
    u64 deadline = pit_ticks() + 100;
    while (pit_ticks() < deadline) {
        sc = reg_rd(port_off);
        if (sc & PORT_EN) break;
        cpu_relax();
    }
    if (!(reg_rd(port_off) & PORT_EN)) {
        reg_wr(port_off, PORT_EN);
        pit_sleep_ms(20);
    }
    pit_sleep_ms(20);

    /* Default-address probe: learn the control endpoint packet size. */
    if (get_desc(0, 8, 1, 0, buf, 8) != 0) return -1;
    u16 ep0max = buf[7];
    if (ep0max == 0 || ep0max > 64) ep0max = 8;
    s_ep0max = ep0max;

    /* Assign address 1, then read the full device descriptor. */
    if (usb_control(0, ep0max, 0x00, 5, 1, 0, NULL, 0) != 0) return -1;
    s_addr = 1;
    pit_sleep_ms(20);
    if (get_desc(1, ep0max, 1, 0, buf, 18) != 0) return -1;
    if (buf[0] != 18 || buf[1] != 1) return -1;
    s_vid = rd16le(buf + 8);
    s_pid = rd16le(buf + 10);
    s_devclass = buf[4];

    /* Configuration: header first, then the whole blob. */
    if (get_desc(1, ep0max, 2, 0, buf, 9) != 0) return -1;
    u32 total = rd16le(buf + 2);
    if (total < 9 || total > 3500) total = 9;
    if (get_desc(1, ep0max, 2, 0, buf, (u16)total) != 0) return -1;

    int is_mass = 0;
    u32 off = buf[0];                   /* skip the config header itself */
    while (off + 2 <= total) {
        u8 dlen = buf[off];
        u8 dtype = buf[off + 1];
        if (dlen < 2) break;
        if (dtype == 4 && dlen >= 9) {          /* interface */
            if (buf[off + 5] == 0x08 && buf[off + 6] == 0x06) is_mass = 1;
        } else if (dtype == 5 && dlen >= 7) {   /* endpoint */
            u8 addr = buf[off + 2];
            u8 attr = buf[off + 3] & 3;
            u16 maxp = rd16le(buf + off + 4) & 0x7FF;
            if (attr == 2 && maxp) {            /* bulk */
                if (addr & 0x80) {
                    s_bulk_in_ep = addr & 0x0F;
                    s_bulk_in_max = maxp;
                } else {
                    s_bulk_out_ep = addr & 0x0F;
                    s_bulk_out_max = maxp;
                }
            }
        }
        off += dlen;
    }
    if (!is_mass || !s_bulk_in_ep || !s_bulk_out_ep) return -1;

    if (usb_control(1, ep0max, 0x00, 9, buf[5], 0, NULL, 0) != 0)
        return -1;                              /* SET_CONFIGURATION */

    s_in_toggle = 0;
    s_out_toggle = 0;
    s_tag = 0;
    if (bot_setup() != 0) return -1;
    return 1;
}

void usb_init(void)
{
    pci_dev_t dev;
    if (!pci_find_class(0x0C0300, &dev)) {
        kputs("usb: no UHCI controller\n");
        return;
    }
    pci_enable(&dev);
    s_io = (u16)pci_bar(&dev, 4);
    if (!s_io) {
        kputs("usb: UHCI controller has no I/O BAR\n");
        return;
    }

    s_framelist = pmm_alloc_page();
    s_qh_page = pmm_alloc_page();
    s_td_page = pmm_alloc_page();
    s_scratch = pmm_alloc_page();
    if (!s_framelist || !s_qh_page || !s_td_page || !s_scratch) {
        kputs("usb: cannot allocate transfer memory\n");
        return;
    }
    memset((void *)(uintptr_t)s_framelist, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)s_qh_page, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)s_td_page, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)s_scratch, 0, PAGE_SIZE);
    s_qh = (volatile qh_t *)(uintptr_t)s_qh_page;
    s_td = (volatile td_t *)(uintptr_t)s_td_page;
    s_qh->hlink = LINK_T;
    s_qh->elink = LINK_T;
    for (int i = 0; i < 1024; i++) {
        ((volatile u32 *)(uintptr_t)s_framelist)[i] =
            (u32)s_qh_page | LINK_QH;
    }

    /* Controller reset, then halted-state programming. */
    reg_wr(U_CMD, CMD_HCRESET);
    pit_sleep_ms(20);
    reg_wr(U_INTR, 0);
    reg_wr(U_FLBASE, (u16)s_framelist);
    reg_wr(U_FLBASE + 2, (u16)(s_framelist >> 16));
    reg_wr(U_FRNUM, 0);
    reg_wr(U_SOF, 64);
    s_have_ctrl = 1;
    reg_wr(U_CMD, CMD_RS);

    u64 deadline = pit_ticks() + 100;
    while ((reg_rd(U_STS) & STS_HALTED) && pit_ticks() < deadline)
        cpu_relax();

    int r = enumerate_port(U_PORTSC1);
    if (r <= 0) r = enumerate_port(U_PORTSC2);
    if (r > 0) {
        s_ready = 1;
        kprintf("usb: UHCI mass storage ready (IO %#x, %s %s, %llu sectors)\n",
                s_io, s_vendor, s_product,
                (unsigned long long)s_sectors);
    } else {
        kputs("usb: UHCI controller ready, no mass-storage device\n");
    }
}
