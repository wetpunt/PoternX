#include "gdt.h"
#include "io.h"
#include "string.h"

typedef struct {
    u16 limit;
    u64 base;
} PACKED gdtr_t;

typedef struct {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 iomap_base;
} PACKED tss_t;

static u64    gdt_entries[9];
static tss_t  tss;
static gdtr_t gdtr;

static void gdt_set(int index, u32 base, u32 limit, u8 access, u8 flags)
{
    u64 desc = (u64)(limit & 0xFFFF)
             | ((u64)(base & 0xFFFFFF) << 16)
             | ((u64)access << 40)
             | ((u64)((limit >> 16) & 0x0F) << 48)
             | ((u64)(flags & 0x0F) << 52)
             | ((u64)((base >> 24) & 0xFF) << 56);
    gdt_entries[index] = desc;
}

static void tss_set(int index, u64 base, u32 limit)
{
    u64 low = (u64)(limit & 0xFFFF)
            | ((base & 0xFFFFFF) << 16)
            | ((u64)0x89 << 40)
            | ((u64)((limit >> 16) & 0x0F) << 48)
            | ((base >> 24) & 0xFF) << 56;
    gdt_entries[index] = low;
    gdt_entries[index + 1] = base >> 32;
}

void gdt_init(void)
{
    memset(gdt_entries, 0, sizeof(gdt_entries));

    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xA);   /* 0x08 kernel code, long mode */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xC);   /* 0x10 kernel data */
    gdt_set(3, 0, 0xFFFFF, 0x9A, 0xA);   /* 0x18 kernel code (same selector as PotLoader) */
    gdt_set(4, 0, 0xFFFFF, 0x92, 0xC);   /* 0x20 kernel data */
    gdt_set(5, 0, 0xFFFFF, 0xFA, 0xA);   /* 0x28 user code */
    gdt_set(6, 0, 0xFFFFF, 0xF2, 0xC);   /* 0x30 user data (CS+8 for sysret) */

    memset(&tss, 0, sizeof(tss));
    tss.rsp0 = 0x90000;
    tss.iomap_base = (u16)sizeof(tss);
    tss_set(7, (u64)(uintptr_t)&tss, (u32)sizeof(tss) - 1);

    gdtr.limit = (u16)(sizeof(gdt_entries) - 1);
    gdtr.base  = (u64)(uintptr_t)gdt_entries;

    gdt_apply(1);
}

void gdt_apply(int load_tss)
{
    __asm__ volatile("lgdt %0" : : "m"(gdtr) : "memory");
    /* Reload CS explicitly: lgdt alone leaves the old selector in
     * CS. PotLoader jumps in on 0x18 (still a code descriptor here),
     * but UEFI firmware enters on its own GDT -- often CS=0x38,
     * which is the TSS slot in this table and faults on the first
     * interrupt return. A far return onto 0x08 fixes CS for both. */
    __asm__ volatile(
        "pushq $8\n"
        "pushq $1f\n"
        "lretq\n"
        "1:\n"
        ::: "memory");
    __asm__ volatile(
        "mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n"
        "mov %%ax, %%es\n"
        "mov %%ax, %%ss\n"
        "mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n"
        : : : "ax", "memory");
    /* APs pass load_tss=0: the shared TSS descriptor is already busy
     * on the BSP, and LTR of a busy TSS raises #GP.  Ring-0 interrupts
     * on an AP never need TR (IST stacks are unset, no ring-3 here). */
    if (!load_tss) return;
    __asm__ volatile("ltr %%ax" : : "a"((u16)GDT_TSS) : "memory");
}
