#pragma once

#include "types.h"

/* Minimal polling virtio-net driver (modern virtio 1.0 PCI). */
int  vnet_init(void);
void vnet_shutdown(void);
int  vnet_active(void);

const char *vnet_name(void);
const char *vnet_pci_id(void);
u32  vnet_queue_size(void);
u64  vnet_host_features(void);
const u8 *vnet_mac(void);
int  vnet_link_up(void);

/* Move one completed RX descriptor into the software queue.
 * Returns 1 when a frame was queued, 0 when nothing arrived. */
int  vnet_poll(void);

/* Number of complete frames waiting in the software RX queue. */
int  vnet_pending(void);

/* Inspect one queued frame without removing it.  Index 0 is the oldest.
 * Returns its length or -1 when the index is out of range. */
int  vnet_peek(u32 index, void *buf, u32 cap);

/* Pop one Ethernet frame (without the 10-byte virtio-net header).
 * Returns its length or -1 when the software queue is empty. */
int  vnet_recv(void *buf, u32 cap);

/* Prepend a zeroed virtio-net header and transmit one Ethernet frame.
 * Returns len on success, -1 on failure/timeout. */
int  vnet_send(const void *frame, u32 len);

u32  vnet_rx_packets(void);
u32  vnet_tx_packets(void);
u32  vnet_rx_bytes(void);
u32  vnet_tx_bytes(void);
