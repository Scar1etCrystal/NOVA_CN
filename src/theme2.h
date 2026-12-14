/* Native menu theme v2 ("S9 look") for GX80 firmware v1.2 — pass dayS9, 19 Nov 2026.
 * Analysis, addresses and confidence tags: map/native-theme2.md.  Supersedes theme.c (do not run both).
 *
 * RAM-only changes, all verified against stock values before writing, journalled, reversible (theme2_restore() or
 * power-off).  Five independent parts (flags):
 *   T2_F_PALETTE  palette-0 words (program 0x6b3fa8 + live copies 0x3de4208/0x3de4a08): S9 greys/yellow, new text
 *                 colours in the unused slots 131..134, tab column 269 / help strip 271 -> black.
 *   T2_F_COLOURS  widget style table pb1 0xb24218 (menu rows, buttons): text fg of the normal / disabled states.
 *   T2_F_IMAGES   THEME2UI.BIN: S9 replacements for the menu images (index-table re-pointing, sets 2/3).
 *   T2_F_FONT     THEMEDCW.BIN + two 4-byte code patches (0x95d144 path builder, 0x93d5c4 measurer) that make the
 *                 DynaComware text engine use Noto Sans outlines for Latin strings.  Installed IN THE UI TASK via
 *                 p_ui_call (state: theme2_font_state()).
 *   T2_F_LAYOUT   menu geometry immediates (see theme2.c LAYOUT table and native-theme2.md §2).
 *   T2_F_BLACKBG  menu background: plain black instead of the brushed picture (see native-theme2.md §3.2).
 * Call theme2_apply()/theme2_restore() from NOVA's own task (file I/O), never from an interrupt.
 */
#pragma once
#include "plat.h"

#define T2_F_PALETTE  0x01u
#define T2_F_COLOURS  0x02u
#define T2_F_IMAGES   0x04u
#define T2_F_FONT     0x08u
#define T2_F_LAYOUT   0x10u
#define T2_F_BLACKBG  0x20u
#define T2_F_REFRESH  0x40u    /* queue one menu redraw (0x2bd114) after patching (only sensible while a menu is open) */
#define T2_DEFAULT    (T2_F_PALETTE | T2_F_COLOURS | T2_F_IMAGES | T2_F_FONT | T2_F_BLACKBG)
#define T2_ALL        (T2_DEFAULT | T2_F_LAYOUT)

#define T2_UI_PATH    "a:\\THEME2UI.BIN"
#define T2_DCW_PATH   "a:\\THEMEDCW.BIN"
#ifndef T2_POOL_BYTES                   /* S9: build.sh shrinks it when the S9 menu is built in (no room for both) */
#define T2_POOL_BYTES (120u * 1024u)    /* THEMEDCW 74,172 B + THEME2UI 42,356 B = 116,528 B (+16-byte alignment): was 160 KiB,
                                           cut for the HUD sprites (mod integration). --latin-ext (136 KiB DCW) would not fit: raise */
#endif
#define T2_MAX_PATCH  768             /* build 3: level 5 journals 706 words (emu); 1600 -> 1024 frees 9 KiB for the image.
                                       * b61: 1024 -> 768 frees another 4 KiB of BSS, which is exactly the arena the CJK
                                       * glyph cache lives in (cn.c: arena = _end .. 0x90a800). 768 still clears level 5's
                                       * 706 with 8% headroom, and the only cost of overflow would be a refused patch. */

/* returns number of journalled words (>= 0) or < 0: -1 firmware check, -2 blob missing/corrupt, -3 pool, -4 journal,
 * -5 UI-task call unavailable (font part); on error everything already applied is rolled back. */
int  theme2_apply(u32 flags);
void theme2_restore(void);           /* font hook removal is queued to the UI task as well */
u32  theme2_flags(void);             /* flags currently applied (0 = stock) */
u32  theme2_patched_words(void);
int  theme2_font_state(void);        /* 0 off, 1 queued, 2 installed, <0 install error (-1 blob, -3 code bytes not stock) */
