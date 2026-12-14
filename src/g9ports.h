/* g9ports.h -- G9 v2.7 features ported to the GX80 v1.2 for NOVA (pass nightG9F, 19 Nov 2026).
 * Findings and hardware tests: map/g9-ports.md.
 *
 * Common contract for every module in this directory
 *  - Freestanding C for NOVA (plat.h API only: p_peek* / p_poke* / p_code_patch / p_call / p_ui_call / p_file_*).
 *    No libc, no floating point, no 64-bit division, no unaligned accesses.
 *  - Each feature exposes   int  g9x_init(void)      -- verify original bytes / firmware version; 0 = usable, <0 = refused
 *                           int  g9x_apply(const g9x_cfg *c)  -- install / update behaviour with the user's settings
 *                           void g9x_remove(void)    -- exact restore of every byte patched, idempotent
 *    plus, where a feature needs it, a poll function called from NOVA's task (g9x_poll) and Fn actions (g9_fn_*).
 *  - Settings live in NOVA.CFG (owned by the NOVA menu layer); modules never write the camera's saved settings
 *    area (0x40000..) unless the feature is explicitly "restore camera settings".
 *  - Code patches stay inside one 64-byte cache line, check the original bytes first and restore them exactly.
 *  - Return codes: 0 ok, <0 refused / not available (nothing changed).
 *
 * Per-feature declarations are in the g9_*.h headers included below (one per module) so that the modules can be
 * developed independently; this header is the single include for the menu layer.
 */
#pragma once
#include "plat.h"

#define G9P_ERR_VERSION  (-1)   /* original bytes / firmware data not as expected: v1.2 only */
#define G9P_ERR_STATE    (-2)   /* camera state does not allow it now (recording, playback, menu ...) */
#define G9P_ERR_ARG      (-3)
#define G9P_ERR_IO       (-4)

/* NOVA Fn function ids dispatched through the single spare Fn code (native.c fn_assign / NV_FN_CODE).
 * The menu layer stores one id per assigned Fn slot and calls g9_fn_run(id, pressed). */
enum g9_fn_id {
    G9FN_NONE = 0,
    G9FN_AF_SCOPE = 1,          /* feature 5 */
    G9FN_NIGHT_MODE = 2,        /* feature 3: toggle */
    G9FN_FIRST_EXTRA = 16       /* feature 6: ids 16.. defined in g9_fnx.h */
};

#include "g9_ae.h"        /* 1 + 2: Min. shutter speed for Auto ISO, ISO limits photo/video, exposure offset adjust */
#include "g9_night.h"     /* 3: Night Mode (red LCD / EVF) */
#include "g9_camset.h"    /* 4: save / restore camera settings */
#include "g9_afscope.h"   /* 5: AF point scope */
#include "g9_fnx.h"       /* 6: extra Fn functions */
#include "g9_rating.h"    /* 7: playback star rating */
#include "g9_folder.h"    /* 8: folder / file name settings */
