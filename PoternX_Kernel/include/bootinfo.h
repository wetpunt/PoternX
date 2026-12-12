#pragma once

#include "types.h"

#define POT_BOOT_MAGIC   0x31544F50u   /* 'POT1' */
#define POT_BOOT_VERSION 2u
/* boot_drive sentinel when the UEFI loader hands off (BIOS passes DL). */
#define POT_BOOT_DRIVE_UEFI 0x49464555u   /* 'UEFI' */

typedef struct {
    u32 magic;
    u32 version;
    u32 memmap_addr;
    u32 memmap_count;
    u32 memmap_entry_size;
    u32 boot_drive;
    u64 kernel_phys;
    u64 kernel_size;
    u64 kernel_entry;
    u64 stack_top;
    u64 vga_base;
    u32 vga_width;
    u32 vga_height;
    u64 rsdp;

    /* v2: linear framebuffer text console */
    u64 fb_addr;            /* physical == virtual (identity mapped) */
    u32 fb_width;
    u32 fb_height;
    u32 fb_pitch;           /* bytes per scan line */
    u32 fb_bpp;
    u32 fb_red_pos;
    u32 fb_red_size;
    u32 fb_green_pos;
    u32 fb_green_size;
    u32 fb_blue_pos;
    u32 fb_blue_size;
    u32 fb_available;
    u32 font_addr;          /* 8x16 glyphs for chars 32..127 */
    u32 font_width;
    u32 font_height;
    u32 text_mode;          /* 1 = bootloader kept VGA text mode */
} PACKED pot_bootinfo_t;

typedef struct {
    u64 base;
    u64 length;
    u32 type;
    u32 acpi;
} PACKED e820_entry_t;

#define E820_USABLE 1u

extern pot_bootinfo_t *g_bootinfo;
