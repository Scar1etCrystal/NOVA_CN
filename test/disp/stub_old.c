/* pre-night-4 implementation: tmp/night4/base/src/hud.c (present hook 0x966d08, hold, gate, menu-frame copy) */
#include "stub_common.h"
void t_menu_frame(int on, int ready) { hud_menu_frame(on, ready); }
void t_hold(int on) { hud_hold(on); }
void t_gate(int on) { hud_set_gate(on); }
int t_busy(void) { return hud_busy(); }
__attribute__((section(".text.entry"))) int test_entry(void) { return 0; }
