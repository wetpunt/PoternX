#include "nvme.h"
#include "console.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "pmm.h"
#include "string.h"

/* NVMe controller registers (BAR0). */
#define NVME_CAP       0x00u            /* u64 */
#define NVME_CC        0x14u
#define NVME_CSTS      0x1Cu
#define NVME_AQA       0x24u
#define NVME_ASQ       0x28u            /* u64 */
#define NVME_ACQ       0x30u            /* u64 */
#define NVME_DOORBELL  0x1000u

#define CC_EN          (1u << 0)
#define CSTS_RDY       (1u << 0)

#define QUEUE_ENTRIES  64
#define CMD_TIMEOUT_TICKS 200u          /* 2 s at 100 Hz */
#define RDY_TIMEOUT_TICKS 500u          /* 5 s */

typedef struct {
    u64 sq;                             /* submission queue base */
    u64 cq;                             /* completion queue base */
    u32 size;                           /* entries in each queue */
    u32 sq_tail;
    u32 cq_head;
    u32 cq_phase;                       /* current completion phase */
    u64 sq_db;                          /* tail doorbell address */
    u64 cq_db;                          /* head doorbell address */
    u32 next_cid;
} nvme_queue_t;

static u64 s_bar0;
static u32 s_db_stride;                 /* bytes between doorbells */
static nvme_queue_t s_admin;
static nvme_queue_t s_io;
static int s_ready;
static u64 s_sectors;
static u64 s_prp_list_page;
static u64 s_id_page;

static u32 rd32r(u64 off)
{
    return *(volatile u32 *)(uintptr_t)(s_bar0 + off);
}

static void wr32r(u64 off, u32 value)
{
    *(volatile u32 *)(uintptr_t)(s_bar0 + off) = value;
}

static void wr64r(u64 off, u64 value)
{
    *(volatile u64 *)(uintptr_t)(s_bar0 + off) = value;
}

static void db_write(u64 addr, u32 value)
{
    *(volatile u32 *)(uintptr_t)addr = value;
}

static int wait_rdy(int want)
{
    u64 deadline = pit_ticks() + RDY_TIMEOUT_TICKS;
    while (((rd32r(NVME_CSTS) & CSTS_RDY) != 0) != (want != 0)) {
        if (pit_ticks() >= deadline) return -1;
        cpu_relax();
    }
    return 0;
}

static void queue_setup(nvme_queue_t *q, u64 sq, u64 cq, u32 id)
{
    memset(q, 0, sizeof(*q));
    q->sq = sq;
    q->cq = cq;
    q->size = QUEUE_ENTRIES;
    q->cq_phase = 1;
    u64 db = s_bar0 + NVME_DOORBELL + (u64)id * 2u * s_db_stride;
    q->sq_db = db;
    q->cq_db = db + s_db_stride;
}

/* Submit one 64-byte NVMe command and poll its completion.
 * Layout: dword0 opcode/CID, dword1 NSID, dwords 6/7 PRP1,
 * dwords 8/9 PRP2, dwords 10..15 command-specific (c10..c15). */
static int nvme_submit(nvme_queue_t *q, u8 opcode, u32 nsid,
                       u32 c10, u32 c11, u32 c12, u32 c13, u32 c14, u32 c15,
                       u64 prp1, u64 prp2)
{
    u32 cid = q->next_cid++ & 0xFFFFu;
    if (cid == 0) cid = q->next_cid++ & 0xFFFFu;

    u32 *cmd = (u32 *)(uintptr_t)(q->sq + (u64)q->sq_tail * 64u);
    for (int i = 0; i < 16; i++) cmd[i] = 0;
    cmd[0] = (u32)opcode | (cid << 16);
    cmd[1] = nsid;
    cmd[6] = (u32)prp1;
    cmd[7] = (u32)(prp1 >> 32);
    cmd[8] = (u32)prp2;
    cmd[9] = (u32)(prp2 >> 32);
    cmd[10] = c10;
    cmd[11] = c11;
    cmd[12] = c12;
    cmd[13] = c13;
    cmd[14] = c14;
    cmd[15] = c15;

    __asm__ volatile("mfence" ::: "memory");
    q->sq_tail = (q->sq_tail + 1) % q->size;
    db_write(q->sq_db, q->sq_tail);

    u64 deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
    for (;;) {
        u32 *cqe = (u32 *)(uintptr_t)(q->cq + (u64)q->cq_head * 16u);
        u32 dw3 = cqe[3];
        if ((((dw3 >> 16) & 1u) == q->cq_phase)) {
            u32 got_cid = dw3 & 0xFFFFu;
            u32 status = (dw3 >> 17) & 0x7FFFu;
            q->cq_head++;
            if (q->cq_head == q->size) {
                q->cq_head = 0;
                q->cq_phase ^= 1u;
            }
            db_write(q->cq_db, q->cq_head);
            if (got_cid != cid || status) {
                kprintf("nvme: cmd %#x dw3 %#x status %#x cid %u expect %u\n",
                        opcode, dw3, status, got_cid, cid);
                return -1;
            }
            return 0;
        }
        if (pit_ticks() >= deadline) return -1;
        cpu_relax();
    }
}

static u64 alloc_zero_page(void)
{
    u64 page = pmm_alloc_page();
    if (page) memset((void *)(uintptr_t)page, 0, 4096);
    return page;
}

static int admin_identify(u32 nsid, u32 cns, void *buf)
{
    /* cdw10: CNS in bits 7:0. */
    return nvme_submit(&s_admin, 0x06, nsid, cns, 0, 0, 0, 0, 0,
                       (u64)(uintptr_t)buf, 0);
}

void nvme_init(void)
{
    pci_dev_t dev;
    if (!pci_find_class(0x010802, &dev)) {
        kputs("nvme: no NVMe controller\n");
        return;
    }

    pci_enable(&dev);
    s_bar0 = pci_bar(&dev, 0);
    if (!s_bar0) {
        kputs("nvme: controller has no BAR0\n");
        return;
    }

    u64 cap = *(volatile u64 *)(uintptr_t)s_bar0;
    /* CAP.DSTRD lives in bits 35:32 (the high dword's low nibble). */
    u32 dstrd = (u32)((cap >> 32) & 0xFu);
    s_db_stride = 4u << dstrd;

    /* Stop the controller if firmware left it running. */
    if (rd32r(NVME_CC) & CC_EN) {
        wr32r(NVME_CC, rd32r(NVME_CC) & ~CC_EN);
        if (wait_rdy(0) != 0) {
            kputs("nvme: controller did not stop\n");
            return;
        }
    }

    u64 asq = alloc_zero_page();
    u64 acq = alloc_zero_page();
    u64 iosq = alloc_zero_page();
    u64 iocq = alloc_zero_page();
    s_id_page = alloc_zero_page();
    s_prp_list_page = alloc_zero_page();
    if (!asq || !acq || !iosq || !iocq || !s_id_page || !s_prp_list_page) {
        kputs("nvme: cannot allocate queue memory\n");
        return;
    }

    /* Admin queue size (64 entries, fields are size-1), then enable
     * with 64-byte SQ entries (IOSQES=6, i.e. 2^6 bytes) and 16-byte
     * CQ entries (IOCQES=4). The entry-size fields are byte-size
     * exponents; controllers reject queue creation on a mismatch. */
    wr32r(NVME_AQA, (QUEUE_ENTRIES - 1) | ((QUEUE_ENTRIES - 1) << 16));
    wr64r(NVME_ASQ, asq);
    wr64r(NVME_ACQ, acq);
    queue_setup(&s_admin, asq, acq, 0);

    u32 cc = CC_EN | (6u << 16) | (4u << 20);
    wr32r(NVME_CC, cc);
    if (wait_rdy(1) != 0) {
        kputs("nvme: controller did not become ready\n");
        return;
    }

    if (admin_identify(0, 1, (void *)(uintptr_t)s_id_page) != 0) {
        kputs("nvme: controller identify failed\n");
        return;
    }
    if (admin_identify(1, 0, (void *)(uintptr_t)s_id_page) != 0) {
        kputs("nvme: namespace identify failed\n");
        return;
    }
    const u8 *ns = (const u8 *)(uintptr_t)s_id_page;
    u64 nsze = 0;
    for (int i = 0; i < 8; i++) nsze |= (u64)ns[i] << (8 * i);
    u8 lbads = ns[128 + 2];                    /* LBAF0.LBADS */
    if (!nsze || lbads != 9) {
        kputs("nvme: namespace 1 missing or not 512-byte\n");
        return;
    }
    s_sectors = nsze;

    /* One I/O completion queue (id 1, polling), then one submission
     * queue bound to it. Create commands carry queue id in cdw10 low
     * half and size-1 in the high half. */
    queue_setup(&s_io, iosq, iocq, 1);
    if (nvme_submit(&s_admin, 0x05, 0,
                    1u | ((QUEUE_ENTRIES - 1) << 16), 1u,
                    0, 0, 0, 0, iocq, 0) != 0) {
        kputs("nvme: create IO completion queue failed\n");
        return;
    }
    if (nvme_submit(&s_admin, 0x01, 0,
                    1u | ((QUEUE_ENTRIES - 1) << 16), 1u | (1u << 16),
                    0, 0, 0, 0, iosq, 0) != 0) {
        kputs("nvme: create IO submission queue failed\n");
        return;
    }

    s_ready = 1;
    kprintf("nvme: namespace ready (queue 1, %llu sectors)\n", s_sectors);
}

int nvme_available(void)
{
    return s_ready;
}

/* Fill PRP1/PRP2 for a phys==virt buffer, using the PRP list page for
 * transfers spanning more than two pages. */
static int setup_prp(void *buf, u32 bytes, u64 *prp1, u64 *prp2)
{
    u64 addr = (u64)(uintptr_t)buf;
    u64 off = addr & 4095u;
    u64 pages = (off + bytes + 4095u) / 4096u;
    u64 base = addr & ~4095ULL;

    *prp1 = addr;
    if (pages == 1) {
        *prp2 = 0;
    } else if (pages == 2) {
        *prp2 = base + 4096u;
    } else {
        if (pages - 1 > 512) return -1;       /* list page capacity */
        u64 *list = (u64 *)(uintptr_t)s_prp_list_page;
        for (u64 i = 1; i < pages; i++) {
            list[i - 1] = base + i * 4096u;
        }
        *prp2 = s_prp_list_page;
    }
    return 0;
}

static int nvme_io(u32 lba, u16 count, void *buf, int is_write)
{
    if (!s_ready || !buf || count == 0 || count > 128) return -1;
    if ((u64)lba + count > s_sectors) return -1;

    u64 prp1 = 0, prp2 = 0;
    if (setup_prp(buf, (u32)count * 512u, &prp1, &prp2) != 0) return -1;

    /* Read (0x02) / Write (0x01) on namespace 1: cdw10/11 = LBA,
     * cdw12 low half = NLB-1. */
    return nvme_submit(&s_io, is_write ? 0x01 : 0x02, 1,
                       lba, 0, (u32)count - 1, 0, 0, 0,
                       prp1, prp2);
}

int nvme_read_sectors(u32 lba, u16 count, void *buf)
{
    return nvme_io(lba, count, buf, 0);
}

int nvme_write_sectors(u32 lba, u16 count, const void *buf)
{
    return nvme_io(lba, count, (void *)buf, 1);
}
