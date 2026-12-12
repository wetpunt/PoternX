#!/usr/bin/env python3
"""Build a GPT disk image with a FAT16 ESP holding BOOTX64.EFI.

Usage: mkesp.py BOOTX64.EFI out.img [esp_sectors]

The ESP starts at LBA 2048 (1 MiB) as on real firmware installs. The
PoternX userfs snapshot disk is separate (LBA 4096 slots live in the
BIOS image), so attach build/poternx.img as the snapshot disk when
booting this image under UEFI.
"""
import struct
import sys
import zlib

SECTOR = 512
PART_START = 2048
DEFAULT_ESP_SECTORS = 65536  # 32 MiB

ESP_TYPE_GUID = bytes.fromhex("28732ac11ff8d211ba4b00a0c93ec93b")
DISK_GUID = bytes.fromhex("505f544f545f4449534b2d4755494401")
PART_GUID = bytes.fromhex("505f544f545f504152542d4755494402")


def fat16_layout(total_sectors):
    """Return (fat_sectors, data_start_sector, cluster_count)."""
    reserved = 1
    root_sectors = 32  # 512 entries * 32 B
    spc = 8  # 4 KiB clusters
    fat_sectors = 1
    for _ in range(4):
        data_sectors = total_sectors - reserved - 2 * fat_sectors - root_sectors
        clusters = data_sectors // spc
        fat_sectors = ((clusters + 2) * 2 + SECTOR - 1) // SECTOR
    data_sectors = total_sectors - reserved - 2 * fat_sectors - root_sectors
    return reserved, fat_sectors, root_sectors, reserved + 2 * fat_sectors + root_sectors, data_sectors // spc


def dir_entry(name, ext, attr, cluster, size):
    e = bytearray(32)
    e[0:8] = name.encode("ascii").ljust(8, b" ")
    e[8:11] = ext.encode("ascii").ljust(3, b" ")
    e[11] = attr
    struct.pack_into("<H", e, 14, 0)        # creation time
    struct.pack_into("<H", e, 16, 0x5821)   # creation date 2024-01-01
    struct.pack_into("<H", e, 18, 0x5821)   # last access date
    struct.pack_into("<H", e, 20, (cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", e, 22, 0)        # write time
    struct.pack_into("<H", e, 24, 0x5821)   # write date
    struct.pack_into("<H", e, 26, cluster & 0xFFFF)
    struct.pack_into("<I", e, 28, size)
    return bytes(e)


def dot_entries(self_cluster, parent_cluster):
    out = bytearray()
    out += dir_entry(".", "", 0x10, self_cluster, 0)
    out += dir_entry("..", "", 0x10, parent_cluster, 0)
    return out


def build_fat16(efi_bytes, esp_sectors):
    reserved, fat_sectors, root_sectors, data_start, clusters = fat16_layout(esp_sectors)
    spc = 8
    img = bytearray(esp_sectors * SECTOR)

    # --- boot sector with BPB ---
    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x3c\x90"
    bs[3:11] = b"POTERNX "
    struct.pack_into("<H", bs, 11, SECTOR)
    bs[13] = spc
    struct.pack_into("<H", bs, 14, reserved)
    bs[16] = 2
    struct.pack_into("<H", bs, 17, 512)       # root entries
    struct.pack_into("<H", bs, 19, 0)         # total16 (use 32)
    bs[21] = 0xF8
    struct.pack_into("<H", bs, 22, fat_sectors)
    struct.pack_into("<H", bs, 24, 63)
    struct.pack_into("<H", bs, 26, 255)
    struct.pack_into("<I", bs, 28, PART_START)
    struct.pack_into("<I", bs, 32, esp_sectors)
    bs[36] = 0x80
    bs[38] = 0x29
    struct.pack_into("<I", bs, 39, 0x504F5421)
    bs[43:54] = b"POTERNX    "
    bs[54:62] = b"FAT16   "
    bs[510:512] = b"\x55\xaa"
    img[0:SECTOR] = bs

    fat = bytearray(fat_sectors * SECTOR)
    def set_fat(cluster, value):
        struct.pack_into("<H", fat, cluster * 2, value)

    # Cluster allocation: 2 = /EFI, 3 = /EFI/BOOT, 4.. = BOOTX64.EFI
    file_clusters = (len(efi_bytes) + spc * SECTOR - 1) // (spc * SECTOR)
    set_fat(0, 0xFF00 | 0xF8)
    set_fat(1, 0xFFFF)
    set_fat(2, 0xFFFF)
    set_fat(3, 0xFFFF)
    for i in range(file_clusters):
        c = 4 + i
        set_fat(c, 0xFFFF if i == file_clusters - 1 else c + 1)
    if 4 + file_clusters > clusters + 2:
        raise SystemExit("BOOTX64.EFI does not fit in the ESP")

    fat_off = reserved * SECTOR
    img[fat_off:fat_off + len(fat)] = fat
    img[fat_off + fat_sectors * SECTOR:fat_off + 2 * fat_sectors * SECTOR] = fat

    # --- root directory: EFI/ ---
    root_off = (reserved + 2 * fat_sectors) * SECTOR
    img[root_off:root_off + 32] = dir_entry("EFI", "", 0x10, 2, 0)

    # --- data area ---
    data_off = data_start * SECTOR
    clus_size = spc * SECTOR

    efi_dir = bytearray(clus_size)
    dots = dot_entries(2, 0)
    efi_dir[0:len(dots)] = dots
    efi_dir[len(dots):len(dots) + 32] = dir_entry("BOOT", "", 0x10, 3, 0)
    img[data_off:data_off + clus_size] = efi_dir

    boot_off = data_off + (3 - 2) * clus_size
    boot_dir = bytearray(clus_size)
    dots = dot_entries(3, 2)
    boot_dir[0:len(dots)] = dots
    boot_dir[len(dots):len(dots) + 32] = dir_entry(
        "BOOTX64", "EFI", 0x20, 4, len(efi_bytes))
    img[boot_off:boot_off + clus_size] = boot_dir

    file_off = data_off + (4 - 2) * clus_size
    img[file_off:file_off + len(efi_bytes)] = efi_bytes
    return bytes(img)


def build_gpt_disk(esp_bytes, esp_sectors):
    total_sectors = PART_START + esp_sectors + 34
    disk = bytearray(total_sectors * SECTOR)
    disk[PART_START * SECTOR:(PART_START + esp_sectors) * SECTOR] = esp_bytes

    # protective MBR
    mbr = bytearray(SECTOR)
    struct.pack_into("<B3sB", mbr, 446, 0x00, b"\x00\x02\x00", 0xEE)
    struct.pack_into("<I", mbr, 454, 1)
    struct.pack_into("<I", mbr, 458, min(total_sectors - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    disk[0:SECTOR] = mbr

    # partition entries
    entries = bytearray(128 * 128)
    name = "POTERNX ESP".encode("utf-16-le")
    struct.pack_into("<16s16sQQQ",
                     entries, 0, ESP_TYPE_GUID, PART_GUID,
                     PART_START, PART_START + esp_sectors - 1, 0)
    entries[56:56 + len(name)] = name
    entries_crc = zlib.crc32(bytes(entries)) & 0xFFFFFFFF

    def header(my_lba, alt_lba):
        h = bytearray(SECTOR)
        h[0:8] = b"EFI PART"
        struct.pack_into("<I", h, 8, 0x00010000)
        struct.pack_into("<I", h, 12, 92)
        struct.pack_into("<Q", h, 24, my_lba)
        struct.pack_into("<Q", h, 32, alt_lba)
        struct.pack_into("<Q", h, 40, 2048)
        struct.pack_into("<Q", h, 48, total_sectors - 34)
        h[56:72] = DISK_GUID
        struct.pack_into("<Q", h, 72, 2)
        struct.pack_into("<I", h, 80, 128)
        struct.pack_into("<I", h, 84, 128)
        struct.pack_into("<I", h, 88, entries_crc)
        crc = zlib.crc32(bytes(h[:92])) & 0xFFFFFFFF
        struct.pack_into("<I", h, 16, crc)
        return bytes(h)

    disk[SECTOR:2 * SECTOR] = header(1, total_sectors - 1)
    disk[2 * SECTOR:2 * SECTOR + len(entries)] = entries
    backup_entries_off = (total_sectors - 33) * SECTOR
    disk[backup_entries_off:backup_entries_off + len(entries)] = entries
    disk[(total_sectors - 1) * SECTOR:total_sectors * SECTOR] = header(total_sectors - 1, 1)
    return bytes(disk)


def main():
    if len(sys.argv) not in (3, 4):
        print("usage: mkesp.py BOOTX64.EFI out.img [esp_sectors]", file=sys.stderr)
        return 2
    with open(sys.argv[1], "rb") as f:
        efi = f.read()
    esp_sectors = int(sys.argv[3]) if len(sys.argv) == 4 else DEFAULT_ESP_SECTORS
    esp = build_fat16(efi, esp_sectors)
    disk = build_gpt_disk(esp, esp_sectors)
    with open(sys.argv[2], "wb") as f:
        f.write(disk)
    total = PART_START + esp_sectors + 34
    print(f"  esp      : {len(efi)} bytes BOOTX64.EFI in {esp_sectors} sectors (FAT16)")
    print(f"  uefi img : {len(disk)} bytes ({total} sectors) -> {sys.argv[2]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
