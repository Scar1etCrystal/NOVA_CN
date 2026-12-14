/* Emulator harness (test/disp): minimal plat.h implementation shared by the old and the new image (not for the camera). */
#include "hud.h"
volatile u32 test_now = 1000;
u32 p_ticks(void) { return test_now; }
u32 p_peek32(u32 a) { return *(volatile u32 *)a; } u16 p_peek16(u32 a) { return *(volatile u16 *)a; } u8 p_peek8(u32 a) { return *(volatile u8 *)a; }
void p_poke32(u32 a, u32 v) { *(volatile u32 *)a = v; }
void *p_memset(void *d, int c, u32 n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memset(void *d, int c, unsigned n) { return p_memset(d, c, n); }
void *memcpy(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void p_code_patch(u32 addr, const u8 *b, u32 n) { for (u32 i = 0; i < n; i++) ((volatile u8 *)addr)[i] = b[i]; }
static u32 spr[64 * 32] __attribute__((aligned(64)));
static hud_elem *el;
volatile u32 test_elem_tag = 0x48000000u;
static void draw(hud_elem *e, u32 *px, int w, int h, void *u) { (void)e; (void)u; for (int i = 0; i < w * h; i++) px[i] = test_elem_tag; }
int t_install(void) { return hud_install(); }
int t_add_elem(void) { el = hud_add(1, HUD_SLOT_FIXED, 64, 32, spr, 0, draw, 0); if (!el) return -1; hud_place(el, 384, 116); hud_show(el, 1); return 1; }
void t_elem_show(int on) { hud_show(el, on); }
void t_elem_inval(void) { hud_invalidate(el); }
void t_tick(void) { hud_tick(test_now); }
const hud_stats *t_hud_stats(void) { return hud_get_stats(); }
