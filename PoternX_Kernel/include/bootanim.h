#pragma once

#include "types.h"

/* Boot splash ("bootanim"): black screen, the PoternX logo in the
 * centre and a white loading indicator below it, in the style of
 * the Material Design 3 expressive loading indicator (drawn from
 * the published spec with our own code; Material Design 3 is by
 * Google, Apache-2.0 licensed, and this project is not affiliated
 * with or endorsed by Google).
 *
 * Animation runs only on the virtio-gpu backend (gfx_backend()
 * == 2), like every other animation in the system; on VBE/GOP and
 * VGA text the boot log goes straight to the console as before.
 * While the splash is up, console output is redirected to the
 * serial port only, so the boot log is still recorded (and the
 * regression harness still sees it) without drawing over the
 * splash; bootanim_end() restores the console and clears. */

void bootanim_begin(void);
void bootanim_tick(void);
void bootanim_end(void);
