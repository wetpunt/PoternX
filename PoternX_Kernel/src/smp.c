#include "smp.h"
#include "acpi.h"
#include "console.h"
#include "cpu.h"
#include "gdt.h"
#include "idt.h"
#include "io.h"
#include "pit.h"
#include "string.h"
#include "smp_tramp.h"

/* Local APIC registers (MMIO, accessed through the identity map). */
#define LAPIC_ID       0x20u
#define LAPIC_EOI      0xB0u
#define LAPIC_SPURIOUS 0xF0u
#define LAPIC_ESR      0x280u
#define LAPIC_ICR_LO   0x300u
#define LAPIC_ICR_HI   0x310u

#define APIC_SPURIOUS_ENABLE 0x100u
#define APIC_SPURIOUS_VECTOR 0xFFu
#define MSR_APIC_BASE        0x1Bu
#define APIC_TRAMPOLINE_ADDR 0x8000u
#define AP_STACK_SIZE        16384u

/* Trampoline patch magics (see PoternX_Kernel/smp_tramp.asm). */
#define MAGIC_STACK 0x5354414Bu
#define MAGIC_CR3   0x43524333u
#define MAGIC_CR3B  0x43524334u
#define MAGIC_APIC  0x41504943u
#define MAGIC_GDTB  0x47445442u     /* GDT start, restored to 0 */
#define MAGIC_GDTBASE 0x47445054u
#define MAGIC_ENTRY 0xE57E00000000A917ULL

typedef struct {
    u8 apic_id;
    volatile int online;
    volatile u64 ipi_count;
    u64 stack_top;
} PACKED smp_cpu_t;

static smp_cpu_t cpus[SMP_MAX_CPUS];
static int cpu_slots;               /* filled slots incl. BSP */
static int cpu_total;               /* MADT-enabled CPUs (capped) */
static volatile u32 *lapic_mmio;
static u8 ap_stacks[SMP_MAX_CPUS][AP_STACK_SIZE] __attribute__((aligned(16)));

/* AP startup page tables, valid under both interpretations the CPU
 * walks through: PAE (3-level, CR3 page = PDP) between CR0.PG and the
 * far jump, then long mode (4-level, CR3 page = PML4) after it.  The
 * same four pages serve both: A[0]->B, B[0]->C, and C holds 4 KiB
 * entries for PAE (C[i] = phys i*4 KiB) with C[0] additionally a
 * 2 MiB PS entry for long mode.  The AP switches to the BSP CR3 in
 * the 64-bit trampoline stub before calling smp_ap_entry. */
static u64 ap_pt[4][512] __attribute__((aligned(4096)));
static u64 bsp_cr3_for_ap;

static void build_ap_tables(void)
{
    memset(ap_pt, 0, sizeof(ap_pt));
    u64 *a = ap_pt[0], *b = ap_pt[1], *c = ap_pt[2];
    a[0] = (u64)(uintptr_t)&ap_pt[1][0] | 0x03;
    b[0] = (u64)(uintptr_t)&ap_pt[2][0] | 0x03;
    c[0] = 0x83;                                /* 2 MiB page at phys 0 */
    for (int i = 1; i < 512; i++) {
        c[i] = ((u64)i << 12) | 0x03;
    }
    bsp_cr3_for_ap = read_cr3();
}

static u32 lapic_read(u32 off)
{
    return *(volatile u32 *)((u8 *)lapic_mmio + off);
}

static void lapic_write(u32 off, u32 value)
{
    *(volatile u32 *)((u8 *)lapic_mmio + off) = value;
}

static u32 lapic_id(void)
{
    return lapic_read(LAPIC_ID) >> 24;
}

static smp_cpu_t *find_slot(u32 apic_id)
{
    for (int i = 0; i < cpu_slots; i++) {
        if (cpus[i].apic_id == (u8)apic_id) return &cpus[i];
    }
    return 0;
}

static int lapic_init_here(int is_bsp)
{
    if (!cpu_has_feature(9)) return 0;      /* CPUID.1:EDX APIC */

    u64 base = rdmsr(MSR_APIC_BASE);
    base |= 1ULL << 11;                     /* APIC global enable */
    if (is_bsp) base |= 1ULL << 8;          /* BSP */
    wrmsr(MSR_APIC_BASE, base);

    lapic_write(LAPIC_SPURIOUS, APIC_SPURIOUS_ENABLE | APIC_SPURIOUS_VECTOR);
    lapic_write(LAPIC_ESR, 0);              /* clear ESR (self-write) */
    (void)lapic_read(LAPIC_ESR);
    lapic_write(LAPIC_EOI, 0);
    return 1;
}

static void ipi_wait_idle(void)
{
    u64 deadline = pit_ticks() + 100;       /* ~1 s at 100 Hz */
    while ((lapic_read(LAPIC_ICR_LO) & (1u << 12)) && pit_ticks() < deadline) {
        cpu_relax();
    }
}

static void send_ipi(u32 apic_id, u32 icr_lo)
{
    lapic_write(LAPIC_ICR_HI, apic_id << 24);
    lapic_write(LAPIC_ICR_LO, icr_lo);
    ipi_wait_idle();
}

/* --- trampoline patching --------------------------------------------- */

static int patch32_all(u8 *base, u32 size, u32 magic, u32 value)
{
    int hits = 0;
    for (u32 i = 0; i + 4 <= size; i += 1) {
        if (*(u32 *)(base + i) == magic) {
            *(u32 *)(base + i) = value;
            hits++;
            i += 3;
        }
    }
    return hits;
}

static int scan32(u8 *base, u32 size, u32 magic)
{
    for (u32 i = 0; i + 4 <= size; i += 1) {
        if (*(u32 *)(base + i) == magic) return (int)i;
    }
    return -1;
}

static int patch64_all(u8 *base, u32 size, u64 magic, u64 value)
{
    int hits = 0;
    for (u32 i = 0; i + 8 <= size; i += 1) {
        if (*(u64 *)(base + i) == magic) {
            *(u64 *)(base + i) = value;
            hits++;
            i += 7;
        }
    }
    return hits;
}

/* --- AP entry --------------------------------------------------------- */

void smp_ap_entry(u32 apic_id)
{
    irq_disable();
    gdt_apply(0);               /* APs share the kernel GDT but must not
                                   LTR the BSP's (already busy) TSS */
    idt_apply();

    if (!lapic_init_here(0)) {
        for (;;) halt();
    }

    smp_cpu_t *slot = find_slot(apic_id);
    if (slot) slot->online = 1;

    irq_enable();
    for (;;) halt();
}

void smp_handle_ipi(void)
{
    u32 id = lapic_id();
    smp_cpu_t *slot = find_slot(id);
    if (slot) slot->ipi_count++;
    lapic_write(LAPIC_EOI, 0);
}

/* --- BSP side --------------------------------------------------------- */

static int start_ap(smp_cpu_t *slot)
{
    u8 *tramp = (void *)(uintptr_t)APIC_TRAMPOLINE_ADDR;

    if (SMP_TRAMPOLINE_BIN_SIZE > 0x7000u) return 0;
    memcpy(tramp, smp_trampoline_bin, SMP_TRAMPOLINE_BIN_SIZE);

    int gdt_off = scan32(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_GDTB);
    int gdtbase_off = scan32(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_GDTBASE);
    if (gdt_off < 0 || gdtbase_off < 0) return 0;
    *(u32 *)(tramp + gdt_off) = 0;          /* restore null descriptor */
    *(u32 *)(tramp + gdtbase_off) = APIC_TRAMPOLINE_ADDR + gdt_off;

    if (!patch32_all(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_STACK,
                     (u32)slot->stack_top)) return 0;
    if (!patch32_all(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_CR3,
                     (u32)(uintptr_t)&ap_pt[0][0])) return 0;
    if (!patch32_all(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_CR3B,
                     (u32)bsp_cr3_for_ap)) return 0;
    if (!patch32_all(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_APIC,
                     slot->apic_id)) return 0;
    if (!patch64_all(tramp, SMP_TRAMPOLINE_BIN_SIZE, MAGIC_ENTRY,
                     (u64)(uintptr_t)smp_ap_entry)) return 0;

    slot->online = 0;
    u64 deadline = pit_ticks() + 100;

    send_ipi(slot->apic_id, 0x4500u);       /* INIT, assert, edge */
    pit_sleep_ms(10);
    send_ipi(slot->apic_id, 0x600u | 0x08u); /* SIPI, vector 8 (0x8000) */
    pit_sleep_ms(2);
    if (!slot->online) {
        send_ipi(slot->apic_id, 0x600u | 0x08u);
    }

    while (!slot->online && pit_ticks() < deadline) {
        cpu_relax();
    }
    return slot->online ? 1 : 0;
}

int smp_probe(void)
{
    int ok = 1;
    for (int i = 1; i < cpu_slots; i++) {
        if (!cpus[i].online) {
            ok = 0;
            continue;
        }
        u64 before = cpus[i].ipi_count;
        send_ipi(cpus[i].apic_id, 0x4000u | SMP_IPI_VECTOR);
        u64 deadline = pit_ticks() + 50;
        while (cpus[i].ipi_count == before && pit_ticks() < deadline) {
            cpu_relax();
        }
        if (cpus[i].ipi_count == before) ok = 0;
    }
    return ok;
}

void smp_init(void)
{
    memset(cpus, 0, sizeof(cpus));
    lapic_mmio = (volatile u32 *)(uintptr_t)acpi_lapic_addr();

    acpi_cpu_entry_t entries[64];
    int found = acpi_madt_cpus(entries, 64);
    int enabled = 0;
    for (int i = 0; i < found; i++) {
        if (entries[i].flags & 1u) enabled++;
    }
    cpu_total = enabled;
    if (cpu_total > SMP_MAX_CPUS) cpu_total = SMP_MAX_CPUS;

    if (!lapic_init_here(1)) {
        kputs("smp: no local APIC, running uniprocessor\n");
        cpu_slots = 1;
        cpus[0].apic_id = 0;
        cpus[0].online = 1;
        return;
    }

    u32 bsp_id = lapic_id();
    cpus[0].apic_id = (u8)bsp_id;
    cpus[0].online = 1;
    cpu_slots = 1;

    if (!enabled) {
        cpu_total = 1;
        kprintf("smp: 1 CPU online (APIC %u, BSP), no MADT APs\n", bsp_id);
        return;
    }

    for (int i = 0; i < found && cpu_slots < SMP_MAX_CPUS; i++) {
        if (!(entries[i].flags & 1u)) continue;
        if (entries[i].apic_id == (u8)bsp_id) continue;
        if (find_slot(entries[i].apic_id)) continue;
        smp_cpu_t *slot = &cpus[cpu_slots++];
        slot->apic_id = entries[i].apic_id;
        slot->stack_top = (u64)(uintptr_t)(ap_stacks[cpu_slots - 1] + AP_STACK_SIZE);
    }

    build_ap_tables();

    int started = 0;
    for (int i = 1; i < cpu_slots; i++) {
        if (start_ap(&cpus[i])) started++;
    }

    int probe_ok = smp_probe();
    kprintf("smp: %d CPU(s) online (%d AP(s) started, BSP APIC %u)%s\n",
            smp_online_count(), started, bsp_id,
            probe_ok ? ", IPI probe ok" : ", IPI probe FAILED");
}

int smp_cpu_count(void) { return cpu_total; }

int smp_online_count(void)
{
    int n = 0;
    for (int i = 0; i < cpu_slots; i++) {
        if (cpus[i].online) n++;
    }
    return n;
}

int smp_slot(int idx, u32 *apic_id, int *online, u64 *ipi_count)
{
    if (idx < 0 || idx >= cpu_slots) return 0;
    if (apic_id) *apic_id = cpus[idx].apic_id;
    if (online) *online = cpus[idx].online;
    if (ipi_count) *ipi_count = cpus[idx].ipi_count;
    return 1;
}

void smp_print_info(void)
{
    int probe_ok = cpu_slots > 1 ? smp_probe() : 1;
    kprintf("smp: %d CPU(s) known, %d online%s\n",
            cpu_total, smp_online_count(),
            probe_ok ? ", IPI probe ok" : ", IPI probe FAILED");
    for (int i = 0; i < cpu_slots; i++) {
        kprintf("  cpu%u: APIC %u, %s, %llu IPI(s)\n", i, cpus[i].apic_id,
                cpus[i].online ? "online" : "offline", cpus[i].ipi_count);
    }
}
