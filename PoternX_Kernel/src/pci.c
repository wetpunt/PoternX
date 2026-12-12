#include "pci.h"
#include "io.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static u32 pci_addr(const pci_dev_t *d, u8 off)
{
    return 0x80000000u
         | ((u32)d->bus << 16)
         | ((u32)d->dev << 11)
         | ((u32)d->func << 8)
         | (u32)(off & 0xFC);
}

u8 pci_cfg_read8(const pci_dev_t *d, u8 off)
{
    u32 v = pci_cfg_read32(d, (u8)(off & 0xFC));
    return (u8)(v >> ((off & 3) * 8));
}

u16 pci_cfg_read16(const pci_dev_t *d, u8 off)
{
    u32 v = pci_cfg_read32(d, (u8)(off & 0xFC));
    return (u16)(v >> ((off & 2) * 8));
}

u32 pci_cfg_read32(const pci_dev_t *d, u8 off)
{
    outl(PCI_CONFIG_ADDR, pci_addr(d, off));
    return inl(PCI_CONFIG_DATA);
}

void pci_cfg_write16(const pci_dev_t *d, u8 off, u16 value)
{
    u32 v = pci_cfg_read32(d, (u8)(off & 0xFC));
    u32 shift = (off & 2) * 8;

    v &= ~(0xFFFFu << shift);
    v |= (u32)value << shift;
    outl(PCI_CONFIG_ADDR, pci_addr(d, off));
    outl(PCI_CONFIG_DATA, v);
}

static int pci_scan_bus(u8 bus, u16 vendor, u16 device, pci_dev_t *out)
{
    for (u8 dev = 0; dev < 32; dev++) {
        for (u8 func = 0; func < 8; func++) {
            pci_dev_t d;

            d.bus = bus;
            d.dev = dev;
            d.func = func;
            if (pci_cfg_read16(&d, 0x00) != vendor) {
                continue;
            }
            if (pci_cfg_read16(&d, 0x02) == device) {
                *out = d;
                return 1;
            }
        }
    }
    return 0;
}

int pci_find(u16 vendor, u16 device, pci_dev_t *out)
{
    /* Most of the interesting devices (including virtio-gpu in QEMU's
     * PC machine) sit on bus 0, so try that first before walking buses. */
    if (pci_scan_bus(0, vendor, device, out)) {
        return 1;
    }
    for (u16 bus = 1; bus < 256; bus++) {
        if (pci_scan_bus((u8)bus, vendor, device, out)) {
            return 1;
        }
    }
    return 0;
}

static int pci_scan_class_bus(u8 bus, u32 class24, pci_dev_t *out)
{
    for (u8 dev = 0; dev < 32; dev++) {
        for (u8 func = 0; func < 8; func++) {
            pci_dev_t d;

            d.bus = bus;
            d.dev = dev;
            d.func = func;
            if (pci_cfg_read16(&d, 0x00) == 0xFFFF) continue;
            if ((pci_cfg_read32(&d, 0x08) >> 8) == class24) {
                *out = d;
                return 1;
            }
        }
    }
    return 0;
}

int pci_find_class(u32 class24, pci_dev_t *out)
{
    if (pci_scan_class_bus(0, class24, out)) {
        return 1;
    }
    for (u16 bus = 1; bus < 256; bus++) {
        if (pci_scan_class_bus((u8)bus, class24, out)) {
            return 1;
        }
    }
    return 0;
}

u64 pci_bar(const pci_dev_t *d, int bar)
{
    u8 off;
    u32 v;
    u64 addr;

    if (bar < 0 || bar > 5) {
        return 0;
    }
    off = (u8)(0x10 + bar * 4);
    v = pci_cfg_read32(d, off);
    if (v & 1u) {
        return (u64)(v & 0xFFFCu);          /* I/O space */
    }
    addr = (u64)(v & 0xFFFFFFF0u);
    if (((v >> 1) & 3u) == 2u && bar < 5) {
        addr |= (u64)pci_cfg_read32(d, (u8)(off + 4)) << 32;
    }
    return addr;
}

void pci_enable(const pci_dev_t *d)
{
    u16 cmd = pci_cfg_read16(d, 0x04);

    cmd |= 0x0007;                          /* I/O, memory, bus master */
    pci_cfg_write16(d, 0x04, cmd);
}
