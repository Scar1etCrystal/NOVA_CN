/* night-4 implementation: src/disp.c + src/hud.c */
#include "stub_common.h"
#include "disp.h"
int t_own(void) { return disp_own(); }
void t_release(int kind, int app0) { disp_release(kind, app0); }
void t_poll(void) { disp_poll(test_now); }
u32 t_front(void) { return disp_front(); }
int t_state(void) { return disp_state(); }
int t_owned(void) { return disp_owned(); }
void t_dead(void) { disp_task_dead(); }
void t_reset(void) { disp_reset(); }
const disp_stats *t_disp_stats(void) { return disp_get_stats(); }
__attribute__((section(".text.entry"))) int test_entry(void) { return 0; }
