#pragma once

#include "types.h"

/* Minimal ACPI: locate the FADT via RSDP->RSDT/XSDT and cache the PM1
 * control blocks, the \_S5 sleep types and the FADT reset register, so
 * poweroff can do a real S5 transition on hardware (not just the QEMU
 * isa-debug-exit port) and reboot can use the firmware reset register. */

void acpi_init(void);
int acpi_available(void);

/* MADT (APIC) inventory, filled by acpi_init.  One entry per LAPIC
 * record (MADT type 0); flags bit 0 means the processor is enabled. */
typedef struct {
    u8 apic_id;
    u32 flags;
} acpi_cpu_entry_t;

int acpi_madt_cpus(acpi_cpu_entry_t *out, int max);
u64 acpi_lapic_addr(void);          /* 0xFEE00000 when no MADT says otherwise */

/* Issue the S5 shutdown sequence. Returns 1 when an ACPI transition was
 * issued, 0 when no usable tables were found (legacy ports attempted). */
int acpi_shutdown(void);

/* Issue the FADT reset register write when present. Returns 1 when the
 * reset was issued, 0 when unsupported. */
int acpi_reboot(void);
