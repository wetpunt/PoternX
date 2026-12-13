#pragma once

#include "types.h"

/*
 * Read-only ext2 filesystem over the volume baked into the disk image
 * at EXT2FS_LBA (tools/mkext2.py). Sector IO goes through the userfs
 * snapshot-disk dispatch (NVMe > AHCI > EHCI > UHCI > ATA), the same
 * device userfs/fatfs use, at a disjoint LBA range. Directory listing
 * and file printing only; the volume is never written.
 */
#define EXT2FS_LBA 77824u

void ext2_list(const char *path);          /* NULL/"/" = root */
int  ext2_cat(const char *path);           /* 0 ok, -1 error */
