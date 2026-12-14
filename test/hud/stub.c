/* Emulator harness for mod/src/hud.c (integrated): minimal plat.h implementation + test entry points (not for the camera). */
#include "hud.h"
#include "disp.h"
volatile u32 test_now = 1000;
u32 p_ticks(void) { return test_now; }
u32 p_peek32(u32 a) { return *(volatile u32 *)a; } u16 p_peek16(u32 a) { return *(volatile u16 *)a; } u8 p_peek8(u32 a) { return *(volatile u8 *)a; }
void p_poke32(u32 a, u32 v) { *(volatile u32 *)a = v; }
void *p_memset(void *d, int c, u32 n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memset(void *d, int c, unsigned n) { return p_memset(d, c, n); }
void *memcpy(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void p_code_patch(u32 addr, const u8 *b, u32 n) { for (u32 i = 0; i < n; i++) ((volatile u8 *)addr)[i] = b[i]; }
static u32 spr_a[2][64 * 32] __attribute__((aligned(64)));
static u32 spr_b[128 * 16] __attribute__((aligned(64)));
volatile u32 test_colour = 0x11223344;
static void draw_fill(hud_elem *e, u32 *px, int w, int h, void *user) { (void)e; (void)user; for (int i = 0; i < w * h; i++) px[i] = test_colour + (u32)(i & 15); }
hud_elem *test_e[2];
int test_install(void) { return hud_install(); }
int test_add(void)
{
    test_e[0] = hud_add(1, HUD_SLOT_FIXED, 64, 32, spr_a[0], spr_a[1], draw_fill, 0);
    test_e[1] = hud_add(2, HUD_SLOT_FIXED, 128, 16, spr_b, 0, draw_fill, 0);
    if (!test_e[0] || !test_e[1]) return -1;
    hud_place(test_e[0], 96, 120); hud_place(test_e[1], 304, 200);
    hud_show(test_e[0], 1); hud_show(test_e[1], 1);
    return 2;
}
void test_tick(void) { hud_tick(test_now); }
void test_show(int i, int on) { hud_show(test_e[i], on); }
void test_move(int i, int x, int y) { hud_place(test_e[i], x, y); hud_invalidate(test_e[i]); }
void test_inval(int i) { hud_invalidate(test_e[i]); }
void test_remove(void) { hud_remove(); }
int test_layout(void) { return hud_layout(); }
int test_boxes(int *o) { return hud_native_boxes(o, 64); }
const hud_stats *test_stats(void) { return hud_get_stats(); }
int test_reason(void) { return hud_hidden_reason(); }
u32 test_yields(int i) { return test_e[i]->n_yield; }
static u32 spr_scope[256 * 100], spr_chip[176 * 32], spr_aud[32 * 72], spr_ft[720 * 4], spr_fl[4 * 472], spr_line[64 * 2];
hud_elem *lay[8];
int test_layout_full(int *out)
{
    lay[0] = hud_add(10, HUD_SLOT_SCOPE, 256, 100, spr_scope, 0, 0, 0);
    lay[1] = hud_add(11, HUD_SLOT_CHIP, 176, 32, spr_chip, 0, 0, 0);
    lay[2] = hud_add(12, HUD_SLOT_AUDIO, 32, 72, spr_aud, 0, 0, 0);
    lay[3] = hud_add(13, HUD_SLOT_FRAME_T, 720, 4, spr_ft, 0, 0, 0);
    lay[4] = hud_add(14, HUD_SLOT_FRAME_L, 4, 472, spr_fl, 0, 0, 0);
    int n = hud_layout();
    for (int i = 0; i < 5; i++) { out[5 * i] = lay[i] ? lay[i]->x : -1; out[5 * i + 1] = lay[i] ? lay[i]->y : -1; out[5 * i + 2] = lay[i] ? lay[i]->w : 0; out[5 * i + 3] = lay[i] ? lay[i]->h : 0; out[5 * i + 4] = lay[i] ? lay[i]->placed : 0; }
    return n;
}
int test_hline(int y) { for (int i = 0; i < 128; i++) spr_line[i] = 0xffffff80; return hud_add_hline(20, 40, 680, y, 2, 64, spr_line); }
int test_style(void) { return hud_style(); }
/* integration additions: menu frame mode, suspend, synchronous hide */
/* night 4: NOVA menu ownership (disp.c) replaces hold / menu-frame copy */
int test_own(void) { return disp_own(); }
void test_release(int kind, int app0) { disp_release(kind, app0); }
void test_poll(void) { disp_poll(test_now); }
u32 test_front(void) { return disp_front(); }
int test_dstate(void) { return disp_state(); }
const disp_stats *test_dstats(void) { return disp_get_stats(); }
void test_suspend(int on) { hud_suspend(on); }
void test_show_sync(int i, int on) { hud_show_sync(test_e[i], on); }
void test_recheck(void) { hud_recheck(); }
int test_installed(void) { return hud_installed(); }
__attribute__((section(".text.entry"))) int test_entry(void) { return 0; }
