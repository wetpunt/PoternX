#pragma once

#include "types.h"

/* Minimal SMP bring-up: the BSP parses the MADT, initialises its
 * LAPIC and starts each application processor through an INIT/SIPI
 * trampoline in low memory.  APs land in smp_ap_entry(), adopt the
 * kernel GDT/IDT, enable their LAPIC (spurious vector only) and park
 * in a HLT loop that services diagnostic IPIs.  Scheduling and the
 * drivers stay on the BSP for now (one big kernel lock, implicitly);
 * this layer proves every CPU is online, initialised and reachable. */

#define SMP_MAX_CPUS 16

void smp_init(void);
int smp_cpu_count(void);            /* MADT-enabled CPUs known (capped) */
int smp_online_count(void);
int smp_probe(void);                /* IPI round-trip to every AP */
void smp_print_info(void);

/* Per-slot snapshot for the shell: returns 0 when the slot is empty. */
int smp_slot(int idx, u32 *apic_id, int *online, u64 *ipi_count);

/* 64-bit landing pad called from the trampoline (never returns). */
void smp_ap_entry(u32 apic_id);

/* ISR side of the diagnostic IPI (called from isr_dispatch). */
void smp_handle_ipi(void);
