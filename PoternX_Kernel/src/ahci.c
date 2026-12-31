#include "ahci.h"
#include "console.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "pmm.h"
#include "string.h"

/* AHCI register offsets (HBA memory space, BAR5). */
#define HBA_CAP     0x00u
#define HBA_GHC     0x04u
#define HBA_PI      0x0Cu

#define GHC_AE      (1u << 31)          /* AHCI enable */
#define GHC_HR      (1u << 0)           /* HBA reset */

#define PX_CLB      0x00u
#define PX_CLBU     0x04u
#define PX_FB       0x08u
#define PX_FBH      0x0Cu
#define PX_IS       0x10u
#define PX_IE       0x14u
#define PX_CMD      0x18u
#define PX_TFD      0x20u
#define PX_SIG      0x24u
#define PX_SSTS     0x28u
#define PX_SERR     0x30u
#define PX_CI       0x38u

#define PX_CMD_ST   (1u << 0)
#define PX_CMD_FRE  (1u << 4)
#define PX_CMD_FR   (1u << 14)
#define PX_CMD_CR   (1u << 15)

#define PX_TFD_ERR  (1u << 0)
#define PX_TFD_DRQ  (1u << 3)
#define PX_TFD_BSY  (1u << 7)

#define PX_IS_TFES  (1u << 30)          /* task file error status */

#define SATA_SIG    0x00000101u         /* ATA disk signature */
#define DET_PRESENT 3u

#define CMD_SLOTS   32
#define CMD_TIMEOUT_TICKS 200u          /* 2 s at 100 Hz */

static u64 s_abar;
static int s_port = -1;
static int s_ready;
static u64 s_sectors;
static char s_model[41];

/* DMA structures (phys == virt under the boot identity map). */
static u64 s_cmdlist;                   /* 32 headers, 1 page */
static u64 s_fis;                       /* received FIS area, 1 page */
static u64 s_cmdtab;                    /* 32 x 256 B command tables */
static u64 s_idbuf;                     /* IDENTIFY page */

static u32 hba_rd(u32 off)
{
    return *(volatile u32 *)(uintptr_t)(s_abar + off);
}

static void hba_wr(u32 off, u32 value)
{
    *(volatile u32 *)(uintptr_t)(s_abar + off) = value;
}

static u32 px_rd(u32 off)
{
    return hba_rd(0x100u + (u32)s_port * 0x80u + off);
}

static void px_wr(u32 off, u32 value)
{
    hba_wr(0x100u + (u32)s_port * 0x80u + off, value);
}

static int port_stop(void)
{
    u32 cmd = px_rd(PX_CMD);
    if (cmd & PX_CMD_ST) {
        px_wr(PX_CMD, cmd & ~PX_CMD_ST);
        u64 deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
        while (px_rd(PX_CMD) & PX_CMD_CR) {
            if (pit_ticks() >= deadline) return -1;
            cpu_relax();
        }
    }
    cmd = px_rd(PX_CMD);
    if (cmd & PX_CMD_FRE) {
        px_wr(PX_CMD, cmd & ~PX_CMD_FRE);
        u64 deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
        while (px_rd(PX_CMD) & PX_CMD_FR) {
            if (pit_ticks() >= deadline) return -1;
            cpu_relax();
        }
    }
    return 0;
}

static int port_start(void)
{
    if (port_stop() != 0) return -1;

    px_wr(PX_CLB, (u32)s_cmdlist);
    px_wr(PX_CLBU, (u32)(s_cmdlist >> 32));
    px_wr(PX_FB, (u32)s_fis);
    px_wr(PX_FBH, (u32)(s_fis >> 32));
    px_wr(PX_SERR, 0xFFFFFFFFu);
    px_wr(PX_IS, 0xFFFFFFFFu);
    px_wr(PX_IE, 0);

    px_wr(PX_CMD, PX_CMD_FRE | PX_CMD_ST);

    u64 deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
    while (px_rd(PX_TFD) & PX_TFD_BSY) {
        if (pit_ticks() >= deadline) return -1;
        cpu_relax();
    }
    return 0;
}

/* Issue one command in polling mode. `buf` is a phys==virt DMA buffer
 * for transfers; count is in sectors (0 only for FLUSH). */
static int ahci_issue(u8 command, u32 lba, u16 count, void *buf, int is_write)
{
    if (s_port < 0) return -1;

    /* Wait until the port is idle, then claim a free command slot. */
    u64 deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
    while (px_rd(PX_TFD) & PX_TFD_BSY) {
        if (pit_ticks() >= deadline) return -1;
        cpu_relax();
    }

    u32 ci = px_rd(PX_CI);
    int slot = -1;
    for (int i = 0; i < CMD_SLOTS; i++) {
        if (!(ci & (1u << i))) { slot = i; break; }
    }
    if (slot < 0) return -1;

    u8 *ct = (u8 *)(uintptr_t)(s_cmdtab + (u64)slot * 256u);
    memset(ct, 0, 256);

    /* Register FIS (host-to-device) at the head of the command table. */
    u8 *fis = ct;
    fis[0] = 0x27;                      /* FIS type: register H2D */
    fis[1] = 0x80;                      /* C bit: update command */
    fis[2] = command;
    fis[3] = 0;                         /* features 7:0 */
    if (command != 0xEC) {              /* IDENTIFY: LBA fields stay 0 */
        fis[4] = (u8)lba;
        fis[5] = (u8)(lba >> 8);
        fis[6] = (u8)(lba >> 16);
        fis[7] = 0x40;                  /* device: LBA mode */
        fis[8] = (u8)(lba >> 24);
        fis[9] = 0;                     /* LBA bits 32..47 (u32 API) */
        fis[10] = 0;
        fis[11] = 0;                    /* features 15:8 */
        fis[12] = (u8)count;
        fis[13] = (u8)(count >> 8);
        fis[14] = 0;
        fis[15] = 0;
    }

    u32 prdtl = 0;
    u32 bytes = (u32)count * 512u;
    if (count > 0) {
        u32 *prdt = (u32 *)(uintptr_t)(s_cmdtab + (u64)slot * 256u + 128u);
        prdt[0] = (u32)(uintptr_t)buf;
        prdt[1] = (u32)((u64)(uintptr_t)buf >> 32);
        prdt[2] = 0;
        prdt[3] = (bytes - 1) | (1u << 31);   /* byte count - 1, IRQ on completion */
        prdtl = 1;
    }

    u32 *hdr = (u32 *)(uintptr_t)(s_cmdlist + (u64)slot * 32u);
    for (int i = 0; i < 8; i++) hdr[i] = 0;
    hdr[0] = 5u | (is_write ? (1u << 14) : 0u) | (prdtl << 16);
    hdr[1] = bytes;
    hdr[2] = (u32)(s_cmdtab + (u64)slot * 256u);
    hdr[3] = (u32)((s_cmdtab + (u64)slot * 256u) >> 32);

    px_wr(PX_SERR, 0xFFFFFFFFu);
    px_wr(PX_IS, 0xFFFFFFFFu);

    __asm__ volatile("mfence" ::: "memory");
    px_wr(PX_CI, 1u << slot);

    deadline = pit_ticks() + CMD_TIMEOUT_TICKS;
    while (px_rd(PX_CI) & (1u << slot)) {
        if (pit_ticks() >= deadline) return -1;
        if (px_rd(PX_IS) & PX_IS_TFES) return -1;
        if (px_rd(PX_TFD) & PX_TFD_ERR) return -1;
        cpu_relax();
    }
    if (px_rd(PX_IS) & PX_IS_TFES) return -1;
    if (px_rd(PX_TFD) & PX_TFD_ERR) return -1;
    return 0;
}

static int ahci_flush(void)
{
    return ahci_issue(0xEA, 0, 0, NULL, 0);     /* FLUSH CACHE EXT */
}

void ahci_init(void)
{
    pci_dev_t dev;
    if (!pci_find_class(0x010601, &dev)) {
        kputs("ahci: no SATA AHCI controller\n");
        return;
    }

    pci_enable(&dev);
    s_abar = pci_bar(&dev, 5);
    if (!s_abar || (pci_cfg_read32(&dev, 0x10 + 5 * 4) & 1u)) {
        kputs("ahci: controller has no MMIO BAR5\n");
        return;
    }

    hba_wr(HBA_GHC, hba_rd(HBA_GHC) | GHC_AE);

    /* DMA structures: command list page, FIS page, 32 command tables
     * (8 KiB) in one contiguous block, plus an IDENTIFY page. */
    u64 block = pmm_alloc_pages(4);
    s_idbuf = pmm_alloc_page();
    if (!block || !s_idbuf) {
        kputs("ahci: cannot allocate DMA structures\n");
        return;
    }
    memset((void *)(uintptr_t)block, 0, 4 * 4096);
    memset((void *)(uintptr_t)s_idbuf, 0, 4096);
    s_cmdlist = block;
    s_fis = block + 4096;
    s_cmdtab = block + 8192;

    u32 pi = hba_rd(HBA_PI);
    for (int port = 0; port < 32; port++) {
        if (!(pi & (1u << port))) continue;
        s_port = port;
        if (px_rd(PX_SIG) != SATA_SIG) continue;
        if ((px_rd(PX_SSTS) & 0xFu) != DET_PRESENT) continue;
        if (px_rd(PX_TFD) == 0xFFu) continue;   /* floating bus: no device */

        if (port_start() != 0) continue;
        if (ahci_issue(0xEC, 0, 1, (void *)(uintptr_t)s_idbuf, 0) != 0) {
            continue;                            /* IDENTIFY failed */
        }

        const u16 *id = (const u16 *)(uintptr_t)s_idbuf;
        for (int i = 0; i < 20; i++) {
            s_model[i * 2] = (char)(id[27 + i] >> 8);
            s_model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
        }
        s_model[40] = 0;
        for (int i = 39; i >= 0 && s_model[i] == ' '; i--) s_model[i] = 0;

        u64 total48 = (u64)id[100] | ((u64)id[101] << 16) |
                      ((u64)id[102] << 32) | ((u64)id[103] << 48);
        u64 total28 = (u64)id[60] | ((u64)id[61] << 16);
        s_sectors = (id[83] & 0x0400u) && total48 ? total48 : total28;
        s_ready = 1;
        break;
    }

    if (s_ready) {
        kprintf("ahci: SATA disk ready (port %d, \"%s\", %llu sectors)\n",
                s_port, s_model, s_sectors);
    } else {
        s_port = -1;
        kputs("ahci: controller present, no SATA disk\n");
    }
}

int ahci_available(void)
{
    return s_ready;
}

static int ahci_xfer(u32 lba, u16 count, void *buf, int is_write)
{
    if (!s_ready || !buf || count == 0 || count > 8192) return -1;
    if (s_sectors && (u64)lba + count > s_sectors) return -1;

    u8 cmd = is_write ? 0x35 : 0x25;    /* WRITE/READ DMA EXT */
    if (ahci_issue(cmd, lba, count, buf, is_write) != 0) return -1;
    if (is_write && ahci_flush() != 0) return -1;
    return 0;
}

int ahci_read_sectors(u32 lba, u16 count, void *buf)
{
    return ahci_xfer(lba, count, buf, 0);
}

int ahci_write_sectors(u32 lba, u16 count, const void *buf)
{
    return ahci_xfer(lba, count, (void *)buf, 1);
}
