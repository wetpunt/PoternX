#include "pmm.h"
#include "console.h"
#include "string.h"
#include "panic.h"

static u8  bitmap[MAX_PAGES / 8];
static u64 total_pages;
static u64 used_pages;
static u64 highest_addr;
static u64 last_alloc;
static u64 kernel_end;

static inline int page_used(u64 index)
{
    if (index >= MAX_PAGES) return 1;
    return (bitmap[index >> 3] >> (index & 7)) & 1;
}

static inline void page_mark_used(u64 index)
{
    bitmap[index >> 3] |= (u8)(1u << (index & 7));
}

static inline void page_mark_free(u64 index)
{
    bitmap[index >> 3] &= (u8)~(1u << (index & 7));
}

static void reserve_range(u64 start, u64 end)
{
    if (end < start) return;
    u64 first = start >> 12;
    u64 last  = (end + PAGE_SIZE - 1) >> 12;
    if (last <= first) return;  /* overflow check */
    if (last > total_pages) {
        last = total_pages;
    }
    for (u64 i = first; i < last; i++) {
        page_mark_used(i);
    }
}

void pmm_init(const pot_bootinfo_t *bi)
{
    memset(bitmap, 0xFF, sizeof(bitmap));
    total_pages = 0;
    used_pages = 0;
    highest_addr = 0;
    last_alloc = 0;

    const e820_entry_t *entries = (const e820_entry_t *)(uintptr_t)bi->memmap_addr;
    u64 limit = MAX_PAGES * PAGE_SIZE;

    for (u32 i = 0; i < bi->memmap_count; i++) {
        const e820_entry_t *e = &entries[i];
        if (e->type != E820_USABLE || e->length == 0) {
            continue;
        }
        u64 base = e->base;
        u64 end  = e->base + e->length;
        if (end < base) {
            continue;
        }
        if (base >= limit) {
            continue;
        }
        if (end > limit) {
            end = limit;
        }
        base = (base + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        end &= ~(PAGE_SIZE - 1);
        if (end <= base) {
            continue;
        }
        for (u64 page = base >> 12; page < (end >> 12); page++) {
            page_mark_free(page);
        }
        if (end > highest_addr) {
            highest_addr = end;
        }
    }

    if (highest_addr > limit) {
        highest_addr = limit;
    }
    total_pages = highest_addr >> 12;

    /* low 1 MiB: BIOS, PotLoader, stage2, IVT, BDA, boot info, E820 map */
    reserve_range(0, 0x100000);

    /* the kernel image, including its .bss */
    kernel_end = (bi->kernel_phys + bi->kernel_size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    reserve_range(bi->kernel_phys, kernel_end);

    /* fixed userland window: loader maps 4..6 MiB-equivalent slot at 32 MiB */
    reserve_range(0x2000000ULL, 0x2200000ULL);

    used_pages = 0;
    for (u64 i = 0; i < total_pages; i++) {
        if (page_used(i)) {
            used_pages++;
        }
    }
}

u64 pmm_alloc_page(void)
{
    if (total_pages == 0) {
        return 0;
    }
    for (u64 pass = 0; pass < 2; pass++) {
        u64 start = (pass == 0) ? last_alloc : 0;
        u64 end   = (pass == 0) ? total_pages : last_alloc;
        for (u64 i = start; i < end; i++) {
            if (!page_used(i)) {
                page_mark_used(i);
                used_pages++;
                last_alloc = i + 1;
                return i * PAGE_SIZE;
            }
        }
    }
    return 0;
}

u64 pmm_alloc_pages(u64 count)
{
    if (count == 0 || count > total_pages) {
        return 0;
    }
    /* Avoid overflow: if start > total_pages - count, start + count overflows */
    u64 run = 0;
    u64 start = 0;
    for (u64 i = 0; i < total_pages; i++) {
        if (!page_used(i)) {
            if (run == 0) {
                start = i;
            }
            run++;
            if (run == count) {
                if (start > total_pages - count) {
                    /* would overflow, skip this run */
                    run = 0;
                    continue;
                }
                for (u64 j = start; j < start + count; j++) {
                    page_mark_used(j);
                }
                used_pages += count;
                return start * PAGE_SIZE;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

/* Allocate a contiguous run whose physical base is aligned to `align`.
 * Used for per-process 2 MiB user windows that back a huge page. */
u64 pmm_alloc_pages_aligned(u64 count, u64 align)
{
    if (count == 0 || count > total_pages) {
        return 0;
    }
    if (align < PAGE_SIZE) {
        align = PAGE_SIZE;
    }
    if ((align & (align - 1)) != 0) {
        return 0;
    }
    u64 step = align >> 12;
    if (step == 0) {
        step = 1;
    }
    for (u64 base = 0; base + count <= total_pages; base += step) {
        int free_run = 1;
        for (u64 j = 0; j < count; j++) {
            if (page_used(base + j)) {
                free_run = 0;
                break;
            }
        }
        if (!free_run) {
            continue;
        }
        for (u64 j = 0; j < count; j++) {
            page_mark_used(base + j);
        }
        used_pages += count;
        return base * PAGE_SIZE;
    }
    return 0;
}

void pmm_free_page(u64 addr)
{
    if ((addr & (PAGE_SIZE - 1)) != 0 || addr < 0x100000 || addr >= MAX_PAGES * PAGE_SIZE) {
        return;
    }
    u64 index = addr >> 12;
    if (index >= total_pages) {
        return;
    }
    if (page_used(index)) {
        page_mark_free(index);
        used_pages--;
    }
}

void pmm_free_pages(u64 addr, u64 count)
{
    for (u64 i = 0; i < count; i++) {
        pmm_free_page(addr + i * PAGE_SIZE);
    }
}

u64 pmm_total_pages(void)      { return total_pages; }
u64 pmm_used_pages(void)       { return used_pages; }
u64 pmm_free_pages_count(void) { return total_pages > used_pages ? total_pages - used_pages : 0; }
u64 pmm_total_bytes(void)      { return total_pages * PAGE_SIZE; }
u64 pmm_used_bytes(void)       { return used_pages * PAGE_SIZE; }
u64 pmm_highest_address(void)  { return highest_addr; }
int pmm_page_is_used(u64 index) { return index < total_pages ? page_used(index) : 1; }
