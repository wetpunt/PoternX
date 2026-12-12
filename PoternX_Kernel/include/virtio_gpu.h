#pragma once

#include "types.h"

/*
 * virtio-gpu 2D display backend (QEMU: -device virtio-vga / virtio-gpu-pci).
 *
 * The desktop and the text console are rendered by gfx.c/ui.c into a linear
 * guest surface, which is registered as a virtio-gpu resource and used as
 * the scanout.  Every repaint is pushed to the host with
 * TRANSFER_TO_HOST_2D + RESOURCE_FLUSH.
 *
 * This is a display transport, not a rasteriser: the CPU still draws every
 * pixel.  The surface lives in guest RAM because the 2D mode of virtio-gpu
 * has no other way to hand pixels to the host.
 *
 * The driver talks to the modern (virtio 1.0) PCI interface: QEMU 10
 * exposes virtio-gpu-pci and virtio-vga as vendor 1af4 device 0x1050 with
 * the common/notify/device capabilities and no legacy I/O BAR.
 */

/* Native panel size.  The surface is a static buffer, so this is also the
 * memory cost of the driver (1600 * 900 * 4 = 5.6 MiB of .bss). */
#define VGPU_MAX_WIDTH  1600
#define VGPU_MAX_HEIGHT 900

int  vgpu_init(void);
void vgpu_shutdown(void);
int  vgpu_active(void);

/* Recreate the 2D resource at a new size (Settings / "video WxH").
 * Returns 0 on success, -1 when virtio-gpu is not the backend or the
 * host rejected the new mode (the old surface is restored then). */
int  vgpu_set_resolution(u32 width, u32 height);

u8  *vgpu_framebuffer(void);
u32  vgpu_width(void);
u32  vgpu_height(void);
u32  vgpu_pitch(void);
u32  vgpu_bpp(void);

/* Push a rectangle of the guest surface to the host scanout. */
void vgpu_flush(i32 x, i32 y, i32 w, i32 h);

/* Diagnostics for the "video" shell command. */
const char *vgpu_name(void);
const char *vgpu_pci_id(void);
u32  vgpu_queue_size(void);
u32  vgpu_commands(void);
u32  vgpu_host_features(void);
