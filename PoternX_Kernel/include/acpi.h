#pragma once

/* Minimal ACPI: locate the FADT via RSDP->RSDT/XSDT and cache the PM1
 * control blocks, the \_S5 sleep types and the FADT reset register, so
 * poweroff can do a real S5 transition on hardware (not just the QEMU
 * isa-debug-exit port) and reboot can use the firmware reset register. */

void acpi_init(void);
int acpi_available(void);

/* Issue the S5 shutdown sequence. Returns 1 when an ACPI transition was
 * issued, 0 when no usable tables were found (legacy ports attempted). */
int acpi_shutdown(void);

/* Issue the FADT reset register write when present. Returns 1 when the
 * reset was issued, 0 when unsupported. */
int acpi_reboot(void);
