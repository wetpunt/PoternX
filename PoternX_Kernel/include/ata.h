#pragma once

#include "types.h"

/* Minimal primary-master ATA PIO helper for the userfs snapshot.
 * The boot image uses legacy IDE ports on QEMU -machine pc. */
int ata_read_sectors(u32 lba, u16 count, void *buf);
int ata_write_sectors(u32 lba, u16 count, const void *buf);
