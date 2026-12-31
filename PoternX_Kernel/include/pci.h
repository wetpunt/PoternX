#pragma once

#include "types.h"

/* Minimal PCI configuration-space access over the legacy 0xCF8/0xCFC pair.
 * Enough to locate a device and read its BARs; firmware has already
 * assigned the addresses by the time the kernel runs. */

typedef struct {
    u8 bus, dev, func;
} pci_dev_t;

int  pci_find(u16 vendor, u16 device, pci_dev_t *out);
/* Find by 24-bit class code (base<<16 | sub<<8 | prog-if), e.g. 0x010601
 * for a SATA AHCI controller. */
int  pci_find_class(u32 class24, pci_dev_t *out);

u8   pci_cfg_read8(const pci_dev_t *d, u8 off);
u16  pci_cfg_read16(const pci_dev_t *d, u8 off);
u32  pci_cfg_read32(const pci_dev_t *d, u8 off);
void pci_cfg_write16(const pci_dev_t *d, u8 off, u16 value);

u64  pci_bar(const pci_dev_t *d, int bar);
void pci_enable(const pci_dev_t *d);
