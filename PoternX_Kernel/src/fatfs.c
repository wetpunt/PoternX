/*
 * FAT12/16/32 read/write driver.
 *
 * The volume starts at FATFS_LBA and is laid out by tools/mkfat.py as
 * a regular FAT filesystem whose sectors are relative to FATFS_LBA.
 * Only the primary FAT is kept in sync; the mirror is refreshed on
 * writes when it exists. Free clusters come from a first-fit scan
 * over the FAT (correct, if not fast); FSInfo is updated best-effort.
 * Long file names are understood on read (they render as their 8.3
 * alias here) and never written.
 */
#include "fatfs.h"
#include "userland.h"
#include "console.h"
#include "string.h"
#include "types.h"

#define SECTOR_SIZE 512u
#define FAT_EOC     0x0FFFFFF8u
#define FAT_BAD     0x0FFFFFF7u
#define FAT_MASK    0x0FFFFFFFu

typedef struct {
    u8  spc;              /* sectors per cluster */
    u16 reserved;
    u8  nfats;
    u32 fatsz;            /* sectors per FAT */
    u32 root_sectors;     /* FAT12/16 only */
    u32 fat_start;        /* relative sectors */
    u32 data_start;       /* relative sectors */
    u32 root_cluster;
    u32 total_clusters;
    u32 fat_bits;         /* 12, 16 or 32 */
    char label[12];
    u8  mounted;
} fat_vol_t;

static fat_vol_t g_vol;
static u8 g_sector[SECTOR_SIZE];

/* ---- little-endian helpers on raw bytes ---- */
static u16 rd16(const u8 *p) { return (u16)p[0] | ((u16)p[1] << 8); }
static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

/* ---- sector IO (relative to the volume start) ---- */
static int vol_read(u32 rel, void *buf)
{
    return userfs_disk_read(FATFS_LBA + rel, 1, buf) == 0 ? 0 : -1;
}
static int vol_write(u32 rel, const void *buf)
{
    return userfs_disk_write(FATFS_LBA + rel, 1, buf) == 0 ? 0 : -1;
}

/* ---- BPB ---- */
static int vol_mount(void)
{
    u8 bs[SECTOR_SIZE];
    u32 total, data_sectors, clusters;

    if (g_vol.mounted) return 0;
    memset(&g_vol, 0, sizeof(g_vol));
    if (vol_read(0, bs) != 0) return -1;
    if (bs[510] != 0x55 || bs[511] != 0xAA) return -1;
    if (rd16(bs + 11) != SECTOR_SIZE) return -1;
    g_vol.spc = bs[13];
    if (g_vol.spc == 0 || (g_vol.spc & (g_vol.spc - 1)) != 0) return -1;
    g_vol.reserved = rd16(bs + 14);
    g_vol.nfats = bs[16];
    if (g_vol.nfats == 0) return -1;
    total = rd16(bs + 19);
    if (!total) total = rd32(bs + 32);
    if (!total) return -1;
    g_vol.root_sectors = rd16(bs + 17) * 32u / SECTOR_SIZE;
    g_vol.fatsz = rd16(bs + 22);
    if (!g_vol.fatsz) {
        g_vol.fatsz = rd32(bs + 36);
        if (!g_vol.fatsz) return -1;
        g_vol.fat_bits = 32;
        g_vol.root_cluster = rd32(bs + 44);
    } else {
        g_vol.root_sectors = rd16(bs + 17) * 32u / SECTOR_SIZE;
    }
    g_vol.fat_start = g_vol.reserved;
    g_vol.data_start = g_vol.reserved + (u32)g_vol.nfats * g_vol.fatsz
                     + g_vol.root_sectors;
    if (g_vol.data_start >= total) return -1;
    data_sectors = total - g_vol.data_start;
    clusters = data_sectors / g_vol.spc;
    g_vol.total_clusters = clusters;
    if (g_vol.fat_bits == 0) {
        g_vol.fat_bits = clusters < 4085 ? 12 : 16;
        g_vol.root_cluster = 0;   /* fixed root dir for FAT12/16 */
    } else if (clusters < 65525) {
        /* A "FAT32" BPB on a tiny volume: treat per the cluster count. */
        g_vol.fat_bits = clusters < 4085 ? 12 : 16;
        g_vol.root_cluster = 0;
    }
    memcpy(g_vol.label, bs + 71, 11);
    g_vol.label[11] = 0;
    for (int i = 10; i >= 0 && g_vol.label[i] == ' '; i--) g_vol.label[i] = 0;
    g_vol.mounted = 1;
    return 0;
}

static const char *fat_kind(void)
{
    return g_vol.fat_bits == 32 ? "FAT32" : (g_vol.fat_bits == 16 ? "FAT16" : "FAT12");
}

/* ---- cluster <-> sector ---- */
static u32 cluster_sector(u32 cl)
{
    return g_vol.data_start + (cl - 2) * g_vol.spc;
}
static int cluster_valid(u32 cl)
{
    return cl >= 2 && cl < g_vol.total_clusters + 2;
}

/* ---- FAT12/16/32 access ---- */
/* One-sector cache for FAT reads: allocation scans probe the same
 * FAT sector many times in a row. Invalidated by every write. */
static i32 g_fat_cache_rel = -1;

static int fat_read_sector(u32 rel)
{
    if ((i32)rel == g_fat_cache_rel) return 0;
    if (vol_read(rel, g_sector) != 0) return -1;
    g_fat_cache_rel = (i32)rel;
    return 0;
}

static u32 fat_get_raw(u32 cl)
{
    u32 off;
    if (g_vol.fat_bits == 32) {
        off = cl * 4u;
        if (fat_read_sector(g_vol.fat_start + off / SECTOR_SIZE) != 0) return FAT_BAD;
        return rd32(g_sector + (off % SECTOR_SIZE)) & FAT_MASK;
    }
    if (g_vol.fat_bits == 16) {
        off = cl * 2u;
        if (fat_read_sector(g_vol.fat_start + off / SECTOR_SIZE) != 0) return FAT_BAD;
        return rd16(g_sector + (off % SECTOR_SIZE));
    }
    off = cl + cl / 2;
    if (fat_read_sector(g_vol.fat_start + off / SECTOR_SIZE) != 0) return FAT_BAD;
    if ((off % SECTOR_SIZE) == SECTOR_SIZE - 1 && (cl & 1) == 0) {
        /* Entry straddles a sector boundary: low byte here, the high
         * nibble in the first byte of the next sector. */
        u8 hi = g_sector[SECTOR_SIZE - 1];
        if (fat_read_sector(g_vol.fat_start + off / SECTOR_SIZE + 1) != 0)
            return FAT_BAD;
        return (u32)hi | (((u32)(g_sector[0] & 0x0Fu)) << 8);
    }
    u32 v = rd16(g_sector + (off % SECTOR_SIZE));
    return (cl & 1) ? (v >> 4) : (v & 0x0FFFu);
}

static int fat_put_at(u32 fat_index, u32 cl, u32 val)
{
    u32 off;
    u8 sec[SECTOR_SIZE];
    g_fat_cache_rel = -1;   /* any cached FAT sector is now stale */
    if (vol_read(g_vol.fat_start + fat_index * g_vol.fatsz +
                 (g_vol.fat_bits == 32 ? cl * 4u :
                  g_vol.fat_bits == 16 ? cl * 2u : cl + cl / 2) / SECTOR_SIZE,
                 sec) != 0)
        return -1;
    if (g_vol.fat_bits == 32) {
        off = (cl * 4u) % SECTOR_SIZE;
        u32 old = rd32(sec + off);
        wr32(sec + off, (old & 0xF0000000u) | (val & FAT_MASK));
    } else if (g_vol.fat_bits == 16) {
        off = (cl * 2u) % SECTOR_SIZE;
        wr16(sec + off, (u16)val);
    } else {
        off = (cl + cl / 2) % SECTOR_SIZE;
        if ((cl & 1) == 0 && off == SECTOR_SIZE - 1) {
            /* Straddling entry: low byte here, high nibble next sector. */
            sec[off] = (u8)val;
            if (vol_write(g_vol.fat_start + fat_index * g_vol.fatsz +
                          (cl + cl / 2) / SECTOR_SIZE, sec) != 0)
                return -1;
            u8 sec2[SECTOR_SIZE];
            u32 s2 = g_vol.fat_start + fat_index * g_vol.fatsz +
                     (cl + cl / 2) / SECTOR_SIZE + 1;
            if (vol_read(s2, sec2) != 0) return -1;
            sec2[0] = (u8)(sec2[0] & 0xF0u) | (u8)((val >> 8) & 0x0Fu);
            if (vol_write(s2, sec2) != 0) return -1;
            return 0;
        }
        u32 v = rd16(sec + off);
        if (cl & 1) v = (v & 0x000Fu) | ((val & 0x0FFFu) << 4);
        else        v = (v & 0xF000u) | (val & 0x0FFFu);
        wr16(sec + off, (u16)v);
    }
    return vol_write(g_vol.fat_start + fat_index * g_vol.fatsz +
                     (g_vol.fat_bits == 32 ? cl * 4u :
                      g_vol.fat_bits == 16 ? cl * 2u : cl + cl / 2) / SECTOR_SIZE,
                     sec);
}

static int fat_put(u32 cl, u32 val)
{
    for (u32 i = 0; i < g_vol.nfats; i++) {
        if (fat_put_at(i, cl, val) != 0) return -1;
    }
    return 0;
}

static u32 fat_next(u32 cl)
{
    u32 v = fat_get_raw(cl);
    if (g_vol.fat_bits == 12) return v >= 0x0FF8u ? FAT_EOC : v;
    if (g_vol.fat_bits == 16) return v >= 0xFFF8u ? FAT_EOC : v;
    return v >= FAT_EOC ? FAT_EOC : v;
}

static u32 fat_alloc(void)
{
    u32 limit = g_vol.total_clusters + 2;
    for (u32 cl = 2; cl < limit; cl++) {
        if (fat_get_raw(cl) == 0) {
            u32 eoc = g_vol.fat_bits == 12 ? 0x0FFFu :
                      g_vol.fat_bits == 16 ? 0xFFFFu : 0x0FFFFFFFu;
            if (fat_put(cl, eoc) != 0) return 0;
            return cl;
        }
    }
    return 0;
}

static int fat_free_chain(u32 first)
{
    u32 cl = first;
    u32 guard = g_vol.total_clusters + 2;
    while (cluster_valid(cl) && guard--) {
        u32 nxt = fat_next(cl);
        if (fat_put(cl, 0) != 0) return -1;
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
    /* Refresh FSInfo free count/stat for FAT32 (best effort). */
    if (g_vol.fat_bits == 32) {
        u8 fs[SECTOR_SIZE];
        if (vol_read(1, fs) == 0 && rd32(fs + 0) == 0x41615252u) {
            /* Chunked sector-wise scan: a handful of multi-sector
             * reads instead of hundreds of single-sector ones (the
             * latter crawl over USB mass storage at 67k clusters). */
            static u8 chunk_buf[64 * SECTOR_SIZE];
            u32 free_n = 0, next = 0xFFFFFFFFu;
            u32 limit = g_vol.total_clusters + 2;
            for (u32 s = 0; s < g_vol.fatsz; s += 64) {
                u32 n = g_vol.fatsz - s;
                if (n > 64) n = 64;
                u32 base_cl = s * (SECTOR_SIZE / 4u);
                if (base_cl >= limit) break;
                if (userfs_disk_read(FATFS_LBA + g_vol.fat_start + s,
                                     (u16)n, chunk_buf) != 0)
                    break;
                for (u32 i = 0; i < n * SECTOR_SIZE; i += 4) {
                    u32 cl = base_cl + i / 4;
                    if (cl < 2 || cl >= limit) continue;
                    if ((rd32(chunk_buf + i) & FAT_MASK) == 0) {
                        free_n++;
                        if (next == 0xFFFFFFFFu) next = cl;
                    }
                }
            }
            /* 0xFFFFFFFF means "unknown" in FSInfo; 0 free clusters is
             * only written when the scan really found none... which a
             * zero count also says, so keep it simple. */
            wr32(fs + 488, free_n ? free_n : 0xFFFFFFFFu);
            wr32(fs + 492, next);
            vol_write(1, fs);
        }
    }
    return 0;
}

/* ---- 8.3 names ---- */
static int name_is_end(const u8 name[11])
{
    return name[0] == 0x00;
}
static int name_is_deleted(const u8 name[11])
{
    return name[0] == 0xE5;
}
static int name_is_dot(const u8 name[11])
{
    if (name[0] != '.') return 0;
    if (name[1] == ' ') return 1;
    return name[1] == '.' && name[2] == ' ';
}

static void format83(const u8 name[11], char out[13])
{
    int o = 0;
    for (int i = 0; i < 8 && name[i] != ' '; i++) out[o++] = (char)name[i];
    if (name[8] != ' ') {
        out[o++] = '.';
        for (int i = 8; i < 11 && name[i] != ' '; i++) out[o++] = (char)name[i];
    }
    out[o] = 0;
    if ((u8)out[0] == 0x05) out[0] = (char)0xE5;
}

/* Convert "NAME.EXT" (the shell's view) to a padded 8.3 entry. */
static int to83(const char *s, u8 out[11])
{
    int o = 0;
    const char *p = s;
    memset(out, ' ', 11);
    if (!*p) return -1;
    /* LFN safety: reject characters that cannot appear in 8.3 at all. */
    for (const char *q = s; *q; q++) {
        char c = *q;
        if ((c >= 'a' && c <= 'z')) continue;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '-' || c == '.' || c == '~' || c == '$' ||
            c == '%' || c == '\'' || c == '@' || c == '#' || c == '(' ||
            c == ')' || c == '{' || c == '}' || c == '^' || c == '&' ||
            c == '!' || c == '`')
            continue;
        return -1;
    }
    /* "." and ".." are kept as-is (dot entries). */
    if (!strcmp(s, ".") || !strcmp(s, "..")) {
        memcpy(out, s, strlen(s));
        return 0;
    }
    while (*p && *p != '.') {
        char c = *p++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (o >= 8) return -1;
        out[o++] = (u8)c;
    }
    if (*p == '.') {
        p++;
        int e = 0;
        while (*p) {
            char c = *p++;
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if (e >= 3) return -1;
            out[8 + e++] = (u8)c;
        }
    }
    if (o == 0) return -1;
    return 0;
}

/* ---- directory walking ---- */
typedef struct {
    u32 sector;        /* relative sector holding the entry */
    u32 offset;        /* byte offset within the sector */
    u8  raw[11];
    u8  attr;
    u32 first_cluster;
    u32 size;
    int found;
    int free_slot_sector;  /* -1 if none seen */
    int free_slot_offset;
    u16 del_count;
} dir_hit_t;

static void entry_decode(const u8 *e, dir_hit_t *h)
{
    memcpy(h->raw, e, 11);
    h->attr = e[11];
    h->first_cluster = ((u32)rd16(e + 20) << 16) | rd16(e + 26);
    h->size = rd32(e + 28);
    h->found = 1;
}

/* Scan one directory (root or a cluster chain) for an 8.3 name.
 * When want is NULL, stops at the first non-LFN entry. */
static int dir_scan(u32 start_cluster /*0 = FAT12/16 root*/, u32 size_bytes,
                    const u8 want[11], int want_any,
                    dir_hit_t *hit, u32 *skip_lfn)
{
    u8 sec[SECTOR_SIZE];
    hit->found = 0;
    hit->free_slot_sector = -1;
    hit->free_slot_offset = -1;
    hit->del_count = 0;
    if (skip_lfn) *skip_lfn = 0;

    if (!g_vol.root_cluster) {
        /* FAT12/16 fixed root directory region. */
        for (u32 s = 0; s < g_vol.root_sectors; s++) {
            u32 rel = g_vol.data_start - g_vol.root_sectors + s;
            if (vol_read(rel, sec) != 0) return -1;
            for (u32 o = 0; o < SECTOR_SIZE; o += 32) {
                const u8 *e = sec + o;
                if (name_is_end(e)) return 0;
                if ((e[11] & 0x0F) == 0x0F) { if (skip_lfn) (*skip_lfn)++; continue; }
                if (name_is_deleted(e)) {
                    if (hit->free_slot_sector < 0) {
                        hit->free_slot_sector = (int)rel;
                        hit->free_slot_offset = (int)o;
                    }
                    hit->del_count++;
                    continue;
                }
                if (want_any || memcmp(e, want, 11) == 0) {
                    hit->sector = rel;
                    hit->offset = o;
                    entry_decode(e, hit);
                    return 0;
                }
                if (hit->free_slot_sector < 0 && name_is_end(e)) {
                    hit->free_slot_sector = (int)rel;
                    hit->free_slot_offset = (int)o;
                }
            }
        }
        (void)size_bytes;
        return 0;
    }

    /* Cluster chain (FAT32 root, or a subdirectory). */
    u32 cl = start_cluster;
    u32 guard = g_vol.total_clusters + 2;
    while (cluster_valid(cl) && guard--) {
        u32 base = cluster_sector(cl);
        for (u32 s = 0; s < g_vol.spc; s++) {
            u32 rel = base + s;
            if (vol_read(rel, sec) != 0) return -1;
            for (u32 o = 0; o < SECTOR_SIZE; o += 32) {
                const u8 *e = sec + o;
                if (name_is_end(e)) {
                    if (hit->free_slot_sector < 0) {
                        hit->free_slot_sector = (int)rel;
                        hit->free_slot_offset = (int)o;
                    }
                    return 0;
                }
                if ((e[11] & 0x0F) == 0x0F) { if (skip_lfn) (*skip_lfn)++; continue; }
                if (name_is_deleted(e)) {
                    if (hit->free_slot_sector < 0) {
                        hit->free_slot_sector = (int)rel;
                        hit->free_slot_offset = (int)o;
                    }
                    hit->del_count++;
                    continue;
                }
                if (want_any || memcmp(e, want, 11) == 0) {
                    hit->sector = rel;
                    hit->offset = o;
                    entry_decode(e, hit);
                    return 0;
                }
            }
        }
        u32 nxt = fat_next(cl);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
    (void)size_bytes;
    return 0;
}

/* Resolve a path to the directory that holds its final component.
 * Returns 0 and fills *hit with the parent directory's first cluster
 * (for the parent itself) via parent_cluster when want is set. */
static int resolve_parent(const char *path, u8 leaf83[11],
                          u32 *parent_cluster, dir_hit_t *leaf_hit)
{
    u32 cur = g_vol.root_cluster;   /* 0 = fixed root for FAT12/16 */
    const char *p = path;
    char comp[64];

    if (p[0] == '/') p++;
    if (!*p) return -2;             /* the root itself */

    while (1) {
        const char *slash = p;
        while (*slash && *slash != '/') slash++;
        u32 clen = (u32)(slash - p);
        if (clen == 0) { p = slash + 1; continue; }
        if (clen >= sizeof(comp)) return -1;
        memcpy(comp, p, clen);
        comp[clen] = 0;
        int last = (*slash == 0);
        u8 want83[11];
        if (to83(comp, want83) != 0) return -1;
        dir_hit_t h;
        u32 sz = 0xFFFFFFFFu;
        if (cur == 0 && !g_vol.root_cluster)
            sz = g_vol.root_sectors * SECTOR_SIZE;
        if (dir_scan(cur, sz, want83, 0, &h, 0) != 0) return -1;
        if (!h.found) {
            if (last) {
                /* Missing leaf: caller may create it in this dir. */
                memcpy(leaf83, want83, 11);
                *parent_cluster = cur;
                if (leaf_hit) *leaf_hit = h;
                return 1;
            }
            return -1;
        }
        if (last) {
            memcpy(leaf83, want83, 11);
            *parent_cluster = cur;
            if (leaf_hit) *leaf_hit = h;
            return 0;
        }
        if (!(h.attr & 0x10)) return -1;   /* not a directory */
        cur = h.first_cluster;
        p = slash + 1;
    }
}

/* ---- public API ---- */
void fatfs_list(const char *path)
{
    u8 sec[SECTOR_SIZE];
    u32 first;
    u32 root_sectors = 0;

    if (vol_mount() != 0) {
        kprintf("fat: no FAT volume at LBA %u\n", (unsigned)FATFS_LBA);
        return;
    }
    if (!path || !*path || !strcmp(path, "/")) {
        first = g_vol.root_cluster;
        root_sectors = g_vol.root_sectors;
    } else {
        dir_hit_t h;
        u32 parent;
        u8 leaf[11];
        int rc = resolve_parent(path, leaf, &parent, &h);
        if (rc != 0 || !h.found || !(h.attr & 0x10)) {
            kprintf("fat: %s: not a directory\n", path);
            return;
        }
        first = h.first_cluster;
    }
    if (first == 0 && !g_vol.root_cluster) {
        /* FAT12/16 fixed root directory. */
        kprintf("fat %s: %u clusters of %u sectors, label \"%s\"\n",
                fat_kind(), (unsigned)g_vol.total_clusters,
                (unsigned)g_vol.spc, g_vol.label);
        for (u32 s = 0; s < root_sectors; s++) {
            u32 rel = g_vol.data_start - root_sectors + s;
            if (vol_read(rel, sec) != 0) break;
            for (u32 o = 0; o < SECTOR_SIZE; o += 32) {
                const u8 *e = sec + o;
                if (name_is_end(e)) goto done12;
                if ((e[11] & 0x0F) == 0x0F || name_is_deleted(e)) continue;
                char nm[13];
                format83(e, nm);
                if (e[11] & 0x10) kprintf("  <dir>  %s\n", nm);
                else if (e[11] & 0x08) kprintf("  label  %s\n", nm);
                else kprintf("  %8u %s\n", (unsigned)rd32(e + 28), nm);
            }
        }
done12:
        return;
    }
    kprintf("fat %s: %u clusters of %u sectors, label \"%s\"\n",
            fat_kind(), (unsigned)g_vol.total_clusters,
            (unsigned)g_vol.spc, g_vol.label);
    u32 cl = first;
    u32 guard = g_vol.total_clusters + 2;
    while (cluster_valid(cl) && guard--) {
        u32 base = cluster_sector(cl);
        for (u32 s = 0; s < g_vol.spc; s++) {
            if (vol_read(base + s, sec) != 0) goto done;
            for (u32 o = 0; o < SECTOR_SIZE; o += 32) {
                const u8 *e = sec + o;
                if (name_is_end(e)) goto done;
                if ((e[11] & 0x0F) == 0x0F || name_is_deleted(e)) continue;
                if (name_is_dot(e)) continue;
                char nm[13];
                format83(e, nm);
                if (e[11] & 0x10) kprintf("  <dir>  %s\n", nm);
                else if (e[11] & 0x08) kprintf("  label  %s\n", nm);
                else kprintf("  %8u %s\n", (unsigned)rd32(e + 28), nm);
            }
        }
        u32 nxt = fat_next(cl);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
done:
    ;
}

int fatfs_cat(const char *path)
{
    u8 sec[SECTOR_SIZE];
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];
    u32 remaining;

    if (vol_mount() != 0) {
        kprintf("fat: no FAT volume\n");
        return -1;
    }
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc != 0 || !h.found) {
        kprintf("fat: %s: no such file\n", path);
        return -1;
    }
    if (h.attr & 0x10) {
        kprintf("fat: %s: is a directory\n", path);
        return -1;
    }
    remaining = h.size;
    u32 cl = h.first_cluster;
    u32 guard = g_vol.total_clusters + 2;
    while (remaining && cluster_valid(cl) && guard--) {
        u32 base = cluster_sector(cl);
        for (u32 s = 0; s < g_vol.spc && remaining; s++) {
            if (vol_read(base + s, sec) != 0) return -1;
            u32 n = remaining < SECTOR_SIZE ? remaining : SECTOR_SIZE;
            for (u32 i = 0; i < n; i++) kputc((char)sec[i]);
            remaining -= n;
        }
        if (!remaining) break;
        u32 nxt = fat_next(cl);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
    return 0;
}

/* Read a whole file into a caller buffer (used by the PoternX App
 * Installer for local database entries and installed ELF verification). */
int fatfs_read(const char *path, char *buf, u32 cap)
{
    u8 sec[SECTOR_SIZE];
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];

    if (!buf || cap == 0 || vol_mount() != 0) return -1;
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc != 0 || !h.found || (h.attr & 0x10)) return -1;
    u32 remaining = h.size;
    if (remaining > cap) return -1;
    u32 cl = h.first_cluster;
    u32 guard = g_vol.total_clusters + 2;
    u32 off = 0;
    while (remaining && cluster_valid(cl) && guard--) {
        u32 base = cluster_sector(cl);
        for (u32 s = 0; s < g_vol.spc && remaining; s++) {
            if (vol_read(base + s, sec) != 0) return -1;
            u32 n = remaining < SECTOR_SIZE ? remaining : SECTOR_SIZE;
            memcpy(buf + off, sec, n);
            off += n;
            remaining -= n;
        }
        if (!remaining) break;
        u32 nxt = fat_next(cl);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
    return remaining == 0 ? (int)off : -1;
}

int fatfs_size(const char *path)
{
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];
    if (vol_mount() != 0) return -1;
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc != 0 || !h.found || (h.attr & 0x10)) return -1;
    return (int)h.size;
}

int fatfs_exists(const char *path)
{
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];
    if (vol_mount() != 0) return 0;
    int rc = resolve_parent(path, leaf, &parent, &h);
    return rc == 0 && h.found ? 1 : 0;
}

/* Newline-separated lowercase 8.3 file names in a directory. */
int fatfs_dir_names(const char *path, char *buf, u32 cap)
{
    u8 sec[SECTOR_SIZE];
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];

    if (!buf || cap == 0 || vol_mount() != 0) return -1;
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc != 0 || !h.found || !(h.attr & 0x10)) return -1;
    u32 cl = h.first_cluster;
    u32 guard = g_vol.total_clusters + 2;
    u32 off = 0;
    while (cluster_valid(cl) && guard--) {
        u32 base = cluster_sector(cl);
        for (u32 s = 0; s < g_vol.spc; s++) {
            if (vol_read(base + s, sec) != 0) return -1;
            for (u32 o = 0; o < SECTOR_SIZE; o += 32) {
                const u8 *e = sec + o;
                if (name_is_end(e)) return (int)off;
                if ((e[11] & 0x0F) == 0x0F || name_is_deleted(e) ||
                    name_is_dot(e) || (e[11] & 0x08)) continue;
                char nm[13];
                format83(e, nm);
                for (char *p = nm; *p; p++) {
                    if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
                    if (off + 2 >= cap) return (int)off;
                    buf[off++] = *p;
                }
                if (off + 2 >= cap) return (int)off;
                buf[off++] = '\n';
            }
        }
        u32 nxt = fat_next(cl);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        cl = nxt;
    }
    return (int)off;
}

int fatfs_write(const char *path, const char *data, u32 len)
{
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];
    u32 first_cluster = 0;
    u32 cur_cluster = 0;
    u32 bytes_left = len;
    u32 written = 0;
    const u8 *src = (const u8 *)data;

    if (vol_mount() != 0) {
        kprintf("fat: no FAT volume\n");
        return -1;
    }
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc == 0 && h.found) {
        if (h.attr & 0x10) {
            kprintf("fat: %s: is a directory\n", path);
            return -1;
        }
        /* Truncate: free the old chain. */
        if (h.first_cluster) fat_free_chain(h.first_cluster);
    } else if (rc != 1) {
        kprintf("fat: %s: bad path\n", path);
        return -1;
    }

    /* Write the data chain. */
    while (bytes_left) {
        u32 cl = fat_alloc();
        if (!cl) {
            kprintf("fat: out of space\n");
            return -1;
        }
        if (!first_cluster) {
            first_cluster = cl;
        } else {
            u32 eoc = g_vol.fat_bits == 12 ? 0x0FFFu :
                      g_vol.fat_bits == 16 ? 0xFFFFu : 0x0FFFFFFFu;
            if (fat_put(cur_cluster, cl) != 0) return -1;
            (void)eoc;
        }
        u32 base = cluster_sector(cl);
        u32 this_chunk = bytes_left;
        u32 cap = g_vol.spc * SECTOR_SIZE;
        if (this_chunk > cap) this_chunk = cap;
        /* zero-fill the tail of the final cluster */
        for (u32 s = 0; s < g_vol.spc; s++) {
            u8 sec[SECTOR_SIZE];
            u32 off_in_chunk = s * SECTOR_SIZE;
            if (off_in_chunk >= this_chunk) {
                memset(sec, 0, SECTOR_SIZE);
            } else {
                u32 n = this_chunk - off_in_chunk;
                if (n > SECTOR_SIZE) n = SECTOR_SIZE;
                memcpy(sec, src + written + off_in_chunk, n);
                if (n < SECTOR_SIZE) memset(sec + n, 0, SECTOR_SIZE - n);
            }
            if (vol_write(base + s, sec) != 0) return -1;
        }
        written += this_chunk;
        bytes_left -= this_chunk;
        cur_cluster = cl;
    }

    /* Directory entry: reuse the leaf hit or the first free slot. */
    u8 entry[32];
    memset(entry, 0, sizeof(entry));
    memcpy(entry, leaf, 11);
    entry[11] = 0x20;                        /* archive */
    wr16(entry + 20, (u16)(first_cluster >> 16));
    wr16(entry + 26, (u16)first_cluster);
    wr32(entry + 28, len);
    /* fixed, valid date/time: 2026-01-01 00:00:00 */
    u16 fat_date = (u16)(((2026 - 1980) << 9) | (1 << 5) | 1);
    wr16(entry + 14, 0);                     /* crtTime */
    wr16(entry + 16, fat_date);              /* crtDate */
    wr16(entry + 18, fat_date);              /* accDate */
    wr16(entry + 22, 0);                     /* wrtTime */
    wr16(entry + 24, fat_date);              /* wrtDate */

    if (h.found) {
        u8 sec[SECTOR_SIZE];
        if (vol_read(h.sector, sec) != 0) return -1;
        memcpy(sec + h.offset, entry, 32);
        if (vol_write(h.sector, sec) != 0) return -1;
        return 0;
    }
    /* New entry: place it at the free slot, growing the directory
     * chain if every known slot is used up. */
    if (h.free_slot_sector >= 0) {
        u8 sec[SECTOR_SIZE];
        if (vol_read((u32)h.free_slot_sector, sec) != 0) return -1;
        memcpy(sec + h.free_slot_offset, entry, 32);
        if (vol_write((u32)h.free_slot_sector, sec) != 0) return -1;
        return 0;
    }
    /* Grow: allocate one more cluster for the parent directory. */
    if (parent == 0 && !g_vol.root_cluster) {
        kprintf("fat: root directory full\n");
        return -1;
    }
    u32 last = parent;
    u32 guard = g_vol.total_clusters + 2;
    while (guard--) {
        u32 nxt = fat_next(last);
        if (nxt == FAT_EOC || nxt == FAT_BAD) break;
        last = nxt;
    }
    u32 ncl = fat_alloc();
    if (!ncl) {
        kprintf("fat: out of space\n");
        return -1;
    }
    u32 eoc = g_vol.fat_bits == 12 ? 0x0FFFu :
              g_vol.fat_bits == 16 ? 0xFFFFu : 0x0FFFFFFFu;
    if (fat_put(last, ncl) != 0) return -1;
    (void)eoc;
    {
        u8 sec[SECTOR_SIZE];
        memset(sec, 0, SECTOR_SIZE);
        memcpy(sec, entry, 32);
        if (vol_write(cluster_sector(ncl), sec) != 0) return -1;
    }
    return 0;
}

int fatfs_remove(const char *path)
{
    dir_hit_t h;
    u32 parent;
    u8 leaf[11];

    if (vol_mount() != 0) {
        kprintf("fat: no FAT volume\n");
        return -1;
    }
    int rc = resolve_parent(path, leaf, &parent, &h);
    if (rc != 0 || !h.found) {
        kprintf("fat: %s: no such file\n", path);
        return -1;
    }
    if (h.attr & 0x10) {
        kprintf("fat: %s: is a directory\n", path);
        return -1;
    }
    /* Mark the entry deleted, then free the cluster chain. */
    {
        u8 sec[SECTOR_SIZE];
        if (vol_read(h.sector, sec) != 0) return -1;
        sec[h.offset] = 0xE5;
        if (vol_write(h.sector, sec) != 0) return -1;
    }
    if (h.first_cluster) fat_free_chain(h.first_cluster);
    return 0;
}
