#pragma once

#include "types.h"

/* Polled Intel 82801AA AC97 audio driver (PCI 8086:2415, class
 * 0x040100). BAR0 is the Native Audio Mixer (codec registers), BAR1
 * the Native Audio Bus Master (buffer descriptor lists). Playback is
 * fully polled: a tone is rendered into a DMA buffer, handed to the
 * PCM-out stream through one or more buffer descriptors, and the
 * driver waits for the BCIS/DCH status bits. When no AC97 device is
 * present ac97_available() stays 0 and callers fall back to the PC
 * speaker. */

#define AC97_RATE_HZ 48000u

void ac97_init(void);
int  ac97_available(void);

/* Render and play a sine tone. Returns 0 on success, -1 when there
 * is no device, -2 on allocation/timeout failure. */
int  ac97_play_tone(u32 hz, u32 ms);

/* LCD-style one-line status for the shell `sound` command. */
void ac97_print_status(void);
