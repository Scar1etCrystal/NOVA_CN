/* NOVA display ownership (night 4, pass "disp"): who may reach the LCD/EVF/HDMI output, decided at the lowest level.
 * GX80 firmware v1.2 ONLY (every patch checks the original bytes). Evidence: map/display-ownership.md.
 *
 * Model (map/display-ownership.md §1-2):
 *   - The UI is ONE OpenVG window surface, two buffers OSD0/OSD1 (0x0564cd00 / 0x059d0d00). The GPU only ever renders
 *     into EGL's back buffer. Every buffer exchange of that surface goes through ONE function: pb1 0x964408 (the only
 *     caller of eglSwapBuffers for the UI, called only from 0x972e5a). 0x972e5a has six call sites: the present 0x9724be
 *     (dirty path 0x97252e/0x972542, resync path 0x97264a/0x972696) AND the frame-begin path 0x973d88 -> 0x966cf0 ->
 *     0x9720e4 (0x9721d8/0x9721ec), which does NOT pass through the old hook at 0x966d08 (root cause of the glitches).
 *   - Every plane-D (UI plane) address the firmware programs is computed from the surface's buffer index (0x972e30)
 *     at its three writers (0x970f2c, 0x9723ca, 0x972296). So while no swap happens, the scan-out address cannot move.
 *   - Planes A/B/C (A = colour-table overlay layer above the UI plane: live histogram etc.) and the UI plane's own
 *     enable are switched ONLY through 0x2b57ba -> bl 0x1b83a2 at 0x2b583c (the single applier of the per-client
 *     visibility masks).
 *
 * Design ("freeze + mask + atomic hand-back"):
 *   OWN (NOVA menu):  the swap funnel 0x964408 is frozen (returns the current index, swaps nothing): the displayed buffer
 *                     F is never a GPU target again and never leaves the scan-out; NOVA draws only into F. The
 *                     visibility applier forces planes A/B/C off and the UI plane on. Two plane-D source writers
 *                     (0x970f78, 0x97249c) are additionally pinned to F (and counted).
 *   release:          NOVA asks; the GUI task, at the next PRESENT swap of a complete firmware frame (after
 *                     eglWaitClient), lets that one swap through, copies the new front into F (F becomes the back
 *                     buffer with valid content), and restores the firmware's visibility exactly (its own cached mask).
 *                     So the screen goes from NOVA's frame to a complete firmware frame in one flip.
 *   STOCK / HUD:      every real swap of the LCD surface (all six paths) carries the HUD composition (hud.c).
 *   NOVA task dead:   the funnel releases on its own after DISP_DEAD_MS without heartbeat; the key-task watchdog can
 *                     force it. Nothing ever waits for NOVA.
 */
#pragma once
#include "plat.h"

enum { DISP_STOCK = 0, DISP_FREEZING, DISP_OWN, DISP_RELEASING };
enum { DISP_REL_NONE = 0, DISP_REL_CLOSE, DISP_REL_HANDOVER, DISP_REL_DEAD };
/* swap call sites (return address into 0x972e5a's caller) */
enum { DSC_BEGIN_LCD = 0, DSC_BEGIN_TV, DSC_PRESENT_LCD, DSC_PRESENT_TV, DSC_RESYNC_LCD, DSC_RESYNC_TV, DSC_OTHER, DSC_N };

typedef struct {
    u32 magic;                         /* 'DISP' */
    u32 state_copy, rel_req, front, installed;
    u32 owns, releases, release_timeouts, dead_releases, cancels, release_ms_last, release_ms_max;
    u32 calls[DSC_N], suppressed[DSC_N], real[DSC_N];   /* per swap call site */
    u32 vis_applies, vis_owned, vis_masked, vis_reapplies;
    u32 src_writes[2], src_pinned[2];  /* plane-D source writes at 0x970f78 / 0x97249c, and how many were re-pointed to F */
    u32 shadow_checks, shadow_last, open_mismatch, open_aborts, gui_wait_ms_max;
    /* MUST STAY 0: any of these means a foreign pixel could have reached the screen while NOVA owned it */
    u32 violations;                    /* sum of the four below */
    u32 v_shadow;                      /* plane-D shadow address != F while owned (sampled by task and funnel) */
    u32 v_swap;                        /* a real swap while owned (impossible by construction) */
    u32 v_layer;                       /* a visibility apply left A/B/C on or the UI plane off while owned */
    u32 v_srcpin;                      /* a pinned source write still carried another address (after pinning) */
    u32 copy_us_last, hb_age_max;
} disp_stats;

#define DISP_DEAD_MS        3000u      /* no NOVA heartbeat for this long while owned -> the GUI task gives the screen back
                                          (the key-task watchdog acts after 1.5 s already when the task is really gone) */
#define DISP_REL_TIMEOUT_MS 1500u      /* no present swap after a release request -> task-side fallback release */
#define DISP_HANDOVER_ANY_MS 400u      /* hand-over: after this, any present swap releases (not only after the app changed) */

int  disp_install(void);               /* verify + patch the four sites; 1 = installed, <0 = refused (nothing changed) */
void disp_remove(void);                /* STOCK only: restore the original bytes */
int  disp_installed(void);
void disp_recheck(void);               /* warm restart: original bytes back -> forget the install */
int  disp_own(void);                   /* NOVA task: take the screen; 1 = owned (draw into disp_front() only) */
void disp_release(int kind, int app0); /* NOVA task, non-blocking: give the screen back at the next complete firmware frame */
void disp_poll(u32 now);               /* NOVA task, every loop: heartbeat, release timeout, shadow check */
void disp_alive(void);                 /* heartbeat only (long operations in the NOVA task) */
int  disp_owned(void);                 /* 1 = NOVA owns the screen (OWN, FREEZING or release pending) */
int  disp_state(void);
u32  disp_front(void);                 /* while owned: NOVA's scan-out buffer (CPU address), else 0 */
void disp_task_dead(void);             /* key-task watchdog: NOVA's task is gone */
void disp_reset(void);                 /* nova_entry (warm restart): give the screen back now */
const disp_stats *disp_get_stats(void);
/* hook bodies (GUI task / any task with lock 0x13), exported for the tramps and the emulator test */
int  disp_swap_pre(u32 eglsurf, u32 *idxp, u32 caller);
void disp_swap_post(u32 eglsurf, u32 *idxp, u32 caller);
u32  disp_vis_hook(u32 *v);
int  disp_setsrc(u32 *s, u32 cb, u32 site);
/* emulator / experiment knobs */
extern volatile u32 disp_sync_on;      /* 1: eglWaitClient before a suppressed / released swap (default 1) */
extern volatile u32 disp_release_wait_ms; /* sleep in the GUI task between the hand-back swap and reusing F (default 34; 0 in emu.py) */
