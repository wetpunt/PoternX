#pragma once

#include "types.h"

/* Polled EHCI (USB 2.0 high-speed) host controller plus USB Mass
 * Storage (BOT) and HID devices: the high-speed counterpart of
 * usb.c. Found by PCI class 0x0C0320 (e.g. QEMU's usb-ehci). One
 * static async schedule (head QH -> control -> bulk-out -> bulk-in)
 * serves synchronous transfers: prime a QH overlay with qTDs, ring
 * the IAAD doorbell, poll the overlay token. HID interrupt endpoints
 * are polled off a static periodic frame list (interrupt QHs chained
 * from every frame entry). Full-speed HID devices sit behind a
 * high-speed hub here (QEMU only enables high-speed root ports);
 * their QHs carry the hub address/port for split transactions.
 * userfs prefers EHCI over UHCI in its snapshot-disk dispatch. */

void ehci_init(void);
int  ehci_available(void);          /* mass-storage device ready */
int  ehci_read_sectors(u32 lba, u16 count, void *buf);
int  ehci_write_sectors(u32 lba, u16 count, const void *buf);

/* Harvest completed periodic HID reports into the shared keyboard /
 * pointer queues (mirrors usb_hid_poll). Returns reports consumed. */
int  ehci_hid_poll(void);

/* One-line status for the shell `usb` command. */
void ehci_print_status(void);
