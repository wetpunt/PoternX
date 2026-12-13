/* PotLoader -- UEFI entry point (BOOTX64.EFI).
 *
 * Loads the embedded kernel image at its link address (0x100000),
 * converts the UEFI memory map to the PoternX E820-style boot info
 * block, takes the current GOP framebuffer, exits boot services and
 * jumps to the kernel exactly like the BIOS stage2 does. The kernel
 * binary is embedded at build time (build/kernel_embed.h); the
 * reserved size covers .bss, which the kernel clears itself in
 * _start. Memory is identity-mapped by UEFI, matching the kernel's
 * phys == virt assumption. */
#include "bootinfo.h"
#include "kernel_embed.h"

typedef struct {
    u32 data1;
    u16 data2;
    u16 data3;
    u8  data4[8];
} efi_guid_t;

typedef struct {
    u64 hdr[3];
    void *firmware_vendor;
    u32 firmware_revision;
    u32 pad0;
    void *console_in_handle;
    void *con_in;
    void *console_out_handle;
    void *con_out;
    void *std_err_handle;
    void *std_err;
    void *runtime_services;
    void *boot_services;
    u64 number_of_table_entries;
    void *configuration_table;
} efi_system_table_t;

typedef u64 (*efi_alloc_pages_fn)(u32 type, u32 mem_type, u64 pages, u64 *addr);
typedef u64 (*efi_alloc_pool_fn)(u32 mem_type, u64 size, void **buf);
typedef u64 (*efi_get_memmap_fn)(u64 *size, void *map, u64 *key, u64 *desc_size, u32 *desc_ver);
typedef u64 (*efi_exit_bs_fn)(void *image, u64 map_key);
typedef u64 (*efi_watchdog_fn)(u64 timeout, u64 code, u64 data_size, void *data);
typedef u64 (*efi_locate_proto_fn)(const efi_guid_t *guid, void *reg, void **iface);
typedef u64 (*efi_output_fn)(void *con_out, const u16 *text);

#define EFI_SUCCESS 0ULL
#define EFI_BUFFER_TOO_SMALL 0x8000000000000005ULL

#define ALLOC_ANY_PAGES 0u
#define ALLOC_ADDRESS 2u
#define MEM_LOADER_CODE 1u
#define MEM_LOADER_DATA 2u
#define MEM_BS_DATA 4u

#define KERNEL_PHYS 0x100000ULL
#define BOOTINFO_TRY_ADDR 0x4000ULL
#define MEMMAP_TRY_ADDR 0x5000ULL
#define MEMMAP_PAGES 32u
#define MAX_E820 1024

static void *s_bs;        /* EFI_BOOT_SERVICES table */
static void *s_con_out;
static char s_msg[64];

static void serial_outb(u16 port, u8 v)
{
    __asm__ volatile("outb %0, %1" ::"a"(v), "Nd"(port));
}

static u8 serial_inb(u16 port)
{
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static void serial_putc(char c)
{
    while ((serial_inb(0x3FD) & 0x20u) == 0) {
        /* spin until THR empty */
    }
    serial_outb(0x3F8, (u8)c);
}

static void serial_puts(const char *s)
{
    while (*s) serial_putc(*s++);
}

static void serial_hex64(u64 v)
{
    char buf[17];
    int i = 16;
    buf[16] = 0;
    if (!v) buf[--i] = '0';
    while (v && i > 0) {
        u64 d = v & 0xF;
        buf[--i] = (char)(d < 10 ?('0' + d) :('a' + d - 10));
        v >>= 4;
    }
    serial_puts("0x");
    serial_puts(buf + i);
}

static void con_prints(const char *s)
{
    efi_output_fn out;
    u16 wide[128];
    u64 n = 0;
    if (!s_con_out) return;
    while (s[n] && n < 120) {
        wide[n] = (u16)(u8)s[n];
        n++;
    }
    wide[n] = 0;
    out = *(efi_output_fn *)s_con_out;
    out(s_con_out, wide);
}

void *memcpy(void *dst, const void *src, size_t n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int v, size_t n)
{
    u8 *d = (u8 *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (u8)v;
    return dst;
}

static efi_alloc_pages_fn bs_alloc_pages(void) { return *(efi_alloc_pages_fn *)((u8 *)s_bs + 40); }
static efi_alloc_pool_fn bs_alloc_pool(void) { return *(efi_alloc_pool_fn *)((u8 *)s_bs + 64); }
static efi_get_memmap_fn bs_get_memmap(void) { return *(efi_get_memmap_fn *)((u8 *)s_bs + 56); }
static efi_exit_bs_fn bs_exit_bs(void) { return *(efi_exit_bs_fn *)((u8 *)s_bs + 232); }
static efi_watchdog_fn bs_watchdog(void) { return *(efi_watchdog_fn *)((u8 *)s_bs + 256); }
static efi_locate_proto_fn bs_locate_proto(void) { return *(efi_locate_proto_fn *)((u8 *)s_bs + 320); }

static u64 s_last_alloc_status;

static u64 bs_alloc(u32 alloc_type, u32 mem_type, u64 pages, u64 addr)
{
    u64 a = addr;
    u64 st = bs_alloc_pages()(alloc_type, mem_type, pages, &a);
    s_last_alloc_status = st;
    return st == EFI_SUCCESS ? a : 0;
}

static u64 alloc_fixed_or_any(u32 mem_type, u64 pages, u64 preferred)
{
    u64 a = bs_alloc(ALLOC_ADDRESS, mem_type, pages, preferred);
    if (a) return a;
    return bs_alloc(ALLOC_ANY_PAGES, mem_type, pages, 0);
}

static void append_entry(e820_entry_t *out, int *count, u64 base, u64 length, u32 type)
{
    e820_entry_t *e;
    if (!length || *count >= MAX_E820) return;
    e = &out[*count];
    e->base = base;
    e->length = length;
    e->type = type;
    e->acpi = 0;
    (*count)++;
}

/* Split entries around [start, end) and mark the middle reserved
 * (type 2) so pages holding boot info / the converted memory map
 * are never handed out by the physical memory manager. */
static int carve_reserved(e820_entry_t *in, int count, u64 start, u64 end,
                            e820_entry_t *out)
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        u64 b = in[i].base;
        u64 e = b + in[i].length;
        u32 t = in[i].type;
        if (end <= b || start >= e) {
            if (n < MAX_E820) out[n++] = in[i];
            continue;
        }
        if (b < start) append_entry(out, &n, b, start - b, t);
        append_entry(out, &n, start < b ? b : start,
                     (end > e ? e : end) - (start < b ? b : start), 2);
        if (e > end) append_entry(out, &n, end, e - end, t);
    }
    return n;
}

static u32 ctz32(u32 v)
{
    u32 n = 0;
    while (v && (v & 1u) == 0) { v >>= 1; n++; }
    return n;
}

static u32 popcnt32(u32 v)
{
    u32 n = 0;
    while (v) { n += v & 1u; v >>= 1; }
    return n;
}

static void mask_pos_size(u32 mask, u32 *pos, u32 *size)
{
    *pos = mask ? ctz32(mask) : 0;
    *size = popcnt32(mask);
}

static const efi_guid_t g_gop_guid = {
    0x9042A9DEu, 0x23DCu, 0x4A38u, {0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A}
};
/* ACPI table GUIDs (MdePkg/Include/Guid/Acpi.h). Mind the near
 * twins: EB9D2D31-...-0090273FC14D is SMBIOS, ACPI 1.0 ends in
 * 2D30; the ACPI 2.0 GUID exists in two data4 spellings in the
 * wild (00 80 C7 3C 88 81 in EDK2, 00 80 5F 9A 93 AD elsewhere). */
static const efi_guid_t g_acpi_guids[] = {
    {0x8868E871u, 0xE4F1u, 0x11D3u, {0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81}},
    {0x8868E871u, 0xE4F1u, 0x11D3u, {0xBC, 0x22, 0x00, 0x80, 0x5F, 0x9A, 0x93, 0xAD}},
    {0xEB9D2D30u, 0x2D88u, 0x11D3u, {0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D}},
};

static int guid_equal(const efi_guid_t *a, const efi_guid_t *b)
{
    const u8 *x = (const u8 *)a;
    const u8 *y = (const u8 *)b;
    for (int i = 0; i < 16; i++) {
        if (x[i] != y[i]) return 0;
    }
    return 1;
}

static u64 fail(const char *what, u64 status)
{
    serial_puts("uefi: ");
    serial_puts(what);
    serial_puts(" failed, status ");
    serial_hex64(status);
    serial_puts("\n");
    con_prints("PotLoader UEFI: ");
    con_prints(what);
    con_prints(" failed\r\n");
    return status ? status : 1;
}

static void u64_to_str(char *dst, u64 v)
{
    char tmp[20];
    int n = 0, i = 0;
    if (!v) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) dst[i++] = tmp[--n];
    dst[i] = 0;
}

u64 efi_main(void *image_handle, efi_system_table_t *st)
{
    static e820_entry_t tmp_entries[MAX_E820];
    static e820_entry_t carved_entries[MAX_E820];
    u64 status;
    void *gop = NULL;
    void *gop_mode = NULL;
    void *gop_info = NULL;
    u64 kernel_pages;
    u64 kernel_addr;
    u64 bootinfo_addr;
    u64 memmap_addr;
    u64 stack_addr;
    pot_bootinfo_t *bi;
    u64 map_size = 0;
    void *raw_map = NULL;
    u64 map_key = 0;
    u64 desc_size = 0;
    u32 desc_ver = 0;
    u64 rsdp = 0;

    s_bs = st->boot_services;
    s_con_out = st->con_out;

    serial_puts("uefi: PotLoader handoff starting\n");
    con_prints("PotLoader (UEFI)\r\n");

    /* The firmware watchdog would reset us 5 minutes in; the kernel
     * owns the machine from ExitBootServices on. */
    bs_watchdog()(0, 0, 0, NULL);

    /* GOP framebuffer (optional: kernel falls back to VGA text). */
    status = bs_locate_proto()(&g_gop_guid, NULL, &gop);
    if (status == EFI_SUCCESS && gop) {
        gop_mode = *(void **)((u8 *)gop + 24);
        if (gop_mode) gop_info = *(void **)((u8 *)gop_mode + 8);
    }

    /* ACPI RSDP from the configuration table (either revision). */
    {
        u64 n = st->number_of_table_entries;
        const u8 *tab = (const u8 *)st->configuration_table;
        for (u64 i = 0; i < n; i++) {
            const efi_guid_t *g = (const efi_guid_t *)(tab + i * 24);
            void *tbl = *(void **)(tab + i * 24 + 16);
            for (unsigned k = 0; k < sizeof(g_acpi_guids) / sizeof(g_acpi_guids[0]); k++) {
                if (guid_equal(g, &g_acpi_guids[k])) {
                    rsdp = (u64)(uintptr_t)tbl;
                    break;
                }
            }
            if (rsdp) break;
        }
    }
    if (rsdp) {
        serial_puts("uefi: RSDP at ");
        serial_hex64(rsdp);
        serial_puts("\n");
    }

    /* Kernel image at its link address; contents are position
     * dependent, so a failure here is fatal. */
    kernel_pages = (POTERNX_KERNEL_RESERVED + 4095ULL) / 4096ULL;
    if (POTERNX_KERNEL_RESERVED > POTERNX_KERNEL_BIN_SIZE) {
        /* nothing to do: reserved covers .bss */
    }
    kernel_addr = bs_alloc(ALLOC_ADDRESS, MEM_LOADER_CODE, kernel_pages, KERNEL_PHYS);
    if (!kernel_addr) {
        return fail("allocating kernel at 0x100000 from UEFI", s_last_alloc_status);
    }
    memset((void *)(uintptr_t)kernel_addr, 0, (size_t)(kernel_pages * 4096ULL));
    memcpy((void *)(uintptr_t)kernel_addr, poternx_kernel_bin, POTERNX_KERNEL_BIN_SIZE);
    serial_puts("uefi: kernel placed at 0x100000\n");

    /* Boot info + converted memory map. Prefer the same low
     * addresses the BIOS stage2 uses; fall back to any pages and
     * carve them out of the usable map below. */
    bootinfo_addr = alloc_fixed_or_any(MEM_BS_DATA, 1, BOOTINFO_TRY_ADDR);
    memmap_addr = alloc_fixed_or_any(MEM_BS_DATA, MEMMAP_PAGES, MEMMAP_TRY_ADDR);
    stack_addr = bs_alloc(ALLOC_ANY_PAGES, MEM_LOADER_DATA, 8, 0);
    if (!bootinfo_addr || !memmap_addr || !stack_addr) {
        return fail("allocating boot info pages", 0x800000000000000EULL);
    }
    bi = (pot_bootinfo_t *)(uintptr_t)bootinfo_addr;
    memset(bi, 0, sizeof(*bi));
    memset((void *)(uintptr_t)memmap_addr, 0, MEMMAP_PAGES * 4096);

    bi->magic = POT_BOOT_MAGIC;
    bi->version = POT_BOOT_VERSION;
    bi->memmap_addr = (u32)memmap_addr;
    bi->memmap_entry_size = 24;
    bi->boot_drive = POT_BOOT_DRIVE_UEFI;
    bi->kernel_phys = KERNEL_PHYS;
    bi->kernel_size = POTERNX_KERNEL_RESERVED;
    bi->kernel_entry = KERNEL_PHYS;
    bi->stack_top = stack_addr + 8 * 4096ULL;
    bi->vga_base = 0xB8000ULL;
    bi->vga_width = 80;
    bi->vga_height = 25;
    bi->rsdp = rsdp;

    /* Framebuffer from GOP mode info. */
    bi->text_mode = 1;
    if (gop_mode && gop_info) {
        u32 *info = (u32 *)gop_info;
        u64 fb_base = *(u64 *)((u8 *)gop_mode + 24);
        u32 width = info[1];
        u32 height = info[2];
        u32 fmt = info[3];
        u32 ppsl = info[8];
        if (fb_base && width && height && fmt != 3u) {  /* not BltOnly */
            bi->fb_addr = fb_base;
            bi->fb_width = width;
            bi->fb_height = height;
            bi->fb_pitch = ppsl * 4u;
            bi->fb_bpp = 32;
            if (fmt == 0u) {          /* PixelRedGreenBlue32 */
                bi->fb_red_pos = 0; bi->fb_red_size = 8;
                bi->fb_green_pos = 8; bi->fb_green_size = 8;
                bi->fb_blue_pos = 16; bi->fb_blue_size = 8;
            } else if (fmt == 1u) {   /* PixelBlueGreenRed32 */
                bi->fb_red_pos = 16; bi->fb_red_size = 8;
                bi->fb_green_pos = 8; bi->fb_green_size = 8;
                bi->fb_blue_pos = 0; bi->fb_blue_size = 8;
            } else {                  /* PixelBitMask */
                u32 rpos, rsize, gpos, gsize, bpos, bsize;
                mask_pos_size(info[4], &rpos, &rsize);
                mask_pos_size(info[5], &gpos, &gsize);
                mask_pos_size(info[6], &bpos, &bsize);
                bi->fb_red_pos = rpos; bi->fb_red_size = rsize;
                bi->fb_green_pos = gpos; bi->fb_green_size = gsize;
                bi->fb_blue_pos = bpos; bi->fb_blue_size = bsize;
            }
            bi->fb_available = 1;
            bi->text_mode = 0;
            serial_puts("uefi: GOP framebuffer ");
            u64_to_str(s_msg, width);
            serial_puts(s_msg);
            serial_putc('x');
            u64_to_str(s_msg, height);
            serial_puts(s_msg);
            serial_puts(" at ");
            serial_hex64(fb_base);
            serial_puts("\n");
        }
    }
    (void)image_handle;

    /* Scratch buffer for the raw firmware memory map. */
    status = bs_get_memmap()(&map_size, NULL, &map_key, &desc_size, &desc_ver);
    if (status != EFI_BUFFER_TOO_SMALL || !map_size) {
        return fail("querying memory map size", status);
    }
    status = bs_alloc_pool()(MEM_LOADER_DATA, map_size + 8192, &raw_map);
    if (status != EFI_SUCCESS || !raw_map) {
        return fail("allocating memory map buffer", status);
    }

    for (int attempt = 0; attempt < 8; attempt++) {
        u64 size = map_size + 8192;
        status = bs_get_memmap()(&size, raw_map, &map_key, &desc_size, &desc_ver);
        if (status != EFI_SUCCESS) {
            return fail("getting memory map", status);
        }

        /* Convert EFI memory types to E820-style entries. */
        int count = 0;
        u64 off = 0;
        while (off + 40 <= size && desc_size >= 40) {
            const u8 *d = (const u8 *)raw_map + off;
            u32 type = *(const u32 *)d;
            u64 phys = *(const u64 *)(d + 8);
            u64 pages = *(const u64 *)(d + 24);
            u32 e820type;
            switch (type) {
            case 1: case 2: case 7: case 14: e820type = 1; break;  /* loader + conventional + persistent */
            case 9: e820type = 3; break;                             /* ACPI reclaim */
            case 10: e820type = 4; break;                            /* ACPI NVS */
            default: e820type = 2; break;                            /* reserved / runtime / MMIO / BS */
            }
            append_entry(tmp_entries, &count, phys, pages * 4096ULL, e820type);
            off += desc_size;
        }

        /* Keep our own handoff pages out of the usable pool; the
         * kernel range and low 1 MiB are reserved by the kernel's
         * PMM on top of this map. */
        int n2 = carve_reserved(tmp_entries, count, bootinfo_addr,
                                bootinfo_addr + 4096, carved_entries);
        int n3 = carve_reserved(carved_entries, n2, memmap_addr,
                                memmap_addr + MEMMAP_PAGES * 4096ULL, tmp_entries);
        memcpy((void *)(uintptr_t)memmap_addr, tmp_entries,
               (size_t)n3 * sizeof(e820_entry_t));
        bi->memmap_count = (u32)n3;

        status = bs_exit_bs()(image_handle, map_key);
        if (status == EFI_SUCCESS) break;
        if (attempt == 7) {
            return fail("ExitBootServices", status);
        }
        /* Map changed under us: loop re-reads it; boot services are
         * still alive after a failed ExitBootServices. */
    }

    /* Boot services are gone. The kernel (_start) switches to its
     * own stack and clears .bss; we only hand over rdi = boot info
     * with a sane 16-byte aligned stack. */
    serial_puts("uefi: exiting boot services, jumping to kernel\n");
    {
        u64 entry = KERNEL_PHYS;
        u64 sp = bi->stack_top & ~15ULL;
        __asm__ volatile(
            "cli\n"
            "mov %0, %%rsp\n"
            "xor %%rbp, %%rbp\n"
            "mov %1, %%rdi\n"
            "jmp *%2\n"
            :
            : "r"(sp), "r"((u64)(uintptr_t)bi), "r"(entry)
            : "memory");
    }
    return 1;   /* unreachable */
}
