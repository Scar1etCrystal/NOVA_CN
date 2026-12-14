/* natmenu.c -- see natmenu.h and map/native-menu-model.md (pass eveMENU). GX80 firmware v1.2 only. */
#include "natmenu.h"
#include "natmenu_table.inc"
#include "native.h"                     /* natm: ui_jobs_done / ui_hook_active for the timeout diagnosis */

/* ---- firmware addresses (v1.2), all CERTAIN unless noted in the map */
#define FW_STR_PTR     0x00a3c380u   /* pb1: const u16 *str_ptr(sid): current-language string (clamped to 0x1fd6) */
#define FW_LANG_BYTE   0x03c64e70u   /* pb1: u8 current UI language */
#define FW_VAL_GET     0x00a578e4u   /* pb1: u16 menu_value(kind, item id): value the native menu displays, 0xffff none */
#define FW_REFRESH     0x002152ccu   /* MenuRefreshStates */
#define FW_REC_SCREEN  0x003cf4e4u   /* back to recording screen (menu close path, runs 0x212302 re-apply) */
#define FW_APP_ID      0x01d6dbd4u   /* u16 current UI app ([0x1d6dbd0+4]) */
#define G_BLOCK        0x01f5fd80u   /* menu globals: +0 page u8, +2 item u16, +4 value u16, +0xa level u8, +0xc table */
#define G_PAGE         (G_BLOCK + 0x0)
#define G_ITEM         (G_BLOCK + 0x2)
#define G_VAL          (G_BLOCK + 0x4)
#define G_LEVEL        (G_BLOCK + 0xa)
#define G_TBL          (G_BLOCK + 0xc)
#define G_SAVE         0x28u          /* bytes saved/restored (= what 0x215e8e saves) */

static u32 page_table(int pidx)
{
    switch (pidx) { case 0: return 0x01d20ab4u; case 9: return 0x01d21f84u; case 1: return 0x01d23ad4u;
                    case 2: return 0x01d22fa4u; case 3: return 0x01d22c74u; } return 0;
}
static u32 l1_handler(int pidx)
{
    switch (pidx) { case 0: case 9: return 0x002329d2u; case 1: return 0x002322e8u; case 2: return 0x0023200cu;
                    case 3: return 0x0023265au; } return 0;
}
static u32 l2_handler(int pidx)
{
    switch (pidx) { case 0: case 9: return 0x00231660u; case 1: return 0x00230edeu; case 2: return 0x00230cd0u;
                    case 3: return 0x00231444u; } return 0;
}

/* ---------------- diagnostics (natm): reason codes + ring, read over USB through the symbol nm_diag */
nm_diag_t nm_diag;
static volatile int last_reason;
void nm_note(int op, int item, int value, int reason, u32 fwret, int extra)
{
    nm_logent *e = &nm_diag.e[nm_diag.n % NM_LOG_N];
    e->t = p_ticks(); e->op = (u8)op; e->reason = (u8)reason; e->item = (u16)item; e->value = (u16)value;
    e->app = p_peek16(0x01d6dbd4u); e->fwret = fwret; e->extra = extra;
    nm_diag.n++; nm_diag.magic = 0x47444d4eu;
    if (reason) { nm_diag.last_reason = (u32)reason; last_reason = reason; }
}
int nm_last_reason(void) { return last_reason; }
static int refuse(int op, int item, int value, int reason, int err, u32 fwret, int extra)
{
    nm_diag.refusals++; nm_note(op, item, value, reason, fwret, extra); return err;
}

/* firmware identity check (v1.2): first word of every firmware function natmenu calls, plus the IMMUTABLE part of the first
 * row of each native page table ({u16 id, u8 state, u8 type, u32 sub}: id, type and sub only).
 * natm fix: the build that ran on the camera compared whole row words, i.e. also the live row-state byte (+2) that the
 * firmware's MenuRefreshStates 0x2152cc rewrites at every menu open: Playback row 0 (2D/3D, id 0x15) goes 4 -> 1 (hidden,
 * no 3D lens), Photo Style goes 4 -> 2 in modes that lock it. The dumps hold the never-refreshed .data state, so the
 * check passed in emulation and failed on the camera as soon as its menu had been opened once (map/natmenu-fix.md). */
static const u32 nm_sig[][2] = {
    {0x00231660u, 0x5ff0e92du}, {0x00230edeu, 0xe92d4872u}, {0x00230cd0u, 0xb570480bu}, {0x00231444u, 0xb5104898u},
    {0x002329d2u, 0x41f0e92du}, {0x002322e8u, 0xf642480eu}, {0x0023200cu, 0xe92d49c5u}, {0x0023265au, 0x4c8ab570u},
    {0x002152ccu, 0xf7f1b570u}, {0x00a3c380u, 0x71d6f641u}, {0x00a578e4u, 0xf64f4602u}, {0x003cf4e4u, 0xb57048fdu}};
static const struct { u32 row; u16 id; u8 type; u32 sub; } nm_rowsig[] = {
    {0x01d20ab4u, 0x032, 1, 0}, {0x01d21f84u, 0x032, 1, 0}, {0x01d23ad4u, 0x0d3, 1, 0x01d23c6cu},
    {0x01d22fa4u, 0x0cf, 1, 0}, {0x01d22c74u, 0x015, 1, 0}};
static int nm_ok = -1;
int nm_init(void)
{
    int bad = -1; u32 got = 0;
    for (u32 k = 0; k < sizeof nm_sig / sizeof nm_sig[0] && bad < 0; k++) {
        u32 w = p_peek16(nm_sig[k][0]) | ((u32)p_peek16(nm_sig[k][0] + 2) << 16);
        if (w != nm_sig[k][1]) { bad = (int)k; got = w; }
    }
    for (u32 k = 0; k < sizeof nm_rowsig / sizeof nm_rowsig[0] && bad < 0; k++) {
        u32 a = nm_rowsig[k].row, sub = p_peek16(a + 4) | ((u32)p_peek16(a + 6) << 16);
        if (p_peek16(a) != nm_rowsig[k].id || p_peek8(a + 3) != nm_rowsig[k].type || sub != nm_rowsig[k].sub) {
            bad = 0x100 + (int)k; got = p_peek16(a) | ((u32)p_peek8(a + 3) << 24); }
    }
    nm_ok = bad < 0;
    if (!nm_ok) { nm_diag.sig_fail++; nm_note(NM_OP_INIT, 0, 0, NM_R_SIG, got, bad); }
    return nm_ok ? 0 : -1;
}
static int fw_ok(void) { if (nm_ok != 1) nm_init(); return nm_ok == 1; }   /* a failure is re-checked, never cached */

int nm_item_count(void) { return NM_ITEM_COUNT; }
int nm_s9_tab_count(void) { return NM_S9_TABS; }
u16 nm_key(int i) { return (u16)(nm_items[i].id | (nm_items[i].play ? 0x8000u : 0)); }
int nm_find(u16 key)
{
    for (int i = 0; i < NM_ITEM_COUNT; i++) if (nm_key(i) == key) return i;
    return -1;
}

/* ---------------- strings */
static int put_utf8(char *b, int n, int max, u32 c)
{
    if (c < 0x80) { if (n + 1 >= max) return -1; b[n] = (char)c; return n + 1; }
    if (c < 0x800) { if (n + 2 >= max) return -1; b[n] = (char)(0xc0 | (c >> 6)); b[n + 1] = (char)(0x80 | (c & 0x3f)); return n + 2; }
    if (n + 3 >= max) return -1;
    b[n] = (char)(0xe0 | (c >> 12)); b[n + 1] = (char)(0x80 | ((c >> 6) & 0x3f)); b[n + 2] = (char)(0x80 | (c & 0x3f)); return n + 3;
}
int nm_language(void) { return p_peek8(FW_LANG_BYTE); }
int nm_string(u16 sid, char *buf, int max)
{
    if (max < 1) return NM_E_RANGE;
    buf[0] = 0;
    if (sid > 0x1fd6) return NM_E_RANGE;
    if (!fw_ok()) return NM_E_UI;
    u32 p = p_call(FW_STR_PTR | 1, sid, 0, 0, 0);
    if (p < 0x051dcd00u || p >= 0x05204d00u || (p & 1)) return NM_E_ICON;    /* not in the loaded text block: icon string */
    int n = 0;
    for (int k = 0; k < 512; k++) {
        u32 c = p_peek16(p + 2u * (u32)k);
        if (!c) break;
        if (c == 0x0a) c = '\n';
        else if (c < 0x20 || (c >= 0xe000 && c <= 0xf8ff)) continue;          /* layout codes / icon glyphs */
        int r = put_utf8(buf, n, max, c);
        if (r < 0) break;
        n = r;
    }
    buf[n] = 0;
    return n;
}
int nm_title(int i, char *b, int max) { if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE; return nm_string(nm_items[i].title_sid, b, max); }
int nm_help(int i, char *b, int max) { if (i < 0 || i >= NM_ITEM_COUNT) return NM_E_RANGE; return nm_string(nm_items[i].help_sid, b, max); }

/* ---------------- read side */
int nm_available(int i, int which)
{
    if (i < 0 || i >= NM_ITEM_COUNT || which < 0 || which > 1 || !nm_items[i].entry[which]) return -1;
    return p_peek8(nm_items[i].entry[which] + 2);
}
int nm_value_available(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return -1;
    u32 a = nm_items[i].sub[0];
    if (!a) return -1;
    for (int k = 0; k < 64; k++, a += 8) {
        u16 x = p_peek16(a);
        if (x == 0xffff) break;
        if (x == v) return p_peek8(a + 2);
    }
    return -1;
}
const nm_value *nm_value_info(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return 0;
    const nm_item *it = &nm_items[i];
    for (int k = 0; k < it->val_count; k++) if (nm_values[it->val_first + k].value == v) return &nm_values[it->val_first + k];
    return 0;
}
const nm_value *nm_value_at(int i, int k)   /* added by eveS9UI */
{
    if (i < 0 || i >= NM_ITEM_COUNT || k < 0 || k >= nm_items[i].val_count) return 0;
    return &nm_values[nm_items[i].val_first + k];
}
int nm_get(int i)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return -1;
    const nm_item *it = &nm_items[i];
    if (it->get_mode == NM_G_FIELD) return (p_peek8(it->get_addr) & it->get_mask) >> it->get_shift;
    if (it->get_mode == NM_G_MAP) {
        u32 raw = p_peek8(it->get_addr) & it->get_mask;
        for (int k = 0; k < it->val_count; k++)
            if (nm_values[it->val_first + k].raw == raw) return nm_values[it->val_first + k].value;
        return -1;
    }
    if (it->get_mode == NM_G_PB1) {
        if (!fw_ok()) return -1;
        u32 v = p_call(FW_VAL_GET | 1, it->pb1_kind, it->id, 0, 0) & 0xffff;
        return v == 0xffff ? -1 : (int)v;
    }
    return -1;
}
static int put_str(char *b, int max, const char *s)
{
    int n = 0;
    while (s[n] && n + 1 < max) { b[n] = s[n]; n++; }
    b[n] = 0; return n;
}
int nm_value_text(int i, u16 v, char *b, int max)
{
    if (max < 8) return NM_E_RANGE;
    const nm_value *x = nm_value_info(i, v);
    if (x && x->text) return put_str(b, max, x->text);
    static const char hx[] = "0123456789ABCDEF";
    u32 g = x ? x->glyph : v; int n = 0;
    b[n++] = '#';
    for (int s = 12; s >= 0; s -= 4) b[n++] = hx[(g >> s) & 15];
    b[n] = 0; return n;
}

/* values whose level-2 commit opens a firmware screen (0x215e8e + screen; eveMENU emulation "opens_screen", CERTAIN):
 * {item id, bit mask of values}; all are Rec/MP/Custom ids, values 1..4 */
static const struct { u16 id, mask; } nm_opens[] = {
    {0x03c, 1u << 3}, {0x021, 1u << 2}, {0x038, 0x1eu}, {0x07b, 1u << 2}, {0x0d3, 0x0eu}, {0x115, 1u << 4},
    {0x0e6, 1u << 1}, {0x0e7, 1u << 3}};
int nm_value_opens_screen(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT || nm_items[i].play || v > 15) return 0;
    for (u32 k = 0; k < sizeof nm_opens / sizeof nm_opens[0]; k++)
        if (nm_opens[k].id == nm_items[i].id) return (nm_opens[k].mask >> v) & 1;
    return 0;
}

/* ---------------- UI-task jobs (run by the firmware UI task via p_ui_call)
 * The job runs at the top level of the UI task's message loop (hook at 0xa355c, between two messages), never inside a
 * menu handler: no re-entrancy with the firmware menu (CERTAIN, native-integration.md §3). The level-2 commit reads only
 * item (+2), value (+4) and level (+0xa) of the menu globals (0x231660 body, CERTAIN) and has no UI-app precondition, so it
 * works the same with the firmware menu open behind NOVA (app 2) and on the plain shooting screen (app 1). The globals
 * are saved and restored around it so that a firmware menu that is really open keeps its own page / cursor. */
enum { JOB_SET = 1, JOB_OPEN = 2 };
enum { PD_IDLE = 0, PD_QUEUED, PD_DONE };
static struct { volatile u32 seq; u32 t0; int item; u16 value; volatile u8 state; u8 reason; u8 opens; u32 fwret; int got, app1; } pend;
static u32 pend_seq;
static u32 nm__job(u32 opx, u32 i, u32 v, u32 seq)
{
    const nm_item *it = &nm_items[i];
    u32 op = opx & 0xff, expect_screen = opx >> 8;    /* JOB_SET | 0x100: a value whose commit opens a firmware screen */
    int pidx = it->page_idx[0];
    u8 save[G_SAVE];
    u16 app0 = p_peek16(FW_APP_ID);
    nm_diag.jobs_run++;
    for (u32 k = 0; k < G_SAVE; k++) save[k] = p_peek8(G_BLOCK + k);
    p_poke8(G_PAGE, (u8)pidx); p_poke16(G_ITEM, it->id); p_poke32(G_TBL, page_table(pidx));
    u32 r;
    if (op == JOB_SET) {
        p_poke16(G_VAL, (u16)v); p_poke8(G_LEVEL, 2);
        r = p_call(l2_handler(pidx) | 1, 0, 0, 0, 0);
        u16 app1 = p_peek16(FW_APP_ID);
        int opened = app1 != app0;
        /* a screen opened by the commit (HDR SET, C1..C3 ...) saved this context (0x215e8e) for its own return path:
         * leave the globals to it; otherwise put back whatever menu state was there */
        if (!opened) for (u32 k = 0; k < G_SAVE; k++) p_poke8(G_BLOCK + k, save[k]);
        int got = nm_get((int)i);
        int reason = opened ? (expect_screen ? NM_R_OK : NM_R_SCREEN) : expect_screen ? NM_R_OK : (it->get_mode == NM_G_FIELD || it->get_mode == NM_G_MAP) && got != (int)v ? NM_R_NOTAKE : NM_R_OK;
        if (pend.seq == seq) { pend.fwret = r; pend.got = got; pend.app1 = app1; pend.reason = (u8)reason; __asm volatile("dmb ish" ::: "memory"); pend.state = PD_DONE; }
        nm_note(NM_OP_JOBSET, (int)i, (int)v, expect_screen && !opened ? NM_R_NOSCREEN : reason, r, opened ? app1 : got);   /* the S9 hand-over watchdog reports E23 itself */
    } else {
        p_poke8(G_LEVEL, 1);                    /* the handler saves this context (0x215e8e) for its return path */
        r = p_call(l1_handler(pidx) | 1, 0, 0, 0, 0);
        u16 app1 = p_peek16(FW_APP_ID);
        nm_note(NM_OP_JOBOPEN, (int)i, 0, 0, r, app1);   /* extra = app after the handler (app0 is in the entry's app field) */
        (void)app0;
    }
    return r;
}
static int queue(int op, int i, int v, u32 fn, u32 a0, u32 a1, u32 a2, u32 a3)
{
    int t = p_ui_call(fn, a0, a1, a2, a3);
    if (t == -1) return refuse(op, i, v, NM_R_NOHOOK, NM_E_UI, (u32)t, 0);
    if (t < 0) return refuse(op, i, v, NM_R_QFULL, NM_E_UI, (u32)t, 0);
    return t;
}

int nm_set(int i, u16 v)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return refuse(NM_OP_SET, i, v, NM_R_RANGE, NM_E_RANGE, 0, 0);
    const nm_item *it = &nm_items[i];
    if (it->cls != NM_C_PLAIN && it->cls != NM_C_APPLY) return refuse(NM_OP_SET, i, v, NM_R_CLASS, NM_E_CLASS, 0, it->cls);
    if (!nm_value_info(i, v)) return refuse(NM_OP_SET, i, v, NM_R_VALUE, NM_E_VALUE, 0, 0);
    if (!page_table(it->page_idx[0])) return refuse(NM_OP_SET, i, v, NM_R_PAGE, NM_E_CLASS, 0, it->page_idx[0]);
    int st = nm_available(i, 0);
    /* natm: state 4 only. State 3 = drawn but not selectable: in the live state the two state-3 rows are exactly Picture Size
     * with Quality = RAW (U+0x67 = 3 in the dump) and MP Exposure Mode outside Creative Video; the firmware's own "row
     * enabled" test 0x216288 is state == 4 (map/natmenu-fix.md). b3 accepted 3 and would have bypassed that rule. */
    if (st != NM_ST_ENABLED) return refuse(NM_OP_SET, i, v, NM_R_ROW, NM_E_UNAVAIL, 0, st);
    int vs = nm_value_available(i, v);
    if (vs >= 0 && vs != NM_ST_ENABLED) return refuse(NM_OP_SET, i, v, NM_R_VSTATE, NM_E_UNAVAIL, 0, vs);
    if (p_recording()) return refuse(NM_OP_SET, i, v, NM_R_REC, NM_E_BUSY, 0, 0);
    if (!fw_ok()) return refuse(NM_OP_SET, i, v, NM_R_SIG, NM_E_UI, 0, 0);
    u32 seq = ++pend_seq; if (!seq) seq = ++pend_seq;
    pend.state = PD_IDLE; pend.seq = seq; pend.item = i; pend.value = v; pend.opens = (u8)nm_value_opens_screen(i, v); pend.t0 = p_ticks();
    pend.state = PD_QUEUED; __asm volatile("dmb ish" ::: "memory");     /* before queueing: the UI task may run the job at once */
    int t = queue(NM_OP_SET, i, v, (u32)nm__job | 1, JOB_SET | (pend.opens ? 0x100u : 0), (u32)i, v, seq);
    if (t < 0) { pend.seq = 0; pend.state = PD_IDLE; return t; }
    nm_note(NM_OP_SET, i, v, 0, (u32)t, st);
    return t;
}
int nm_poll(int *item)
{
    if (item) *item = pend.item;
    if (pend.state == PD_QUEUED) {
        if (p_ticks() - pend.t0 < 1500u) return 0;
        pend.state = PD_IDLE; pend.seq = 0;
        return refuse(NM_OP_POLL, pend.item, pend.value, NM_R_TIMEOUT, NM_E_UI, ui_jobs_done(), ui_hook_active());
    }
    if (pend.state != PD_DONE) return 0;
    pend.state = PD_IDLE;
    if (pend.reason == NM_R_SCREEN) { last_reason = NM_R_SCREEN; return NM_E_SCREEN; }
    if (pend.reason) { nm_diag.refusals++; last_reason = pend.reason; nm_diag.last_reason = pend.reason; return NM_E_UI; }
    nm_diag.ok_commits++;
    return 1;
}
int nm_open_native(int i)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return refuse(NM_OP_OPEN, i, 0, NM_R_RANGE, NM_E_RANGE, 0, 0);
    const nm_item *it = &nm_items[i];
    if (it->kind == NM_K_LIST) return refuse(NM_OP_OPEN, i, 0, NM_R_LIST, NM_E_CLASS, 0, 0);   /* plain lists open the native sub-list: only valid inside the native menu */
    if (!page_table(it->page_idx[0])) return refuse(NM_OP_OPEN, i, 0, NM_R_PAGE, NM_E_CLASS, 0, it->page_idx[0]);
    int st = nm_available(i, 0);
    if (st != NM_ST_ENABLED) return refuse(NM_OP_OPEN, i, 0, NM_R_ROW, NM_E_UNAVAIL, 0, st);
    if (p_recording()) return refuse(NM_OP_OPEN, i, 0, NM_R_REC, NM_E_BUSY, 0, 0);
    if (!fw_ok()) return refuse(NM_OP_OPEN, i, 0, NM_R_SIG, NM_E_UI, 0, 0);
    int t = queue(NM_OP_OPEN, i, 0, (u32)nm__job | 1, JOB_OPEN, (u32)i, 0, 0);
    if (t >= 0) nm_note(NM_OP_OPEN, i, 0, 0, (u32)t, st);
    return t;
}
int nm_action(int i)
{
    if (i < 0 || i >= NM_ITEM_COUNT) return refuse(NM_OP_ACTION, i, 0, NM_R_RANGE, NM_E_RANGE, 0, 0);
    if (nm_items[i].cls != NM_C_ACTION) return refuse(NM_OP_ACTION, i, 0, NM_R_CLASS, NM_E_CLASS, 0, nm_items[i].cls);
    return nm_open_native(i);
}
int nm_refresh(void)
{
    if (!fw_ok()) return refuse(NM_OP_REFRESH, 0, 0, NM_R_SIG, NM_E_UI, 0, 0);
    return queue(NM_OP_REFRESH, 0, 0, FW_REFRESH | 1, 0, 0, 0, 0);
}
int nm_close_native(void)
{
    if (!fw_ok()) return refuse(NM_OP_CLOSE, 0, 0, NM_R_SIG, NM_E_UI, 0, 0);
    int t = queue(NM_OP_CLOSE, 0, 0, FW_REC_SCREEN | 1, 0, 0, 0, 0);
    if (t >= 0) nm_note(NM_OP_CLOSE, 0, 0, 0, (u32)t, 0);
    return t;
}
int nm_native_app(void) { return p_peek16(FW_APP_ID); }

/* ---------------- My Menu */
int nm_my_add(nm_mymenu *m, u16 key)
{
    for (int k = 0; k < m->count; k++) if (m->key[k] == key) return -2;
    if (m->count >= NM_MY_MAX) return -1;
    m->key[m->count++] = key; return 0;
}
int nm_my_del(nm_mymenu *m, int pos)
{
    if (pos < 0 || pos >= m->count) return -1;
    for (int k = pos; k + 1 < m->count; k++) m->key[k] = m->key[k + 1];
    m->count--; return 0;
}
void nm_my_clear(nm_mymenu *m) { m->count = 0; }
int nm_my_move(nm_mymenu *m, int from, int to)
{
    if (from < 0 || from >= m->count || to < 0 || to >= m->count) return -1;
    u16 k = m->key[from];
    if (from < to) for (int j = from; j < to; j++) m->key[j] = m->key[j + 1];
    else for (int j = from; j > to; j--) m->key[j] = m->key[j - 1];
    m->key[to] = k; return 0;
}
