/* Simulator stand-in for src/natmenu.c (pass eveS9UI): the same API and the same generated item / S9 tables, with the
 * camera replaced by data from the RAM dump (host/nm_mock_data.inc, gen/mks9data.py): firmware strings in English and
 * Italian, the current value of every item, live row and value states. nm_set changes a settings memory; screen items
 * "open" a fake firmware screen whose app id the simulator script can end (nm_mock_native_exit). Language: nm_mock_lang. */
#include "../src/natmenu.h"
#include "../src/natmenu_table.inc"
#include "nm_mock_data.inc"
#include <string.h>
#include <stdio.h>
int nm_mock_lang = 1;                  /* 1 English, 5 Italian */
int nm_mock_recording = 0;
static int cur[NM_ITEM_COUNT], inited, app = 1, native_item = -1;
static u8 state_over[NM_ITEM_COUNT][2];    /* 0 = as in the dump, else state + 1 */
static void init(void) { if (inited) return; inited = 1; for (int i = 0; i < NM_ITEM_COUNT; i++) cur[i] = mock_item[i].cur; }
int nm_init(void) { init(); return 0; }
int nm_item_count(void) { return NM_ITEM_COUNT; }
int nm_s9_tab_count(void) { return NM_S9_TABS; }
u16 nm_key(int i) { return (u16)(nm_items[i].id | (nm_items[i].play ? 0x8000u : 0)); }
int nm_find(u16 key) { for (int i = 0; i < NM_ITEM_COUNT; i++) if (nm_key(i) == key) return i; return -1; }
int nm_language(void) { return nm_mock_lang; }
int nm_string(u16 sid, char *buf, int max)
{
    if (max < 1) return NM_E_RANGE;
    buf[0] = 0;
    for (int k = 0; k < MOCK_NSTR; k++) if (mock_str[k].sid == sid) {
        const char *s = nm_mock_lang == 5 && mock_str[k].it ? mock_str[k].it : mock_str[k].en;
        if (!s) return NM_E_ICON;
        int n = 0; while (s[n] && n + 1 < max) { buf[n] = s[n]; n++; } buf[n] = 0; return n; }
    return NM_E_ICON;
}
int nm_title(int i, char *b, int max) { if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE; return nm_string(nm_items[i].title_sid, b, max); }
int nm_help(int i, char *b, int max) { if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE; return nm_string(nm_items[i].help_sid, b, max); }
int nm_available(int i, int which)
{
    if (i < 0 || i >= NM_ITEM_COUNT || which < 0 || which > 1 || !nm_items[i].entry[which]) return -1;
    if (state_over[i][which]) return state_over[i][which] - 1;
    return mock_item[i].st[which];
}
void nm_mock_set_state(int i, int which, int st) { if (i >= 0 && i < NM_ITEM_COUNT) state_over[i][which] = (u8)(st + 1); }
int nm_value_available(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return -1;
    for (int k = 0; k < mock_item[i].nvs; k++) if (mock_item[i].vs[k][0] == v) return mock_item[i].vs[k][1];
    return -1;
}
const nm_value *nm_value_info(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return 0;
    const nm_item *it = &nm_items[i];
    for (int k = 0; k < it->val_count; k++) if (nm_values[it->val_first + k].value == v) return &nm_values[it->val_first + k];
    return 0;
}
const nm_value *nm_value_at(int i, int k) { if (i < 0 || i >= NM_ITEM_COUNT || k < 0 || k >= nm_items[i].val_count) return 0; return &nm_values[nm_items[i].val_first + k]; }
int nm_get(int i) { init(); if (i < 0 || i >= NM_ITEM_COUNT) return -1; return cur[i]; }
int nm_value_text(int i, u16 v, char *b, int max)
{
    const nm_value *x = nm_value_info(i, v);
    if (x && x->text) { snprintf(b, max, "%s", x->text); return (int)strlen(b); }
    return snprintf(b, max, "#%04X", x ? x->glyph : v);
}
static int ticket = 1;
int nm_set(int i, u16 v)
{
    init();
    if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE;
    const nm_item *it = &nm_items[i];
    if (it->cls != NM_C_PLAIN && it->cls != NM_C_APPLY) return NM_E_CLASS;
    if (!nm_value_info(i, v)) return NM_E_VALUE;
    int st = nm_available(i, 0); if (st < 0) st = nm_available(i, 1);
    if (st != NM_ST_ENABLED && st != NM_ST_SHOWN) return NM_E_UNAVAIL;
    int vs = nm_value_available(i, v); if (vs >= 0 && vs != NM_ST_ENABLED) return NM_E_UNAVAIL;
    if (nm_mock_recording) return NM_E_BUSY;
    cur[i] = v; printf("nm_set item %d = 0x%x\n", i, v);
    return ticket++;
}
int nm_open_native(int i)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE;
    if (nm_items[i].kind == NM_K_LIST) return NM_E_CLASS;
    int st = nm_available(i, 0); if (st < 0) st = nm_available(i, 1);
    if (st != NM_ST_ENABLED) return NM_E_UNAVAIL;
    if (nm_mock_recording) return NM_E_BUSY;
    native_item = i; app = 0x1d; printf("nm_open_native item %d (fn %#x)\n", i, nm_items[i].native_fn);
    return ticket++;
}
int nm_action(int i) { if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE; if (nm_items[i].cls != NM_C_ACTION) return NM_E_CLASS; return nm_open_native(i); }
int nm_refresh(void) { return ticket++; }
int nm_close_native(void) { app = 1; return ticket++; }
int nm_native_app(void) { return app; }
int nm_mock_native_item(void) { return app != 1 && app != 2 ? native_item : -1; }
void nm_mock_native_exit(void) { app = 2; native_item = -1; }       /* the firmware screen returns to its menu (menu_return 0x230a22) */
int nm_my_add(nm_mymenu *m, u16 key)
{
    for (int k = 0; k < m->count; k++) if (m->key[k] == key) return -2;
    if (m->count >= NM_MY_MAX) return -1;
    m->key[m->count++] = key; return 0;
}
int nm_my_del(nm_mymenu *m, int pos) { if (pos < 0 || pos >= m->count) return -1; for (int k = pos; k + 1 < m->count; k++) m->key[k] = m->key[k + 1]; m->count--; return 0; }
void nm_my_clear(nm_mymenu *m) { m->count = 0; }
int nm_my_move(nm_mymenu *m, int from, int to)
{
    if (from < 0 || from >= m->count || to < 0 || to >= m->count) return -1;
    u16 k = m->key[from];
    if (from < to) for (int j = from; j < to; j++) m->key[j] = m->key[j + 1]; else for (int j = from; j > to; j--) m->key[j] = m->key[j - 1];
    m->key[to] = k; return 0;
}
/* natm (20 Nov 2026): diagnostics API of natmenu.c (reason codes, nm_diag ring, commit poll), simulator stand-ins */
nm_diag_t nm_diag;
static int mock_last_reason;
int nm_last_reason(void) { return mock_last_reason; }
void nm_note(int op, int item, int value, int reason, u32 fwret, int extra)
{
    nm_logent *e = &nm_diag.e[nm_diag.n % NM_LOG_N]; e->op = (u8)op; e->reason = (u8)reason; e->item = (u16)item; e->value = (u16)value;
    e->fwret = fwret; e->extra = extra; nm_diag.n++; nm_diag.magic = 0x47444d4eu; if (reason) mock_last_reason = reason;
}
int nm_value_opens_screen(int i, u16 v) { (void)i; (void)v; return 0; }
int nm_poll(int *item) { if (item) *item = -1; return 0; }
