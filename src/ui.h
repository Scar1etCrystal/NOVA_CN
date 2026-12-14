/* NOVA design system: a port of the M-Film film OS look (ml-dev/filmos/fos_ui.h, fos_ui.c): warm near-black greys,
 * warm off-white text, a single amber accent, Barlow type, keycap hints, status bar, toasts, sheets, springs. */
#pragma once
#include "gfx.h"
/* colour tokens (fos_ui.h; levels of M-Film's GRAY / AMBER / RED ramps), set by ui_init / ui_theme */
extern u32 C_BG, C_PANEL, C_PANEL_HI, C_LINE, C_TEXT, C_TEXT2, C_TEXT3, C_ACCENT, C_ACCENT2, C_RED, C_CARD, C_ROW, C_SEP, C_KEY, C_DOTOFF;
u32 ui_gray(int level8);
void ui_init(void);
void ui_theme(u32 accent);               /* follows the Accent colour setting; the default yellow becomes M-Film's amber */
u32  ui_bg_alpha(void);                  /* panel opacity (Interface > Panel opacity) */
#define STATUS_H 36
#define HINTS_Y  444
/* ---- touch pass (night 4): touch-first geometry. 1 mm on the LCD = 11.8 px; a comfortable target is >= 106 x 84 px
 * (9 x 7 mm), never below 60 px, with >= 12 px between targets. ---- */
#define TOP_H    64                      /* visual height of the top bar (back / title / peek / close) */
#define TOP_HIT  84                      /* its buttons answer down to here; content starts below */
#define TOUCH_SLOP 14                    /* a press this close to a target (and on no other) still hits it */
/* touch targets: registered while the first band of a frame is drawn (what is on screen is what can be hit) */
enum { HK_MODAL = 1, HK_REPEAT = 2, HK_SCRUB = 4, HK_LIST = 8, HK_NOPRESS = 16, HK_SLIDER = 32, HK_CLIPPED = 64 };   /* CLIPPED: a list row partly scrolled out (full size when scrolled in) */
typedef struct { short x, y, w, h; int id; unsigned short kind; } uihit;
void ui_hits_begin(int record);                                      /* record = 1 for the first band of a frame */
void ui_hits_relist(void);                                           /* drop stale HK_LIST entries and resume recording */
void ui_hit(int x, int y, int w, int h, int id, int kind);           /* later targets lie on top; HK_MODAL hides all earlier ones */
int  ui_hit_find(int x, int y, int slop, int *kind);                 /* id under (x, y), else the nearest within slop; -1 none */
int  ui_hit_count(void); const uihit *ui_hit_get(int i);             /* debug overlay (host/sim.c) */
int  ui_hit_rect(int id, int *x, int *y, int *w, int *h);
enum { UI_BACK = 0x7f01, UI_PEEK = 0x7f02, UI_CLOSE = 0x7f03 };      /* top bar targets */
void ui_topbar(const char *title, int back, int slim, const char *pill, int pressed_id, int peek, int close_on, int pct_on);
void ui_button(int x, int y, int w, int h, const char *label, int primary, int focused, int pressed);
void ui_chip(int x, int y, int w, int h, const char *label, int on, int focused, int pressed);
void ui_switch(int rx, int cy, int k12);                             /* large toggle switch, knob at k (0..4096) */
void ui_stepbtn(int cx, int cy, int plus, int pressed, int enabled); /* round - / + button, 64 px */
void ui_slider_big(int x0, int w, int cy, int k12, int zero12, int ticks, int active);
void ui_bubble(int cx, int bottom, const char *s);                   /* value bubble above a finger / thumb */
void ui_scrollbar(int x, int y, int h, int pos, int vis, int total, int active);
void ui_press_fill(int x, int y, int w, int h, int r);               /* pressed-state wash over a target */
/* ---- animation: fixed point, no floats on the camera ---- */
typedef struct { int x, v; } spring;     /* x in 1/65536 units, v in units/s (same scale) */
#define Q16(v) ((int)((v) * 65536))
int  spring_step(spring *s, int target, int dt_ms, int hz100, int zeta100);   /* 1 while moving (fos_ui.c spring_step) */
int  ease_out(int t12);                  /* cubic, 0..4096 */
int  ease_in_out(int t12);
int  clamp12(int num, int den);          /* num/den as 0..4096 */
/* ---- widgets ---- */
void ui_wordmark(int x, int cy);
void ui_status_bar(const char *title, int back, int close, const char *pill, int pill_red);
int  ui_keycap(int x, int base, const char *key);                  /* "<>", "^v", "<", ">", "^", "v" or a word; returns width */
int  ui_keycap_w(const char *key);
typedef struct { const char *key, *label; u32 bits; } hint;           /* bits: the key a tap on the hint presses */
void ui_hints(const hint *h, int n);
int  ui_hint_hit(int x, int y, u32 *bits);                           /* touch on the hint row: the key it stands for */
void ui_dots(int x, int y, int n, int filled, u32 on);               /* 1..5 rating */
void ui_row_highlight(int x, int w, int y, int h);
void ui_toggle(int rx, int cy, int k12);                             /* switch, knob at k (0..4096) */
void ui_slider(int x0, int w, int cy, int k12, int zero12, int ticks, int selected);
void ui_chev(int x, int cy, int dir, u32 c);                         /* small arrow head */
enum { ICON_FILM, ICON_ROLL, ICON_FINDER, ICON_LENS, ICON_SYSTEM, ICON_PRINTS, ICON_LUT, ICON_INFO };
void ui_icon(int kind, int cx, int cy, u32 c);                       /* the film OS's line icons, about 26 px */
int  ui_wrap(const font *f, const char *s, int x, int y, int w, int lh, u32 c, int centre, int maxlines);
int  ui_wrap_from(const font *f, const char *s, int x, int y, int w, int lh, u32 c, int centre, int maxlines, int skip);
void ui_caption(int cx, int y, const char *s, int maxw);             /* letter-spaced small caps, as M-Film's card captions */
void ui_pill_button(int x, int y, int w, int h, const char *label, int primary, int focused);
/* ---- toast and iris ---- */
void ui_toast_show(const char *msg, u32 ms, u32 now);
int  ui_toast_draw(u32 now);
int  ui_toast_active(u32 now);                                         /* 1 while visible */
/* b72: ui_iris() removed along with the menu's iris wipe */
