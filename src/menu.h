#pragma once
#include "gfx.h"
enum { IT_TOGGLE, IT_CHOICE, IT_INT, IT_ACTION, IT_SUB, IT_INFO, IT_HEADER };
enum { FL_EXP = 1, FL_RESEARCH = 2, FL_DANGER = 4, FL_LIVE = 8, FL_NEW = 16 };   /* experimental / not implemented yet / risky (asks first) / applies immediately */
struct page;
typedef struct item {
    const char *label; u8 type, flags; i16 icon;
    int *val; const char *const *choices; int nch; int min, max, step; const char *unit;
    void (*changed)(struct item *); const struct page *sub; const char *help;
    const char *(*info)(struct item *);                      /* dynamic value text for IT_INFO / IT_ACTION */
} item;
typedef struct page { const char *title; i16 icon; item *items; int n; void (*side)(const struct page *, int sel, int x, int y, int w, int h); } page;
/* b222: the "sub" subtitle field is gone -- nothing ever drew it (menu.c kept a v_sub that no renderer read). */
typedef struct { u32 bg, rail, row, row_sel, text, dim, accent, accent_text, warn, ok, line; } theme;
extern theme T;
void menu_init(const page *const *tabs, int ntabs);
void menu_open(void); void menu_close(void); int menu_is_open(void);
void menu_open_classic(void);                          /* S9 (build 3): NOVA's own menu even when the S9 style is on (held MENU) */
void menu_open_shelf(void);                            /* b105: open straight on the film shelf (held Fn1 on the live view) */
void menu_open_lut(void);                              /* b107: open straight on the Live LUT page (held Fn2 on the live view) */
void menu_key(u32 pressed_mask, u32 held_mask);        /* newly pressed keys / all held keys (for repeat) */
void menu_tick(u32 now_ms);                            /* once per frame */
int  menu_animating(void);
int  menu_hl_window(int *y0, int *y1);   /* b228: bands a cursor-glide frame has to repaint (0 = all ten) */
int  menu_page_gen(void);
void menu_draw(void);                                  /* renders the current band; call once per band */
int  menu_dirty_top(void);                             /* b31: first row that may have changed this frame (0 = all) */
void menu_toast(const char *msg, u32 ms);
void menu_goto_tab(int t);
int  menu_compact(void);                                 /* peek mode: one line, picture visible */
void menu_touch(int x, int y, int state);               /* LCD coordinates 720x480; 1 press, 3 move, 2 release */
void menu_run_app(void (*draw)(int x, int y, int w, int h, u32 now), int (*key)(u32 pressed));   /* key returns 0 to exit */
void menu_donate(void);                                  /* b225: the About page's support screen (reward code + text) */
int  fmt_int(char *d, int v); int fmt_hex(char *d, u32 v, int digits); char *s_cat(char *d, const char *s);
/* added by the restyle */
extern int ui_lut_strength;                              /* Live LUT strength 0..100 (shown and previewed; feat.c should blend the table by it) */
extern int menu_smooth;                                  /* kept for compatibility (animations are always on now) */
/* test entry points (emu.py): -1 closed, else screen | depth << 8 | peek << 12; select a row / film by label */
extern int menu_touch_on;                                /* touch pass: always on (b199 removed the Interface > Touch control switch); the touch hook itself stays installed (cfg.touch) */
void menu_set_touch_mode(int on);                        /* touch pass: the simulator shows a screen as after a touch (no key hints) */
int menu_test_screen(void); int menu_test_sel(void); int menu_test_select(const char *label); int menu_test_row_y(int i);
/* S9: added for the S9-style menu (s9menu.c) */
const page *const *menu_pages(int *n);                   /* the pages.c tabs given to menu_init */
void menu_delegate(int what, const page *pg, void (*ret)(int closed));   /* open a NOVA screen for the S9 menu: 0 film shelf, 1 Real Time LUT, 2 page pg; ret(0) on back, ret(1) when closed */
