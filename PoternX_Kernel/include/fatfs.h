#pragma once

#include "types.h"

/*
 * FAT12/16/32 filesystem over the volume baked into the disk image at
 * FATFS_LBA (tools/mkfat.py). Sector IO goes through the userfs
 * snapshot-disk dispatch (NVMe > AHCI > USB > ATA), the same device
 * userfs uses, at a disjoint LBA range. Read/write/delete of files;
 * directories created by other tools can be browsed and written
 * into, but this driver does not create subdirectories.
 */
#define FATFS_LBA 8192u

void fatfs_list(const char *path);                  /* NULL/"/" = root */
int  fatfs_cat(const char *path);                   /* 0 ok, -1 error */
int  fatfs_read(const char *path, char *buf, u32 cap); /* bytes or -1 */
int  fatfs_size(const char *path);                    /* bytes or -1 */
int  fatfs_write(const char *path, const char *data, u32 len);
int  fatfs_remove(const char *path);
int  fatfs_exists(const char *path);                /* 1 yes, 0 no */
int  fatfs_dir_names(const char *path, char *buf, u32 cap); /* newline list */
