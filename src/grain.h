/* grain.h - stills film grain for NOVA via the firmware's own Rough-Monochrome grain stage (pass eveGRAIN).
 * Stills (JPEG, also RAW+JPEG's JPEG) only. Video / live view: not possible with this stage (see map/grain-stage.md).
 * RAM-only code patches, original bytes verified, fully reversible. Call from the NOVA task (not from an IRQ). */
#pragma once
#include "plat.h"

enum { GRAIN_OFF = 0, GRAIN_LOW = 1, GRAIN_STD = 2, GRAIN_HIGH = 3 };
enum { GRAIN_SIZE_NATIVE = 0, GRAIN_SIZE_FINE = 1, GRAIN_SIZE_COARSE = 2 };   /* size: EXPERIMENTAL (GUESS) */

/* strength: GRAIN_OFF/LOW/STD/HIGH; size: GRAIN_SIZE_*.  Returns 0 ok, <0 = firmware bytes not as expected (nothing changed). */
int  grain_set(int strength, int size);
void grain_off(void);                 /* removes every patch, restores original bytes */
/* bit0..1 strength, bit4..5 size, bit8 request hooks installed, bit9 size patch installed, bit31 = mismatch seen */
u32  grain_state(void);
