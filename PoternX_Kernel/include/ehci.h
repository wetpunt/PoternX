#pragma once

#include "types.h"

/* Polled EHCI (USB 2.0 high-speed) host controller plus a USB Mass
 * Storage (BOT) block device: the high-speed counterpart of usb.c.
 * Found by PCI class 0x0C0320 (e.g. QEMU's usb-ehci). One static
 * async schedule (head QH -> control -> bulk-out -> bulk-in) serves
 * synchronous transfers: prime a QH overlay with qTDs, ring the IAAD
 * doorbell, poll the overlay token. Only high-speed devices are
 * claimed; full/low-speed ports stay with the companion UHCI driver.
 * userfs prefers EHCI over UHCI in its snapshot-disk dispatch. */

void ehci_init(void);
int  ehci_available(void);          /* mass-storage device ready */
int  ehci_read_sectors(u32 lba, u16 count, void *buf);
int  ehci_write_sectors(u32 lba, u16 count, const void *buf);

/* One-line status for the shell `usb` command. */
void ehci_print_status(void);
