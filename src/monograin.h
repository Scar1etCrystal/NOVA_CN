/* monograin: L.Monochrome D photo style and a "Grain Effect" for NOVA (GX80 firmware v1.2).
 * Pass eveMONO, 19 Nov 2026. Evidence and status tags: map/lmono-d-grain.md.
 * Freestanding: uses only plat.h (p_peek / p_poke) and pstyle.h. No libc, no float, no division, aligned access only. */
#pragma once
#include "plat.h"

/* ---------------- L.Monochrome D ----------------
 * Built on the firmware's own L.Monochrome style (style 4, descriptor rows 0x29..0x2c): the tone records of those rows
 * are replaced by the L.Mono D records (same segment widths as the ROM records, literal bytes). The firmware keeps doing
 * everything else for style 4: chroma removal, Filter Effect (Yellow/Orange/Red/Green) and Color Tone through its 3D-LUT
 * toning modes 0x17..0x4d, sharpness/NR. So the user selects "L.Monochrome" in the camera's Photo Style menu and gets
 * L.Mono D, with the native filter options. Do not run a NOVA 3D LUT at the same time (it replaces the mono LUT). */
int  mg_lmonod_install(void);          /* 0 ok, <0 pstyle error. Calls pstyle_refresh(). Run from NOVA's task. */
void mg_lmonod_remove(void);           /* exact ROM restore of rows 0x29..0x2c + refresh */
int  mg_lmonod_active(void);
const u8 *mg_lmonod_record(int row);   /* slot-A record for row 0x29..0x2c (for mklooks / display), 0 if out of range */

/* ---------------- monochrome on any style (optional) ----------------
 * Forces the firmware's ROM mono LUT in a register image: mode = 0x17 + 11*filter + tone,
 * filter 0 none, 1 yellow, 2 orange, 3 red, 4 green; tone 0..10 (5 = neutral, 0 warm/sepia, 10 cool).
 * Call from the push hook (feat_ip_edit). The writer reloads the ROM nodes when the mode changes. */
void mg_mono_lut(u8 *img, int filter, int tone);

/* ---------------- Grain Effect ----------------
 * There is no grain/noise generator in the image-processing register image (see the map). The grain is the sensor's
 * own luminance noise, revealed: minimum noise reduction + strong detail (sharpness) gain, written per frame into the
 * register image by the push hook. Works for live view, video (type 0 images) and stills (type != 0).
 * Strength follows ISO (real noise): at ISO 200 it is subtle, from ISO 800 clearly visible. */
enum { MG_GRAIN_OFF = 0, MG_GRAIN_LOW, MG_GRAIN_STD, MG_GRAIN_HIGH };
#ifndef MG_NR_BEYOND_MENU
#define MG_NR_BEYOND_MENU 0   /* 1 = High also writes NR index 0 (below the menu's -5; untested on hardware) */
#endif
void mg_grain_edit(u8 *img, u32 type, int strength);   /* call from feat_ip_edit for every image; idempotent */

/* register-image offsets used (unit selection words are never touched) */
#define MG_IMG_SHARP    0x99au   /* 4 x u16 detail gains (8-bit fields), 128 = sharpness 0; menu -5..+5 = 52..228 */
#define MG_IMG_NR       0x85cu   /* u16 NR level index, menu -5..+5 = 1..10,12 (11 unused) */
#define MG_IMG_NR_POST  0x1462u  /* u8 copy of the NR index for the post stage (section 0x1448, low byte only) */
#define MG_IMG_LUT      0x14e4u  /* 3D LUT section: +4 flags, +6 u16, +8 mode */
