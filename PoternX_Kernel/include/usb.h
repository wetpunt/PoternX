#pragma once

#include "types.h"

/* Polled UHCI (USB 1.1) host-controller driver plus a USB Mass
 * Storage (BOT) block device. The controller is found by PCI class
 * 0x0C0300 (e.g. QEMU's piix3-usb-uhci), the first attached device
 * is enumerated (port reset, SET_ADDRESS, descriptors, SET_CONFIG),
 * and a bulk-only transport endpoint pair then serves sector
 * read/write, mirroring the AHCI/NVMe helper API. userfs uses it as
 * a fallback below AHCI/NVMe when no other snapshot disk answers.
 * All transfers are synchronous/polling: one QH is driven through
 * the frame list and each TD chain is waited to completion. */

void usb_init(void);
int  usb_available(void);          /* mass-storage device ready */
int  usb_read_sectors(u32 lba, u16 count, void *buf);
int  usb_write_sectors(u32 lba, u16 count, const void *buf);

/* Poll the HID devices (if enumerated): consumes a completed
 * interrupt-IN pointer report, re-arms its TD, and feeds the
 * position/buttons/wheel into the mouse state; likewise consumes
 * boot-keyboard reports into the shared keyboard queue (see
 * keyboard_usb_report). Returns 1 when a new report was consumed. */
int usb_hid_poll(void);

/* One-line status for the shell `usb` command. */
void usb_print_status(void);
