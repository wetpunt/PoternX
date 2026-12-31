#!/usr/bin/env python3
"""Build a raw BIOS disk image: boot sector + stage2 + kernel + userfs + FAT + ext2."""
import sys, os, struct

sys.dont_write_bytecode = True   # keep tools/__pycache__ out of the tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkfat
import mkext2

USERFS_LBA = 4096
USERFS_SLOT_SECTORS = 288
USERFS_SLOTS = 2
USERFS_HEADER_LBA = USERFS_LBA + USERFS_SLOT_SECTORS * USERFS_SLOTS

USERFS_MAGIC = 0x31534650  # "PFS1"
USERFS_VERSION = 3
USERFS_HDR_MAGIC = 0x32534650  # "PFS2"
USERFS_HDR_VERSION = 1

SLOT_SIZE = 4 + 4 + 64 + 4096 + 4
HEADER_SIZE = 4 * 5 + 64 + 32 * SLOT_SIZE + 4
HDR_CORE_SIZE = 4 * 5


def fnv32(data):
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def empty_userfs_blob(slot, generation):
    blob = bytearray(USERFS_SLOT_SECTORS * 512)
    struct.pack_into("<IIIII", blob, 0, USERFS_MAGIC, USERFS_VERSION, 0, 0, 0)
    blob[20:21] = b"/"
    struct.pack_into("<I", blob, HEADER_SIZE - 4, generation)
    checksum = fnv32(bytes(blob[:HEADER_SIZE - 4]))
    struct.pack_into("<I", blob, 16, checksum)
    return bytes(blob)


def empty_header_blob():
    blob = bytearray(512)
    struct.pack_into("<IIIII", blob, 0,
                     USERFS_HDR_MAGIC, USERFS_HDR_VERSION, 0, 1, 0)
    checksum = fnv32(bytes(blob[:HDR_CORE_SIZE]))
    struct.pack_into("<I", blob, HDR_CORE_SIZE, checksum)
    return bytes(blob)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def main():
    if len(sys.argv) != 5:
        print("usage: mkimage.py boot.bin stage2.bin kernel.bin out.img")
        sys.exit(2)

    boot, stage2, kernel = (read(p) for p in sys.argv[1:4])
    out = sys.argv[4]

    if len(boot) != 512:
        sys.exit(f"boot sector must be 512 bytes, got {len(boot)}")
    if boot[510:512] != b"\x55\xAA":
        sys.exit("boot sector has no 0xAA55 signature")
    if len(stage2) > 32 * 512:
        sys.exit(f"stage2 too big: {len(stage2)} > {32*512}")

    stage2 = stage2.ljust(32 * 512, b"\0")
    kernel = kernel.ljust((len(kernel) + 511) // 512 * 512, b"\0")

    with open(out, "wb") as f:
        f.write(boot)
        f.write(stage2)
        f.write(kernel)
        f.truncate(USERFS_LBA * 512)
        f.seek(USERFS_LBA * 512)
        f.write(empty_userfs_blob(0, 1))
        f.seek((USERFS_LBA + USERFS_SLOT_SECTORS) * 512)
        f.write(empty_userfs_blob(1, 0))
        f.seek(USERFS_HEADER_LBA * 512)
        f.write(empty_header_blob())
        fat = mkfat.build_volume()
        f.seek(mkfat.FAT_LBA * 512)
        f.write(fat)
        ext2 = mkext2.build_volume()
        f.seek(mkext2.EXT2_LBA * 512)
        f.write(ext2)

    total = 512 + len(stage2) + len(kernel)
    print(f"  boot     : {len(boot)} bytes")
    print(f"  stage2   : {len(stage2)} bytes (32 sectors)")
    print(f"  kernel   : {len(kernel)} bytes ({(len(kernel)+511)//512} sectors)")
    print(f"  kernel end: {total} bytes")
    print(f"  userfs   : 2 x {USERFS_SLOT_SECTORS} sectors at LBA {USERFS_LBA}/{USERFS_LBA + USERFS_SLOT_SECTORS}")
    print(f"  header   : LBA {USERFS_HEADER_LBA}")
    print(f"  fat      : {len(fat) // 512} sectors at LBA {mkfat.FAT_LBA}")
    print(f"  ext2     : {len(ext2) // 512} sectors at LBA {mkext2.EXT2_LBA}")
    print(f"  image    : {(mkext2.EXT2_LBA + len(ext2) // 512) * 512} bytes -> {out}")


if __name__ == "__main__":
    main()
