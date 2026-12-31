#!/usr/bin/env python3
"""Build the FAT volume baked into the PoternX disk image at FAT_LBA.

Pure Python and deterministic (fixed volume id and timestamps), so a
plain `make` needs no dosfstools/mtools. The volume is a spec-shaped
FAT32 filesystem (BPB, FSInfo, two mirrored FATs, backup boot sector
at sector 6) holding HELLO.TXT plus the /apps/bin and /apps/db
directories used by the PoternX App Installer (pxal), so the kernel FAT
driver (fatfs.c) and host tools (mdir/mcopy, Windows) can both read
it. Used as a library by mkimage.py; runnable standalone for tests:

    python3 tools/mkfat.py out.bin [sectors]
"""
import struct
import sys

SECTOR = 512
TOTAL_SECTORS = 68000          # ~34 MiB; > 65525 clusters at 1 sector/cluster
FAT_LBA = 8192                 # must match FATFS_LBA in fatfs.h

HELLO_NAME = b"HELLO   TXT"
HELLO_CONTENT = b"hello from fat32\n"
FAT_DATE = ((2026 - 1980) << 9) | (1 << 5) | 1   # 2026-01-01


def _fat_geometry(total_sectors):
    """Converge the FAT size the way real formatters do."""
    spc = 1
    reserved = 32
    nfats = 2
    fat_secs = 1
    while True:
        data_secs = total_sectors - reserved - nfats * fat_secs
        clusters = data_secs // spc
        need = ((clusters + 2) * 4 + SECTOR - 1) // SECTOR
        if need == fat_secs:
            return spc, reserved, nfats, fat_secs, clusters
        fat_secs = need


def _dir_entry(name11, attr, first_cluster, size):
    e = bytearray(32)
    e[0:11] = name11
    e[11] = attr
    struct.pack_into("<H", e, 14, 0)            # crtTime
    struct.pack_into("<H", e, 16, FAT_DATE)     # crtDate
    struct.pack_into("<H", e, 18, FAT_DATE)     # accDate
    struct.pack_into("<H", e, 20, (first_cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", e, 22, 0)            # wrtTime
    struct.pack_into("<H", e, 24, FAT_DATE)     # wrtDate
    struct.pack_into("<H", e, 26, first_cluster & 0xFFFF)
    struct.pack_into("<I", e, 28, size)
    return bytes(e)


def build_volume(total_sectors=TOTAL_SECTORS):
    spc, reserved, nfats, fat_secs, _clusters = _fat_geometry(total_sectors)
    data_start = reserved + nfats * fat_secs
    # clusters: 2 root, 3 HELLO.TXT, 4 apps, 5 apps/bin, 6 apps/db
    free_clusters = total_sectors - data_start - 5

    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x58\x90"
    bs[3:11] = b"POTERNX "
    struct.pack_into("<H", bs, 11, SECTOR)
    bs[13] = spc
    struct.pack_into("<H", bs, 14, reserved)
    bs[16] = nfats
    bs[21] = 0xF8                                # media: fixed disk
    struct.pack_into("<H", bs, 24, 63)           # sectors/track
    struct.pack_into("<H", bs, 26, 255)          # heads
    struct.pack_into("<I", bs, 28, FAT_LBA)      # hidden sectors (our offset)
    struct.pack_into("<I", bs, 32, total_sectors)
    struct.pack_into("<I", bs, 36, fat_secs)     # FAT32 size
    struct.pack_into("<I", bs, 44, 2)            # root cluster
    struct.pack_into("<H", bs, 48, 1)            # FSInfo sector
    struct.pack_into("<H", bs, 50, 6)            # backup boot sector
    bs[64] = 0x80                                # drive number
    bs[66] = 0x29                                # extended boot signature
    struct.pack_into("<I", bs, 67, 0x504F5445)   # volume id "POTE"
    bs[71:82] = b"POTERNX FAT"
    bs[82:90] = b"FAT32   "
    bs[510:512] = b"\x55\xAA"

    fsinfo = bytearray(SECTOR)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<I", fsinfo, 488, free_clusters)
    struct.pack_into("<I", fsinfo, 492, 7)       # next free cluster
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)

    fat = bytearray(fat_secs * SECTOR)
    struct.pack_into("<I", fat, 0, 0x0FFFFFF8)   # FAT[0]: media + reserved
    struct.pack_into("<I", fat, 4, 0xFFFFFFFF)   # FAT[1]: clean shutdown/EOC
    struct.pack_into("<I", fat, 8, 0x0FFFFFFF)   # FAT[2]: root directory (EOC)
    struct.pack_into("<I", fat, 12, 0x0FFFFFFF)  # FAT[3]: HELLO.TXT (EOC)
    struct.pack_into("<I", fat, 16, 0x0FFFFFFF)  # FAT[4]: APPS dir (EOC)
    struct.pack_into("<I", fat, 20, 0x0FFFFFFF)  # FAT[5]: APPS/BIN dir (EOC)
    struct.pack_into("<I", fat, 24, 0x0FFFFFFF)  # FAT[6]: APPS/DB dir (EOC)

    def cluster_sector(cl):
        return data_start + (cl - 2) * spc

    def dot_entries(here, parent):
        return (_dir_entry(b".          ", 0x10, here, 0)
                + _dir_entry(b"..         ", 0x10, parent, 0))

    root = bytearray(SECTOR)
    root[0:32] = _dir_entry(b"POTERNX FAT", 0x08, 0, 0)
    root[32:64] = _dir_entry(HELLO_NAME, 0x20, 3, len(HELLO_CONTENT))
    root[64:96] = _dir_entry(b"APPS       ", 0x10, 4, 0)

    apps = bytearray(SECTOR)
    apps[0:64] = dot_entries(4, 0)
    apps[64:96] = _dir_entry(b"BIN        ", 0x10, 5, 0)
    apps[96:128] = _dir_entry(b"DB         ", 0x10, 6, 0)

    apps_bin = bytearray(SECTOR)
    apps_bin[0:64] = dot_entries(5, 4)
    apps_db = bytearray(SECTOR)
    apps_db[0:64] = dot_entries(6, 4)

    vol = bytearray(total_sectors * SECTOR)
    vol[0:SECTOR] = bs
    vol[SECTOR:2 * SECTOR] = fsinfo
    vol[6 * SECTOR:7 * SECTOR] = bs              # backup boot sector
    vol[7 * SECTOR:8 * SECTOR] = fsinfo          # backup FSInfo
    fat_off = reserved * SECTOR
    vol[fat_off:fat_off + len(fat)] = fat
    vol[fat_off + len(fat):fat_off + 2 * len(fat)] = fat
    root_off = data_start * SECTOR
    vol[root_off:root_off + SECTOR] = root
    vol[root_off + SECTOR:root_off + 2 * SECTOR] = HELLO_CONTENT.ljust(SECTOR, b"\0")
    for cl, data in ((4, apps), (5, apps_bin), (6, apps_db)):
        off = cluster_sector(cl) * SECTOR
        vol[off:off + SECTOR] = data
    return bytes(vol)


def main():
    if len(sys.argv) not in (2, 3):
        print("usage: mkfat.py out.bin [sectors]")
        sys.exit(2)
    total = int(sys.argv[2]) if len(sys.argv) == 3 else TOTAL_SECTORS
    blob = build_volume(total)
    with open(sys.argv[1], "wb") as f:
        f.write(blob)
    print(f"  fat      : {total} sectors at LBA {FAT_LBA} -> {sys.argv[1]}")


if __name__ == "__main__":
    main()
