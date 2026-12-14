/* s9menu: a complete Lumix S9-style replacement of the camera's settings menu (pass eveS9UI).
 *
 * Main tabs Photo, Video, Custom, Setup, NOVA, My Menu, Playback; sub-tab icon column; S9 list (8 rows per page, page tabs
 * or numbered sub-tabs as on the S9), value pop-up, help box (DISP.), message / confirmation boxes, NOVA's own features
 * as the NOVA tab, My Menu with its edit functions. Reads and changes the camera's real settings through natmenu
 * (firmware level-2 commit handlers), hands complex items over to the firmware's own screens and comes back to the
 * same place. Drawn band by band through gfx.c like the rest of NOVA; strings, widths and values are cached in s9_tick.
 *
 * menu.c routes its public entry points here while the S9 menu is open (see the "S9:" marked lines there), so fw.c keeps
 * calling menu_open / menu_key / menu_touch / menu_tick / menu_draw. fw.c additionally calls s9_native_poll() from the
 * NOVA task loop (hand-over to firmware screens) and opens the menu on a short MENU press (see SPEC.md, integration). */
#pragma once
#include "gfx.h"
#include "menu.h"
#ifdef NOVA_NO_S9                      /* build.sh S9=0: no S9 menu; menu.c / pages.c / feat.c compile against these no-ops */
static int s9_enabled, s9_guide, s9_bar;
static inline void s9_init(void) {} static inline int s9_is_open(void) { return 0; } static inline void s9_open(void) {} static inline void s9_close(void) {}
static inline void s9_key(u32 a, u32 b) { (void)a; (void)b; } static inline void s9_touch(int x, int y, int s) { (void)x; (void)y; (void)s; }
static inline void s9_tick(u32 t) { (void)t; } static inline int s9_animating(void) { return 0; } static inline void s9_draw(void) {}
static inline void s9_toast(const char *m, u32 ms) { (void)m; (void)ms; } static inline char *s9_cfg_save(char *p) { return p; } static inline void s9_cfg_defaults(void) {}
static inline int s9_cfg_line(const char *k, int n, const char *v) { (void)k; (void)n; (void)v; return 0; } static inline void s9_back_from_nova(int c) { (void)c; }
static inline int s9_native_poll(u32 t) { (void)t; return 0; } static inline int s9_native_active(void) { return 0; } static inline int s9_persist(void) { return 0; }
#else
extern int s9_enabled;                 /* option: the S9 menu replaces NOVA's M-Film menu and the camera's menu (NOVA.CFG s9.on) */
extern int s9_guide;                   /* option: bottom guide line with soft keys (s9.guide); off = exact S9 row pitch */
extern int s9_bar;                     /* build 3 option: selection colour 0 = S9 yellow #F4D426 (manual art), 1 = amber #FEB518 (s9.bar) */
int  s9_persist(void);                 /* build 3: re-write the s9.* lines of NOVA.CFG if My Menu / S9 options changed (NOVA task) */
void s9_init(void);                    /* after pages_init(): builds the tab / sub-tab / row tables */
int  s9_is_open(void);                 /* 1 while the S9 menu owns the screen (0 during a hand-over to a firmware screen) */
void s9_open(void);
void s9_close(void);                   /* closes everything (half-press, back from the top level) */
void s9_key(u32 pressed, u32 held);
void s9_touch(int x, int y, int state);  /* 1 press, 3 move, 2 release; LCD 720x480 */
void s9_tick(u32 now_ms);              /* once per frame, also while closed (cheap) */
int  s9_animating(void);
void s9_draw(void);                    /* the current band */
void s9_toast(const char *msg, u32 ms);
/* hand-over to firmware screens (nm_open_native / nm_action): call every NOVA task loop, menu open or not.
 * Returns 1 when the firmware screen has ended and the S9 menu wants the screen back: fw.c then calls menu_open() and
 * sets its open flag (the key hook grabs the buttons again). While a hand-over runs, menu_is_open() is 0, so fw.c gives
 * buttons and display back to the camera exactly as when NOVA is closed. */
int  s9_native_poll(u32 now_ms);
int  s9_native_active(void);
/* NOVA.CFG: plain key=value lines (same style as feat.c) */
char *s9_cfg_save(char *p); void s9_cfg_defaults(void);            /* appends s9.* lines at p, returns the new end (needs < 256 bytes) */
int  s9_cfg_line(const char *key, int keylen, const char *val);   /* 1 if the line was an s9.* key */
/* called by menu.c */
void s9_back_from_nova(int closed);    /* a delegated NOVA screen (film shelf, LUT, page with panel, app) has ended */
/* simulator / test hooks */
void s9_goto(int tab, int sub, int row, int focus);
int  s9_state(void);                   /* focus | overlay << 4 | tab << 8 | sub << 12 | row << 20 */
void s9_mymenu_add_key(u16 key);
int s9_test_find(const char *label); int s9_test_find_nat(int item); int s9_test_force_state(int item, int st); int s9_test_label(char *b); int s9_test_value(char *b); int s9_test_misc(int what);
#endif
