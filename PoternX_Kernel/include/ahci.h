#pragma once

#include "types.h"

/* Polled AHCI (SATA) driver: finds the first AHCI controller by PCI
 * class, brings up the first populated port, and offers sector DMA
 * (READ/WRITE DMA EXT) mirroring the ATA PIO helper API. When no SATA
 * device is present ahci_available() stays 0 and callers fall back to
 * legacy IDE PIO. Note PotLoader still loads the kernel itself through
 * IDE ports, so a boot image on a lone SATA drive is not bootable yet;
 * this driver serves the userfs snapshot disk. */

void ahci_init(void);
int  ahci_available(void);
int  ahci_read_sectors(u32 lba, u16 count, void *buf);
int  ahci_write_sectors(u32 lba, u16 count, const void *buf);
