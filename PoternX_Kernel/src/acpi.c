#include "acpi.h"
#include "bootinfo.h"
#include "console.h"
#include "io.h"
#include "string.h"

/* All ACPI tables are reached through physical addresses: the boot
 * page tables identity-map the first 1 GiB, so phys == virt here. */
#define ACPI_IDENTITY_LIMIT 0x40000000ULL

static u8 rd8(u64 addr)
{
    return *(volatile u8 *)(uintptr_t)addr;
}

static u16 rd16(u64 addr)
{
    return *(volatile u16 *)(uintptr_t)addr;
}

static u32 rd32(u64 addr)
{
    return *(volatile u32 *)(uintptr_t)addr;
}

static u64 rd64(u64 addr)
{
    return *(volatile u64 *)(uintptr_t)addr;
}

static int checksum_ok(u64 addr, u32 length)
{
    u32 sum = 0;
    for (u32 i = 0; i < length; i++) {
        sum += rd8(addr + i);
    }
    return (sum & 0xFF) == 0;
}

static int sig_is(u64 addr, const char *sig)
{
    for (int i = 0; i < 4; i++) {
        if (rd8(addr + (u64)i) != (u8)sig[i]) return 0;
    }
    return 1;
}

#define ACPI_MAX_CPUS 64
static acpi_cpu_entry_t s_madt_cpus[ACPI_MAX_CPUS];
static int s_madt_cpu_count;
static u64 s_lapic_addr = 0xFEE00000ULL;
static int s_madt_seen;

/* Standard descriptor table header: signature@0, length@4. */
static u32 sdt_length(u64 addr)
{
    if (!addr || addr >= ACPI_IDENTITY_LIMIT) return 0;
    u32 length = rd32(addr + 4);
    if (length < 36 || length > 4u * 1024 * 1024) return 0;
    if (addr + length >= ACPI_IDENTITY_LIMIT) return 0;
    return length;
}

static u64 s_rsdp;
static int s_found;
static u32 s_pm1a_cnt;
static u32 s_pm1b_cnt;
static u64 s_slp_typa = 7;
static u64 s_slp_typb = 7;
static int s_slp_from_dsdt;

static u32 s_reset_space;       /* GAS address space: 0 = memory, 1 = I/O */
static u64 s_reset_addr;
static u8 s_reset_value;
static int s_reset_valid;

/* --- DSDT \_S5 scan ------------------------------------------------- */

/* Parse one AML integer at offset `at` in a buffer of `len` bytes.
 * Returns bytes consumed, or 0 when the encoding is not a plain int. */
static u32 aml_int(const u8 *aml, u32 len, u32 at, u64 *value)
{
    if (at >= len) return 0;
    u8 op = aml[at];
    switch (op) {
    case 0x00: *value = 0; return 1;                    /* ZeroOp */
    case 0x01: *value = 1; return 1;                    /* OneOp */
    case 0x0A:                                          /* ByteOp */
        if (at + 1 >= len) return 0;
        *value = aml[at + 1];
        return 2;
    case 0x0B:                                          /* WordOp */
        if (at + 2 >= len) return 0;
        *value = aml[at + 1] | ((u64)aml[at + 2] << 8);
        return 3;
    case 0x0C:                                          /* DWordOp */
        if (at + 4 >= len) return 0;
        *value = (u32)aml[at + 1] | ((u32)aml[at + 2] << 8) |
                 ((u32)aml[at + 3] << 16) | ((u32)aml[at + 4] << 24);
        return 5;
    case 0x0E:                                          /* QWordOp */
        if (at + 8 >= len) return 0;
        *value = 0;
        for (int i = 0; i < 8; i++) {
            *value |= (u64)aml[at + 1 + i] << (8 * i);
        }
        return 9;
    default:
        return 0;
    }
}

/* Find Name(_S5, Package(2){SLP_TYPa, SLP_TYPb}) in the DSDT body and
 * extract the two sleep types. Returns 1 on a sane parse. */
static int dsdt_slp_types(u64 dsdt, u32 length)
{
    const u8 *aml = (const u8 *)(uintptr_t)dsdt;
    if (length < 40) return 0;

    for (u32 i = 36; i + 4 < length; i++) {
        if (aml[i] != 0x5F || aml[i + 1] != 0x53 ||
            aml[i + 2] != 0x35 || aml[i + 3] != 0x5F) {
            continue;                                   /* "_S5_" */
        }
        /* Only the definition Name(_S5, Package(...)) counts: NameOp
         * immediately before the name, PackageOp immediately after.
         * Plain references to \_S5 elsewhere in AML must be skipped. */
        if (i == 36 || aml[i - 1] != 0x08) continue;    /* NameOp */
        if (aml[i + 4] != 0x12) continue;               /* PackageOp */
        u32 q = i + 5;

        /* PkgLength: lead byte bits 7-6 give the follow-byte count. */
        if (q >= length) continue;
        u8 lead = aml[q];
        u32 follow = lead >> 6;
        if (follow == 3) follow = 4;
        if (q + follow >= length) continue;
        q += 1 + follow;

        if (q >= length) continue;
        q++;                                            /* NumElements */
        u64 ta = 0, tb = 0;
        u32 used = aml_int(aml, length, q, &ta);
        if (!used) continue;
        q += used;
        used = aml_int(aml, length, q, &tb);
        if (!used) continue;
        if (ta > 7 || tb > 7) continue;                 /* SLP_TYP is 3 bits */

        s_slp_typa = ta;
        s_slp_typb = tb;
        s_slp_from_dsdt = 1;
        return 1;
    }
    return 0;
}

/* --- RSDP / RSDT / FADT ---------------------------------------------- */

/* MADT ("APIC"): local APIC address at +36, entries at +44.  Entry
 * type 0 is a processor LAPIC: APIC id at +2, flags (enabled = bit 0)
 * at +4.  Other entry types are skipped by their length byte. */
static void parse_madt(u64 madt)
{
    u32 length = sdt_length(madt);
    if (!length || length < 44 || !sig_is(madt, "APIC") ||
        !checksum_ok(madt, length) || s_madt_seen) {
        return;
    }
    s_madt_seen = 1;

    u32 lapic = rd32(madt + 36);
    if (lapic) s_lapic_addr = lapic;

    for (u32 off = 44; off + 2 <= length; ) {
        u8 type = rd8(madt + off);
        u32 elen = rd8(madt + off + 1);
        if (elen < 2 || off + elen > length) break;
        if (type == 0 && elen >= 8 &&
            s_madt_cpu_count < ACPI_MAX_CPUS) {
            s_madt_cpus[s_madt_cpu_count].apic_id = rd8(madt + off + 2);
            s_madt_cpus[s_madt_cpu_count].flags = rd32(madt + off + 4);
            s_madt_cpu_count++;
        }
        off += elen;
    }
}

static void parse_fadt(u64 fadt)
{
    u32 length = sdt_length(fadt);
    if (!length || !sig_is(fadt, "FACP") || !checksum_ok(fadt, length)) {
        return;
    }

    /* FADT (offsets 40..68 hold DSDT and the PM1a/b control blocks). */
    u32 dsdt = rd32(fadt + 40);
    s_pm1a_cnt = rd32(fadt + 64);
    s_pm1b_cnt = rd32(fadt + 68);

    /* FADT reset register (GAS at 116) + value (byte at 128), when the
     * table is long enough to carry them (ACPI 2.0+). Sanity-check the
     * decoded register hard, since a wrong guess here would poke an
     * arbitrary port on reset. */
    if (length >= 129) {
        u32 space = rd8(fadt + 116);
        u32 width = rd8(fadt + 117);
        u64 addr = rd64(fadt + 120);
        u8 value = rd8(fadt + 128);
        if (width == 8 && addr && addr < ACPI_IDENTITY_LIMIT &&
            (space == 0 || space == 1) &&
            (value == 0x06 || value == 0x0E)) {
            s_reset_space = space;
            s_reset_addr = addr;
            s_reset_value = value;
            s_reset_valid = 1;
        }
    }

    if (dsdt) {
        u32 dlen = sdt_length(dsdt);
        if (dlen && sig_is(dsdt, "DSDT") && checksum_ok(dsdt, dlen)) {
            dsdt_slp_types(dsdt, dlen);
        }
    }
    s_found = 1;
}

static void parse_sdt(u64 sdt)
{
    u32 length = sdt_length(sdt);
    if (!length || !checksum_ok(sdt, length)) return;

    u32 is_xsdt = sig_is(sdt, "XSDT");
    if (!is_xsdt && !sig_is(sdt, "RSDT")) return;

    u32 count = is_xsdt ? (length - 36) / 8 : (length - 36) / 4;
    for (u32 i = 0; i < count; i++) {
        u64 entry = is_xsdt ? rd64(sdt + 36 + (u64)i * 8)
                            : rd32(sdt + 36 + (u64)i * 4);
        if (!entry) continue;
        if (!s_found && sig_is(entry, "FACP")) {
            parse_fadt(entry);
        } else if (sig_is(entry, "APIC")) {
            parse_madt(entry);
        }
    }
}

static int rsdp_valid(u64 addr)
{
    if (!addr || addr + 20 >= ACPI_IDENTITY_LIMIT) return 0;
    const char *want = "RSD PTR ";
    for (int i = 0; i < 8; i++) {
        if (rd8(addr + (u64)i) != (u8)want[i]) return 0;
    }
    return checksum_ok(addr, 20);
}

static u64 find_rsdp(void)
{
    /* Bootloader-provided pointer first (unused by PotLoader today). */
    if (g_bootinfo && rsdp_valid(g_bootinfo->rsdp)) {
        return g_bootinfo->rsdp;
    }

    /* EBDA: BIOS data area word at 0x40:0x0E holds the segment. */
    u64 ebda = (u64)rd16(0x40E) << 4;
    if (ebda && ebda < 0xA0000) {
        for (u64 a = ebda; a < ebda + 0x1000; a += 16) {
            if (rsdp_valid(a)) return a;
        }
    }

    /* Classic BIOS search window. */
    for (u64 a = 0xE0000; a < 0x100000; a += 16) {
        if (rsdp_valid(a)) return a;
    }
    return 0;
}

void acpi_init(void)
{
    s_rsdp = find_rsdp();
    if (!s_rsdp) {
        kputs("acpi: no RSDP found, legacy poweroff ports only\n");
        return;
    }

    u8 revision = rd8(s_rsdp + 15);
    u64 sdt = 0;
    if (revision == 0) {
        sdt = rd32(s_rsdp + 16);                        /* RSDT */
    } else {
        sdt = rd64(s_rsdp + 24);                        /* XSDT */
        if (!sdt) sdt = rd32(s_rsdp + 16);
    }
    if (sdt) parse_sdt(sdt);

    if (s_found) {
        kprintf("acpi: S5 shutdown ready (PM1a_CNT %#x", s_pm1a_cnt);
        if (s_pm1b_cnt) kprintf(", PM1b_CNT %#x", s_pm1b_cnt);
        kprintf(" SLP_TYPa %llu SLP_TYPb %llu%s)\n",
                s_slp_typa, s_slp_typb,
                s_slp_from_dsdt ? "" : ", types defaulted");
    } else {
        kputs("acpi: RSDP found but no usable FADT\n");
    }
}

int acpi_available(void)
{
    return s_found;
}

int acpi_madt_cpus(acpi_cpu_entry_t *out, int max)
{
    int n = s_madt_cpu_count < max ? s_madt_cpu_count : max;
    for (int i = 0; i < n; i++) {
        out[i] = s_madt_cpus[i];
    }
    return n;
}

u64 acpi_lapic_addr(void)
{
    return s_lapic_addr;
}

int acpi_shutdown(void)
{
    if (s_found && s_pm1a_cnt) {
        outw((u16)s_pm1a_cnt,
             (u16)(((s_slp_typa & 7) << 10) | (1u << 13)));   /* SLP_EN */
        if (s_pm1b_cnt) {
            outw((u16)s_pm1b_cnt,
                 (u16)(((s_slp_typb & 7) << 10) | (1u << 13)));
        }
        return 1;
    }

    /* Legacy QEMU/Bochs poweroff ports: PM1a_CNT at 0x4004 (old PIIX,
     * S5 type 7) and at 0x604 (i440fx/q35 PM base 0x600 + 4). */
    outw(0x4004, (u16)((7u << 10) | (1u << 13)));
    io_wait();
    outw(0x604, (u16)((7u << 10) | (1u << 13)));
    return 0;
}

int acpi_reboot(void)
{
    if (!s_reset_valid) return 0;
    if (s_reset_space == 1) {
        if (s_reset_addr > 0xFFFF) return 0;
        outb((u16)s_reset_addr, s_reset_value);
    } else {
        *(volatile u8 *)(uintptr_t)s_reset_addr = s_reset_value;
    }
    return 1;
}
