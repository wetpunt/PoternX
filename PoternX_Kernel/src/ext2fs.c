/*
 * Read-only ext2 driver.
 *
 * The volume starts at EXT2FS_LBA and is laid out by tools/mkext2.py
 * as a minimal ext2 filesystem (1 KiB blocks, one group, FILETYPE
 * directory entries). Sector IO goes through the userfs snapshot-disk
 * dispatch (NVMe > AHCI > EHCI > UHCI > ATA), the same device fatfs
 * uses, at a disjoint LBA range. Listing and reading are supported:
 * the 12 direct block pointers plus the single-indirect pointer
 * (double/triple-indirect files are rejected). The volume is never
 * written.
 */
#include "ext2fs.h"
#include "userland.h"
#include "console.h"
#include "string.h"
#include "types.h"

#define SECTOR_SIZE      512u
#define EXT2_SUPER_OFF   1024u          /* superblock byte offset in volume */
#define EXT2_MAGIC       0xEF53u
#define EXT2_INODE_MAX   256u
#define EXT2_ROOT_INO    2u
#define INODE_DIR        0x4000u
#define INODE_REG        0x8000u
#define INODE_TYPE_MASK  0xF000u
#define INODE_FMT(p)     (rd16((p) + 0x00) & INODE_TYPE_MASK)
#define INCOMPAT_FILETYPE 0x0002u
#define FT_REG           1
#define FT_DIR           2
#define FT_SYMLINK       7

typedef struct {
    u32 inodes_count;
    u32 blocks_count;
    u32 first_data_block;
    u32 blocks_per_group;
    u32 inodes_per_group;
    u32 block_size;                     /* 1024 << log_block_size */
    u16 inode_size;
    int has_filetype;
    char label[17];
    u8  mounted;
} ext2_vol_t;

static ext2_vol_t g_vol;
static u8 g_sb[1024];                   /* superblock head */
static u8 g_sec[1024];                  /* two-sector scratch (GDT) */
static u8 g_itable[4096];               /* inode table block */
static u8 g_indir[4096];                /* indirect block */
static u8 g_block[4096];                /* current data/dir block */

/* ---- little-endian helpers on raw bytes ---- */
static u16 rd16(const u8 *p) { return (u16)p[0] | ((u16)p[1] << 8); }
static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* ---- sector/block IO (offsets relative to the volume start) ---- */
static int vol_read(u32 rel_sector, u16 count, void *buf)
{
    return userfs_disk_read(EXT2FS_LBA + rel_sector, count, buf) == 0 ? 0 : -1;
}
static int read_block(u32 blk, u8 *buf)
{
    u32 spb = g_vol.block_size / SECTOR_SIZE;
    if (blk == 0 || blk >= g_vol.blocks_count) return -1;
    return vol_read(blk * spb, (u16)spb, buf);
}

/* ---- superblock / mount ---- */
static int vol_mount(void)
{
    u32 log_bs, rev, incompat;

    if (g_vol.mounted) return 0;
    memset(&g_vol, 0, sizeof(g_vol));
    if (vol_read(EXT2_SUPER_OFF / SECTOR_SIZE, 2, g_sb) != 0) return -1;
    if (rd16(g_sb + 0x38) != EXT2_MAGIC) return -1;
    g_vol.inodes_count = rd32(g_sb + 0x00);
    g_vol.blocks_count = rd32(g_sb + 0x04);
    g_vol.first_data_block = rd32(g_sb + 0x14);
    log_bs = rd32(g_sb + 0x18);
    if (log_bs > 2) return -1;                  /* 1024, 2048 or 4096 */
    g_vol.block_size = 1024u << log_bs;
    g_vol.blocks_per_group = rd32(g_sb + 0x20);
    g_vol.inodes_per_group = rd32(g_sb + 0x28);
    if (!g_vol.blocks_count || !g_vol.inodes_per_group ||
        !g_vol.blocks_per_group)
        return -1;
    rev = rd32(g_sb + 0x4C);
    g_vol.inode_size = (rev >= 1) ? rd16(g_sb + 0x58) : 128;
    if (g_vol.inode_size == 0) g_vol.inode_size = 128;
    if (g_vol.inode_size > EXT2_INODE_MAX) return -1;
    incompat = rd32(g_sb + 0x60);
    g_vol.has_filetype = (incompat & INCOMPAT_FILETYPE) != 0;
    memcpy(g_vol.label, g_sb + 0x78, 16);
    g_vol.label[16] = 0;
    for (int i = 15; i >= 0 && (g_vol.label[i] == 0 || g_vol.label[i] == ' '); i--)
        g_vol.label[i] = 0;
    g_vol.mounted = 1;
    return 0;
}

/* ---- inode table ---- */
/* Copy inode `ino` into out (EXT2_INODE_MAX bytes). 0 ok, -1 error. */
static int read_inode(u32 ino, u8 *out)
{
    u32 group, idx, table_blk, byte_off, blk, off;
    u32 gdt_blk = g_vol.first_data_block + 1;
    u32 desc_off, sec, soff;

    if (ino == 0 || ino > g_vol.inodes_count) return -1;
    group = (ino - 1) / g_vol.inodes_per_group;
    idx = (ino - 1) % g_vol.inodes_per_group;
    desc_off = group * 32u;                     /* 32-byte descriptors */
    sec = (gdt_blk * g_vol.block_size + desc_off) / SECTOR_SIZE;
    soff = (gdt_blk * g_vol.block_size + desc_off) % SECTOR_SIZE;
    /* The descriptor (and its inode-table field at +8) fits in the
     * two sectors read here. */
    if (vol_read(sec, 2, g_sec) != 0) return -1;
    table_blk = rd32(g_sec + soff + 0x08);
    if (!table_blk) return -1;
    byte_off = idx * g_vol.inode_size;
    blk = table_blk + byte_off / g_vol.block_size;
    off = byte_off % g_vol.block_size;
    if (read_block(blk, g_itable) != 0) return -1;
    memcpy(out, g_itable + off, g_vol.inode_size);
    return 0;
}

/* Physical block for logical block `lb` of an inode, or 0 for a hole
 * / unsupported pointer. Errors and holes both read as 0 here; the
 * caller distinguishes via the supported-range check in cat. */
static u32 inode_block(const u8 *ino, u32 lb)
{
    u32 per_block = g_vol.block_size / 4u;

    if (lb < 12) return rd32(ino + 0x28 + 4u * lb);
    if (lb >= 12 + per_block) return 0;          /* double-indirect+ */
    {
        u32 ind = rd32(ino + 0x28 + 48u);
        if (!ind || read_block(ind, g_indir) != 0) return 0;
        return rd32(g_indir + 4u * (lb - 12));
    }
}

static u32 inode_size(const u8 *ino)
{
    return rd32(ino + 0x04);                     /* i_size_lo */
}

/* ---- directory walking ---- */
typedef struct {
    u32 ino;
    u8  file_type;                              /* valid if has_filetype */
    u16 name_len;
} dir_ent_t;

/* Find `name` (namelen bytes) in the directory inode `dir`.
 * Returns 0 and fills *ent on a hit, -1 otherwise. */
static int dir_lookup(const u8 *dir, const char *name, u16 namelen,
                      dir_ent_t *ent)
{
    u32 size = inode_size(dir);
    u32 nblocks = (size + g_vol.block_size - 1) / g_vol.block_size;

    for (u32 lb = 0; lb < nblocks; lb++) {
        u32 pb = inode_block(dir, lb);
        u32 off = 0;
        if (!pb) continue;
        if (read_block(pb, g_block) != 0) return -1;
        while (off < g_vol.block_size) {
            const u8 *e = g_block + off;
            u32 eino = rd32(e + 0);
            u16 rec_len = rd16(e + 4);
            u16 nl = g_vol.has_filetype ? e[6] : rd16(e + 6);

            if (rec_len < 8 || (rec_len & 3u) != 0 ||
                off + rec_len > g_vol.block_size)
                return -1;
            if (eino && nl == namelen &&
                memcmp(e + 8, name, namelen) == 0) {
                ent->ino = eino;
                ent->file_type = g_vol.has_filetype ? e[7] : FT_REG;
                ent->name_len = nl;
                return 0;
            }
            off += rec_len;
        }
    }
    return -1;
}

/* Resolve a path to a raw inode (copied into out). 0 ok, -1 fail.
 * Handles ".", ".." and repeated slashes; more than 16 levels of
 * nesting are rejected. */
static int resolve_path(const char *path, u8 *out)
{
    u32 stack[16];
    int depth = 1;
    u8 cur[EXT2_INODE_MAX];
    u8 child[EXT2_INODE_MAX];
    const char *p = path;

    if (read_inode(EXT2_ROOT_INO, cur) != 0) return -1;
    stack[0] = EXT2_ROOT_INO;
    if (!p) { memcpy(out, cur, EXT2_INODE_MAX); return 0; }
    while (*p) {
        const char *start;
        u16 len;
        dir_ent_t ent;

        while (*p == '/') p++;
        if (!*p) break;
        start = p;
        while (*p && *p != '/') p++;
        len = (u16)(p - start);
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (depth > 1) {
                depth--;
                if (read_inode(stack[depth - 1], cur) != 0) return -1;
            }
            continue;
        }
        if (INODE_FMT(cur) != INODE_DIR) return -1;
        if (dir_lookup(cur, start, len, &ent) != 0) return -1;
        if (read_inode(ent.ino, child) != 0) return -1;
        if (*p) {                               /* more path follows */
            if (INODE_FMT(child) != INODE_DIR) return -1;
            if (depth >= 16) return -1;
            stack[depth++] = ent.ino;
        }
        memcpy(cur, child, EXT2_INODE_MAX);
    }
    memcpy(out, cur, EXT2_INODE_MAX);
    return 0;
}

/* ---- public API ---- */
void ext2_list(const char *path)
{
    u8 dir[EXT2_INODE_MAX];
    u32 size, nblocks;

    if (vol_mount() != 0) {
        kprintf("ext2: no ext2 volume at LBA %u\n", (unsigned)EXT2FS_LBA);
        return;
    }
    if (resolve_path(path, dir) != 0 || INODE_FMT(dir) != INODE_DIR) {
        kprintf("ext2: %s: not a directory\n", path ? path : "/");
        return;
    }
    kprintf("ext2 \"%s\": %u blocks of %u bytes, %u inodes\n",
            g_vol.label, (unsigned)g_vol.blocks_count,
            (unsigned)g_vol.block_size, (unsigned)g_vol.inodes_count);
    size = inode_size(dir);
    nblocks = (size + g_vol.block_size - 1) / g_vol.block_size;
    for (u32 lb = 0; lb < nblocks; lb++) {
        u32 pb = inode_block(dir, lb);
        u32 off = 0;
        if (!pb) continue;
        if (read_block(pb, g_block) != 0) return;
        while (off < g_vol.block_size) {
            const u8 *e = g_block + off;
            u32 eino = rd32(e + 0);
            u16 rec_len = rd16(e + 4);
            u16 nl = g_vol.has_filetype ? e[6] : rd16(e + 6);
            u8 ftype = g_vol.has_filetype ? e[7] : FT_REG;

            if (rec_len < 8 || (rec_len & 3u) != 0 ||
                off + rec_len > g_vol.block_size)
                return;
            if (eino && nl) {
                const char *nm = (const char *)(e + 8);
                int is_dot = (nl == 1 && nm[0] == '.') ||
                             (nl == 2 && nm[0] == '.' && nm[1] == '.');
                if (!is_dot) {
                    char namebuf[256];
                    u16 cpy = nl < 255 ? nl : 255;
                    u32 esz = 0;
                    u16 mode = 0;
                    memcpy(namebuf, nm, cpy);
                    namebuf[cpy] = 0;
                    if (!g_vol.has_filetype || ftype == FT_DIR ||
                        ftype == FT_REG || ftype == FT_SYMLINK) {
                        u8 child[EXT2_INODE_MAX];
                        if (read_inode(eino, child) == 0) {
                            mode = rd16(child + 0);
                            esz = inode_size(child);
                        }
                    }
                    if (ftype == FT_DIR ||
                        ((mode & INODE_TYPE_MASK) == INODE_DIR))
                        kprintf("  <dir>  %s\n", namebuf);
                    else
                        kprintf("  %8u %s\n", (unsigned)esz, namebuf);
                }
            }
            off += rec_len;
        }
    }
}

int ext2_cat(const char *path)
{
    u8 ino[EXT2_INODE_MAX];
    u32 size, remaining, lb, nblocks, max_blocks;

    if (vol_mount() != 0) {
        kprintf("ext2: no ext2 volume\n");
        return -1;
    }
    if (resolve_path(path, ino) != 0) {
        kprintf("ext2: %s: no such file\n", path ? path : "/");
        return -1;
    }
    if (INODE_FMT(ino) == INODE_DIR) {
        kprintf("ext2: %s: is a directory\n", path);
        return -1;
    }
    size = inode_size(ino);
    nblocks = (size + g_vol.block_size - 1) / g_vol.block_size;
    max_blocks = 12 + g_vol.block_size / 4u;     /* direct + single-indirect */
    if (nblocks > max_blocks) {
        kprintf("ext2: %s: too large (double-indirect unsupported)\n", path);
        return -1;
    }
    remaining = size;
    for (lb = 0; lb < nblocks && remaining; lb++) {
        u32 pb = inode_block(ino, lb);
        u32 n = remaining < g_vol.block_size ? remaining : g_vol.block_size;
        if (!pb) {                               /* hole: zero-fill */
            for (u32 i = 0; i < n; i++) kputc(0);
            remaining -= n;
            continue;
        }
        if (read_block(pb, g_block) != 0) return -1;
        for (u32 i = 0; i < n; i++) kputc((char)g_block[i]);
        remaining -= n;
    }
    return 0;
}
