#pragma once

#include "types.h"

/* Polled xHCI (USB 3.x) host controller: the third host-controller
 * driver alongside UHCI (usb.c) and EHCI (ehci.c). Found by PCI
 * class 0x0C0330 (e.g. QEMU's qemu-xhci). Transfers are synchronous
 * from the driver's point of view: commands/transfers are enqueued
 * on TRB rings, the doorbell is rung, and completion events are
 * harvested by polling the event ring (interrupts stay disabled,
 * like the other polling drivers). HID report-protocol tablets and
 * boot-protocol keyboards (SET_PROTOCOL) feed the same shared
 * keyboard/pointer queues as the UHCI/EHCI devices, and one
 * mass-storage device is driven over bulk endpoints with BOT. */

void xhci_init(void);

/* Harvest completed interrupt reports into the shared queues
 * (mirrors usb_hid_poll / ehci_hid_poll). */
int xhci_hid_poll(void);

int xhci_available(void);               /* mass-storage device ready */
int xhci_read_sectors(u32 lba, u16 count, void *buf);
int xhci_write_sectors(u32 lba, u16 count, const void *buf);

/* One-line-per-device status for the shell `usb` command. */
void xhci_print_status(void);
