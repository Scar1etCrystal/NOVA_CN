/* g9_ae.h -- features 1+2 (nightG9F-AE): Min. Shutter Speed for Auto ISO, Auto-ISO limits photo/video.
 * GX80 v1.2 only. Mechanism: Auto-ISO program-line table 0x467358 {Tv_thr, Sv_lo, Sv_hi} consumed by 0x12f9c2,
 * focal-length offset read at 0x12f9f2, movie Auto-ISO ceiling constant movw r8,#0x500 at 0x145876.
 * Exposure Offset Adjust: hook on the EC-application routine 0x130904(out, s16 *bv, ec_idx, cfg) -- bias of the
 * metered Bv per metering mode (out+0: 0 spot, 1 centre, 2 multi), before the firmware applies the user EC.
 * See sections/feature1.md, feature2.md.
 * For separate photo/video ceilings set the native "ISO Limit Set" to OFF: when it is set, the firmware
 * (0x14633a) overrides both ceilings with it. */
#pragma once
#include "plat.h"

typedef struct {
    u8  minss_photo;   /* 0 = AUTO (firmware: 1/60, 1/f above 60 mm); 1..43 = 1/16000 .. 1 s in 1/3 EV:
                          Tv = 3584 - 85.33*(n-1) APEX*256 (1 = 1/16000, 19 = 1/250, 22 = 1/125, 43 = 1 s) */
    u8  minss_flash;   /* 0/1: also apply to the flash tables (0x467368, 0x4673bc) */
    u16 iso_lo_photo;  /* 0 = native (200); else ISO 100..3200 (rounded to 1/3 EV) */
    u16 iso_hi_photo;  /* 0 = native (3200); else ISO 200..25600 */
    u16 iso_lo_video;  /* reserved: not supported (movie floor not located) -- must be 0 */
    u16 iso_hi_video;  /* 0 = native (3200); else ISO 200..25600 (LIKELY movie Auto-ISO, see feature2.md) */
    signed char expo_ofs[3];   /* Exposure Offset Adjust, 1/6 EV steps, -6..+6 (+ = brighter): [0] multi, [1] centre, [2] spot */
} g9_ae_cfg;

int  g9_ae_init(void);                    /* 0 = originals verified */
int  g9_ae_apply(const g9_ae_cfg *c);     /* (re)install; all-zero cfg == remove */
void g9_ae_remove(void);                  /* exact restore, idempotent */
i16  g9_ae_minss_tv(u8 n);                /* helper for the menu: Tv APEX*256 of list index n (0 -> 0x600) */
