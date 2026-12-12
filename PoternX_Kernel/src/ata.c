#include "ata.h"
#include "io.h"

#define ATA_DATA        0x1F0u
#define ATA_ERR         0x1F1u
#define ATA_SECCOUNT    0x1F2u
#define ATA_LBA_LO      0x1F3u
#define ATA_LBA_MID     0x1F4u
#define ATA_LBA_HI      0x1F5u
#define ATA_DRIVE       0x1F6u
#define ATA_STATUS      0x1F7u
#define ATA_COMMAND     0x1F7u

#define ATA_ERR_BIT     0x01u
#define ATA_DRQ         0x08u
#define ATA_DF_BIT      0x20u
#define ATA_BSY         0x80u
#define ATA_TIMEOUT     0x400000u

static u64 ata_irq_flags(void)
{
    u64 flags;
    __asm__ volatile("pushfq\n\tpopq %0" : "=r"(flags));
    return flags;
}

static void ata_irq_restore(u64 flags)
{
    __asm__ volatile("pushq %0\n\tpopfq" : : "r"(flags) : "memory");
}

static int ata_wait(u8 mask, u8 want)
{
    for (u32 i = 0; i < ATA_TIMEOUT; i++) {
        u8 st = inb(ATA_STATUS);
        if (st & (ATA_ERR_BIT | ATA_DF_BIT)) return -1;
        if ((st & mask) == want && !(st & ATA_BSY)) return 0;
        cpu_relax();
    }
    return -1;
}

static void ata_select(u32 lba)
{
    for (u32 i = 0; i < 4; i++) inb(ATA_STATUS);
    outb(ATA_DRIVE, 0xE0u | (u8)((lba >> 24) & 0x0Fu));
    for (u32 i = 0; i < 4; i++) inb(ATA_STATUS);
}

int ata_read_sectors(u32 lba, u16 count, void *buf)
{
    if (!buf || count == 0 || count > 255) return -1;

    u64 flags = ata_irq_flags();
    __asm__ volatile("cli" ::: "memory");

    ata_select(lba);
    outb(ATA_SECCOUNT, (u8)count);
    outb(ATA_LBA_LO, (u8)lba);
    outb(ATA_LBA_MID, (u8)(lba >> 8));
    outb(ATA_LBA_HI, (u8)(lba >> 16));
    outb(ATA_DRIVE, 0xE0u | (u8)((lba >> 24) & 0x0Fu));
    outb(ATA_COMMAND, 0x20u);

    u16 *p = (u16 *)buf;
    for (u16 s = 0; s < count; s++) {
        if (ata_wait(ATA_DRQ, ATA_DRQ) != 0) {
            ata_irq_restore(flags);
            return -1;
        }
        for (u16 i = 0; i < 256; i++) p[i] = inw(ATA_DATA);
        p += 256;
    }
    if (ata_wait(0, 0) != 0) {
        ata_irq_restore(flags);
        return -1;
    }

    ata_irq_restore(flags);
    return 0;
}

int ata_write_sectors(u32 lba, u16 count, const void *buf)
{
    if (!buf || count == 0 || count > 255) return -1;

    u64 flags = ata_irq_flags();
    __asm__ volatile("cli" ::: "memory");

    ata_select(lba);
    outb(ATA_SECCOUNT, (u8)count);
    outb(ATA_LBA_LO, (u8)lba);
    outb(ATA_LBA_MID, (u8)(lba >> 8));
    outb(ATA_LBA_HI, (u8)(lba >> 16));
    outb(ATA_DRIVE, 0xE0u | (u8)((lba >> 24) & 0x0Fu));
    outb(ATA_COMMAND, 0x30u);

    const u16 *p = (const u16 *)buf;
    for (u16 s = 0; s < count; s++) {
        if (ata_wait(ATA_DRQ, ATA_DRQ) != 0) {
            ata_irq_restore(flags);
            return -1;
        }
        for (u16 i = 0; i < 256; i++) outw(ATA_DATA, p[i]);
        p += 256;
        if (ata_wait(0, 0) != 0) {
            ata_irq_restore(flags);
            return -1;
        }
    }

    outb(ATA_COMMAND, 0xE7u);           /* cache flush */
    if (ata_wait(0, 0) != 0) {
        ata_irq_restore(flags);
        return -1;
    }

    ata_irq_restore(flags);
    return 0;
}
