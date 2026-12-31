#pragma once

#include "types.h"

/* Polled NVMe driver: PCI class 0x010802 controller, one admin queue
 * pair plus one I/O queue pair, namespace 1 with 512-byte LBAs, sector
 * DMA (Read/Write) mirroring the ATA/AHCI helper API. PRP1/PRP2/PRP-list
 * transfers cover up to 128 sectors per command, which matches the
 * userfs chunking. Interrupts are unused; completions are polled.
 * When no controller/namespace is usable, nvme_available() stays 0
 * and the userfs disk path falls through to AHCI/ATA PIO. */

void nvme_init(void);
int  nvme_available(void);
int  nvme_read_sectors(u32 lba, u16 count, void *buf);
int  nvme_write_sectors(u32 lba, u16 count, const void *buf);
