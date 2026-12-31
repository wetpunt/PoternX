#!/usr/bin/env python3
"""Build the ext2 volume baked into the PoternX disk image at EXT2_LBA.

Pure Python and deterministic (fixed timestamps and UUID), so a plain
`make` needs no e2fsprogs -- the same approach as mkfat.py. The volume
is a minimal spec-shaped ext2 filesystem: 1 KiB blocks, one block
group, 64 inodes, FILETYPE directory entries, holding

    /hello.txt         small text file
    /docs/readme.txt   in a subdirectory
    /big.txt           12600 bytes, exercising the single-indirect
                       block pointer (12 direct + 1 indirect block)

so the kernel ext2 driver (ext2fs.c, read-only) and host tools
(debugfs, a loop mount) can both read it. Used as a library by
mkimage.py; runnable standalone for tests:

    python3 tools/mkext2.py out.bin [blocks]
"""
import struct
import sys

BLOCK = 1024
BLOCKS = 8192                 # 8 MiB in one group (blocks_per_group)
INODES = 64                   # per group; 8 blocks of 128-byte inodes
INODE_SIZE = 128
EXT2_LBA = 77824              # must match EXT2FS_LBA in ext2fs.h
TS = 1767225600               # 2026-01-01 00:00 UTC

HELLO = b"hello from ext2\n"
README = b"ext2 docs live here\n"
BIG = b"".join(b"%08d\n" % i for i in range(1400))   # 12600 bytes

MODE_DIR = 0o40755
MODE_FILE = 0o100644
FT_REG = 1
FT_DIR = 2


def _inode(mode, size, links, nblocks512, ptrs):
    ino = bytearray(INODE_SIZE)
    struct.pack_into("<H", ino, 0x00, mode)
    struct.pack_into("<I", ino, 0x04, size)
    struct.pack_into("<I", ino, 0x08, TS)        # atime
    struct.pack_into("<I", ino, 0x0C, TS)        # ctime
    struct.pack_into("<I", ino, 0x10, TS)        # mtime
    struct.pack_into("<H", ino, 0x1A, links)
    struct.pack_into("<I", ino, 0x1C, nblocks512)
    for i, p in enumerate(ptrs[:15]):
        struct.pack_into("<I", ino, 0x28 + 4 * i, p)
    return bytes(ino)


def _dir_block(entries):
    """entries: list of (inode, file_type, name bytes)."""
    blk = bytearray(BLOCK)
    off = 0
    for idx, (ino, ftype, name) in enumerate(entries):
        rec_len = 8 + len(name)
        rec_len = (rec_len + 3) & ~3
        if idx == len(entries) - 1:
            rec_len = BLOCK - off               # last entry takes the rest
        struct.pack_into("<I", blk, off, ino)
        struct.pack_into("<H", blk, off + 4, rec_len)
        blk[off + 6] = len(name)
        blk[off + 7] = ftype
        blk[off + 8:off + 8 + len(name)] = name
        off += rec_len
    return bytes(blk)


def build_volume(blocks=BLOCKS):
    if blocks > 8192:
        raise ValueError("single-group generator: blocks <= 8192")
    vol = bytearray(blocks * BLOCK)

    # --- allocate data blocks sequentially from block 13 -------------
    # 0 boot, 1 superblock, 2 GDT, 3 block bitmap, 4 inode bitmap,
    # 5..12 inode table.
    nxt = 13

    def alloc(n=1):
        nonlocal nxt
        first = nxt
        nxt += n
        return first

    root_blk = alloc()
    hello_blk = alloc()
    docs_blk = alloc()
    readme_blk = alloc()
    big_direct = [alloc() for _ in range(12)]
    big_indirect = alloc()
    big_indirect_data = [alloc() for _ in range(1)]

    used_blocks = nxt - 1              # blocks 1..nxt-1 are used
    # Bitmap space starts at first_data_block=1, so block 0 (boot) is
    # outside the free-block accounting.
    free_blocks = blocks - 1 - used_blocks
    used_inodes = 14                    # 1..10 reserved/root, 11..14 ours
    free_inodes = INODES - used_inodes

    # --- superblock (block 1) ------------------------------------------
    sb = bytearray(BLOCK)
    struct.pack_into("<I", sb, 0x00, INODES)          # s_inodes_count
    struct.pack_into("<I", sb, 0x04, blocks)          # s_blocks_count_lo
    struct.pack_into("<I", sb, 0x0C, free_blocks)     # s_free_blocks_count
    struct.pack_into("<I", sb, 0x10, free_inodes)     # s_free_inodes_count
    struct.pack_into("<I", sb, 0x14, 1)               # first_data_block (1K)
    struct.pack_into("<I", sb, 0x18, 0)               # log_block_size -> 1K
    struct.pack_into("<I", sb, 0x1C, 0)               # log_frag_size
    struct.pack_into("<I", sb, 0x20, 8192)            # blocks_per_group
    struct.pack_into("<I", sb, 0x24, 8192)            # frags_per_group
    struct.pack_into("<I", sb, 0x28, INODES)          # inodes_per_group
    struct.pack_into("<I", sb, 0x2C, TS)              # s_mtime
    struct.pack_into("<I", sb, 0x30, TS)              # s_wtime
    struct.pack_into("<H", sb, 0x36, 0xFFFF)          # max_mnt_count = -1
    struct.pack_into("<H", sb, 0x38, 0xEF53)          # s_magic
    struct.pack_into("<H", sb, 0x3A, 1)               # s_state = clean
    struct.pack_into("<H", sb, 0x3E, 1)               # s_errors = continue
    struct.pack_into("<I", sb, 0x40, TS)              # s_lastcheck
    struct.pack_into("<I", sb, 0x4C, 1)               # s_rev_level = dynamic
    struct.pack_into("<I", sb, 0x54, 11)              # s_first_ino
    struct.pack_into("<H", sb, 0x58, INODE_SIZE)      # s_inode_size
    struct.pack_into("<I", sb, 0x60, 0x2)             # incompat: FILETYPE
    sb[0x68:0x78] = b"POTERNX-EXT2-VOL"               # s_uuid (16 bytes)
    sb[0x78:0x78 + 12] = b"POTERNX EXT2"             # s_volume_name
    vol[BLOCK:2 * BLOCK] = sb

    # --- group descriptor (block 2, group 0) ---------------------------
    gd = bytearray(BLOCK)
    struct.pack_into("<I", gd, 0x00, 3)               # block bitmap
    struct.pack_into("<I", gd, 0x04, 4)               # inode bitmap
    struct.pack_into("<I", gd, 0x08, 5)               # inode table
    struct.pack_into("<H", gd, 0x0C, free_blocks)
    struct.pack_into("<H", gd, 0x0E, free_inodes)
    struct.pack_into("<H", gd, 0x10, 2)               # used dirs: root, docs
    vol[2 * BLOCK:3 * BLOCK] = gd

    # --- bitmaps --------------------------------------------------------
    bb = bytearray(BLOCK)
    for b in range(1, nxt):                           # blocks 1..nxt-1 used
        bit = b - 1                                   # first_data_block = 1
        bb[bit // 8] |= 1 << (bit % 8)
    for bit in range(blocks - 1, BLOCK * 8):          # pad bits read as used
        bb[bit // 8] |= 1 << (bit % 8)
    vol[3 * BLOCK:4 * BLOCK] = bb

    ib = bytearray(BLOCK)
    for ino in range(1, used_inodes + 1):
        bit = ino - 1
        ib[bit // 8] |= 1 << (bit % 8)
    for bit in range(INODES, BLOCK * 8):              # pad bits used
        ib[bit // 8] |= 1 << (bit % 8)
    vol[4 * BLOCK:5 * BLOCK] = ib

    # --- inodes (table starts at block 5) -------------------------------
    table = 5 * BLOCK

    def put_inode(num, blob):
        off = table + (num - 1) * INODE_SIZE
        vol[off:off + INODE_SIZE] = blob

    put_inode(2, _inode(MODE_DIR, BLOCK, 3, 2, [root_blk]))
    put_inode(11, _inode(MODE_FILE, len(HELLO), 1, 2, [hello_blk]))
    put_inode(12, _inode(MODE_DIR, BLOCK, 2, 2, [docs_blk]))
    put_inode(13, _inode(MODE_FILE, len(README), 1, 2, [readme_blk]))
    big_ptrs = big_direct + [big_indirect]
    put_inode(14, _inode(MODE_FILE, len(BIG), 1,
                         2 * (len(big_direct) + 1 + len(big_indirect_data)),
                         big_ptrs))

    # --- directory and file data ----------------------------------------
    vol[root_blk * BLOCK:(root_blk + 1) * BLOCK] = _dir_block([
        (2, FT_DIR, b"."),
        (2, FT_DIR, b".."),
        (11, FT_REG, b"hello.txt"),
        (12, FT_DIR, b"docs"),
        (14, FT_REG, b"big.txt"),
    ])
    vol[docs_blk * BLOCK:(docs_blk + 1) * BLOCK] = _dir_block([
        (12, FT_DIR, b"."),
        (2, FT_DIR, b".."),
        (13, FT_REG, b"readme.txt"),
    ])
    vol[hello_blk * BLOCK:(hello_blk + 1) * BLOCK] = \
        HELLO.ljust(BLOCK, b"\0")
    vol[readme_blk * BLOCK:(readme_blk + 1) * BLOCK] = \
        README.ljust(BLOCK, b"\0")

    big_blocks = [BIG[i * BLOCK:(i + 1) * BLOCK].ljust(BLOCK, b"\0")
                  for i in range((len(BIG) + BLOCK - 1) // BLOCK)]
    assert len(big_blocks) == 13
    for blkno, data in zip(big_direct, big_blocks[:12]):
        vol[blkno * BLOCK:(blkno + 1) * BLOCK] = data
    ind = bytearray(BLOCK)
    for i, blkno in enumerate(big_indirect_data):
        struct.pack_into("<I", ind, 4 * i, blkno)
    vol[big_indirect * BLOCK:(big_indirect + 1) * BLOCK] = ind
    for blkno, data in zip(big_indirect_data, big_blocks[12:]):
        vol[blkno * BLOCK:(blkno + 1) * BLOCK] = data

    return bytes(vol)


def main():
    if len(sys.argv) not in (2, 3):
        print("usage: mkext2.py out.bin [blocks]")
        sys.exit(2)
    total = int(sys.argv[2]) if len(sys.argv) == 3 else BLOCKS
    blob = build_volume(total)
    with open(sys.argv[1], "wb") as f:
        f.write(blob)
    print(f"  ext2     : {total * BLOCK // 512} sectors at LBA {EXT2_LBA} -> {sys.argv[1]}")


if __name__ == "__main__":
    main()
