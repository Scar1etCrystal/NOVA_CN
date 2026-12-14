/* NOVA menu engine, restyled after the M-Film film OS (ml-dev/filmos: fos_ui.c, fos_pages.c, fos_shelf.c).
 *
 * Screens: Home (the loaded film on a card, the sections as big rows), settings pages (any page of pages.c: list with
 * toggles / choices / sliders / sub-pages, selection highlight with an amber bar, preview card, help line), the film
 * shelf (canisters on a lit stage), the Live LUT browser (list + colour chart of the LUT), tools that
 * draw themselves (menu_run_app). Everything is drawn band by band through gfx.c; what is expensive is worked out in
 * menu_tick, once per frame. Touch: tap = select + activate, drags scroll (with a short glide), sliders follow the
 * finger, the shelf follows horizontal swipes. Keys: arrows, SET (K_MENU), Fn2 back, DISP peek, dial = next. */
#include "menu.h"
#include "i18n.h"
#include "lutc.h"
#include "ui.h"
#include "can.h"
#include "feat.h"
#include "lutgroups.h"
#include "s9menu.h"                                 /* S9: */
#include "donate_img.h"                              /* b225: the support page's reward code bitmap */
theme T = { RGBA(16,16,19,246), RGB(24,24,28), RGB(30,30,35), RGB(48,48,56), RGB(242,242,245), RGB(150,150,160),
            RGB(255,196,0), RGB(20,16,0), RGB(255,122,69), RGB(95,211,141), RGB(58,58,66) };
int menu_smooth = 1, ui_lut_strength = 100;
int fmt_int(char *d, int v) { char t[12]; int n = 0, neg = v < 0; u32 u = neg ? (u32)-v : (u32)v; do { t[n++] = '0' + u % 10; u /= 10; } while (u); int k = 0; if (neg) d[k++] = '-'; while (n) d[k++] = t[--n]; d[k] = 0; return k; }
int fmt_hex(char *d, u32 v, int digits) { for (int i = 0; i < digits; i++) { u32 x = (v >> (4 * (digits - 1 - i))) & 15; d[i] = x < 10 ? '0' + x : 'a' + x - 10; } d[digits] = 0; return digits; }
char *s_cat(char *d, const char *s) { while (*d) d++; while ((*d = *s++)) d++; return d; }
static int s_has(const char *s, const char *w) { for (; s && *s; s++) { int i = 0; while (w[i] && s[i] && (s[i] | 32) == (w[i] | 32)) i++; if (!w[i]) return 1; } return 0; }
static void upper(char *d, const char *s, int n) { g_upper(d, s, n); }   /* phase 4: translated first (gfx.c) */
#define ABS(v) ((v) < 0 ? -(v) : (v))
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* ---------------------------------------------------------------- layout (fos_pages.c; touch pass night 4: touch-first) */
#define P_X 12
#define P_W 468
#define LIST_Y (TOP_HIT + 2)
#define LIST_BOT_KEYS 438                         /* key hints visible (last input from the keys) */
#define LIST_BOT_TOUCH 474                        /* touch: the hint row is hidden, the list runs to the bottom */
#define LIST_H (list_bot() - LIST_Y)
#define ROW_H 86                                  /* settings rows: 86 px (7.3 mm), the whole row is the target */
#define LROW_H 84                                 /* Live LUT rows */
#define HDR_H 44
#define PV_X 492
#define PV_Y LIST_Y
#define PV_W 216
#define PV_H (list_bot() - LIST_Y)
#define LUT_W (SCR_W - 2 * P_X)                    /* b204: the Live LUT list runs the full width now the side panel is gone */
#define EDGE_W 36                                 /* a horizontal drag starting this close to the left edge = back */
#define DRAG_TH 10
#define CARD_X 24
#define CARD_Y 52
#define CARD_W 268
#define CARD_H 378
#define HOME_TOP 56                               /* b233: home runs the slim bar (44 px) plus an 8 px gap, not the 84 px bar */
#define HOME_BOT 440                              /* and runs down to 4 px above the key hints (HINTS_Y 444) */
#define HC_X 12                                   /* home: the film card and the tile grid, 12 px from each edge */
#define HC_Y HOME_TOP
#define HC_W 200
#define HC_H (HOME_BOT - HOME_TOP)
#define HG_X 224
#define HG_W (SCR_W - HG_X - 12)
#define GAP 12
#define HOME_X 312
#define HOME_W 384
#define FLOOR_Y 262
#define DOTS_Y 290
#define BRAND_Y 320
#define NAME_Y 366
#define DESC_Y 392
#define CHIPS_Y 406
#define TABS_Y 56
/* ---------------------------------------------------------------- state */
enum { SC_HOME, SC_PAGE, SC_SHELF, SC_LUT, SC_APP };      /* b215: SC_DETAIL is gone -- PLAY on the shelf saves the film */
enum { SK_SHELF, SK_LUT, SK_PAGES };
enum { SECT_FINETUNE = 100 };
#define PROC(i) ((i) | 0x1000)                   /* a film OS line icon rather than a Material one */
typedef struct { const char *title; int icon, kind, tabs[3], ntabs; } section;
static section sects[12]; static int nsects, looks_tab = -1;
static const page *const *g_tabs; static int g_ntabs, g_open, compact;
typedef struct { int scr, sect; const page *pg; int sel, scroll; } frame;
static frame stk[10]; static int sp;
static u32 now, last_tick;                          /* b72: opened_at/tr_on/tr_t0 gone -- no iris wipe, no dim wipe */
static void (*app_draw)(int x, int y, int w, int h, u32 now); static int (*app_key)(u32 k);
static const char *app_title = "Tools";   /* b225: an app page can drop the top bar (menu_donate needs the full 412 px) */
static u32 accent_src = 1, accent_set;
/* a list: rows of mixed height, a selection with a gliding highlight, scrolling with a short glide */
#define MAXR 400
typedef struct { int n, x, w, top, vis; short h[MAXR]; int y[MAXR + 1]; int sel; spring scroll, hl, hlh; int scroll_to, fling; } list_t;   /* fling: px/s of momentum */
static list_t L;                                  /* the list of the current screen (home, page, LUT) */
/* the settings view */
typedef struct { item *it; const page *pg; short idx; } vrow;
static vrow vr[MAXR]; static int nvr; static const char *v_title; static spring knob[MAXR];
static int pg_gen;                           /* b176: bumped by enter() -- the renderer warms up on a change */
static const item *hp_it; static short hp_pg; static short hp_more;   /* b52: which help page the preview card shows */
static item hdr_items[4];
/* LUT browser rows */
enum { LR_OFF, LR_STRENGTH, LR_MODE, LR_HEADER, LR_LUT, LR_BASE };
static unsigned char lr_kind[MAXR]; static short lr_val[MAXR]; static int nlr; static item *lut_mode_item;
/* b227: what this page treats as "the LUT that is running". The arrows no longer apply synchronously (feat_lut_toggle,
 * applied by feat_tick), so cfg.lut lags one window behind the key -- without a shown value the ON badge, the Off row and
 * the "Off/Apply" hint would all still point at the previous table while the list has moved on. Set on entry from cfg.lut,
 * moved by lut_set_q() / lut_pill(), and re-synced from cfg.lut whenever nothing is pending (a LUT that fails to load
 * clears it). */
static int lut_shown = -1;
/* shelf */
static int sh_list[160], sh_n, sh_group, sh_target, sh_group_at[SH_COUNT];
static spring sh_pos;                              /* b72: sh_drop/sh_drop_dir gone -- a shelf change no longer drops in */
/* b184: recent[] / nrecent are gone -- the shelf's first page is the user's own favourites now, kept in NOVA.CFG */
static int chip_w[3], chip_x[3], chip_vx[3];
/* detail: b215 -- the film detail screen is gone (dt_film / dt_focus / the 2187 B table buffer with it) */
/* home: b72 -- the film turned a quarter turn as it arrived; gone, it buys a few frames on the way in */
/* sheets: choice picker and "are you sure" */
static item *picker, *confirm; static int pick_sel; static spring sheet;
extern void cn_warm(const void *f, const char *const *v, int n);   /* cn/src/cn.c: batch-fetch a face's glyphs for strings about to be drawn */
/* touch pass: the adjust sheet (numbers: big - / + with hold-to-repeat, a wide slider), picker layout, pending choice */
static item *adj;                                    /* the number being adjusted (the Live LUT opacity uses lut_op_item) */
static int pick_cols, pick_chip_w, pick_list, pick_pend = -1, conf_focus;
static spring sh_scroll; static int sh_scroll_to, sh_fling;  /* long picker list: scroll in px (spring + fling) */
/* touch */
enum { M_NONE, M_SCROLL, M_SHELF, M_SHELFV, M_EDGE, M_SWIPE, M_SCRUB, M_SLIDER, M_SHEET };
static struct { int down, drag, axis, x0, y0, x, y, lx, ly, start, mode, id, kind, sval, repeated, nrep; u32 t0, lt, tn, next; int vel; } tc;
static int touch_mode;                               /* 1 after a touch, 0 after a key: decides whether the key hints show */
static u32 tap_t; static int tap_x = -1, tap_y;           /* last tap that changed the screen (two quick taps must not fall through) */
static int list_bot(void) { return touch_mode ? LIST_BOT_TOUCH : LIST_BOT_KEYS; }
static int home_ft;                                  /* home: the key cursor is on the card's Fine-tune button */
static const char *toast_pending;
/* ---------------------------------------------------------------- helpers */
static int selectable(const item *it) { return it && it->type != IT_HEADER; }
/* b228: the one predicate for "there is something the Fine-tune page can edit". It reads what the user sees, not
 * cfg.lut: a flip is only applied when the pending look flushes, and feat_tick() holds that while the whole menu is
 * open (not just the peek), so right after switching the Live LUT off cfg.lut still said "on" and the home page went
 * on offering Fine-tune -- for as long as the menu stayed open. lut_shown is written the moment the key is read
 * (lut_set_q / lut_pill) and re-synced from cfg.lut whenever nothing is pending, so it is never behind a keypress. */
static int ft_live(void) { return cfg.look > 0 || (lut_shown > 0 && lut_shown <= n_luts); }
static void value_text(const item *it, char *b)
{
    b[0] = 0;
    if (it->info) { const char *s = it->info((item *)it); if (s) s_cat(b, s); return; }
    if (it->type == IT_TOGGLE && it->val) s_cat(b, *it->val ? "On" : "Off");
    else if (it->type == IT_CHOICE && it->val && it->choices) s_cat(b, it->choices[clampi(*it->val, 0, it->nch - 1)]);
    else if (it->type == IT_INT && it->val) { if (*it->val > 0 && it->min < 0) s_cat(b, "+"); fmt_int(b + (b[0] ? 1 : 0), *it->val); if (it->unit) s_cat(b, it->unit); }
}
static void change(item *it, int d)
{
    if (!it || !it->val) return;
    if (it->type == IT_TOGGLE) *it->val = !*it->val;
    else if (it->type == IT_CHOICE) *it->val = (*it->val + d + it->nch) % it->nch;
    else if (it->type == IT_INT) { int v = *it->val + d * (it->step ? it->step : 1); if (v < it->min) v = it->min; if (v > it->max) v = it->max; if (v == *it->val) return; *it->val = v; }
    else return;
    if (it->changed) it->changed(it);
}
static const char *film_name(int f) { if (f <= 0) return "Camera style"; const filmspec *s = can_spec(f); return s->stock[0] ? s->stock : look_get(f)->name; }
static const char *film_brand(int f) { const filmspec *s = can_spec(f); return f > n_looks ? "MY LOOKS" : s->brand; }
void menu_toast(const char *m, u32 ms) { if (g_open) ui_toast_show(m, ms, now); else if (s9_is_open()) s9_toast(m, ms); else feat_note(m, ms); }   /* S9: */    /* closed: the HUD chip shows it */
static int is_wide_int(const item *it) { int st = it->step ? it->step : 1; return (it->max - it->min) / st > 40; }
/* ---------------------------------------------------------------- the list engine */
static void list_layout(int n, int x, int w, int top, int vis)
{
    L.n = n; L.x = x; L.w = w; L.top = top; L.vis = vis; L.y[0] = 0;
    for (int i = 0; i < n; i++) L.y[i + 1] = L.y[i] + L.h[i];
}
static int list_max_scroll(void) { int m = L.y[L.n] - L.vis; return m > 0 ? m : 0; }
static void list_show(int i, int snap)
{
    (void)snap;
    int t = L.scroll_to, top = L.y[i], bot = L.y[i + 1];
    if (i > 0 && L.h[i - 1] == HDR_H && top - HDR_H < t) top -= HDR_H;
    if (top < t) t = top; if (bot > t + L.vis) t = bot - L.vis;
    t = clampi(t, 0, list_max_scroll());
    L.scroll_to = t; L.fling = 0;
    L.scroll.x = t << 16; L.scroll.v = 0;
    L.hl.x = L.y[i] << 16; L.hlh.x = L.h[i] << 16; L.hl.v = L.hlh.v = 0;
}
static int list_ok(int i);
static void list_move(int dir, int wrap)
{
    int s = L.sel, guard = 0;
    do { s += dir; if (s < 0 || s >= L.n) { if (!wrap) return; s = (s + L.n) % L.n; } } while (!list_ok(s) && ++guard < L.n);
    L.sel = s; list_show(s, 1);
}
static int list_tick(int dt)
{
    (void)dt;
    int held = tc.down && tc.mode == M_SCROLL;
    L.fling = 0;
    if (!held) { L.scroll.x = L.scroll_to << 16; L.scroll.v = 0; }
    if (L.n) { L.hl.x = L.y[L.sel] << 16; L.hlh.x = L.h[L.sel] << 16; }
    L.hl.v = L.hlh.v = 0;
    return 0;
}
static int list_row_at(int y) { int sy = (L.scroll.x >> 16) + y - L.top; for (int i = 0; i < L.n; i++) if (sy >= L.y[i] && sy < L.y[i + 1]) return i; return -1; }
/* ---------------------------------------------------------------- sections */
static int tab_of(const char *w) { for (int i = 0; i < g_ntabs; i++) if (s_has(g_tabs[i]->title, w)) return i; return -1; }
/* b222: the section list carries no subtitle any more. menu.c used to keep a v_sub (taken from section.sub or page.sub)
 * that no drawing code ever read -- the bar only ever shows status(title) -- so the whole thing was dead weight: the
 * strings in .rodata, and a string join of the first three row labels on every enter(). */
static void add_sect(const char *title, int icon, int kind, int t0, int t1)
{
    section *s = &sects[nsects++]; s->title = title; s->icon = icon; s->kind = kind; s->ntabs = 0;
    if (t0 >= 0) s->tabs[s->ntabs++] = t0; if (t1 >= 0) s->tabs[s->ntabs++] = t1;
}
void menu_init(const page *const *tabs, int n)
{
    g_tabs = tabs; g_ntabs = n; nsects = 0; can_init(); ui_init();
    looks_tab = tab_of("look");
    int used[16], tv = tab_of("video"), te = tab_of("expo"), tf = tab_of("focus"), to = tab_of("overlay"), ti = tab_of("interface"), tt = tab_of("tool"), ta = tab_of("about");
    if (ti < 0) ti = tab_of("display");
    for (int i = 0; i < 16; i++) used[i] = 0;
    add_sect("Film Simulation", PROC(ICON_FILM), SK_SHELF, looks_tab, -1);
    add_sect("Live LUT", PROC(ICON_LUT), SK_LUT, looks_tab, -1);
    if (looks_tab >= 0) used[looks_tab] = 1;
    if (tv >= 0) { add_sect("Video", IC_VIDEOCAM, SK_PAGES, tv, -1); used[tv] = 1; }
    if (te >= 0 || tf >= 0) { add_sect(te >= 0 && tf >= 0 ? "Exposure & Focus" : te >= 0 ? "Exposure" : "Focus", IC_EXPOSURE, SK_PAGES, te >= 0 ? te : tf, te >= 0 ? tf : -1); if (te >= 0) used[te] = 1; if (tf >= 0) used[tf] = 1; }
    if (to >= 0) { add_sect("Overlays", IC_CROP_FREE, SK_PAGES, to, -1); used[to] = 1; }
    if (ti >= 0) { add_sect("Interface", IC_TUNE, SK_PAGES, ti, -1); used[ti] = 1; }
    for (int i = 0; i < n && i < 16 && nsects < 10; i++) if (!used[i] && i != tt && i != ta) { add_sect(tabs[i]->title, tabs[i]->icon, SK_PAGES, i, -1); used[i] = 1; }
    if (tt >= 0) add_sect("Tools", IC_BUILD, SK_PAGES, tt, -1);
    if (ta >= 0) add_sect("About", PROC(ICON_INFO), SK_PAGES, ta, -1);
    sp = 0; stk[0].scr = SC_HOME; stk[0].sel = 0; stk[0].scroll = 0;
    for (int g = 0; g < SH_COUNT; g++) sh_group_at[g] = -1;
}
int menu_is_open(void) { return g_open || s9_is_open(); }   /* S9: */
int menu_compact(void) { return g_open && compact && !picker && !confirm && !adj; }
static int mr_pos = -1, m_dirty_top, peek_cleared;    /* scroll pos tracking, dirty top, peek clear flag */
static void enter(int fresh);
static void warm_page(int scr);                     /* b83: defined with the picker, called from enter() */
static int row_y(int i);
static void (*s9_ret)(int);                         /* S9: set while a NOVA screen runs on behalf of the S9 menu */
static void s9_return(int closed) { void (*r)(int) = s9_ret; s9_ret = 0; g_open = 0; app_draw = 0; picker = confirm = 0; adj = 0; sp = 0; if (r) r(closed); }   /* S9: */
static int force_classic;                           /* S9 (build 3): held MENU opens this menu even in the S9 style */
void menu_open_classic(void) { force_classic = 1; menu_open(); force_classic = 0; }
void menu_open(void)
{
    if (s9_enabled && !s9_ret && !force_classic) { s9_open(); return; }   /* S9: the S9-style menu replaces this one */
    g_open = 1; picker = confirm = 0; adj = 0; compact = 0; peek_cleared = 0; m_dirty_top = 0; tc.down = 0;
    sheet.x = sheet.v = 0; mr_pos = -2; enter(0);   /* b75: a fresh open must repaint every band once */
}
void menu_close(void) { g_open = 0; picker = confirm = 0; adj = 0; peek_cleared = 0; m_dirty_top = 0; app_draw = 0; if (stk[sp].scr == SC_APP) sp--;
    if (s9_ret) s9_return(1); else if (s9_is_open()) s9_close(); }   /* S9: */
void menu_run_app(void (*draw)(int, int, int, int, u32), int (*key)(u32))
{
    if (draw && !g_open && s9_is_open()) { g_open = 1; sp = 0; stk[0].scr = SC_HOME; s9_ret = s9_back_from_nova; }   /* S9: a tool started from the S9 menu */
    app_draw = draw; app_key = key; app_title = "Tools";
    if (draw && sp + 1 < 10) { stk[sp].sel = L.sel; stk[sp].scroll = L.scroll_to; sp++; stk[sp].scr = SC_APP; }
}
/* ---------------------------------------------------------------- building screens */
static void view_add(item *it, const page *pg, int idx) { if (nvr < MAXR) { vr[nvr].it = it; vr[nvr].pg = pg; vr[nvr].idx = (short)idx; nvr++; } }
static int skip_in_finetune(const item *it)
{
    if (it->type == IT_SUB && it->sub && s_has(it->sub->title, "librar")) return 1;   /* the look and LUT browsers: the shelf and Live LUT replace them */
    /* b227: under a Live LUT there is no film to vary and no look colour to gate (the LUT is the colour), so those two
     * rows are left out of its Fine-tune page -- everything else (WB, tone, mixer, grain, texture, opacity) applies. */
    if (!cfg.look && lut_shown > 0 && lut_shown <= n_luts) { if (s_has(it->label, "variant")) return 1; if (s_has(it->label, "Look colour")) return 1; }   /* b228: same test as ft_live(), not cfg.look -- a pending flip has not touched cfg.lut yet */
    return s_has(it->label, "LUT");                                                    /* LUT settings live in Live LUT */
}
static int knob_of(const item *it) { int r = it->max - it->min; if (r <= 0) r = 1; return (((clampi(*it->val, it->min, it->max) - it->min) << 12) / r) << 4; }
static void build_view(frame *f)
{
    nvr = 0;
    if (f->pg) { const page *p = f->pg; v_title = p->title; for (int i = 0; i < p->n; i++) view_add(&p->items[i], p, i); }
    else if (f->sect == SECT_FINETUNE) {
        v_title = "Fine-tune";
        /* b227: under a Live LUT the Strength row edits that LUT's opacity (the same 0..100 number the Live LUT page
         * shows), so the page starts from what the LUT page left and look_changed() hands edits back there. With a film
         * loaded nothing changes: cfg.look_strength is that film's own stored strength. */
        if (!cfg.look && lut_shown > 0 && lut_shown <= n_luts) cfg.look_strength = ui_lut_strength;
        if (looks_tab >= 0) { const page *p = g_tabs[looks_tab]; for (int i = 0; i < p->n; i++) if (!skip_in_finetune(&p->items[i])) view_add(&p->items[i], p, i); }
        while (nvr && vr[nvr - 1].it->type == IT_HEADER) nvr--;
    } else {
        const section *s = &sects[f->sect]; v_title = s->title;
        for (int k = 0; k < s->ntabs; k++) { const page *p = g_tabs[s->tabs[k]];
            if (k) { item *h = &hdr_items[k]; h->label = p->title; h->type = IT_HEADER; h->icon = -1; view_add(h, p, -1); }
            for (int i = 0; i < p->n; i++) view_add(&p->items[i], p, i); }
    }
    for (int i = 0; i < nvr; i++) { L.h[i] = vr[i].it->type == IT_HEADER ? HDR_H : ROW_H; const item *it = vr[i].it; knob[i].x = it->type == IT_TOGGLE && it->val && *it->val ? Q16(1) : 0; knob[i].v = 0;
        if (it->type == IT_INT && it->val && !is_wide_int(it)) knob[i].x = knob_of(it); }
    list_layout(nvr, P_X, P_W, LIST_Y, LIST_H);
}
static void build_lut(void)
{
    nlr = 0; lut_mode_item = 0;
    if (looks_tab >= 0) { const page *p = g_tabs[looks_tab]; for (int i = 0; i < p->n; i++) if (p->items[i].type == IT_CHOICE && s_has(p->items[i].label, "LUT")) lut_mode_item = &p->items[i]; }
    lr_kind[nlr] = LR_OFF; nlr++; lr_kind[nlr] = LR_STRENGTH; nlr++; lr_kind[nlr] = LR_BASE; nlr++; if (lut_mode_item) { lr_kind[nlr] = LR_MODE; nlr++; }
    /* b120: the table in use may be one the shelf owns and this list therefore hides - keep a row for it so the
     * screen never shows "Off" while a LUT is applied. It disappears as soon as another table is picked. */
    if (cfg.lut > 0 && cfg.lut <= n_luts && feat_lut_hidden(cfg.lut - 1)) { lr_kind[nlr] = LR_LUT; lr_val[nlr] = (short)(cfg.lut - 1); nlr++; }
    for (int k = 0; k < N_LUT_GROUPS; k++) {                     /* "On the card" first (Lumix: card LUTs are V-Log LUTs), then "Built-in" */
        int g = k == 0 ? N_LUT_GROUPS - 1 : k - 1, first = 1;
        if (k == 1) { lr_kind[nlr] = LR_HEADER; lr_val[nlr] = -2; nlr++; }
        for (int i = 0; i < n_luts && nlr < MAXR - 1; i++) if (lut_group[i] == g && !feat_lut_hidden(i)) { if (first) { lr_kind[nlr] = LR_HEADER; lr_val[nlr] = (short)g; nlr++; first = 0; } lr_kind[nlr] = LR_LUT; lr_val[nlr] = (short)i; nlr++; }
    }
    for (int i = 0; i < nlr; i++) L.h[i] = lr_kind[i] == LR_HEADER ? HDR_H : lr_kind[i] == LR_LUT ? LROW_H : ROW_H;
    list_layout(nlr, P_X, LUT_W, LIST_Y, LIST_H);
}
static void build_home(void)
{
    for (int i = 0; i < nsects; i++) L.h[i] = 1;                     /* touch pass: a grid of tiles; the list only carries the cursor */
    list_layout(nsects, HG_X, HG_W, 0, 1000); home_ft = 0;
}
static int list_ok(int i)
{
    switch (stk[sp].scr) { case SC_PAGE: return selectable(vr[i].it); case SC_LUT: return lr_kind[i] != LR_HEADER; default: return 1; }
}
/* the shelves */
static int film_cmp(int a, int b);
static int shelf_of(int f) { if (f > n_looks) return SH_CARD; if (f == 0) return SH_LUMIX; return can_spec(f)->shelf; }
static int shelf_fill(int g, int want)
{
    int at = 0; sh_group = g; sh_n = 0;
    if (g == SH_FAV) {                                               /* b184: every film with its saved bit set, in shelf order */
        for (int f = 1; f <= look_count() && sh_n < 160; f++) if (feat_fav(f)) { if (f == want) at = sh_n; sh_list[sh_n++] = f; }
    } else {
        if (g == SH_LUMIX) { if (want == 0) at = 0; sh_list[sh_n++] = 0; }
        for (int f = 1; f <= look_count() && sh_n < 160; f++) if (shelf_of(f) == g) sh_list[sh_n++] = f;
    }
    for (int i = 1; i < sh_n; i++) { int v = sh_list[i], j = i; while (j > 0 && film_cmp(sh_list[j - 1], v) > 0) { sh_list[j] = sh_list[j - 1]; j--; } sh_list[j] = v; }
    for (int i = 0; i < sh_n; i++) if (sh_list[i] == want) at = i;
    return at;
}
static int brand_rank(const char *b)
{
    static const char *const order[] = { "KODAK", "FUJIFILM", "CINESTILL", "ILFORD", "AGFA", "LOMOGRAPHY", "ROLLEI", "POLAROID", "NOVA LAB", "LUMIX" };
    for (int i = 0; i < 10; i++) { const char *a = order[i], *q = b; while (*a && *a == *q) a++, q++; if (!*a && !*q) return i; } return 10;
}
static int film_cmp(int a, int b)                 /* shelf order: brand as M-Film's shelf (Kodak first), then stock, then source */
{
    if (!a || !b) return a ? 1 : b ? -1 : 0;
    const filmspec *x = can_spec(a), *y = can_spec(b); int r = brand_rank(x->brand) - brand_rank(y->brand); if (r) return r;
    const char *p = x->stock, *q = y->stock; while (*p && *p == *q) p++, q++; if (*p != *q) return (u8)*p - (u8)*q;
    return a - b;
}
static int shelf_visible(int g) { if (g == SH_BW) return 0; if (g == SH_CARD) return look_count() > n_looks; return 1; }   /* b184: the favourites page always exists (it says how to fill itself) */
static void chips_layout(void)
{
    static const char *lab[3] = { "ISO", "PROCESS", "TYPE" }; const char *wide[3] = { "3200", "ECN-2", "Formula" }; int total = 0;
    for (int i = 0; i < 3; i++) { chip_w[i] = g_textb_w(&F_XS, lab[i], 24) + g_textb_w(&F_MDB, wide[i], 0) + 32; total += chip_w[i] + (i ? 10 : 0); }
    int x = 360 - total / 2; for (int i = 0; i < 3; i++) { chip_x[i] = x; chip_vx[i] = x + 12 + g_textb_w(&F_XS, lab[i], 24) + 8; x += chip_w[i] + 10; }
}
static void shelf_enter(void)
{
    int f = cfg.look; if (f < 0 || f > look_count()) f = 0;
    sh_target = shelf_fill(SH_FAV, f);                              /* b184: the film that is in the camera first -- on its
                                                                     * favourites page when it is saved there */
    if (f && (!sh_n || sh_list[sh_target] != f)) sh_target = shelf_fill(shelf_of(f), f);   /* no film: the favourites page itself */
    sh_pos.x = sh_target << 16; sh_pos.v = 0; chips_layout();   /* b91: no slide-in -- the shelf used to start 0.6 of a card to the left and spring back, which is the sideways drift on entry */
}
static void shelf_switch(int dir)
{
    int g = sh_group, guard = 0; sh_group_at[g] = sh_target;
    do { g = (g + dir + SH_COUNT) % SH_COUNT; } while (!shelf_visible(g) && ++guard < SH_COUNT);
    int cur = cfg.look; int at = shelf_fill(g, cur);
    sh_target = sh_group_at[g] >= 0 && sh_group_at[g] < sh_n ? sh_group_at[g] : at;
    sh_pos.x = sh_target << 16; sh_pos.v = 0;
}
static void load_film_ex(int f, int toggle)
{
    feat_look_set(f);                                                  /* b194: switch, keeping each film's own fine-tune */
    /* b183: `toggle` = the peek pill, which flips the film on and off. Those flips are coalesced (feat_look_toggle). */
    if (menu_is_open()) { if (toggle) feat_look_toggle(); else feat_look_defer(); }   /* b28: never apply from the key handler */
    else feat_apply_look();
}
static void load_film(int f) { load_film_ex(f, 0); }                /* b183: a shelf step, applied like before */
/* b144: "Try live" (DISP, the touch button, held Fn1) loads the film the cursor is on. Entering peek used to only set
 * `compact`, so the picture kept whatever had been loaded last and the strip showed a film that was not the one under
 * the cursor -- the label promised a live try of the highlighted film and delivered the previous one. Loading from the
 * key handler is safe: load_film() defers the apply to feat_tick. The Live LUT page keeps b108's rule (nothing is
 * applied on entry, the On/Off pill decides), so this only touches the shelf. */
static void peek_enter(void)
{
    if (stk[sp].scr == SC_SHELF && sh_n && sh_list[sh_target] != cfg.look) load_film(sh_list[sh_target]);
}
/* screen entry; fresh = 1 when pushed (not returning) */
static void enter(int fresh)
{
    frame *f = &stk[sp];
    switch (f->scr) {
    case SC_HOME: build_home(); break;
    case SC_PAGE: build_view(f); break;
    case SC_LUT: build_lut(); break;
    case SC_SHELF: if (fresh) shelf_enter(); break;
    default: break;
    }
    if (f->scr == SC_HOME || f->scr == SC_PAGE || f->scr == SC_LUT) {
        L.sel = clampi(f->sel, 0, L.n ? L.n - 1 : 0);
        if (fresh) { L.sel = 0; if (f->scr == SC_LUT) { L.sel = 0; for (int i = 0; i < nlr; i++) if (lr_kind[i] == LR_LUT && lr_val[i] == cfg.lut - 1) L.sel = i; } }
        if (L.n) { int g = 0; while (!list_ok(L.sel) && g++ < L.n) L.sel = (L.sel + 1) % L.n; }
        L.scroll_to = fresh ? 0 : f->scroll; if (L.n) list_show(L.sel, 1);
    }
    if (f->scr == SC_HOME || f->scr == SC_PAGE || f->scr == SC_LUT) warm_page(f->scr);   /* b83: fill the pool before the frame that shows this page */
    tc.down = 0; compact = 0; peek_cleared = 0; m_dirty_top = 0;
    pg_gen++;                                    /* b176: this is an entry frame; see render() in fw.c */
}
int menu_page_gen(void) { return pg_gen; }
static void push(int scr, int sect, const page *pg)
{
    if (sp + 1 >= 10) return;
    stk[sp].sel = L.sel; stk[sp].scroll = L.scroll_to; sp++;
    stk[sp].scr = scr; stk[sp].sect = sect; stk[sp].pg = pg; stk[sp].sel = 0; stk[sp].scroll = 0;
    enter(1);
}
static void pop(void) { if (stk[sp].scr == SC_APP) app_draw = 0; if (s9_ret && sp <= 1) { s9_return(0); return; } if (sp == 0) { menu_close(); return; } sp--; enter(0); }   /* S9: */
static void home(void) { if (s9_ret) { s9_return(0); return; } app_draw = 0; sp = 0; enter(0); }   /* S9: */
static void open_section(int i)
{
    if (i < 0 || i >= nsects) return;
    if (sects[i].kind == SK_SHELF) push(SC_SHELF, i, 0); else if (sects[i].kind == SK_LUT) push(SC_LUT, i, 0); else push(SC_PAGE, i, 0);
}
/* S9: */
const page *const *menu_pages(int *n) { *n = g_ntabs; return g_tabs; }
void menu_delegate(int what, const page *pg, void (*ret)(int))
{
    g_open = 1; picker = confirm = 0; adj = 0; compact = 0; tc.down = 0; sheet.x = sheet.v = 0; app_draw = 0;
    sp = 0; stk[0].scr = SC_HOME; stk[0].sel = 0; stk[0].scroll = 0; s9_ret = ret;
    int k = what == 0 ? SK_SHELF : SK_LUT;
    if (what == 2) { push(SC_PAGE, -1, pg); return; }
    for (int i = 0; i < nsects; i++) if (sects[i].kind == k) { open_section(i); return; }
    s9_return(0);
}
void menu_goto_tab(int t) { compact = 0; picker = confirm = 0; adj = 0; sp = 0; enter(0); for (int i = 0; i < nsects; i++) for (int k = 0; k < sects[i].ntabs; k++) if (sects[i].tabs[k] == t) { open_section(i); return; } }
/* b105/b106: held Fn1 on the camera's own screen lands on the films -- and not on the shelf page as it is drawn when
 * you walk into it, but on the state that page has after DISP ("Try live"): one strip, the picture left visible, the
 * arrows loading one film after another live. That is the whole of the peek mode: `compact`. Setting it here costs
 * nothing -- no page has to be built and no glyph has to be warmed, which is why the shelf is opened without
 * menu_open() (that one runs enter(0) on the home page and warm_page(SC_HOME), twelve strings read off the card
 * before the first frame). enter(1) resets compact, so it is set after push(). The home page is built lazily: if the
 * user backs out past the shelf, pop() calls enter(), which calls build_home() -- and only then are its glyphs warmed. */
/* b107: the two hold gestures (Fn1 = films, Fn2 = Live LUT) share everything but the section they land on. */
static int open_peek(int kind)
{
    if (menu_is_open()) return 0;
    if (s9_enabled) { menu_open(); return 0; }          /* the S9 style has its own menu: do not mix the two stacks */
    g_open = 1; picker = confirm = 0; adj = 0; compact = 0; tc.down = 0;
    sheet.x = sheet.v = 0; mr_pos = -2; app_draw = 0;
    sp = 0; stk[0].scr = SC_HOME; stk[0].sel = 0; stk[0].scroll = 0;
    for (int i = 0; i < nsects; i++) if (sects[i].kind == kind) { open_section(i); compact = 1; peek_enter(); return 1; }
    menu_close(); return 0;
}
void menu_open_shelf(void) { open_peek(SK_SHELF); }
/* ---------------------------------------------------------------- activation */
/* ---- touch pass: picker sheet (chips for short lists, a scrolling list of big rows for long ones) and adjust sheet ---- */
#define SHEET_TOP_MIN 72
#define CHIP_H 72
#define OPT_H 84
static int risky(const item *it) { return it && (it->flags & FL_DANGER); }
static int pick_rows(void) { return picker ? (picker->nch + pick_cols - 1) / pick_cols : 0; }
static int sheet_h(void)
{
    if (adj) return 252;
    if (confirm) return 214;
    if (!picker) return 0;
    int extra = pick_pend >= 0 ? 96 : 0;
    if (pick_list) return SCR_H - SHEET_TOP_MIN;
    return 84 + pick_rows() * (CHIP_H + GAP) + 12 + extra;
}
static int pick_list_vis(void) { return SCR_H - SHEET_TOP_MIN - 84 - (pick_pend >= 0 ? 96 : 8); }
static int pick_list_max(void) { int m = picker->nch * OPT_H - pick_list_vis(); return m > 0 ? m : 0; }
/* b87: the panel takes the whole lower screen (sheet_h() is SCR_H - SHEET_TOP_MIN for a long list), so every band
 * below its top edge holds nothing but the panel and the nine pixels either side of it. Composing the page into those
 * bands was a full text pass for pixels nobody can see, and it is most of what makes the sheet appear a band at a
 * time on a display that scans one band per write. Those bands get a flat surround instead and the sheet draws over
 * it. The top edge stays composed normally: that is where the rounded corner and the dimmed page still show. */
static int sheet_covers_band(void)
{
    if (!(picker || confirm || adj) || sheet.x < Q16(1)) return 0;
    int y = SCR_H - sheet_h(); if (y < SHEET_TOP_MIN) y = SHEET_TOP_MIN;
    int y0, y1; if (!g_rows(&y0, &y1)) return 0;
    return y0 >= y + 24 && y1 <= SCR_H;                        /* 24 = the border plus the 21 px corner radius */
}
static void pick_show(int k, int snap)
{
    (void)snap;
    if (!pick_list) return;
    int t = sh_scroll_to, top = k * OPT_H, vis = pick_list_vis();
    if (top < t) t = top; if (top + OPT_H > t + vis) t = top + OPT_H - vis;
    sh_scroll_to = clampi(t, 0, pick_list_max()); sh_fling = 0; sh_scroll.x = sh_scroll_to << 16; sh_scroll.v = 0;
}
/* b83: the layout decision split out, because the page now prewarms the pickers it carries and has to know which of
 * them will open as a long list (the expensive ones) before anything is clicked. */
static void pick_layout(const item *it, int *cols, int *chipw)
{
    int mw = 0; for (int k = 0; k < it->nch; k++) { int w = g_textb_w(&F_MDB, it->choices[k], 0); if (w > mw) mw = w; }
    int cw3 = (SCR_W - 48 - 2 * GAP) / 3, cw2 = (SCR_W - 48 - GAP) / 2;
    int c = mw + 64 <= cw3 ? 3 : mw + 64 <= cw2 ? 2 : 1;
    *cols = c; *chipw = c == 3 ? cw3 : cw2;
}
static int pick_is_list(const item *it)
{
    int c = 1, cw = 0; pick_layout(it, &c, &cw);
    return c == 1 || (it->nch + c - 1) / c > 3;
}
/* b83: read this page's picker glyphs while the page is painting, not on the click that opens the sheet.
 *
 * open_picker() used to call cn_warm() itself, i.e. the camera was fetching from the card during the very frame that
 * had to show the panel -- the "loading" the sheet still had after b80 removed its animation. The two shapes a sheet
 * can take draw their options in different faces (a long list in F_ROW, a row of chips in F_MDB) and their title in
 * F_LG, so each picker is prewarmed in the face it will actually use -- one copy, not both. That still covers every
 * sheet this page can open, and the pool holds five or six of them. */
static void warm_page(int scr)
{
    /* b85: the screen comes in as an argument. It used to be read back from stk[sp].scr inside, which is the same
     * value only because push() writes it before enter() -- one refactor away from warming the wrong page, and a
     * silent failure of the whole mechanism.
     *
     * b89: one cn_warm() call per string was the mistake. cn_warm() opens and closes the glyph file every time it is
     * called, so the price of prewarming is set by the number of CALLS, not the number of glyphs: b88 warmed twelve
     * home titles with twelve opens and a page with twenty-odd, all of it synchronous inside enter(), i.e. exactly
     * before the first frame. That is the pause -- a hitch where there used to be only the band-by-band roll. The
     * glyphs were always the cheap part; collecting them per face first and opening once turns twenty-odd opens into
     * three, and the same read that took a couple of hundred milliseconds lands inside one frame's budget. */
    if (scr == SC_HOME) {
        const char *tv[16]; int n = 0;
        for (int i = 0; i < nsects && n < 16; i++) tv[n++] = sects[i].title;
        if (n) cn_warm(&F_MDB, tv, n);
        return;
    }
    if (scr != SC_PAGE && scr != SC_LUT) return;

    const char *lg[6], *row[72], *mdb[24];
    int nlg = 0, nrow = 0, nmdb = 0;
    /* pickers first: they are the proven case, so they must get the pool before the row labels can crowd them out */
    for (int i = 0; i < nvr + 1; i++) {
        item *it = i < nvr ? vr[i].it : (scr == SC_LUT ? lut_mode_item : 0);
        if (!it || it->type != IT_CHOICE || !it->choices || it->nch <= 3) continue;   /* three or fewer: a tap cycles, no sheet */
        int c = 1, cw = 0; pick_layout(it, &c, &cw);         /* measured once: pick_is_list() would measure again */
        int is_list = c == 1 || (it->nch + c - 1) / c > 3;
        if (nlg < 6) lg[nlg++] = it->label;
        for (int k = 0; k < it->nch; k++) {
            if (is_list) { if (nrow < 72) row[nrow++] = it->choices[k]; }
            else         { if (nmdb < 24) mdb[nmdb++] = it->choices[k]; }
        }
    }
    /* then this first screen's row labels. A row is drawn in F_ROW -- label_fit measures in F_ROW and only falls back
     * to F_MDB when the text does not fit -- and F_ROW's prefilled prefix is a hundred glyphs. */
    for (int i = 0; i < nvr; i++) {
        item *it = vr[i].it; if (!it || it->type == IT_HEADER) continue;
        int y = row_y(i); if (y + L.h[i] < L.top - 2 || y > L.top + L.vis + 2) continue;   /* off the first screen */
        if (nrow < 72) row[nrow++] = it->label;
    }
    if (nlg)  cn_warm(&F_LG,  lg,  nlg);
    if (nmdb) cn_warm(&F_MDB, mdb, nmdb);
    if (nrow) cn_warm(&F_ROW, row, nrow);
}
static void open_picker(item *it)
{
    picker = it; pick_sel = it->val ? clampi(*it->val, 0, it->nch - 1) : 0; pick_pend = -1;
    pick_layout(it, &pick_cols, &pick_chip_w);
    pick_list = pick_cols == 1 || pick_rows() > 3;
    if (pick_list) { pick_cols = 1; sh_scroll_to = 0; pick_show(pick_sel, 1); if (pick_sel > 1) { sh_scroll_to = clampi((pick_sel - 1) * OPT_H, 0, pick_list_max()); sh_scroll.x = sh_scroll_to << 16; } }
    /* b81: the sheet now appears instantly, so anything it has to fetch from the card arrives late and shows up as the
     * panel unrolling band by band -- the old slide-in, in the wrong direction. b83: warm_page() has already put this
     * page's long lists in the pool, so these two calls usually find everything and touch nothing. They stay for the
     * paths that never see a page -- a sheet opened from a preview card or from the LUT page's own controls. */
    { const char *t = it->label; cn_warm(&F_LG, &t, 1); }
    if (pick_list) cn_warm(&F_ROW, it->choices, it->nch);
    else           cn_warm(&F_MDB, it->choices, it->nch);
}
static void pick_apply(int k)
{
    item *it = picker; picker = 0; pick_pend = -1;
    if (it && it->val && k >= 0 && k < it->nch && *it->val != k) { *it->val = k; if (it->changed) it->changed(it); }
}
static void lut_op_changed(item *it) { (void)it; if (cfg.lut) feat_apply_engine(); }
static item lut_op_item = { "Opacity", IT_INT, 0, IC_LAYERS, &ui_lut_strength, 0, 0, 0, 100, 10, "%", lut_op_changed, 0, "0% = the base only (camera style, or plain V-Log L), 100% = the full LUT", 0 };
static int rep_mult = 1;
static void set_int(item *it, int v)
{
    int st = it->step ? it->step : 1; v = clampi(v, it->min, it->max); v = it->min + (v - it->min + (v >= it->min ? st / 2 : 0)) / st * st; v = clampi(v, it->min, it->max);
    if (it->val && *it->val != v) { *it->val = v; if (it->changed) it->changed(it); }
}
static void open_adjust(item *it) { adj = it; const char *t = it->label; cn_warm(&F_LG, &t, 1); }   /* b81: sheet title, bulk-fetched before the frame */
#define ADJ_TRACK_X 160
#define ADJ_TRACK_W 400
static void adj_from_x(int x)
{
    if (!adj || !adj->val) return; int r = adj->max - adj->min, k = clampi(x - ADJ_TRACK_X, 0, ADJ_TRACK_W);
    set_int(adj, adj->min + (r <= 4000000 ? k * r / ADJ_TRACK_W : r / ADJ_TRACK_W * k));
}
static void activate(item *it, int from_touch_x)
{
    if (!it) return;
    if (it->flags & FL_RESEARCH) { menu_toast("Not available yet: still being researched", 1800); return; }
    switch (it->type) {
    case IT_TOGGLE: change(it, 1); break;
    case IT_CHOICE: if (it->nch <= 3 && from_touch_x < 0) change(it, 1); else open_picker(it); break;
    case IT_ACTION: if ((it->flags & FL_DANGER) || s_has(it->label, "restore default")) { confirm = it; conf_focus = 1; const char *t = it->label; cn_warm(&F_LG, &t, 1); } else if (it->changed) it->changed(it); break;   /* b81: confirm title, bulk-fetched */
    case IT_SUB: if (it->sub) push(SC_PAGE, -1, it->sub); break;
    case IT_INT: if (from_touch_x >= 0 && it->val) { open_adjust(it); break; }
        if (from_touch_x < 0 && it->val) { int st = it->step ? it->step : 1; if (*it->val + st > it->max) { *it->val = it->min; if (it->changed) it->changed(it); } else change(it, 1); } break;
    default: break;
    }
}
/* b116: the arrows apply at once again. b112/b113 deferred the apply until the arrows went quiet, to hide the cost of
 * a .cube that was not converted yet -- but that is exactly what the user saw as "the picture freezes while the bar
 * still moves, then it races through them". The cost itself is gone: the card now carries .GX3 tables (2203 bytes,
 * read straight into the section by feat_lut_table) instead of ~1 MB .cube text, so one apply is a few milliseconds
 * and there is nothing left to hide. Do not reintroduce a delay here without measuring p_ticks() first. */
/* b227: u2s() went with the "slow apply" toast -- nothing applies synchronously from this page any more. */
/* b183: the peek pill defers the flip to feat_tick (feat_lut_toggle), so a run of flips costs one apply, not one
 * per tap. The picture and the pill are the feedback; no toast, or every frame of the peek would be a full repaint. */
static void lut_pill(int idx) { int want = idx < 0 ? 0 : idx + 1; feat_lut_toggle(want); lut_shown = want; }
/* b227: when nothing is waiting to be applied, cfg.lut is the truth again (a LUT that fails to load clears it, and
 * a stashed film restored under an LUT changes nothing here but keeps the two in step). */
static void lut_sync(void) { if (!feat_look_defer_pending()) lut_shown = cfg.lut; }
static void lut_set_q(int idx, int quiet)
{
    /* b227: the arrows used to apply the LUT synchronously, one full rebuild per tap, while the film shelf has deferred
     * and coalesced its steps since b182 -- that difference is the stutter felt when flipping quickly between the two
     * peek screens. Same machinery for both now: feat_lut_toggle() parks the choice and feat_tick's leading/trailing
     * edge (look_window) runs it, so a quick run of taps costs one or two applies instead of one per tap. The name goes
     * to the toast right away, from the target, because cfg.lut is only written when the apply runs. */
    int want = idx < 0 ? 0 : idx + 1;
    feat_lut_toggle(want);
    lut_shown = want;
    if (quiet) return;
    menu_toast(want && want <= n_luts ? lut_name[want - 1] : "Live LUT off", 1200);
}
static void lut_set(int idx) { lut_set_q(idx, 0); }
/* b107: held Fn2 on the camera's own screen lands on the Live LUT page in the same peek state: the picture stays
 * visible, one bar at the bottom, every arrow press applying a LUT at once. build_lut() lists "On the card" first, so
 * the card's own .cube files are four rows from the top. The cursor starts on the first LUT (or on the one that is on)
 * but nothing is applied: b108's On/Off pill decides, so a LUT the user switched off stays off the next time. */
void menu_open_lut(void)
{
    if (!open_peek(SK_LUT) || !compact || lut_shown > 0) return;
    for (int k = 0; k < nlr; k++) if (lr_kind[k] == LR_LUT) { L.sel = k; list_show(k, 1); return; }
}
static void lut_activate(int r, int dx)
{
    switch (lr_kind[r]) {
    case LR_OFF: lut_set(-1); break;
    case LR_STRENGTH: { int o = ui_lut_strength; ui_lut_strength = clampi(ui_lut_strength + (dx ? dx : 1) * 10, 0, 100); if (!dx && o == 100) ui_lut_strength = 0;
        if (ui_lut_strength != o && lut_shown > 0) feat_apply_engine(); break; }       /* the live table follows the strength */
    case LR_MODE: if (lut_mode_item) change(lut_mode_item, dx ? dx : 1); break;
    case LR_BASE: if (cfg.lut > 0 && feat_lut_is_card(cfg.lut - 1)) { feat_lut_set_base(cfg.lut - 1, !feat_lut_base(cfg.lut - 1)); menu_toast(feat_lut_base(cfg.lut - 1) ? "Base V-Log L: the LUT gets V-Log input" : "Base camera style: on top of the Photo Style", 1600); }
                  else menu_toast("Built-in LUTs are Rec.709 LUTs: base camera style", 1600); break;
    case LR_LUT: lut_set(lut_shown == lr_val[r] + 1 ? -1 : lr_val[r]); break;
    }
}
/* ---------------------------------------------------------------- keys */
/* b52: turn the help page in the preview card -- PLAY, or a tap on the pager line */
static void help_turn(const item *it)
{
    if (!it || !it->help || hp_it != it) return;
    if (hp_more) hp_pg++; else if (hp_pg) hp_pg = 0;
}
static void key_page(u32 k)
{
    item *it = L.n ? vr[L.sel].it : 0;
    if (k & K_UP) list_move(-1, 1);
    if (k & K_DOWN || k & K_DIAL) list_move(1, 1);
    if (k & K_LEFT) { if (it && (it->type == IT_TOGGLE || it->type == IT_CHOICE || it->type == IT_INT)) change(it, -1); else pop(); }
    if (k & K_RIGHT) { if (it && (it->type == IT_TOGGLE || it->type == IT_CHOICE || it->type == IT_INT)) change(it, 1); else if (it && it->type == IT_SUB) activate(it, -1); }
    if (k & K_MENU) activate(it, -1);
    if (k & K_PLAY) help_turn(it);
}
static void key_lut(u32 k)
{
    int r = L.sel;
    if (k & K_UP) list_move(-1, 1);
    if (k & K_DOWN || k & K_DIAL) list_move(1, 1);
    if (k & (K_LEFT | K_RIGHT)) {
        int d = k & K_LEFT ? -1 : 1;
        if (lr_kind[r] == LR_STRENGTH || lr_kind[r] == LR_MODE || lr_kind[r] == LR_BASE) lut_activate(r, d);
        else { int i = r + d; while (i >= 0 && i < nlr && lr_kind[i] != LR_HEADER) i += d; if (i >= 0 && i < nlr) { L.sel = i; list_move(1, 0); } else if (d < 0) { L.sel = 1; list_move(-1, 0); } }
    }
    if (k & K_MENU) lut_activate(r, 0);
}
static void shelf_step(int d) { int t = sh_target + d; if (t < 0 || t >= sh_n) return; sh_target = t; }   /* b92: no overshoot bounce at either end */
static void shelf_load(void)
{
    if (!sh_n) return; int f = sh_list[sh_target];
    if (f == cfg.look && f) { load_film(0); menu_toast("Film unloaded: camera style", 1500); return; }
    load_film(f); sh_pos.x = sh_target << 16; sh_pos.v = 0;
}
/* b215: the film detail screen is gone and its one action worth keeping -- the favourite bit -- moved onto the shelf.
 * PLAY (and AF/AE lock, which opened the detail before) saves / unsaves the film under the cursor. No toast: the pill
 * on the name block changes and a toast would keep menu_animating() true for its whole life (the b182/b183 lesson).
 * On the favourites page the list it was reached from has to follow, so the cursor is put back inside it here, before
 * the shelf is drawn again (b184's code, unchanged). Film 0 on the LUMIX page is the camera style and has no bit. */
static void shelf_fav(void)
{
    if (!sh_n) return;
    int f = sh_list[clampi(sh_target, 0, sh_n - 1)];
    if (f < 1) return;
    feat_fav_toggle(f);
    if (sh_group == SH_FAV) { shelf_fill(SH_FAV, f); if (sh_target >= sh_n) sh_target = sh_n ? sh_n - 1 : 0; sh_pos.x = sh_target << 16; sh_pos.v = 0; }
}
/* b216: Fine-tune from the shelf. The detail screen that held the button went in b215 and the home card's button is a
 * long way round, so Fn1 tunes the film under the cursor. It is loaded first when it is not the active one: load_film()
 * defers the apply to feat_tick (b28), but cfg.look is already the new film, so the page opens on the right values. */
static void shelf_tune(void)
{
    if (!sh_n) return;
    int f = sh_list[clampi(sh_target, 0, sh_n - 1)];
    if (f < 1) return;                                          /* 0 on the LUMIX page is the camera style: nothing to tune */
    if (f != cfg.look) load_film(f);
    push(SC_PAGE, SECT_FINETUNE, 0);
}
static void key_shelf(u32 k)
{
    if (k & K_LEFT) shelf_step(-1);
    if (k & (K_RIGHT | K_DIAL)) shelf_step(1);
    if (k & K_UP) shelf_switch(-1);
    if (k & K_DOWN) shelf_switch(1);
    if (k & K_MENU) shelf_load();
    if (k & K_FN1) shelf_tune();                          /* b216: was nowhere -- the detail screen's button is gone */
    if (k & (K_PLAY | K_AFAE)) shelf_fav();                  /* b215: was "open the film detail" */
}
/* home (touch pass): the film card (with its Fine-tune button) and a block of tiles sized by how often each is used */
static int tile_band(int i)                            /* 0 the Live LUT, 1 Video / Exposure & Focus, 2 the rest */
{
    return i <= 1 ? 0 : i <= 3 ? 1 : 2;
}
static void tile_rect(int i, int *x, int *y, int *w, int *h)          /* i: section 1..nsects-1 */
{
    /* b234: area follows use, not arithmetic. The film card keeps the whole left column, and of the eight pages the
     * Live LUT is the one people come back to shot after shot, so it gets a single 484 x 160 block across the top;
     * Video and Exposure & Focus are set once a session and share a 96 px band; Overlays, Interface, Tools and About
     * are configured once and then left alone, so they sit as four 112 x 104 cells at the bottom. Band heights come
     * out of the 384 px between HOME_TOP and HOME_BOT (less the 12 px gaps) in the ratio 160 : 96 : 104, and a band
     * with no sections hands its share to the others. */
    static const int BW[3] = { 160, 96, 104 };
    int cnt[3] = { 0, 0, 0 }, sum = 0, nb = 0, top[3], hh[3];
    for (int k = 1; k < nsects; k++) cnt[tile_band(k)]++;
    for (int b = 0; b < 3; b++) if (cnt[b]) { sum += BW[b]; nb++; }
    if (!sum) { *x = HG_X; *y = HOME_TOP; *w = HG_W; *h = HOME_BOT - HOME_TOP; return; }
    int avail = (HOME_BOT - HOME_TOP) - (nb - 1) * GAP, cum = 0, prev = 0, yy = HOME_TOP;
    for (int b = 0; b < 3; b++) {
        if (!cnt[b]) { top[b] = yy; hh[b] = 0; continue; }            /* an empty band costs no gap and keeps its neighbours taller */
        cum += BW[b]; int end = avail * cum / sum;
        top[b] = yy; hh[b] = end - prev; yy += hh[b] + GAP; prev = end;
    }
    int b = tile_band(i), k = 0;
    for (int j = 1; j < i; j++) if (tile_band(j) == b) k++;            /* where in its band */
    int cols = cnt[b] > 4 ? 4 : cnt[b]; if (cols < 1) cols = 1;
    int rows = (cnt[b] + cols - 1) / cols, r = k / cols, c = k % cols;
    int left = cnt[b] - r * cols, m = left < cols ? (left < 1 ? 1 : left) : cols;
    int cw = (HG_W - (m - 1) * GAP) / m, chh = (hh[b] - (rows - 1) * GAP) / rows;
    *w = cw; *x = HG_X + c * (cw + GAP); *y = top[b] + r * (chh + GAP); *h = chh;
}
#define FT_H 96                                       /* the card's Fine-tune button zone */
static void home_rect(int c, int *x, int *y, int *w, int *h)
{
    if (c < 0) { *x = HC_X; *y = HC_Y + HC_H - FT_H; *w = HC_W; *h = FT_H; return; }
    if (c == 0) { *x = HC_X; *y = HC_Y; *w = HC_W; *h = HC_H - FT_H; return; }
    tile_rect(c, x, y, w, h);
}
/* arrow keys on the home grid: the nearest element in that direction; one that overlaps the current one across the
 * direction of travel wins over one that does not (the card's right neighbour is the first tile of its row) */
/* b228: nothing on the home grid draws the list bar, but list_tick() still springs it, so every cursor move there
 * called the menu "animating" for ~200 ms -- ten bands a frame with no pixel to change. Park it on the selection. */
static void hl_park(void) { if (L.n) { L.hl.x = L.y[L.sel] << 16; L.hl.v = 0; L.hlh.x = L.h[L.sel] << 16; L.hlh.v = 0; } }
static void home_move(int dx, int dy)
{
    int cur = home_ft ? -1 : L.sel, best = -99, bd = 1 << 30, ax, ay, aw, ah; home_rect(cur, &ax, &ay, &aw, &ah);
    for (int c = ft_live() ? -1 : 0; c < nsects; c++) { if (c == cur) continue; int bx, by, bw, bh; home_rect(c, &bx, &by, &bw, &bh);
        int along = dx ? (dx > 0 ? bx - (ax + aw) : ax - (bx + bw)) : (dy > 0 ? by - (ay + ah) : ay - (by + bh)); if (along < -4) continue;
        int ov = dx ? (by < ay + ah && by + bh > ay) : (bx < ax + aw && bx + bw > ax);
        int across = ov ? 0 : dx ? ABS((by + bh / 2) - (ay + ah / 2)) : ABS((bx + bw / 2) - (ax + aw / 2));
        int d = along * 4 + across * 2 + (ov ? (dx ? by : bx) / 8 : 0); if (d < bd) { bd = d; best = c; } }
    if (best != -99) { home_ft = best < 0; if (best >= 0) L.sel = best; hl_park(); }
}
static void key_home(u32 k)
{
    /* b227: `tunable` = a film or a Live LUT is running -- both have something the Fine-tune page can edit, and both
     * draw the button, so every place that used to test cfg.look only tests this instead. */
    int tunable = ft_live();
    if (!tunable) home_ft = 0;                                   /* b223: the button is not there without one of them */
    if (k & K_FN1) { if (tunable) push(SC_PAGE, SECT_FINETUNE, 0); return; }   /* b216: the same page the card's button opens */
    if (k & K_UP) home_move(0, -1);
    if (k & K_DOWN) home_move(0, 1);
    if (k & K_LEFT) home_move(-1, 0);
    if (k & K_RIGHT) home_move(1, 0);
    if (k & K_DIAL) { if (home_ft) { home_ft = 0; L.sel = 1 % nsects; } else if (L.sel == 0 && tunable) home_ft = 1; else L.sel = (L.sel + 1) % nsects; hl_park(); }
    if (k & K_MENU) { if (home_ft && tunable) push(SC_PAGE, SECT_FINETUNE, 0); else open_section(L.sel); }
}
static void key_picker(u32 k)
{
    item *it = picker; int n = it->nch, c = pick_list ? 1 : pick_cols;
    if (k & K_UP) pick_sel = pick_sel - c >= 0 ? pick_sel - c : pick_list ? n - 1 : pick_sel;
    if (k & K_DOWN) pick_sel = pick_sel + c < n ? pick_sel + c : pick_list ? 0 : pick_sel;
    if (k & K_DIAL) pick_sel = (pick_sel + 1) % n;
    if (!pick_list && (k & K_LEFT)) pick_sel = (pick_sel + n - 1) % n;
    if (!pick_list && (k & K_RIGHT)) pick_sel = (pick_sel + 1) % n;
    if (k & (K_UP | K_DOWN | K_DIAL | K_LEFT | K_RIGHT)) { if (pick_pend >= 0) pick_pend = pick_sel; pick_show(pick_sel, 0); }
    if ((k & K_MENU) || (pick_list && (k & K_RIGHT))) { if (risky(it) && pick_pend != pick_sel) pick_pend = pick_sel; else pick_apply(pick_sel); return; }
    if (k & (K_FN2 | K_HALF) || (pick_list && (k & K_LEFT))) { picker = 0; pick_pend = -1; }
}
static void key_adjust(u32 k)
{
    if (k & (K_LEFT | K_DOWN)) change(adj, -1);
    if (k & (K_RIGHT | K_UP | K_DIAL)) change(adj, 1);
    if (k & (K_MENU | K_FN2 | K_HALF)) adj = 0;
}
static int peek_film_step(int d)
{
    shelf_step(d);
    /* b185: the shelf is not drawn in the preview, but its spring keeps running after sh_target -- and the spring, not
     * the film apply, is what kept a fast flick stuttering. menu_animating() reads this pair (bits 0x0010/0x0020) and
     * render() skips the band hash whenever the menu counts as animating, so every step restarted a ten-band, 1.38 MB
     * frame -- every frame -- for the ~200 ms the spring needs. Flicking through films never let it finish, so the
     * picture was recomposed ten times over while the camera was trying to render live view. Put the strip where the
     * cursor already is on the step itself; exiting the preview then lands on the right film instead of sliding to it. */
    sh_pos.x = sh_target << 16; sh_pos.v = 0;
    if (sh_n) { load_film(sh_list[sh_target]); } return 1;
}
/* b108: the On/Off pill. Both peek pages can leave the effect on the picture or take it off, and the choice stays
 * where it was left: it is cfg.look / cfg.lut, i.e. the same two values the full pages write, so it survives a power
 * cycle and the next hold gesture opens on "Off" instead of applying something behind the user's back. */
static void peek_toggle(void)
{
    int s = stk[sp].scr;
    if (s == SC_SHELF) {
        /* b183: no toast. The picture itself and the status pill already say on or off, and a toast keeps
         * menu_animating() true for its whole life -- a ten-band repaint on every frame while the pill is flipped
         * back and forth. That, more than the apply, is what made flipping feel like a freeze. */
        if (cfg.look) load_film_ex(0, 1);
        else if (sh_n) load_film_ex(sh_list[sh_target], 1);
        return;
    }
    if (s == SC_LUT) {
        if (lut_shown > 0) lut_pill(-1);
        else if (L.n && lr_kind[L.sel] == LR_LUT) lut_pill(lr_val[L.sel]);
    }
}
static void key_peek(u32 k)
{
    int s = stk[sp].scr;
    if (k & (K_DISP | K_FN2 | K_MENU)) { compact = 0; return; }
    if (s == SC_SHELF) { if (k & (K_UP | K_DOWN)) { peek_toggle(); return; } if (k & K_LEFT) peek_film_step(-1); if (k & (K_RIGHT | K_DIAL)) peek_film_step(1); return; }
    if (s == SC_LUT) {
        if (k & (K_UP | K_DOWN)) { peek_toggle(); return; }
        int d = k & K_LEFT ? -1 : k & (K_RIGHT | K_DIAL) ? 1 : 0;
        if (!d) return;
        list_move(d, 0);
        if (lr_kind[L.sel] == LR_LUT) lut_set_q(lr_val[L.sel], 1);         /* b116: apply at once -- a .GX3 read is a few ms */
        return;
    }
    if (s == SC_PAGE) { item *it = vr[L.sel].it; if (k & K_UP) list_move(-1, 1); if (k & K_DOWN) list_move(1, 1); if (k & K_LEFT) change(it, -1); if (k & (K_RIGHT | K_DIAL)) change(it, 1); }
}
void menu_key(u32 k, u32 held)
{
    (void)held;
    if (!g_open && s9_is_open()) { s9_key(k, held); return; }   /* S9: */
    if (!g_open) return;
    if (k) touch_mode = 0;                                           /* the hints follow the input used last */
    if (k & K_HALF) { menu_close(); return; }
    if (stk[sp].scr == SC_APP) { if ((k & K_FN2) || (app_key && !app_key(k))) pop(); return; }
    if (confirm) { if (k & (K_UP | K_DOWN | K_RIGHT | K_DIAL)) conf_focus = !conf_focus;
        if (k & K_MENU) { item *it = confirm; confirm = 0; if (conf_focus && it->changed) it->changed(it); } else if (k & (K_FN2 | K_LEFT)) confirm = 0; return; }
    if (adj) { key_adjust(k); return; }
    if (picker) { key_picker(k); return; }
    if (compact) { key_peek(k); return; }
    if (k & K_DISP) { compact = 1; peek_enter(); return; }
    if (k & K_FN2) { pop(); return; }
    switch (stk[sp].scr) {
    case SC_HOME: key_home(k); break;
    case SC_PAGE: key_page(k); break;
    case SC_LUT: key_lut(k); break;
    case SC_SHELF: key_shelf(k); break;
    }
}
/* ---------------------------------------------------------------- touch (touch pass, night 4)
 * Every screen registers its targets while it draws (ui_hit, first band of the frame), so what is on screen is exactly
 * what can be hit. Press: the target under the finger (or the nearest within TOUCH_SLOP) shows its pressed state.
 * Release on the same target = tap; moving more than DRAG_TH px turns the touch into a drag: vertical in a list scrolls
 * (momentum, rubber band), horizontal on a number row scrubs the value, from the left edge goes back, elsewhere on a section
 * page switches section; a release off the target cancels. Steppers repeat while held (380 ms, then faster). */
#define HT(t, i) ((t) << 12 | ((i) & 0xfff))
enum { T_ROW = 1, T_TILE, T_CARD, T_FT, T_OPT, T_OK, T_CANCEL, T_DONE, T_SCRIM, T_MINUS, T_PLUS, T_SLIDE, T_SHTAB, T_CAN, T_INFO, T_PEEK, T_HPG, T_APPBK };
static int section_page(void) { const frame *f = &stk[sp]; return f->scr == SC_PAGE && !f->pg && f->sect >= 0 && f->sect < nsects && !s9_ret; }
static int section_next(int d) { for (int i = stk[sp].sect + d; i >= 0 && i < nsects; i += d) if (sects[i].kind == SK_PAGES) return i; return -1; }
static void section_step(int d)
{
    int i = section_next(d); if (i < 0) { menu_toast(d > 0 ? "Last section" : "First section", 700); return; }
    if (sp > 0 && stk[sp - 1].scr == SC_HOME) stk[sp - 1].sel = i;
    stk[sp].sect = i; stk[sp].sel = 0; stk[sp].scroll = 0; enter(1);
}
static int in_list(int x, int y) { return y >= L.top && y < L.top + L.vis && x >= L.x && x < L.x + L.w; }
static int pressed_id(void)
{
    if (!tc.down || tc.id < 0 || tc.mode == M_SLIDER || (tc.drag && tc.mode != M_NONE)) return -1;
    return !tc.drag || ui_hit_find(tc.x, tc.y, TOUCH_SLOP, 0) == tc.id ? tc.id : -1;
}
static int scrub_value(const item *it, int sval, int dx)
{
    if (!is_wide_int(it)) return sval + dx * (it->max - it->min) / 300;
    int st = it->step ? it->step : 1, n = dx / 8; n += n * ABS(dx) / 120; return sval + n * st;
}
static int ui_sig(void) { return stk[sp].scr | sp << 4 | (picker != 0) << 8 | (confirm != 0) << 9 | (adj != 0) << 10 | compact << 11 | (int)(stk[sp].sect & 0xff) << 12; }
static void fire(int id, int x, int y)
{
    int t = id >> 12, i = id & 0xfff, s = stk[sp].scr, sig = ui_sig();
    if (id == UI_BACK) { if (sp > 0 || s9_ret) pop(); }
    else if (id == UI_PEEK) compact = 1;
    else if (id == UI_CLOSE) { menu_close(); return; }
    else switch (t) {
    case T_ROW:
        if (s == SC_PAGE && i < nvr) { item *it = vr[i].it; L.sel = i; activate(it, x); }
        else if (s == SC_LUT && i < nlr) { L.sel = i;
            if (lr_kind[i] == LR_STRENGTH) open_adjust(&lut_op_item); else if (lr_kind[i] == LR_MODE && lut_mode_item) open_picker(lut_mode_item); else lut_activate(i, lr_kind[i] == LR_BASE ? 1 : 0); }
        break;
    case T_TILE: L.sel = i; home_ft = 0; open_section(i); break;
    case T_CARD: L.sel = 0; home_ft = 0; open_section(0); break;
    case T_FT: if (!ft_live()) break; home_ft = s == SC_HOME; push(SC_PAGE, SECT_FINETUNE, 0); break;
    case T_OPT: if (picker) { pick_sel = i; if (risky(picker)) pick_pend = i; else pick_apply(i); } break;
    case T_OK: if (confirm) { item *it = confirm; confirm = 0; if (it->changed) it->changed(it); } else if (picker && pick_pend >= 0) pick_apply(pick_pend); break;
    case T_CANCEL: confirm = 0; picker = 0; pick_pend = -1; break;
    case T_APPBK: pop(); break;                             /* b225: the Back pill of a full-bleed app page */
    case T_DONE: case T_SCRIM: if (t == T_SCRIM && i) break; adj = 0; picker = 0; confirm = 0; pick_pend = -1; break;
    case T_MINUS: case T_PLUS: if (adj) { int st = adj->step ? adj->step : 1; set_int(adj, *adj->val + (t == T_PLUS ? 1 : -1) * st * rep_mult); } break;
    case T_SHTAB: if (i != sh_group && shelf_visible(i)) { int g = 0; while (sh_group != i && g++ < SH_COUNT) shelf_switch(i > sh_group ? 1 : -1); } break;
    case T_CAN: { int d = i - 8; if (!d) shelf_load(); else sh_target = clampi(sh_target + d, 0, sh_n - 1); } break;
    case T_INFO: shelf_fav(); break;                       /* b215: the name block saves the film (it opened the detail before) */
    case T_PEEK: if (i == 3) { compact = 1; peek_enter(); } else if (i == 5) peek_toggle(); else if (i == 0) key_peek(K_LEFT); else if (i == 1) key_peek(K_RIGHT); else compact = 0; break;
    case T_HPG: if (s == SC_PAGE && L.n) help_turn(vr[L.sel].it); break;
    }
    if (ui_sig() != sig) { tap_t = now; tap_x = x; tap_y = y; }
}
static int drag_mode(void)
{
    int s = stk[sp].scr;
    if (compact) return tc.axis == 1 ? M_SWIPE : M_NONE;
    if (picker && pick_list && tc.axis == 2 && tc.y0 >= SHEET_TOP_MIN + 84) return M_SHEET;
    if (picker || confirm || adj) return M_NONE;
    if (tc.axis == 1 && tc.x0 < EDGE_W && (sp > 0 || s9_ret || s == SC_HOME)) return M_EDGE;   /* b233: home has no close button */
    if ((s == SC_PAGE || s == SC_LUT) && in_list(tc.x0, tc.y0)) {
        if (tc.axis == 2) return M_SCROLL;
        if (tc.kind & HK_SCRUB) return M_SCRUB;
        if (s == SC_PAGE && section_page()) return M_SWIPE;
        return M_NONE; }
    if (s == SC_PAGE && tc.axis == 1 && section_page()) return M_SWIPE;
    if (s == SC_SHELF && tc.y0 > TABS_Y + 36 && tc.y0 < FLOOR_Y + 30) return tc.axis == 1 ? M_SHELF : M_SHELFV;
    return M_NONE;
}
static int page_scrub(int i);
static int lut_scrub(int i);
static void emit_list_hits(int (*scrub)(int))
{
    for (int i = 0; i < L.n; i++) {
        int y = row_y(i); if (y + L.h[i] < L.top - 2 || y > L.top + L.vis + 2) continue;
        if (list_ok(i)) {
            int y0 = y < L.top ? L.top : y, y1 = y + L.h[i] > L.top + L.vis ? L.top + L.vis : y + L.h[i];
            if (y1 - y0 > 8) ui_hit(L.x, y0, L.w, y1 - y0, HT(T_ROW, i), HK_LIST | (y1 - y0 < L.h[i] ? HK_CLIPPED : 0) | (scrub && scrub(i) ? HK_SCRUB : 0));
        }
    }
}
static void sync_list_hits(void)
{
    int s = stk[sp].scr;
    if (!g_open || compact || picker || confirm || adj || (s != SC_PAGE && s != SC_LUT)) return;
    ui_hits_relist();
    emit_list_hits(s == SC_PAGE ? page_scrub : lut_scrub);
    ui_hits_begin(0);
}
static void emit_sheet_hits(int y, int vis, int sc)
{
    int top = y + 84, n = picker->nch;
    for (int k = 0; k < n; k++) {
        int yy = top + k * OPT_H - sc; if (yy + OPT_H < top || yy > top + vis) continue;
        int y0 = yy < top ? top : yy, y1 = yy + OPT_H > top + vis ? top + vis : yy + OPT_H;
        if (y1 - y0 > 8) ui_hit(8, y0, SCR_W - 16, y1 - y0, HT(T_OPT, k), HK_LIST | (y1 - y0 < OPT_H ? HK_CLIPPED : 0));
    }
}
static void sync_sheet_hits(void)
{
    if (!g_open || !picker || !pick_list) return;
    int y = SCR_H - sheet_h(); if (y < SHEET_TOP_MIN) y = SHEET_TOP_MIN;
    ui_hits_relist();
    emit_sheet_hits(y, pick_list_vis(), sh_scroll.x >> 16);
    ui_hits_begin(0);
}
static item *scrub_item(void)
{
    int r = tc.id & 0xfff, s = stk[sp].scr;
    if (s == SC_PAGE && r < nvr && vr[r].it->type == IT_INT && vr[r].it->val) return vr[r].it;
    if (s == SC_LUT && r < nlr && lr_kind[r] == LR_STRENGTH) return &lut_op_item;
    return 0;
}
int menu_touch_on = 1;                                                /* b199: always on -- the Interface "Touch control" switch is gone, so nothing ever sets this to 0 */
void menu_touch(int x, int y, int state)
{
    if (!menu_touch_on) { tc.down = 0; return; }                     /* kept as a guard; unreachable now */
    if (!g_open && s9_is_open()) { s9_touch(x, y, state); return; }   /* S9: */
    if (!g_open) return;
    u32 t = p_ticks();
    if (state == 1) {
        touch_mode = 1;
        if (tap_x >= 0 && now - tap_t < 300 && ABS(x - tap_x) < 50 && ABS(y - tap_y) < 50) { tc.down = 0; return; }   /* the second of two quick taps after a screen change */
        tc.down = 1; tc.drag = 0; tc.axis = 0; tc.x0 = tc.lx = tc.x = x; tc.y0 = tc.ly = tc.y = y; tc.t0 = tc.lt = t; tc.tn = now; tc.next = now + 380;
        tc.vel = 0; tc.mode = M_NONE; tc.repeated = 0; tc.nrep = 0; tc.kind = 0;
        tc.id = ui_hit_find(x, y, TOUCH_SLOP, &tc.kind);
        L.fling = 0; sh_fling = 0;
        if (tc.kind & HK_SLIDER) { tc.mode = M_SLIDER; adj_from_x(x); }
        return; }
    if (!tc.down) return;
    if (state == 3) {
        int dx = x - tc.x0, dy = y - tc.y0;
        if (!tc.drag && (ABS(dx) > DRAG_TH || ABS(dy) > DRAG_TH)) {
            tc.drag = 1; tc.axis = ABS(dx) > ABS(dy) ? 1 : 2;
            if (tc.mode != M_SLIDER) tc.mode = drag_mode();
            if (tc.mode == M_SCROLL) tc.start = L.scroll.x >> 16;
            if (tc.mode == M_SHEET) tc.start = sh_scroll.x >> 16;
            if (tc.mode == M_SHELF) tc.start = sh_pos.x;
            if (tc.mode == M_SCRUB) { item *it = scrub_item(); if (it) { tc.sval = *it->val; L.sel = tc.id & 0xfff; } else tc.mode = M_NONE; }
        }
        if (tc.drag) {
            int dtm = (int)(t - tc.lt); if (dtm > 0) { int v = ((tc.axis == 1 ? x - tc.lx : y - tc.ly) * 1000) / dtm; tc.vel = (tc.vel + v) / 2; }
            if (tc.mode == M_SCROLL) { int m = list_max_scroll(), sc = clampi(tc.start - dy, 0, m); L.scroll.x = sc << 16; L.scroll.v = 0; L.scroll_to = sc; sync_list_hits(); }
            if (tc.mode == M_SHEET) { int m = pick_list_max(), sc = clampi(tc.start - dy, 0, m); sh_scroll.x = sc << 16; sh_scroll.v = 0; sh_scroll_to = sc; sync_sheet_hits(); }
            if (tc.mode == M_SHELF) { int p = tc.start - dx * 65536 / 150; sh_pos.x = clampi(p, -Q16(1) / 3, ((sh_n - 1) << 16) + Q16(1) / 3); sh_pos.v = 0; sh_target = clampi((sh_pos.x + 32768) >> 16, 0, sh_n - 1); }
            if (tc.mode == M_SCRUB) { item *it = scrub_item(); if (it) set_int(it, scrub_value(it, tc.sval, dx)); }
        }
        if (tc.mode == M_SLIDER) adj_from_x(x);
        tc.lx = x; tc.ly = y; tc.lt = t; tc.x = x; tc.y = y; return; }
    if (state != 2) return;
    tc.down = 0; tc.x = x; tc.y = y;
    int dx = x - tc.x0, dy = y - tc.y0, v = tc.vel > 4000 ? 4000 : tc.vel < -4000 ? -4000 : tc.vel;
    if (tc.mode == M_SLIDER || tc.repeated) return;
    if (!tc.drag || tc.mode == M_NONE) { if (tc.id >= 0 && ui_hit_find(x, y, TOUCH_SLOP, 0) == tc.id) fire(tc.id, x, y); return; }
    switch (tc.mode) {
    case M_SCROLL: L.fling = 0; L.scroll_to = clampi(L.scroll.x >> 16, 0, list_max_scroll()); L.scroll.x = L.scroll_to << 16; L.scroll.v = 0; sync_list_hits(); break;
    case M_SHEET: sh_fling = 0; sh_scroll_to = clampi(sh_scroll.x >> 16, 0, pick_list_max()); sh_scroll.x = sh_scroll_to << 16; sh_scroll.v = 0; sync_sheet_hits(); break;
    case M_SHELF: { int p = sh_pos.x - v * 65536 / 150 * 22 / 100; sh_target = clampi((p + 32768) >> 16, 0, sh_n - 1); } break;
    case M_SHELFV: if (dy < -50 || dy > 50) shelf_switch(dy < 0 ? 1 : -1); break;
    case M_EDGE: if (dx > 70) { pop(); tap_t = now; tap_x = x; tap_y = y; } break;
    case M_SWIPE:
        if (compact) { if (dx < -50 || dx > 50) key_peek(dx < 0 ? K_RIGHT : K_LEFT); }
        else if (dx < -90 || dx > 90) section_step(dx < 0 ? 1 : -1);
        break;
    default: break;
    }
}
/* ---------------------------------------------------------------- tick */
/* b72: iris_on() gone -- the menu now appears at once instead of wiping open over 380 ms */
/* b166: the shelf change is a plain horizontal slide. The roll (rot), the lift off the floor and the
 * shrink were dropped: none of them cost RAM, but the roll dragged the label under the pixel grid -- the
 * canister's right edge twitched while a film went past -- and the extra motion read as fussy. What is
 * left is one number, the spring's x, plus the dim that this file already applied to the sides. */
static void pose_of(int d, can_pose *p, int spread)
{
    int ad = ABS(d), n = ad > 65536 ? 65536 : ad, f = clampi(ad - 65536, 0, Q16(18) / 10), sx = d < 0 ? -1 : 1;
    p->cx8 = 360 * 256 + sx * (int)((((long long)n * 192 + (long long)f * 122) >> 8) * spread >> 8);
    p->scale = 256;
    p->light = clampi(256 - (n * 108 >> 16) - (f * 77 >> 16), 0, 256);
    p->rot = 0;
    p->floor_y = FLOOR_Y;
}
void menu_tick(u32 now_ms)
{
    int dt = (int)(now_ms - last_tick); if (dt < 0 || dt > 60) dt = 33; last_tick = now_ms; now = now_ms;
    s9_tick(now_ms);                                                          /* S9: */
    if (T.accent != accent_set) { accent_src = T.accent; ui_theme(accent_src); accent_set = T.accent = C_ACCENT; T.accent_text = ui_gray(14); T.text = C_TEXT; T.dim = C_TEXT3; T.line = C_LINE; T.row = C_CARD; T.row_sel = C_ROW; }
    if (!g_open) return;
    if (toast_pending) { menu_toast(toast_pending, 1500); toast_pending = 0; }
    int s = stk[sp].scr;
    if (s == SC_HOME || s == SC_PAGE || s == SC_LUT) list_tick(dt);
    if (s == SC_PAGE) for (int i = 0; i < nvr; i++) { const item *it = vr[i].it; int tg;
        if (it->type == IT_TOGGLE) tg = it->val && *it->val ? Q16(1) : 0; else if (it->type == IT_INT && it->val && !is_wide_int(it)) tg = knob_of(it); else continue;
        if (knob[i].x != tg || knob[i].v) spring_step(&knob[i], tg, dt, 400, 75); }
    sheet.x = (picker || confirm || adj) ? Q16(1) : 0; sheet.v = 0;
    if (picker && pick_list && !(tc.down && tc.mode == M_SHEET)) { sh_fling = 0; sh_scroll.x = sh_scroll_to << 16; sh_scroll.v = 0; }
    if (tc.down && !tc.drag && (tc.kind & HK_REPEAT) && tc.id >= 0 && (int)(now - tc.next) >= 0) {      /* press and hold: auto-repeat, faster and faster */
        rep_mult = tc.nrep >= 24 && adj && is_wide_int(adj) ? 10 : 1;
        fire(tc.id, tc.x, tc.y); rep_mult = 1; tc.repeated = 1; tc.nrep++; tc.next = now + (tc.nrep < 5 ? 120 : tc.nrep < 16 ? 70 : 40);
    }
    can_frame();
    if (s == SC_HOME && cfg.look) can_want(cfg.look);
    if (s == SC_SHELF) {
        int goal = sh_target << 16;
        if (!(tc.down && tc.drag && tc.mode == 2) && (sh_pos.x != goal || sh_pos.v)) spring_step(&sh_pos, goal, dt, 210, 86);
        int c = clampi((sh_pos.x + 32768) >> 16, 0, sh_n - 1);
        /* b186: in the preview nothing draws a canister -- draw_peek() is the whole frame -- yet this asked for seven
         * (the pool holds five) on every tick, so each step evicted and re-painted the film labels that were about to
         * scroll off anyway. They are painted on the tick the preview ends, before that frame is drawn. */
        if (!compact) for (int d = 0; d <= 3 && sh_n; d++) { if (c + d < sh_n) can_want(sh_list[c + d]); if (d && c - d >= 0) can_want(sh_list[c - d]); }
    }
}
u32 nova_mask;                               /* b172 diag: which term said the page was still moving -- in the title pill */
int menu_animating(void)
{
    if (!g_open) return s9_animating();                                       /* S9: */
    int s = stk[sp].scr, m = 0;
    /* b172: the truth value is exactly the b171 expression; it is only split up so the pill can name the term that is
     * stuck instead of making us guess which one. A page that reads 30/10 in the pill forever is one of these bits
     * never clearing -- that is a bug, not an animation. */
    /* b185: in the preview (compact) the strip is all that is drawn -- draw_peek(), and it has nothing that animates.
     * The page underneath nevertheless keeps its list springs and its shelf spring running, invisibly: an arrow key in
     * the preview moved L.sel / sh_target and bought ~200 ms of "still animating", i.e. a ten-band frame per frame
     * while the live picture was what the user was looking at. Only a sheet opened on top of the preview animates. */
    if (compact && !picker && !confirm && !adj) { if (ui_toast_active(now)) m |= 0x1000; nova_mask = (u32)m; return m; }
    if (s == SC_PAGE) for (int i = 0; i < nvr; i++) if (knob[i].v) m |= 0x0008;
    if (s == SC_SHELF) { if (sh_pos.v) m |= 0x0010; if (sh_pos.x != (sh_target << 16)) m |= 0x0020; }
    if (s == SC_APP) m |= 0x0080;
    if (sheet.x != ((picker || confirm || adj) ? Q16(1) : 0)) m |= 0x0200;
    if (tc.down && (tc.drag || tc.mode == M_SLIDER)) m |= 0x0400;
    if (ui_toast_active(now)) m |= 0x1000;
    nova_mask = (u32)m;
    return m;
}
int menu_hl_window(int *y0, int *y1) { (void)y0; (void)y1; return 0; }
/* ---------------------------------------------------------------- drawing: shared */
static void pill_text(char *b)
{
    /* b227: the bar carries the Live LUT again, and only that -- the film name stays off it (b219: the card below says
     * which film is loaded). One word and the name, so it fits the pill even with the clock and the battery in front. */
    b[0] = 0;
    if (lut_shown > 0 && lut_shown <= n_luts) { s_cat(b, "LUT  "); s_cat(b, lut_name[lut_shown - 1]); }
}
/* b219: the bar carries neither the film pill nor the peek (eye) button any more -- on the home page (b219) nor on the
 * pages below it (b220). The film card on the home page says which film is loaded, and the Live LUT list shows the active
 * LUT with its ON badge, so the pill repeated what the body already spelled out. peek_on also decides the touch target,
 * so no invisible 106 x 84 zone is left behind; DISP still opens the peek from the keyboard on every screen. */
static void status_x(const char *title, int pill_on, int peek_on)
{
    int y0, y1;
    /* b175: draw_page() runs once per band, so this ran ten times a frame -- and every run calls into the camera
     * firmware: p_state_text(5, ...) goes through st_rtc_get(), which copies the clock with interrupts masked. Nine
     * of those ten runs painted nothing at all, because their band lies below a bar that is only 44 px tall. On the
     * camera this region measured 81% of the draw time -- the whole frame's 14 ms, spent nine times over on work
     * nobody can see. Only the band that can actually show the bar draws it now. Touch targets are unaffected:
     * ui_hits_begin() records them on the first band only, and that is one of the bands that still draws. */
    if (!g_rows(&y0, &y1) || y0 >= TOP_H) return;
    char pill[48]; pill[0] = 0; if (pill_on) pill_text(pill);
    ui_topbar(title, sp > 0 || s9_ret != 0, 0, pill, pressed_id(), peek_on, 1);
}
static void status(const char *title) { status_x(title, 0, 0); }   /* b220: same bare bar on the pages below the home screen */
static void status_slim(const char *title, int peek)           /* the shelf: its own art row, same big buttons */
{
    char pill[48], t[24]; pill_text(pill); upper(t, title, sizeof t);
    ui_topbar(t, sp > 0 || s9_ret != 0, 1, peek ? pill : 0, pressed_id(), peek, 1);
}
/* b233: the home page gets the slim bar (wordmark, the Live LUT pill, the clock, the battery) and no close button:
 * holding the last 84 px of the bar for a 56 px "x" left the grid pushed down by 30 px for nothing. Fn2 still closes
 * the menu, and on touch a drag from the left edge does the same thing (drag_mode / M_EDGE). */
static void status_home(void)
{
    int y0, y1; if (!g_rows(&y0, &y1) || y0 >= HOME_TOP) return;
    char pill[48]; pill[0] = 0; pill_text(pill);
    ui_topbar("", 0, 1, pill, pressed_id(), 0, 0);
}
static void icon_at(int ic, int cx, int cy, u32 c) { if (ic & 0x1000) ui_icon(ic & 0xfff, cx, cy, c); else if (ic >= 0 && ic < IC_COUNT) g_icon(icons_M, ic, cx - 14, cy - 14, c); }
static void more_marks(void)
{
    int sc = L.scroll.x >> 16, act = tc.down && tc.mode == M_SCROLL;
    ui_scrollbar(L.x + L.w + 2, L.top + 6, L.vis - 12, sc, L.vis, L.y[L.n], act);
    if (sc < list_max_scroll() - 2) { g_vgrad(L.x, L.top + L.vis - 18, L.w, 18, 0, ALPHA(ui_gray(8), 200)); }   /* a soft edge: more below */
}
static int row_y(int i) { return L.top + L.y[i] - (L.scroll.x >> 16); }
static int rows_moving;
static int list_moving(void)
{
    return tc.down && tc.mode == M_SCROLL;
}
static int band_vis(int y0, int y1) { int a, b; if (!g_rows(&a, &b)) return 0; return y1 > a && y0 < b; }   /* touch pass: skip what the current band cannot show */
static void header_row(const char *label, int y, int count)
{
    char b[48]; upper(b, label, sizeof b);
    int w = g_textb(&F_XS, P_X + 20, y + HDR_H - 12, b, C_TEXT3, 48);
    if (count > 0) { char c[12]; fmt_int(c, count); w += 10 + g_textb(&F_XS, P_X + 30 + w, y + HDR_H - 12, c, C_ACCENT2, 16); }
    g_fill(P_X + 32 + w, y + HDR_H - 16, P_W - 52 - w, 1, C_SEP);
}
static void section_dots(void)
{
    int sy0, sy1; if (!section_page() || !g_rows(&sy0, &sy1) || sy0 >= TOP_H + 20) return;   /* b175: same guard -- the
        * dots sit right under the bar, so only the bands that cover them need to draw */

    
    int n = 0, cur = 0; for (int i = 0; i < nsects; i++) if (sects[i].kind == SK_PAGES) { if (i == stk[sp].sect) cur = n; n++; }
    int x0 = P_X + P_W / 2 - (n * 14) / 2;
    for (int k = 0; k < n; k++) { if (k == cur) g_rrect(x0 + k * 14 - 4, TOP_H + 8, 14, 4, 2, C_ACCENT); else g_disc((x0 + k * 14 + 3) * 256, (TOP_H + 10) * 256, 2 * 256 + 64, ui_gray(60)); }
}
/* ---------------------------------------------------------------- settings page */
static const char *set_label(const item *it)
{
    if (!it) return "Open";
    switch (it->type) { case IT_TOGGLE: return "Toggle"; case IT_INT: return "Step"; case IT_CHOICE: return it->nch <= 3 ? "Change" : "Choose"; case IT_ACTION: return it->flags & FL_DANGER ? "Run…" : "Run"; case IT_SUB: return "Open"; default: return "Open"; }
}
static void tag(int x, int cy, const char *t, u32 c) { int w = g_textb_w(&F_XS, t, 24) + 12; g_rframe(x, cy - 10, w, 20, 10, 1, c); g_textb(&F_XS, x + 6, cy + 5, t, c, 24); }
static void chev(int x, int cy, u32 c) { g_line8((x - 4) * 256, (cy - 8) * 256, (x + 3) * 256, cy * 256, 560, c); g_line8((x + 3) * 256, cy * 256, (x - 4) * 256, (cy + 8) * 256, 560, c); }
/* a number: its value in a pill (it can be dragged sideways, a tap opens the adjust sheet), a small track for short ranges */
static int value_pill(int rx, int cy, const char *b, int sel)
{
    int w = g_textb_w(&F_MDB, b, 0) + 28; if (w < 64) w = 64;
    g_rrect(rx - w, cy - 19, w, 38, 19, sel ? ui_gray(36) : ui_gray(24));
    g_textb_c(&F_MDB, rx - w / 2, cy + 7, b, sel ? C_ACCENT : C_TEXT, 0);
    return w;
}
static int label_fit(int x, int base, const char *s, u32 c, int room)
{
    if (g_textb_w(&F_ROW, s, 0) <= room) return g_textb(&F_ROW, x, base, s, c, 0);
    return g_textb_fit(&F_MDB, x, base - 1, s, c, 0, room);
}
static void prow(int i, int y, int sel)
{
    const item *it = vr[i].it; char b[64];
    if (it->type == IT_HEADER) { header_row(it->label, y, 0); return; }
    int h = L.h[i], cy = y + h / 2, base = cy + 8, rx = P_X + P_W - 18, lx = P_X + 20, right = 0, research = it->flags & FL_RESEARCH;
    u32 lc = research ? C_TEXT3 : sel ? C_TEXT : ui_gray(205);
    value_text(it, b);
    if (research) { right = 0; }
    else switch (it->type) {
    case IT_TOGGLE: ui_switch(rx, cy, knob[i].x >> 4); right = 76; break;
    case IT_INT: {
        int w = value_pill(rx, cy, b, sel); right = w + 14;
        if (!is_wide_int(it) && it->val) { int zero = it->min < 0 && it->max > 0 ? (-it->min << 12) / (it->max - it->min) : 0, st = it->step ? it->step : 1, ticks = (it->max - it->min) / st;
            ui_slider(rx - w - 14 - 104, 104, cy, knob[i].x >> 4, zero, ticks <= 12 ? ticks : (zero ? 2 : 0), sel); right += 118; }
        break; }
    case IT_CHOICE: {
        int w = g_textb_w(&F_MDB, b, 0); if (w > 200) w = 200;
        g_textb_fit(&F_MDB, rx - 20 - w, base, b, sel ? C_ACCENT : C_TEXT2, 0, 200); chev(rx - 4, cy, sel ? C_ACCENT : C_TEXT3); right = w + 34; break; }
    case IT_SUB: chev(rx - 4, cy, sel ? C_ACCENT : C_TEXT3); right = 20; if (b[0]) right += 10 + g_textb_r(&F_MD, rx - 22, base, b, C_TEXT3, 0); break;
    case IT_ACTION: chev(rx - 4, cy, sel ? C_ACCENT : C_TEXT3); right = 20; if (b[0]) right += 10 + g_textb_r(&F_MDB, rx - 22, base, b, sel ? C_ACCENT : C_TEXT2, 0); break;
    case IT_INFO: if (b[0]) { right = g_textb_w(&F_MD, b, 0) > 230 ? 230 : g_textb_w(&F_MD, b, 0); g_textb_fit(&F_MD, rx - right, base, b, C_TEXT3, 0, 230); } break;
    }
    int room = rx - right - 14 - lx, w = label_fit(lx, base, it->label, lc, room);
    if (research && w + 60 < room + 40) { if (!rows_moving) tag(lx + w + 10, cy, "SOON", C_TEXT3); }
    else if ((it->flags & FL_NEW) && w + 56 < room) { if (!rows_moving) tag(lx + w + 10, cy, "NEW", C_ACCENT2); }
}
static void preview_item(const vrow *v)
{
    const item *it = v->it; int cx = PV_X + PV_W / 2; char b[64];
    if (v->pg && v->pg->side && v->idx >= 0) { v->pg->side(v->pg, v->idx, PV_X, PV_Y, PV_W, PV_H); return; }
    if (it->flags & FL_EXP) g_textb_c(&F_XS, cx, PV_Y + 26, "EXPERIMENTAL", C_ACCENT2, 40);
    if (it->flags & FL_RESEARCH) g_textb_c(&F_XS, cx, PV_Y + 26, "COMING LATER", C_TEXT3, 40);
    if (it->icon >= 0) g_icon(icons_M, it->icon, cx - 14, PV_Y + 44, C_ACCENT); else ui_icon(ICON_SYSTEM, cx, PV_Y + 58, C_ACCENT);
    value_text(it, b);
    if (!b[0]) s_cat(b, tr(it->type == IT_SUB ? "Open" : it->type == IT_ACTION ? "Run" : it->label));
    g_textb_cfit(&F_LG, cx, PV_Y + 104, b, C_TEXT, 0, PV_W - 24);
    int hy = PV_Y + 136;
    if (it->type == IT_CHOICE && it->val && it->choices && !(it->flags & FL_RESEARCH)) {          /* the choices around the current one */
        int cur = clampi(*it->val, 0, it->nch - 1), first = clampi(cur - 2, 0, it->nch > 5 ? it->nch - 5 : 0);
        for (int k = 0; k < 5 && first + k < it->nch; k++) { int c = first + k; g_textb_cfit(&F_SM, cx, hy + k * 22, it->choices[c], c == cur ? C_ACCENT : C_TEXT3, 0, PV_W - 28); }
        hy += 5 * 22 + 8;
    } else if (it->type == IT_INT && it->val) {
        char r[40], t[12]; r[0] = 0; fmt_int(t, it->min); s_cat(r, t); s_cat(r, " to "); fmt_int(t, it->max); s_cat(r, t); if (it->unit) s_cat(r, it->unit);
        g_textb_cfit(&F_XS, cx, hy, r, C_ACCENT2, 32, PV_W - 24); hy += 26;
    } else if (it->type == IT_SUB && it->sub) {
        const page *q = it->sub; int k = 0;
        for (int j = 0; j < q->n && k < 4; j++) if (q->items[j].type != IT_HEADER) { g_textb_cfit(&F_SM, cx, hy + k * 22, q->items[j].label, C_TEXT3, 0, PV_W - 28); k++; }
        if (q->n > 4) g_textb_c(&F_SM, cx, hy + k * 22, "…", C_TEXT3, 0);
        hy += 5 * 22 + 8; if (hy > PV_Y + PV_H - 70) hy = PV_Y + PV_H;
    }
    /* b52: the help paragraph no longer has to fit the card. At 20 px a line holds nine characters, which used to be
     * the whole of what a long help text got: anything past the third line was cut at "…". It now pages -- PLAY
     * turns to the next screenful and wraps back to the first page from the last -- and the two lines of slack the
     * card had above the value and between value and choices went up so a page holds three lines instead of two. */
    if (hp_it != it) { hp_it = it; hp_pg = 0; hp_more = 0; }
    int lines = (PV_Y + PV_H - 30 - hy) / 20; if (lines > 4) lines = 4;   /* b60: 6->4 lines/page cuts the help working set below the 170-glyph cache, stopping the scroll thrash */
    if (lines > 0 && it->help && !(nova_abl & 8u)) {
        int y0 = hy + (it->type == IT_INT ? 0 : 6), t = ui_wrap_from(&F_SM, it->help, PV_X + 14, y0, PV_W - 28, 20, C_TEXT2, 1, lines, hp_pg > 0 ? hp_pg * lines : 0);
        if (hp_pg > 0 && t > 0 && t <= hp_pg * lines) { hp_pg = 0; t = ui_wrap_from(&F_SM, it->help, PV_X + 14, y0, PV_W - 28, 20, C_TEXT2, 1, lines, 0); }   /* past the end: back to page one */
        if (t) hp_more = t < 0;                             /* 0 = this band does not cover the help box: keep the last verdict */
        if (hp_more || hp_pg > 0) { char n[16], d[6]; n[0] = 0; fmt_int(d, hp_pg + 1); s_cat(n, d); s_cat(n, hp_more ? "  >" : "  <"); g_textb_c(&F_XS, cx, PV_Y + PV_H - 34, n, C_TEXT3, 20); }
    }
    ui_caption(cx, PV_Y + PV_H - 14, it->label, PV_W - 16);
}
/* the rows of the current list: highlight, rows, separators, targets (the visible part of every selectable row) */
static void draw_list_rows(void (*row)(int, int, int), int (*scrub)(int))
{
    g_clip(0, L.top, L.x + L.w + 6, L.vis);
    rows_moving = list_moving();
    int sc = L.scroll.x >> 16, pid = pressed_id();
    if (L.n) ui_row_highlight(L.x, L.w, L.top + (L.hl.x >> 16) - sc, L.hlh.x >> 16);
    for (int i = 0; i < L.n; i++) {
        int y = row_y(i); if (y + L.h[i] < L.top - 2 || y > L.top + L.vis + 2) continue;
        if (band_vis(y - 2, y + L.h[i] + 2)) {
            if (pid == HT(T_ROW, i)) ui_press_fill(L.x, y + 2, L.w, L.h[i] - 4, 14);
            row(i, y, i == L.sel);
            if (i < L.n - 1 && i != L.sel && i + 1 != L.sel && L.h[i] != HDR_H && L.h[i + 1] != HDR_H) g_fill(L.x + 20, y + L.h[i], L.w - 40, 1, C_SEP); }
    }
    emit_list_hits(scrub);
    g_noclip(); more_marks();
}
static int page_scrub(int i) { const item *it = vr[i].it; return it->type == IT_INT && it->val && !(it->flags & FL_RESEARCH); }
static void list_fit(void) { L.vis = LIST_H; if (L.scroll_to > list_max_scroll()) L.scroll_to = list_max_scroll(); }
static void scrub_bubble(void)
{
    if (!(tc.down && tc.mode == M_SCRUB)) return;
    item *it = scrub_item(); if (!it) return; char b[32]; value_text(it, b);
    int r = tc.id & 0xfff, y = row_y(r); ui_bubble(clampi(tc.x, 60, PV_X - 60), y + 4, b);
}
static void draw_page(void)
{
    list_fit();
    can_backdrop();
    status(stk[sp].pg ? stk[sp].pg->title : v_title);
    section_dots();
    g_rrect(PV_X, PV_Y, PV_W, PV_H, 16, C_CARD);
    if (L.n) { g_clip(PV_X, PV_Y, PV_W, PV_H); preview_item(&vr[L.sel]); g_noclip(); }
    draw_list_rows(prow, page_scrub);
    const item *it = L.n ? vr[L.sel].it : 0;
    int paged = it && hp_it == it && (hp_more || hp_pg > 0);
    if (!touch_mode) { hint h[6] = { { "^v", "Select", K_DOWN }, { "<>", "Change", K_RIGHT }, { "SET", set_label(it), K_MENU }, { "Fn2", "Back", K_FN2 }, { "DISP", "Peek", K_DISP }, { "PLAY", hp_more ? "More" : "First", K_PLAY } }; ui_hints(h, paged ? 6 : 5); }
    if (paged) ui_hit(PV_X + 8, PV_Y + PV_H - 34, PV_W - 16, 26, HT(T_HPG, 0), 0);
    scrub_bubble();
}
/* ---------------------------------------------------------------- home */
static void home_tile(int i, int focus, int pressed)
{
    const section *s = &sects[i]; int x, y, w, h; tile_rect(i, &x, &y, &w, &h);
    ui_hit(x, y, w, h, HT(T_TILE, i), 0);
    if (!band_vis(y - 4, y + h + 4)) return;
    g_rrect(x, y, w, h, 16, pressed ? ui_gray(30) : C_CARD);
    if (pressed) ui_press_fill(x, y, w, h, 16);
    int on = s->kind == SK_LUT && cfg.lut > 0;
    if (w > 300 && h >= 120) {                           /* b234: the Live LUT block -- the largest cell, so it carries the table's name */
        int cy = y + h / 2;
        g_disc((x + 62) * 256, cy * 256, 38 * 256, ui_gray(24));
        icon_at(s->icon, x + 62, cy, focus || on ? C_ACCENT : C_TEXT2);
        g_textb_fit(&F_LG, x + 120, cy - 4, s->title, C_TEXT, 0, w - 200);
        const char *sub = lut_shown > 0 && lut_shown <= n_luts ? lut_name[lut_shown - 1] : "Off";
        g_textb_fit(&F_SM, x + 120, cy + 28, sub, on ? C_ACCENT2 : C_TEXT3, 0, w - 200);
        if (on) g_disc((x + w - 26) * 256, (y + 28) * 256, 6 * 256, C_ACCENT);
    } else if (h < 78) {                                 /* b233: a short cell: one line, icon beside the title */
        icon_at(s->icon, x + 34, y + h / 2, focus || on ? C_ACCENT : C_TEXT2);
        if (on) g_disc((x + w - 22) * 256, (y + h / 2 - 6) * 256, 5 * 256, C_ACCENT);
        g_textb_fit(&F_MDB, x + 62, y + h / 2 + 7, s->title, C_TEXT, 0, w - 76);
    } else if (w < 140) {                                /* b234: a 112 px cell: icon and title stacked and centred */
        int cx = x + w / 2;
        icon_at(s->icon, cx, y + 34, focus || on ? C_ACCENT : C_TEXT2);
        if (on) g_disc((x + w - 12) * 256, (y + 16) * 256, 4 * 256, C_ACCENT);
        g_textb_cfit(&F_SM, cx, y + h - 16, s->title, C_TEXT, 0, w - 12);
    } else {                                             /* 236 x 96: icon at the top left, the title along the bottom */
        icon_at(s->icon, x + 34, y + 26, focus || on ? C_ACCENT : C_TEXT2);
        if (on) g_disc((x + w - 22) * 256, (y + 20) * 256, 5 * 256, C_ACCENT);
        g_textb_fit(&F_MDB, x + 20, y + h - 16, s->title, C_TEXT, 0, w - 32);           /* "Exposure & Focus" measures 159 */
    }
    if (focus) g_rframe(x - 3, y - 3, w + 6, h + 6, 19, 2, C_ACCENT);
}
static void film_card(int focus_card, int focus_ft, int pid)
{
    int cx = HC_X + HC_W / 2, ch = HC_H - FT_H; char b[64];
    /* b234: the card is 384 px tall since b233 and its contents were still placed around the 348 px it used to be, which
     * left a 52 px dead band above the Fine-tune button. Everything in the body is placed from dy instead, so the group
     * (label, canister, name, meter -- 226 px in all) sits centred in whatever height the card has. */
    int dy = (ch - 226) / 2 - 10; if (dy < 0) dy = 0;
    g_rrect(HC_X, HC_Y, HC_W, HC_H, 18, C_CARD);
    if (pid == HT(T_CARD, 0)) ui_press_fill(HC_X, HC_Y, HC_W, ch, 18);
    if (!cfg.look && lut_shown > 0 && lut_shown <= n_luts) {
        /* b227: a Live LUT is running with no film under it -- the card shows that LUT (name, base and opacity) instead
         * of "No film": the home page is where the user looks to see what the camera is set to, and until now a Live
         * LUT was invisible there. Same slots as a film: label above the canister, name, meter. */
        g_textb_c(&F_XS, cx, HC_Y + 24 + dy, "Live LUT", C_TEXT3, 48);
        g_disc(cx * 256, (HC_Y + 96 + dy) * 256, 54 * 256, ui_gray(24));
        icon_at(IC_LAYERS, cx, HC_Y + 96 + dy, C_ACCENT);
        int y = HC_Y + 184 + dy;
        g_textb_cfit(&F_XS, cx, y, feat_lut_base(lut_shown - 1) ? "V-Log L" : "Camera style", C_ACCENT, 48, HC_W - 20);
        g_textb_cfit(&F_LG, cx, y + 28, lut_name[lut_shown - 1], C_TEXT, 0, HC_W - 20);
        int n = 20, fw = 6, gap = 2, sw = n * (fw + gap) - gap, sx = cx - sw / 2, sy = y + 42, lit = (ui_lut_strength + 4) / 5;
        for (int i = 0; i < n; i++) g_fill(sx + i * (fw + gap), sy, fw, 10, i < lit - 1 ? C_ACCENT2 : i == lit - 1 ? C_ACCENT : ui_gray(30));
    } else if (!cfg.look) {
        g_rframe(cx - 32, HC_Y + 44 + dy, 64, 106, 12, 2, ui_gray(48));
        g_textb_cfit(&F_LG, cx, HC_Y + 190 + dy, "No film", C_TEXT, 0, HC_W - 16);         /* phase 4: translations may be longer */
        g_textb_cfit(&F_SM, cx, HC_Y + 214 + dy, "Camera colour", C_TEXT3, 0, HC_W - 16);
        g_textb_cfit(&F_SM, cx, HC_Y + 236 + dy, "Tap to load a film", C_ACCENT2, 0, HC_W - 16);
    } else {
        g_textb_c(&F_XS, cx, HC_Y + 24 + dy, "IN CAMERA", C_TEXT3, 48);
        can_pose p = { cx * 256, HC_Y + 150 + dy, 150, 0, 256 };   /* b72: no arrival spin, no shadow */
        can_draw(cfg.look, &p);
        int y = HC_Y + 184 + dy; upper(b, film_brand(cfg.look), sizeof b);
        g_textb_cfit(&F_XS, cx, y, b, C_ACCENT, 48, HC_W - 20);
        g_textb_cfit(&F_LG, cx, y + 28, film_name(cfg.look), C_TEXT, 0, HC_W - 20);
        int n = 20, fw = 6, gap = 2, sw = n * (fw + gap) - gap, sx = cx - sw / 2, sy = y + 42, lit = (cfg.look_strength + 4) / 5;
        for (int i = 0; i < n; i++) g_fill(sx + i * (fw + gap), sy, fw, 10, i < lit - 1 ? C_ACCENT2 : i == lit - 1 ? C_ACCENT : ui_gray(30));
        /* b220: the "100%  ·  LUT On/Off" caption under the meter is gone -- the meter alone shows the strength, and the
         * LUT state has its own dot on the tile and its ON badge in the Live LUT list. */
    }
    if (focus_card) g_rframe(HC_X - 3, HC_Y - 3, HC_W + 6, ch + 3, 20, 2, C_ACCENT);
    ui_hit(HC_X, HC_Y, HC_W, ch, HT(T_CARD, 0), 0);
    g_fill(HC_X + 16, HC_Y + ch, HC_W - 32, 1, C_SEP);
    /* b223: no film, no fine-tune. The page edits the loaded film -- its curve, its colour family, its own stored
     * tone -- and with the camera style selected there is nothing under it to tune, so the button is not drawn and its
     * 200 x 96 touch target is not registered either (a hidden but live button is worse than a missing one). The FN1
     * row of the hint line goes with it.
     * b227: a Live LUT is tunable too (tone tuner, colour mixer, WB, grain and its opacity), so the button and its
     * target are there whenever either one of them is running. */
    if (ft_live()) { ui_button(HC_X + 14, HC_Y + ch + 20, HC_W - 28, 56, "Fine-tune", 0, focus_ft, pid == HT(T_FT, 0));
        ui_hit(HC_X, HC_Y + ch, HC_W, FT_H, HT(T_FT, 0), 0); }
}
static void draw_home(void)
{
    lut_sync();
    can_backdrop(); status_home();               /* b227: the bar's pill names the Live LUT that is running */
    int pid = pressed_id(), kf = !touch_mode;
    film_card(kf && !home_ft && L.sel == 0, kf && home_ft, pid);
    for (int i = 1; i < nsects; i++) home_tile(i, kf && !home_ft && L.sel == i, pid == HT(T_TILE, i));
    if (!touch_mode) {
        int tunable = ft_live();                                     /* b228: one predicate, see ft_live() */
        if (tunable) { static const hint h[] = { { "<>", "Move", K_RIGHT }, { "^v", "Move", K_DOWN }, { "SET", "Open", K_MENU }, { "FN1", "Fine-tune", K_FN1 }, { "Fn2", "Close", K_FN2 }, { "DISP", "Peek", K_DISP } }; ui_hints(h, 6); }
        else { static const hint h[] = { { "<>", "Move", K_RIGHT }, { "^v", "Move", K_DOWN }, { "SET", "Open", K_MENU }, { "Fn2", "Close", K_FN2 }, { "DISP", "Peek", K_DISP } }; ui_hints(h, 5); }   /* b223: no film, no FN1 row */
    }
}
/* ---------------------------------------------------------------- Live LUT */
static const char *lut_src(int i) { return lut_group[i] == N_LUT_GROUPS - 1 ? "Card" : LUT_GROUP[lut_group[i]]; }
static void lrow(int i, int y, int sel)
{
    int h = L.h[i], rx = P_X + LUT_W - 18, lx = P_X + 20, cy = y + h / 2; char b[48], c[24];
    u32 lc = sel ? C_TEXT : ui_gray(205);
    switch (lr_kind[i]) {
    case LR_HEADER: { int g = lr_val[i], n = 0; for (int k = 0; k < n_luts; k++) if (!feat_lut_hidden(k)) n += g == -2 ? lut_group[k] < N_LUT_GROUPS - 1 : lut_group[k] == g; header_row(g == -2 ? "Built-in" : g == N_LUT_GROUPS - 1 ? "On the card" : LUT_GROUP[g], y, g == -2 ? n : g == N_LUT_GROUPS - 1 ? n : 0); return; }
    case LR_BASE: { int card = cfg.lut > 0 && feat_lut_is_card(cfg.lut - 1); const char *v = card ? (feat_lut_base(cfg.lut - 1) ? "V-Log L" : "Camera style") : "Rec.709";
        g_textb(&F_ROW, lx, cy - 2, "Input base", lc, 0); if (!rows_moving) g_textb(&F_XS, lx, cy + 22, card ? "OF THE ACTIVE CARD LUT" : "BUILT-IN: CAMERA STYLE", C_TEXT3, 24);
        if (card) value_pill(rx, cy, v, sel); else g_textb_r(&F_MDB, rx, cy + 7, v, C_TEXT3, 0); break; }
    case LR_OFF:
        g_textb(&F_ROW, lx, cy - 2, "Off", lc, 0); if (!rows_moving) g_textb(&F_XS, lx, cy + 22, "CAMERA COLOUR", C_TEXT3, 24);
        g_ring((rx - 12) * 256, cy * 256, 12 * 256, 2 * 256, lut_shown > 0 ? ui_gray(90) : C_ACCENT); if (lut_shown <= 0) g_disc((rx - 12) * 256, cy * 256, 6 * 256, C_ACCENT); break;
    case LR_STRENGTH: {
        g_textb(&F_ROW, lx, cy + 8, "Opacity", lc, 0);
        fmt_int(c, ui_lut_strength); s_cat(c, "%"); int w = value_pill(rx, cy, c, sel);
        ui_slider(rx - w - 14 - 120, 120, cy, ui_lut_strength * 4096 / 100, 0, 10, sel); break; }
    case LR_MODE: { const item *it = lut_mode_item; value_text(it, b); int w = g_textb_w(&F_MDB, b, 0);
        label_fit(lx, cy + 8, it->label, lc, rx - w - 50 - lx);
        g_textb_r(&F_MDB, rx - 20, cy + 7, b, sel ? C_ACCENT : C_TEXT2, 0); chev(rx - 4, cy, sel ? C_ACCENT : C_TEXT3); break; }
    case LR_LUT: { int k = lr_val[i], on = lut_shown == k + 1;
        label_fit(lx, cy - 2, lut_name[k], on ? C_ACCENT : lc, rx - (on ? 80 : 20) - lx);
        if (!rows_moving) { upper(b, lut_src(k), sizeof b); s_cat(b, feat_lut_base(k) ? "  ·  V-LOG" : "  ·  709"); g_textb(&F_XS, lx, cy + 22, b, C_TEXT3, 24); }
        if (on) { g_rrect(rx - 56, cy - 15, 56, 30, 15, C_ACCENT); g_textb_c(&F_XS, rx - 28, cy + 5, "ON", ui_gray(14), 24); } break; }
    }
}
static int lut_scrub(int i) { return lr_kind[i] == LR_STRENGTH; }
static void draw_lut(void)
{
    lut_sync();
    list_fit();
    can_backdrop(); status("Live LUT");
    draw_list_rows(lrow, lut_scrub);
    int k = L.n ? lr_kind[L.sel] : 0;
    if (!touch_mode) { hint h[] = { { "^v", "Select", K_DOWN }, { "<>", k == LR_LUT ? "Pack" : "Change", K_RIGHT }, { "SET", k == LR_LUT && lut_shown == lr_val[L.sel] + 1 ? "Off" : "Apply", K_MENU }, { "Fn2", "Back", K_FN2 }, { "DISP", "Peek", K_DISP } }; ui_hints(h, 5); }
    if (tc.down && tc.mode == M_SCRUB) { char c[12]; fmt_int(c, ui_lut_strength); s_cat(c, "%"); ui_bubble(clampi(tc.x, 60, P_X + LUT_W - 60), row_y(tc.id & 0xfff) + 4, c); }
}
/* ---------------------------------------------------------------- film shelf (fos_shelf.c) */
static void draw_static(int alpha)
{
    int r0, r1; if (!g_rows(&r0, &r1)) return;   /* b75: three separate strips -- the tab measuring used to run in all ten bands */
    if (r1 > TABS_Y - 16 && r0 < TABS_Y + 40) {
        int tw = -30;
        for (int g = 0; g < SH_COUNT; g++) if (shelf_visible(g)) tw += g_textb_w(&F_XS, shelf_names[g], 64) + 30;
        int tx = 360 - tw / 2, cx[SH_COUNT], gs[SH_COUNT], nv = 0;
        for (int g = 0; g < SH_COUNT; g++) if (shelf_visible(g)) { int w = g_textb_w(&F_XS, shelf_names[g], 64);
            g_textb(&F_XS, tx, TABS_Y, shelf_names[g], ALPHA(g == sh_group ? C_ACCENT : C_TEXT3, alpha), 64);
            if (g == sh_group) g_rrect(tx + w / 2 - 8, TABS_Y + 6, 16, 3, 1, ALPHA(C_ACCENT, alpha)); cx[nv] = tx + w / 2; gs[nv++] = g; tx += w + 30; }
        if (alpha == 255) for (int k = 0; k < nv; k++) {      /* touch pass: each shelf name answers up to half way to its neighbours (>= 106 px) */
            int a = k ? (cx[k - 1] + cx[k]) / 2 : cx[k] - 60, b = k < nv - 1 ? (cx[k] + cx[k + 1]) / 2 : cx[k] + 60;
            if (b - a < 106) { int m = (a + b) / 2; a = m - 53; b = m + 53; }
            if (a < 116) a = 116; if (b > SCR_W - 110) b = SCR_W - 110;              /* the corners belong to Back and Close */
            ui_hit(a, TABS_Y - 30, b - a, 66, HT(T_SHTAB, gs[k]), 0); }
    }
    if (r1 > CHIPS_Y && r0 < CHIPS_Y + 26) {
        static const char *lab[3] = { "ISO", "PROCESS", "TYPE" };
        for (int i = 0; i < 3; i++) { int ex = i == 2;
            g_rrect(chip_x[i], CHIPS_Y, chip_w[i], 26, 13, ALPHA(ex ? ui_gray(24) : ui_gray(17), alpha));
            g_rframe(chip_x[i], CHIPS_Y, chip_w[i], 26, 13, 1, ALPHA(ex ? C_ACCENT2 : ui_gray(46), alpha));
            g_textb(&F_XS, chip_x[i] + 12, CHIPS_Y + 18, lab[i], ALPHA(C_TEXT3, alpha), 24); }
    }
    if (r1 > DOTS_Y && r0 < DOTS_Y + 4) {
        int n = sh_n, step = n > 40 ? 8 : 12, x0 = 360 - n * step / 2;
        for (int i = 0; i < n; i++) g_disc((x0 + i * step + step / 2) * 256, DOTS_Y * 256, 2 * 256, ALPHA(ui_gray(60), alpha));
    }
}
static void draw_canisters(int spread, int fade_sides)
{
    struct { int i, d; } o[8]; int n = 0;
    for (int i = 0; i < sh_n && n < 8; i++) { int d = (i << 16) - sh_pos.x; if (ABS(d) > Q16(27) / 10) continue; o[n].i = i; o[n].d = d; n++; }
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) if (ABS(o[b].d) > ABS(o[a].d)) { int ti = o[a].i, td = o[a].d; o[a] = o[b]; o[b].i = ti; o[b].d = td; }
    for (int k = 0; k < n; k++) {
        int f = sh_list[o[k].i], d = o[k].d, mid = ABS(d) < 32768; can_pose p;
        pose_of(d, &p, spread);
        if (!mid) p.light = p.light * (4096 - fade_sides) >> 12;
        if (p.light <= 4) continue;
        can_draw(f, &p);
        if (f && f == cfg.look) {
            int cx = p.cx8 >> 8, top = p.floor_y + 4, tw = g_textb_w(&F_XS, "IN CAMERA", 24);     /* under the canister: above it are the shelf names */
            g_rrect(cx - tw / 2 - 10, top, tw + 20, 18, 9, can_ramp(R_AMBER, 186 * p.light / 256));
            g_textb_c(&F_XS, cx, top + 13, "IN CAMERA", ui_gray(14), 24);
        }
    }
}
/* b216: the favourite star. g_convex() fills convex shapes only and a pentagram is not one, so its ten vertices are
 * filled here: four sub-scanlines per row, every span accumulated into the pixels it covers (coverage 0..255), which
 * gives an anti-aliased edge without a second rasteriser. Vertices in 1/256 px, inner radius 0.382 R (the pentagram's). */
static void star_fill(int cx, int cy, int rad, u32 rgb, int al)
{
    static const short uv[10][2] = { { 0, -10000 }, { 5878, -8090 }, { 9511, -3090 }, { 9511, 3090 }, { 5878, 8090 },
                                     { 0, 10000 }, { -5878, 8090 }, { -9511, 3090 }, { -9511, -3090 }, { -5878, -8090 } };
    int px[10], py[10], cov[32], x0 = cx - rad - 1, w = 2 * rad + 3;
    if (al <= 0 || w > 32) return;
    for (int i = 0; i < 10; i++) {                                  /* outer vertex, then the inner one 36 degrees on */
        int r = i & 1 ? (rad * 382 + 500) / 1000 : rad, k = r * 256;
        px[i] = cx * 256 + 128 + (k * uv[i][0] + (uv[i][0] > 0 ? 5000 : -5000)) / 10000;
        py[i] = cy * 256 + 128 + (k * uv[i][1] + (uv[i][1] > 0 ? 5000 : -5000)) / 10000;
    }
    for (int y = cy - rad - 1; y <= cy + rad + 2; y++) {
        for (int i = 0; i < w; i++) cov[i] = 0;
        for (int s = 0; s < 4; s++) {
            int yc = y * 256 + 32 + s * 64, xs[10], n = 0;
            for (int i = 0; i < 10; i++) {
                int j = i == 9 ? 0 : i + 1;
                if ((py[i] <= yc) == (py[j] <= yc)) continue;
                xs[n++] = px[i] + (yc - py[i]) * (px[j] - px[i]) / (py[j] - py[i]);   /* < 2^25: 32-bit is enough */
            }
            for (int i = 1; i < n; i++) { int v = xs[i], k = i; while (k && xs[k - 1] > v) { xs[k] = xs[k - 1]; k--; } xs[k] = v; }
            for (int i = 0; i + 1 < n; i += 2) {                    /* the star is simple: pairs of crossings bound it */
                for (int x = xs[i] >> 8; x <= (xs[i + 1] - 1) >> 8; x++) {
                    int lo = xs[i] > x * 256 ? xs[i] : x * 256, hi = xs[i + 1] < x * 256 + 256 ? xs[i + 1] : x * 256 + 256, k = x - x0;
                    if (hi > lo && k >= 0 && k < w) cov[k] += hi - lo;
                }
            }
        }
        for (int i = 0; i < w; i++) { int a = cov[i] >> 2; if (a <= 0) continue; if (a > 255) a = 255; g_fill(x0 + i, y, 1, 1, ALPHA(rgb, al * a / 255)); }
    }
}
static void draw_info(void)
{
    if (!sh_n) return;
    int place = clampi((sh_pos.x + 32768) >> 16, 0, sh_n - 1), f = sh_list[place], frac = sh_pos.x - (place << 16);
    int a = (int)clampi(65536 - ABS(frac) * 22 / 10, 0, 65536) >> 4;   /* 0..4096 -- b72: no sh_drop fade any more */
    a = (int)((long long)a * a * (3 * 4096 - 2 * a) >> 24);                                                   /* smoothstep */
    int al = a * 255 >> 12, xo = -frac * 70 >> 16; char b[32]; const filmspec *s = can_spec(f);
    if (al > 0) {
        upper(b, film_brand(f), sizeof b);
        g_textb_c(&F_XS, 360 + xo, BRAND_Y, b, ALPHA(C_ACCENT, al), 64);
        if (f >= 1) { int fav = feat_fav(f), r = 11, sx = SCR_W - 24 - r;   /* b217: the star and its label grew a step (r 9 -> 11,
                                                                            * F_XS -> F_SM) so both read at arm's length; b224 takes the
                                                                            * label to F_MD -- the star stays 22 px wide, so the row still
                                                                            * ends where it did */
            star_fill(sx, BRAND_Y - 5, r, fav ? C_ACCENT : C_TEXT3, al);
            g_textb_r(&F_MD, sx - r - 14, BRAND_Y + 3, fav ? "Saved to favourites" : "Press PLAY to save", ALPHA(fav ? C_ACCENT : C_TEXT3, al), 0); }
        g_textb_cfit(&F_XL, 360 + xo, NAME_Y, film_name(f), ALPHA(C_TEXT, al), 0, 680);
        /* b217: the style line under the film name is gone at the user's request; the chips carry ISO / process / kind */
        b[0] = 0; fmt_int(b, s->iso);
        g_textb(&F_MDB, chip_vx[0], CHIPS_Y + 19, b, ALPHA(C_TEXT, al), 0);
        g_textb_fit(&F_MDB, chip_vx[1], CHIPS_Y + 19, s->process, ALPHA(C_TEXT, al), 0, chip_x[1] + chip_w[1] - 8 - chip_vx[1]);
        g_textb_fit(&F_MDB, chip_vx[2], CHIPS_Y + 19, s->kind, ALPHA(C_ACCENT, al), 0, chip_x[2] + chip_w[2] - 8 - chip_vx[2]);
    }
    int n = sh_n, step = n > 40 ? 8 : 12, x0 = 360 - n * step / 2, px = x0 + (clampi(sh_pos.x, 0, (n - 1) << 16) * step >> 16) + step / 2;
    g_rrect(px - 7, DOTS_Y - 2, 14, 4, 2, C_ACCENT);
}
static void draw_shelf(void)
{
    can_backdrop(); status_slim("Film", 0);
    draw_static(255);
    draw_canisters(256, 4060);   /* b91: only the canister on the stage. pose_of() dims the neighbours but
                                        * still leaves them lit enough to draw (light 148 at one card out), so three
                                        * canisters came back. 4060 of 4096 takes any non-centre canister to light 1,
                                        * under the `light <= 4` skip in draw_canisters(). */
    draw_info();
    /* touch pass: the stage zones (side canisters step, the centre one loads) and the star. b224: the old T_INFO
     * target was the whole block under the canister -- full width, BRAND_Y-24 down to HINTS_Y-6 -- so 720 x 142 px
     * of empty-looking space saved or unsaved the film on any stray tap. Only the star itself takes a tap now; the
     * label next to it promises PLAY, and PLAY works from the keyboard on this page as it always did. */
    { static const int zx[6] = { 0, 140, 300, 420, 580, 720 }; int top = TABS_Y + 36;
      for (int z = 0; z < 5; z++) ui_hit(zx[z], top, zx[z + 1] - zx[z], FLOOR_Y + 30 - top, HT(T_CAN, 8 + z - 2), HK_NOPRESS);
      int sf = sh_n ? sh_list[clampi((sh_pos.x + 32768) >> 16, 0, sh_n - 1)] : 0;
      if (sf >= 1) ui_hit(SCR_W - 24 - 11 - 22, BRAND_Y - 27, 44, 44, HT(T_INFO, 0), HK_NOPRESS); }
    if (pressed_id() == HT(T_INFO, 0)) ui_press_fill(SCR_W - 24 - 11 - 22, BRAND_Y - 27, 44, 44, 22);
    if (sh_group == SH_FAV && !sh_n) {                              /* b184: an empty page says how to fill it */
        g_textb_c(&F_SM, 360, 206, "No favourite films yet", C_TEXT2, 0);
        g_textb_c(&F_SM, 360, 234, "Press PLAY to save a film", C_TEXT3, 0);
    }
    int f = sh_n ? sh_list[clampi(sh_target, 0, sh_n - 1)] : 0;
    /* b217: the PLAY entry left the hint row at the user's request -- the star and its label already say what PLAY does */
    if (!touch_mode) { hint h[] = { { "<>", "Film", K_RIGHT }, { "^v", "Shelf", K_DOWN }, { "SET", f && f == cfg.look ? "Unload" : "Load", K_MENU }, { "FN1", "Fine-tune", K_FN1 }, { "Fn2", "Back", K_FN2 }, { "DISP", "Try live", K_DISP } }; ui_hints(h, 6); }
    else { g_textb(&F_XS, 24, SCR_H - 12, "SWIPE: FILMS  ·  UP / DOWN: SHELVES", ui_gray(70), 24);
      int pid = pressed_id(); ui_button(SCR_W - 148, SCR_H - 52, 136, 44, "Try live", 0, 0, pid == HT(T_PEEK, 3));   /* the shelf's peek (DISP): films load live */
      ui_hit(SCR_W - 160, SCR_H - 84, 160, 84, HT(T_PEEK, 3), 0); }
}
/* ---------------------------------------------------------------- tools that draw themselves */
static void draw_app(void)
{
    can_backdrop(); if (app_title) status(app_title);
    if (app_draw) app_draw(24, TOP_HIT, SCR_W - 48, HINTS_Y - TOP_HIT - 8, now);
    if (!touch_mode) { hint h[] = { { "Fn2", "Back", K_FN2 } }; ui_hints(h, 1); }
}

/* ---------------------------------------------------------------- b225: support the developer
 * The About page opens this as a self-drawn page (menu_run_app). Full-bleed on purpose: the code is 412 px tall and
 * needs almost the whole screen, so the top bar is dropped (app_title = 0) and the words go in the 260 px column on the
 * right; the only chrome is the Fn2 hint, plus a Back pill in touch mode.
 * The code is a *bitmap* of the original, not drawn from a payload: it is a sunburst (polar) reward code, which is not a
 * QR grid at all -- no encoder produces it and no decoder reads it (see donate_img.h). The gold "like" badge is painted
 * over the spot the original has it on, so it covers only pixels that were covered in the source too. */
static void donate_draw(int x, int y, int w, int h, u32 now)
{
    (void)x; (void)y; (void)w; (void)h; (void)now;
    const int qx = 16, qy = 28;
    g_fill(qx, qy, DONATE_W, DONATE_H, RGB(255, 255, 255));
    int by0, by1; if (!g_rows(&by0, &by1)) return;            /* only the rows of the band being composed */
    int r0 = clampi(by0 - qy, 0, DONATE_H), r1 = clampi(by1 - qy, 0, DONATE_H);
    for (int r = r0; r < r1; r++) {                           /* 1bpp rows -> runs, ~10 fills per row */
        const unsigned char *row = donate_bitmap[r];
        for (int c = 0; c < DONATE_W; ) {
            if (!((row[c >> 3] >> (7 - (c & 7))) & 1)) { c++; continue; }
            int e = c + 1;
            while (e < DONATE_W && ((row[e >> 3] >> (7 - (e & 7))) & 1)) e++;
            g_fill(qx + c, qy + r, e - c, 1, RGB(0, 0, 0));
            c = e;
        }
    }
    { int bx = qx + DONATE_BADGE_X, by = qy + DONATE_BADGE_Y;
      g_disc(bx << 8, by << 8, DONATE_BADGE_R << 8, RGB(252, 181, 0));
      g_line8((bx - 12) << 8, by << 8, (bx - 3) << 8, (by + 10) << 8, 5 << 8, RGB(255, 255, 255));
      g_line8((bx - 3) << 8, (by + 10) << 8, (bx + 13) << 8, (by - 11) << 8, 5 << 8, RGB(255, 255, 255)); }
    g_textb_fit(&F_MD, 452, 172, "Support the developer", C_ACCENT, 0, 256);
    g_textb_fit(&F_SM, 452, 222, "If NOVA got you a few good shots,", C_TEXT, 0, 256);
    g_textb_fit(&F_SM, 452, 250, "buy the developer a coffee.", C_TEXT, 0, 256);
    g_textb_fit(&F_SM, 452, 278, "Support funds the next build.", C_TEXT, 0, 256);
    g_textb(&F_XS, 452, 322, "by xhs: A墨白", C_TEXT3, 0);
    if (touch_mode) { int pid = pressed_id(); ui_button(SCR_W - 148, 10, 136, 44, "Back", 0, 0, pid == HT(T_APPBK, 0)); ui_hit(SCR_W - 160, 0, 160, 64, HT(T_APPBK, 0), 0); }
}
static int donate_key(u32 k) { (void)k; return 1; }
void menu_donate(void) { menu_run_app(donate_draw, donate_key); app_title = 0; }
/* ---------------------------------------------------------------- peek: one strip, the picture stays visible
 * touch pass: an 80 px strip with 112 x 96 previous / next buttons (hold = repeat on settings), the middle returns to the
 * menu; a swipe on the strip also steps; a tap on the picture returns */
static void draw_peek(void)
{
    lut_sync();
    int y = SCR_H - 92, x0 = 16, w = SCR_W - 32, h = 80, s = stk[sp].scr, pid = pressed_id(); char lab[64], val[64]; lab[0] = val[0] = 0;
    int sw = s == SC_SHELF || s == SC_LUT;                    /* b108: these two pages have an effect to switch off */
    int on = s == SC_SHELF ? cfg.look != 0 : lut_shown > 0;      /* what the picture actually shows, not where the cursor is */
    if (s == SC_SHELF) { int f = cfg.look; if (f) { s_cat(lab, film_brand(f)); s_cat(val, film_name(f)); } else if (lut_shown > 0 && lut_shown <= n_luts) { s_cat(lab, "LIVE LUT"); s_cat(val, lut_name[lut_shown - 1]); } else { s_cat(lab, "NOVA"); s_cat(val, "Camera style"); } }
    else if (s == SC_LUT) { int k = lut_shown > 0 && lut_shown <= n_luts ? lut_shown - 1 : -1; s_cat(lab, "LIVE LUT"); s_cat(val, k >= 0 ? lut_name[k] : "Off"); }
    else if (s == SC_PAGE && L.n) { upper(lab, vr[L.sel].it->label, sizeof lab); value_text(vr[L.sel].it, val); }
    else { s_cat(lab, "NOVA"); s_cat(val, cfg.look ? film_name(cfg.look) : "Camera style"); }
    int steps = s == SC_SHELF || s == SC_LUT || s == SC_PAGE;
    int cx = sw ? 304 : 360, cw = sw ? 348 : 420;             /* the pill takes the right end of the strip */
    ui_hit(0, 0, SCR_W, SCR_H, HT(T_PEEK, 2), HK_MODAL | HK_NOPRESS);
    g_rrect(x0, y, w, h, 22, ALPHA(ui_gray(48), 236)); g_rrect(x0 + 1, y + 1, w - 2, h - 2, 21, ui_gray(20));
    if (steps) for (int d = 0; d < 2; d++) { int bx = d ? x0 + w - 104 : x0 + 8, pr = pid == HT(T_PEEK, d);
        g_rrect(bx, y + 8, 96, h - 16, 16, pr ? C_ACCENT : ui_gray(30));
        u32 c = pr ? ui_gray(14) : C_TEXT; int dx = bx + 48, cy = y + h / 2, dd = d ? 1 : -1;
        g_line8((dx - dd * 5) * 256, (cy - 12) * 256, (dx + dd * 7) * 256, cy * 256, 800, c); g_line8((dx + dd * 7) * 256, cy * 256, (dx - dd * 5) * 256, (cy + 12) * 256, 800, c);
        ui_hit(d ? SCR_W - 132 : 0, y - 16, 132, SCR_H - (y - 16), HT(T_PEEK, d), s == SC_PAGE ? HK_REPEAT : 0); }
    if (pid == HT(T_PEEK, 4)) ui_press_fill(x0 + 120, y + 6, w - 240, h - 12, 16);
    g_textb_cfit(&F_XS, cx, y + 28, lab, C_ACCENT, 48, cw - 60);
    g_textb_cfit(&F_LG, cx, y + 60, val[0] ? val : "—", C_TEXT, 0, cw);
    ui_hit(132, y - 16, SCR_W - 264, SCR_H - (y - 16), HT(T_PEEK, 4), 0);
    if (sw) { int pr = pid == HT(T_PEEK, 5);
        g_rrect(496, y + 16, 88, 48, 16, pr ? ui_gray(60) : on ? C_ACCENT : ui_gray(34));
        g_textb_cfit(&F_MD, 540, y + 45, on ? "ON" : "OFF", on || pr ? ui_gray(14) : C_TEXT, 0, 80);
        ui_hit(492, y + 10, 96, 60, HT(T_PEEK, 5), 0); }
    else if (!touch_mode) g_textb_r(&F_XS, x0 + w - 120, y + 28, "DISP", C_TEXT3, 24);
}
/* ---------------------------------------------------------------- sheets (fos_ui.c ui_sheet; touch pass: big options)
 * picker: a grid of 72 px chips for short lists, a scrolling list of 76 px rows for long ones; risky items ask Apply /
 * Cancel; confirm: two 300 x 64 buttons; adjust: the value large, - / + 120 x 100 (hold = repeat), a 400 px slider. */
static void sheet_frame(int y, int h, const char *title, int done_btn)
{
    ui_hit(0, 0, SCR_W, SCR_H, HT(T_SCRIM, 0), HK_MODAL | HK_NOPRESS);
    g_rrect(8, y, SCR_W - 16, h + 24, 22, ui_gray(48)); g_rrect(9, y + 1, SCR_W - 18, h + 22, 21, ui_gray(24));   /* border as two spans: cheaper than g_rframe */
    ui_hit(8, y, SCR_W - 16, SCR_H - y, HT(T_SCRIM, 1), HK_NOPRESS);  /* the sheet itself: a tap between targets does nothing */
    g_textb_fit(&F_LG, 32, y + 52, title, C_TEXT, 0, done_btn ? SCR_W - 220 : SCR_W - 64);
    if (done_btn) { int pid = pressed_id(); ui_button(SCR_W - 160, y + 20, 128, 48, done_btn == 2 ? "Cancel" : "Done", 0, 0, pid == HT(T_DONE, 0));
        ui_hit(SCR_W - 176, y, 168, 84, HT(T_DONE, 0), 0); }
}
static void draw_sheets(void)
{
    if (sheet.x <= 200) return;
    int s12 = sheet.x >> 4, e = ease_out(s12), pid = pressed_id(), kf = !touch_mode;
    int h = sheet_h(), y = SCR_H - h * e / 4096;
    if (y < SHEET_TOP_MIN) y = SHEET_TOP_MIN;
    g_dim(0, 0, SCR_W, y + 22, 256 - s12 * 130 / 4096);
    if (picker) {
        const item *it = picker; int n = it->nch, pend = pick_pend >= 0;
        sheet_frame(y, h, it->label, 2);
        if (!pick_list) {
            for (int k = 0; k < n; k++) { int r = k / pick_cols, c = k % pick_cols, cx = 24 + c * (pick_chip_w + GAP), cy = y + 84 + r * (CHIP_H + GAP);
                int on = pend ? k == pick_pend : (it->val && *it->val == k);
                ui_hit(cx - GAP / 2, cy - GAP / 2, pick_chip_w + GAP, CHIP_H + GAP, HT(T_OPT, k), 0);
                if (band_vis(cy - 6, cy + CHIP_H + 6)) ui_chip(cx, cy, pick_chip_w, CHIP_H, it->choices[k], on, kf && k == pick_sel, pid == HT(T_OPT, k)); }
        } else {
            int top = y + 84, vis = pick_list_vis(), sc = sh_scroll.x >> 16;
            g_clip(8, top, SCR_W - 16, vis);
            emit_sheet_hits(y, vis, sc);
            for (int k = 0; k < n; k++) { int yy = top + k * OPT_H - sc; if (yy + OPT_H < top || yy > top + vis) continue;
                int on = pend ? k == pick_pend : (it->val && *it->val == k);
                if (!band_vis(yy, yy + OPT_H + 1)) continue;
                if (pid == HT(T_OPT, k)) ui_press_fill(20, yy + 2, SCR_W - 40, OPT_H - 4, 14);
                if (kf && k == pick_sel) ui_row_highlight(20, SCR_W - 40, yy + 2, OPT_H - 4);
                g_ring(56 * 256, (yy + OPT_H / 2) * 256, 12 * 256, 2 * 256, on ? C_ACCENT : ui_gray(90)); if (on) g_disc(56 * 256, (yy + OPT_H / 2) * 256, 6 * 256, C_ACCENT);
                g_textb_fit(&F_ROW, 88, yy + OPT_H / 2 + 8, it->choices[k], on ? C_ACCENT : C_TEXT, 0, SCR_W - 140);
                if (k < n - 1) g_fill(88, yy + OPT_H, SCR_W - 120, 1, C_SEP); }
            g_noclip();
            ui_scrollbar(SCR_W - 20, top + 6, vis - 12, sc, vis, n * OPT_H, tc.down && tc.mode == M_SHEET);
            if (n > 5) { char b[16], t[8]; b[0] = 0; fmt_int(t, pick_sel + 1); s_cat(b, t); s_cat(b, " / "); fmt_int(t, n); s_cat(b, t); g_textb_r(&F_SM, SCR_W - 190, y + 50, b, C_TEXT3, 0); }
        }
        if (pend) { int by = y + h - 84; g_fill(24, by - 6, SCR_W - 48, 1, C_SEP);
            ui_button(24, by + 8, 320, 60, "Cancel", 0, 0, pid == HT(T_CANCEL, 0)); ui_hit(16, by, 336, 84, HT(T_CANCEL, 0), 0);
            ui_button(SCR_W - 344, by + 8, 320, 60, "Apply", 1, kf, pid == HT(T_OK, 0)); ui_hit(SCR_W - 352, by, 336, 84, HT(T_OK, 0), 0); }
    } else if (confirm) {
        char t[64]; t[0] = 0; s_cat(t, tr(confirm->label)); s_cat(t, "?");
        sheet_frame(y, h, t, 0);
        ui_wrap(&F_MD, confirm->help ? confirm->help : "This cannot be undone.", 32, y + 86, SCR_W - 64, 26, C_TEXT2, 0, 2);
        int by = y + h - 92;
        ui_button(24, by + 12, 320, 64, "Cancel", 0, kf && !conf_focus, pid == HT(T_CANCEL, 0)); ui_hit(16, by, 336, 92, HT(T_CANCEL, 0), 0);
        ui_button(SCR_W - 344, by + 12, 320, 64, "Yes, go ahead", 1, kf && conf_focus, pid == HT(T_OK, 0)); ui_hit(SCR_W - 352, by, 336, 92, HT(T_OK, 0), 0);
    } else if (adj) {
        const item *it = adj; char b[40], r[40], t[12]; value_text(it, b);
        sheet_frame(y, h, it->label, 1);
        g_textb_c(&F_XL, 360, y + 128, b, C_ACCENT, 0);
        int cy = y + 178, v = it->val ? *it->val : 0, rr = it->max - it->min > 0 ? it->max - it->min : 1, k = clampi(rr < 500000 ? (v - it->min) * 4096 / rr : (v - it->min) / (rr >> 12), 0, 4096);
        int zero = it->min < 0 && it->max > 0 ? (rr < 500000 ? -it->min * 4096 / rr : -it->min / (rr >> 12)) : 0, st = it->step ? it->step : 1, ticks = (it->max - it->min) / st;
        ui_stepbtn(76, cy, 0, pid == HT(T_MINUS, 0), v > it->min); ui_hit(8, cy - 50, 136, 100, HT(T_MINUS, 0), HK_REPEAT);
        ui_stepbtn(SCR_W - 76, cy, 1, pid == HT(T_PLUS, 0), v < it->max); ui_hit(SCR_W - 144, cy - 50, 136, 100, HT(T_PLUS, 0), HK_REPEAT);
        ui_slider_big(ADJ_TRACK_X, ADJ_TRACK_W, cy, k, zero, ticks <= 20 ? ticks : 0, tc.down && tc.mode == M_SLIDER);
        ui_hit(ADJ_TRACK_X - 12, cy - 44, ADJ_TRACK_W + 24, 88, HT(T_SLIDE, 0), HK_SLIDER | HK_NOPRESS);
        r[0] = 0; fmt_int(t, it->min); s_cat(r, t); if (it->unit) s_cat(r, it->unit); g_textb(&F_SM, ADJ_TRACK_X, cy + 46, r, C_TEXT3, 0);
        r[0] = 0; fmt_int(t, it->max); s_cat(r, t); if (it->unit) s_cat(r, it->unit); g_textb_r(&F_SM, ADJ_TRACK_X + ADJ_TRACK_W, cy + 46, r, C_TEXT3, 0);
        if (!touch_mode) g_textb_c(&F_XS, 360, cy + 46, "<  >  STEP   ·   SET  DONE", C_TEXT3, 24);
    }
}
/* ---------------------------------------------------------------- test entry points (emu.py; tiny, always compiled)
 * Select a row of the current screen by its label (exact, case-insensitive, else the first containing it), so the test
 * presses SET / arrows on the row it means instead of counting rows. On the shelf: a film by look or stock name. */
static int s_eq(const char *a, const char *b) { while (*a && *b && (*a | 32) == (*b | 32)) a++, b++; return !*a && !*b; }
void menu_set_touch_mode(int on) { touch_mode = on; }
int menu_test_screen(void) { return g_open ? (stk[sp].scr | sp << 8 | compact << 12) : -1; }
int menu_test_sel(void) { return stk[sp].scr == SC_SHELF ? sh_target : L.sel; }
static const char *test_label(int i)
{
    switch (stk[sp].scr) {
    case SC_HOME: return sects[i].title;
    case SC_PAGE: return vr[i].it->type == IT_HEADER ? 0 : vr[i].it->label;
    case SC_LUT: return lr_kind[i] == LR_OFF ? "Off" : lr_kind[i] == LR_STRENGTH ? "Opacity" : lr_kind[i] == LR_BASE ? "Input base" : lr_kind[i] == LR_LUT ? lut_name[lr_val[i]] : 0;
    default: return 0;
    }
}
int menu_test_select(const char *w)
{
    int s = stk[sp].scr;
    if (!g_open) return -1;
    if (s == SC_SHELF) {
        for (int pass = 0; pass < 2; pass++) for (int g = 0; g < SH_COUNT; g++) { if (!shelf_visible(g) || g == SH_FAV) continue; shelf_fill(g, cfg.look);
            for (int i = 0; i < sh_n; i++) { int f = sh_list[i]; const char *n = f ? look_get(f)->name : "Camera style";
                if (pass ? (s_has(n, w) || s_has(film_name(f), w)) : (s_eq(n, w) || s_eq(film_name(f), w))) { sh_target = i; sh_pos.x = i << 16; sh_pos.v = 0; return i; } } }
        return -1;
    }
    if (s != SC_HOME && s != SC_PAGE && s != SC_LUT) return -1;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < L.n; i++) { const char *l = test_label(i);
        if (l && (pass ? s_has(l, w) : s_eq(l, w))) { L.sel = i; list_show(i, 1); return i; } }
    return -1;
}
/* row i of the current list on screen: y of its top (for touch tests), -1 if not visible */
int menu_test_row_y(int i) { if (i < 0 || i >= L.n) return -1;
    if (stk[sp].scr == SC_HOME) { int x, y, w, h; if (i == 0) return HC_Y; tile_rect(i, &x, &y, &w, &h); return y; }   /* touch pass: home is a grid */ int y = row_y(i); return y + L.h[i] / 2 < L.top || y + L.h[i] / 2 >= L.top + L.vis ? -1 : y; }
/* ---------------------------------------------------------------- frame */
/* b92: edge_hint() removed -- the left-edge swipe still works, it just draws no follow-the-finger bubble */
static int m_last_sel, m_last_sp, m_last_n;
void menu_draw(void)
{
    g_noclip();
    lut_sync();                                  /* b228: one place where the shown LUT state catches up with cfg.lut */
    m_last_sel = L.sel; m_last_sp = sp; m_last_n = stk[sp].scr == SC_LUT ? nlr : nvr;   /* b31/b75: what the last frame showed, for menu_dirty_top */
    { int y0, y1;
      if (g_rows(&y0, &y1)) {
          if (y0 == 0) {
              ui_hits_begin(1);
              peek_cleared = (g_open && compact && !picker && !confirm && !adj && !ui_toast_active(now)) ? 1 : 0;
              m_dirty_top = 0;
          } else if (m_dirty_top > 0 && y0 <= m_dirty_top && m_dirty_top < y1) {
              if (compact && !picker && !confirm && !adj) ui_hits_begin(1);
              else ui_hits_relist();
          } else {
              ui_hits_begin(0);
          }
      } }
    if (!g_open && s9_is_open()) { s9_draw(); return; }                       /* S9: */
    if (!g_open) { g_clear(0); return; }
    if (compact && !picker && !confirm && !adj) { g_clear(0); draw_peek(); ui_toast_draw(now); return; }
    if (sheet_covers_band()) g_clear(ui_gray(4));   /* b87: nothing of the page shows here, stop composing it */
    else switch (stk[sp].scr) {
    case SC_HOME: draw_home(); break;
    case SC_PAGE: draw_page(); break;
    case SC_LUT: draw_lut(); break;
    case SC_SHELF: draw_shelf(); break;
    case SC_APP: draw_app(); break;
    }
    g_noclip();
    draw_sheets();
    ui_toast_draw(now);
    /* b72: no dim wipe on a page change, no iris wipe when the menu opens -- both were pure decoration */
}
/* b31: while the list is gliding, the bands above it still hold the previous frame's pixels. Drawing them again is
 * pure work -- and every glyph they contain is looked up in the Chinese cache once more, which on a C4 card is what
 * actually stalls the frame. Returns the first row that may have changed (0 = the whole screen). Deliberately
 * conservative: anything that is not a bare list glide returns 0. */
int menu_dirty_top(void)
{
    int scr;
    if (!g_open || picker || confirm || adj || s9_is_open() || ui_toast_active(now)) { peek_cleared = 0; return (m_dirty_top = 0); }
    if (compact) return (m_dirty_top = peek_cleared ? (SCR_H - 96) : 0);
    peek_cleared = 0;
    scr = stk[sp].scr;
    if (scr != SC_PAGE && scr != SC_LUT) return (m_dirty_top = 0);
    if (sp != m_last_sp || L.sel != m_last_sel || (scr == SC_LUT ? nlr : nvr) != m_last_n) return (m_dirty_top = 0);
    if (!menu_animating()) return (m_dirty_top = 0);
    { int pos = L.scroll.x >> 16;
      if (mr_pos < -1) { mr_pos = pos; return (m_dirty_top = 0); }
      if (pos != mr_pos) { mr_pos = pos; return (m_dirty_top = L.top); } }
    return (m_dirty_top = 0);
}
