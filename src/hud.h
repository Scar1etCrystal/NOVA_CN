/* NOVA HUD: live-view overlay elements that behave like native elements of the shooting screen.
 * GX80 firmware v1.2 ONLY (every patch checks the original bytes). Pass dayHUD, 19 Nov 2026; integrated into NOVA the same
 * day (menu frame mode, suspend, lock, sync show: marked 'integration').
 * Analysis, evidence and experiments: map/native-overlays.md.
 *
 * Mechanism ("exclusive-rect compositing", map/native-overlays.md §1):
 *   1. Swap hook (night 4: moved from the present 0x966d08 to the swap funnel 0x964408 owned by disp.c, which sees
 *      EVERY buffer exchange, including the frame-begin swap that bypassed 0x966d08). Before each real swap,
 *      hud_swap_begin() waits for the GPU (eglWaitClient 0x98b31f),
 *      then copies every visible element sprite into the BACK buffer (the one eglSwapBuffers is about to show) and cleans
 *      the D-cache. So every frame the firmware presents already contains our elements: nothing is ever shown without
 *      them or half drawn.
 *   2. Own updates. Between firmware frames hud_tick() (NOVA task) writes changed sprites straight into the FRONT
 *      (displayed) buffer. The firmware never renders into the front buffer, so no repaint request is needed and the
 *      firmware's frame rate is irrelevant for our 15 fps meters.
 *   3. Ownership guard. NOVA only writes pixels it owns: before writing a rect in buffer b it checks that the rect is
 *      either fully transparent or still holds exactly what NOVA wrote there last time (32-bit hash per element and
 *      buffer). Anything else means a native element (toast, menu, AF frame, touch panel) is there now -> the element
 *      yields (is not drawn) until the area is free again. Firmware pixels are never overwritten or blended away.
 *   4. Layout. Elements are placed in areas the firmware leaves transparent in the active display style
 *      (hud_layout(), table in hud.c + touch-region records read at run time). Rect x and w are multiples of 16 px so
 *      that no 64-byte cache line is shared with firmware pixels.
 *
 * Context rules: hud_install/hud_remove/hud_add/hud_tick/hud_layout: NOVA task only (not the UI or GUI task, not an IRQ).
 * hud_swap_begin/end: GUI task only (called by disp.c).
 * Pixel format of sprites = the OSD buffer word: 0xRRGGBBAA (bytes A,B,G,R in memory), alpha 0 = live view shows through.
 */
#pragma once
#include "plat.h"

#define HUD_PX(r, g, b, a) (((u32)(r) << 24) | ((u32)(g) << 16) | ((u32)(b) << 8) | (u32)(a))
#define HUD_MAX       120        /* elements (guide lines, darkening tiles and safe-area lines are many small elements) */
#define HUD_ALIGN     4          /* px: x and w multiples of 4. Correctness does not need cache-line alignment (the GPU
                                    never writes a buffer while NOVA does, §1.6); use multiples of 16 for speed */
#define HUD_MAX_AREA  (64 * 1024) /* px per element (sprite memory is NOVA's: w*h*4 bytes per sprite buffer) */

typedef struct hud_elem hud_elem;
/* draw the element's current content into px (w x h, row stride w words, 0xRRGGBBAA). Runs in the NOVA task. */
typedef void (*hud_draw_fn)(hud_elem *e, u32 *px, int w, int h, void *user);

/* where an element wants to live; hud_layout() turns this into a rect for the active display style */
enum hud_slot { HUD_SLOT_FIXED = 0,       /* x, y given by the caller (hud_place); the guard still protects natives */
                HUD_SLOT_AUDIO,           /* stereo audio meter (horizontal 320x24 in movie mode, else vertical 32x72) */
                HUD_SLOT_CHIP,            /* NOVA info chip (<= 176x32) */
                HUD_SLOT_SCOPE,           /* 256x100 histogram / waveform */
                HUD_SLOT_FRAME_T, HUD_SLOT_FRAME_B, HUD_SLOT_FRAME_L, HUD_SLOT_FRAME_R,   /* recording frame strips in the 0..7 px margin */
                HUD_SLOT_N };

struct hud_elem {
    /* set by hud_add */
    int id, slot, w, h, nbuf;             /* nbuf 1 or 2 sprite buffers (2 = never torn) */
    u32 *spr[2];                          /* NOVA-owned sprite memory, each w*h words */
    hud_draw_fn draw; void *user;
    /* placement (hud_layout), LCD 720x480 coordinates */
    int x, y, placed;
    /* state */
    volatile u32 pub;                     /* index of the sprite buffer the compositor copies (0/1) */
    volatile u32 seq;                     /* incremented each time a new sprite is published */
    volatile int want;                    /* NOVA wants it shown (hud_show) */
    volatile int dirty;                   /* content must be redrawn (hud_invalidate) */
    /* per OSD buffer (0 = 0x0564cd00, 1 = 0x059d0d00): what NOVA last wrote there */
    int bx[2], by[2], bw[2], bh[2];       /* rect written (bw = 0: nothing of ours in that buffer) */
    u32 bhash[2], bseq[2];                /* hash of the written pixels, sprite seq written */
    u8  bunk[2];                          /* 1 = a task write into that buffer was cut by a swap: rect holds a mix of
                                             our own pixels (hash unknown); the next write/erase there is forced */
    u32 yield_until;                      /* a native element covers the rect: do not draw before this tick */
    u32 n_yield;                          /* statistics */
    u32 solid;                            /* build 2: != 0 = the element is this one colour (no sprite read) */
    u8  force;                            /* b310: compose even where the rect already holds firmware pixels. The
                                           * ownership guard protects native UI, but cannot tell a native element from
                                           * the live-view picture itself; an overlay lying on the picture (the
                                           * recording frame) then yielded for ever. Set only for such overlays. */
};

typedef struct {
    u32 presents, swaps, composed, skipped_hidden, skipped_nolock, yields, task_writes, sync_ms_max, hook_us_last;
    u32 last_back, last_front, style, hidden_reason;
    /* build 2 (menu open/close diagnostics): presents skipped because the present was held / NOVA was writing the shown
     * buffer; presents while NOVA's menu was open; of those, presents that did NOT carry NOVA's frame (must stay 0) */
    u32 held_skips, gate_skips, mf_presents, mf_bad;   /* night 4: unused (kept for the layout the PC tools read) */
    u32 task_lock_fail, front_mismatch;                 /* night 4: task gave up the lock for a tick / scan-out != predicted front */
} hud_stats;

/* style / visibility (hud_style()) */
enum { HUD_ST_LIVE = 1, HUD_ST_MOVIE = 2, HUD_ST_REC = 4, HUD_ST_INFO_OFF = 8, HUD_ST_GAUGE = 16, HUD_ST_HIST = 32,
       HUD_ST_VF_STYLE = 64, HUD_ST_LVF = 128 };
/* image (live-view picture) rect of the current aspect and display style, LCD px (firmware table 0x3dfc1ac) */
void hud_image_rect(int *x0, int *y0, int *x1, int *y1);
/* add a horizontal line made of segments (each its own element sharing one solid sprite of seg x thick px, which the
 * caller provides and fills): segments that would cover a native element yield individually, so the line shows gaps
 * exactly where native elements are. Returns the number of segments added. */
int  hud_add_hline(int id, int x0, int x1, int y, int thick, int seg, u32 *sprite);
enum { HUD_HIDE_NONE = 0, HUD_HIDE_APP, HUD_HIDE_SCREEN, HUD_HIDE_MESSAGE, HUD_HIDE_TV, HUD_HIDE_HELD, HUD_HIDE_OFF, HUD_HIDE_NOSURF, HUD_HIDE_MENU };

int  hud_install(void);                   /* verify firmware, install the display funnel (disp.c); 1 = installed, <0 = refused */
void hud_remove(void);                    /* erase our pixels (both buffers), restore the firmware */
int  hud_installed(void);
void hud_recheck(void);                   /* warm restart: site holds the original bytes again -> not installed */
/* night 4: the NOVA menu no longer goes through the HUD (hold / gate / menu-frame copy are gone): it owns the screen
 * through disp.c (disp_own / disp_release). While it does, every element is hidden (reason MENU). */
void hud_suspend(int on);                 /* 1: hide everything (NOVA's task is gone); the GUI hook erases our pixels */
void hud_lock(u32 *irq); void hud_unlock(u32 irq);   /* compositor lock (IRQs off): short element edits from the task */
void hud_show_sync(hud_elem *e, int on);  /* hud_show + guarantee that the compositor no longer reads the old sprite */
/* swap-funnel hooks (GUI task, called by disp.c around every real buffer exchange of the UI surface) */
void hud_swap_begin(u32 back);            /* back = LCD buffer about to be shown (0: lock only); takes the lock */
void hud_swap_end(u32 new_front);         /* releases the lock */
void hud_buffer_copied(u32 dst, u32 src); /* disp.c copied src over dst (inside begin/end) */
void hud_buffer_lost(u32 fb);             /* NOVA overwrote fb completely */

hud_elem *hud_add(int id, int slot, int w, int h, u32 *spr0, u32 *spr1, hud_draw_fn draw, void *user);
hud_elem *hud_add_solid(int id, int w, int h, u32 colour);   /* HUD_SLOT_FIXED, one colour, no sprite memory */
void hud_show(hud_elem *e, int on);
void hud_set_force(hud_elem *e, int on);  /* b310: 1 = skip the ownership guard (overlays that sit on the live-view
                                           * picture). Placement is unaffected: hud_place still keeps it on screen. */
void hud_invalidate(hud_elem *e);         /* content changed: redraw (draw callback) at the next hud_tick */
void hud_place(hud_elem *e, int x, int y);/* for HUD_SLOT_FIXED */
void hud_tick(u32 now_ms);                /* NOVA task, every 10..30 ms: visibility, layout re-flow, redraw, front-buffer write */

/* layout queries */
int  hud_style(void);                     /* HUD_ST_* bits of the active shooting screen, 0 = not a plain shooting screen */
int  hud_hidden_reason(void);             /* HUD_HIDE_*: why NOVA elements are hidden now (NONE = shown) */
int  hud_layout(void);                    /* recompute rects for the current style; returns number placed */
int  hud_native_boxes(int *xywh, int max);/* native element boxes of the current style (LCD coords): touch regions + table */
int  hud_rect_free(int x, int y, int w, int h);   /* 1 = no native box overlaps */
const hud_stats *hud_get_stats(void);
void hud_set_sync(int on);                /* 1 (default): eglWaitClient before compositing; 0: skip (experiment E3) */

/* old hook body, kept as a wrapper for the emulator test (one present = begin + end on the LCD back buffer) */
void hud_present_hook(void);
