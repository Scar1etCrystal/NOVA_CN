#!/usr/bin/env python3
"""natm (20 Nov 2026): native settings through natmenu on the REAL camera state sequence (map/natmenu-fix.md).

Reproduces the hardware failure of build b3 ("This function is not available" for every camera setting) and checks the fix.
Runs NOVA.BIN (natmenu.c) against the v1.2 image + live RAM dumps under Unicorn through emu.py's machine model; the firmware's
own code runs for: the menu open 0x2308ec (-> MenuRefreshStates 0x2152cc), the level-2 commit handlers, the level-1 row
handlers (hand-over), the menu-exit path 0x3cf4e4. natmenu's jobs run in the "UI task" exactly as on the camera: queued by
p_ui_call from NOVA's side, executed by nv_ui_recv (the hook at 0xa355c) when the UI loop comes round.

State sequence (what the camera did tonight, not what the dump holds):
  A. the camera's own menu is opened first (by the user, or by NOVA's "camera menu as backdrop" when NOVA's menu opens):
     0x2308ec(1) runs MenuRefreshStates -> live row states (Playback 2D/3D -> hidden). Only THEN does the S9 menu make its
     first natmenu call (s9_open -> nm_refresh). 26 commits across all five native tabs + refusals + hand-overs.
  B. firmware menu closed again (0x3cf4e4 -> plain shooting screen, app 1), language switched to Italian: commits again.

usage: test_natcommit.py [nova_out_dir]      (default: ../../out; b3 binary for the failing run: scratch/old)"""
import os, sys, json, struct
HERE = os.path.dirname(os.path.abspath(__file__)); MOD = os.path.abspath(HERE + '/../..'); G = os.path.abspath(MOD + '/..')
G = os.environ.get('GX80_ROOT', os.path.abspath(MOD + '/..'))
if len(sys.argv) > 1: os.environ['NOVA_OUT'] = os.path.abspath(sys.argv[1])
sys.argv = [sys.argv[0]]
sys.path.insert(0, MOD)
os.environ.setdefault('TMPDIR', G + '/tmp/night4/natm/scratch'); os.environ.setdefault('GX80_ROOT', G)
import emu as E
from unicorn import UcError

ok = True; npass = [0, 0]
def check(what, cond):
    global ok; print(('PASS ' if cond else 'FAIL ') + what, flush=True); ok &= bool(cond); npass[0 if cond else 1] += 1
SYM = E.SYM; call = E.call; s32 = E.s32; u8 = E.u8; u16 = E.u16; u32 = E.u32; w8 = E.w8; w32 = E.w32; rd = E.rd
APP = 0x01d6dbd4; GB = 0x01f5fd80
IX = json.load(open(G + '/tmp/eveMENU/natmenu_index.json'))
MODEL = json.load(open(G + '/tmp/eveMENU/menu_model.json'))['items']
NEW = 'nm_poll' in SYM
print('NOVA build:', os.environ.get('NOVA_OUT', MOD + '/out'), '(natm fix present)' if NEW else '(b3: no natm fix)')

# ---------------- machine: start NOVA, then the S9 environment of emu.py's s9_block (settings, pb2/pb5, strings, stubs)
r = call(E.BASE, 0); E.schedule(60); E.wait_ready()   # slim phase 2: NOVA initialises in its task once the camera is ready
check('NOVA entry creates its task (%d)' % r, r == 217)
D22 = open(G + '/dumps/gx80_mem_22m.bin', 'rb').read()
E.mu.mem_write(0x40000, D22[0x40000:0x55000]); E.w16(0x40426, 0); E.w16(0x40428, 0x102)
E.mu.mem_write(0xd20000, D22[0xd20000:0x1600000])
E._OVR.append(open(G + '/decrypted_v12/osdover.plaintext.bin', 'rb').read()); E.S9['on'] = True
w32(0x51dca68, 0xffffffff); call(0xa3c17c, 1); w8(0x3c64e70, 1)
for a in (0x2329d2, 0x3cf4e4):                     # emu.py stubs these two for its S9 block: run the real firmware here
    E.HOOKS.pop(a, None)
UISTACK = 0x30048000
def _ui_dly(): E.ticks[0] += max(1, E.R(E.UC_ARM_REG_R0)); E.ret(0)
UIK = {'on': False, 'slp': 0}
def _ui_slp():                                      # kernel sleep-until-wakeup 0x2f8ac (94 callers): i.Dynamic AUTO waits here for
    if UIK['on']: UIK['slp'] += 1; E.ret(0)         # the camera-control task's wake-up; no other task runs in this model -> woken at once
E.HOOKS[0x2f8ac] = _ui_slp; E.mu.hook_add(E.UC_HOOK_CODE, E.code, begin=0x2f8ac, end=0x2f8ac)
def ui_task():                                      # the UI loop comes round: nv_ui_recv runs the queued jobs (tmo 0)
    if rd(0xa355c, 4) == E.UI_ORIG: return
    h = E.HOOKS[0x2e53c]; E.HOOKS[0x2e53c] = _ui_dly   # a setter that sleeps (dly_tsk) just sleeps: the UI task is not NOVA's emulated task
    UIK['on'] = True
    try: call(SYM['nv_ui_recv'], 0x9e, 0x30050000, 0, stack=UISTACK)
    finally: E.HOOKS[0x2e53c] = h; UIK['on'] = False
def fw(fn, *a):                                     # a firmware routine run in the UI task's context
    return call(fn, *a, stack=UISTACK)
def nm(name, *a): return s32(call(SYM[name], *a))
def item_info(key):
    it = MODEL[key]; g = it.get('get') if isinstance(it.get('get'), dict) else None
    return it, (int(g['u_off'], 16) if g and g.get('u_off') else None)
def row_state(key, w=0): return nm('nm_available', IX[key], w)
def diag_last():
    n = u32(SYM['nm_diag'] + 4); e = SYM['nm_diag'] + 32 + 20 * ((n - 1) % 32)
    t, op, rs, item, val, app, fr, ex = struct.unpack('<IBBHHHIi', rd(e, 20)); return dict(op=op, reason=rs, item=item, value=val, app=app, fwret=fr, extra=ex)

# ---------------- A. the camera's own menu was opened before the first natmenu call (backdrop / user)
P2D = 0x01d22c74
st_before = u8(P2D + 2); app0 = u32(APP)
try: fw(0x2308ec, 1); opened = True
except UcError as e: opened = False; print('  menu open error', e)
check('A: firmware menu open 0x2308ec ran for real: app %d -> %d, menu globals page %d level %d table %#x' % (app0, u32(APP), u8(GB), u8(GB + 0xa), u32(GB + 0xc)),
      opened and u32(APP) == 2 and u32(GB + 0xc) != 0)
check('A: MenuRefreshStates (from the menu open) changed Playback row 0 (2D/3D, id 0x15) state %d -> %d; word now %#010x (b3 signature wanted 0x01040015)' % (st_before, u8(P2D + 2), u32(P2D)),
      st_before == 4 and u8(P2D + 2) == 1)
# first natmenu call of the S9 menu: s9_open() -> nm_refresh()
rr = nm('nm_refresh'); ui_task()
check('A: s9_open\'s nm_refresh is queued (%d) -- b3 refuses here with NM_E_UI (-6) for ever: its nm_init compared the live state byte' % rr, rr > 0)
if NEW:
    check('A: nm_init accepts the refreshed firmware (only immutable bytes compared; sig_fail %d)' % u32(SYM['nm_diag'] + 12), nm('nm_init') == 0 and u32(SYM['nm_diag'] + 12) == 0)

if NEW:   # Picture Size with Quality = RAW (dump: U+0x67 = 3) is a state-3 row: the firmware does not open it, neither does natmenu
    i = IX['M:0x002']; st = row_state('M:0x002'); a0 = u32(APP); r = nm('nm_open_native', i); ui_task()
    check('A: Picture Size hand-over refused while Quality = RAW (row state %d, quality %d): %d, reason E%d, app stays %d' % (st, u8(0x40067) & 7, r, nm('nm_last_reason'), u32(APP)),
          st == 3 and r == -4 and nm('nm_last_reason') == 13 and u32(APP) == a0)
COMMITS = ['M:0x00c', 'M:0x003', 'M:0x030', 'M:0x00a', 'M:0x009', 'M:0x019', 'M:0x03b', 'M:0x017', 'M:0x016', 'M:0x01a',     # Rec
           'M:0x025', 'M:0x035', 'M:0x027', 'M:0x07f', 'M:0x02d',                                                               # Motion Picture
           'M:0x119', 'M:0x0de', 'M:0x0e2', 'M:0x0ff', 'M:0x0e9',                                                               # Custom
           'M:0x0c6', 'M:0x0af', 'M:0x0bc', 'M:0x0c4',                                                                          # Setup
           'P:0x1d', 'P:0x0a']                                                                                                  # Playback
def pick(key):
    i = IX[key]; it, uo = item_info(key); cur = nm('nm_get', i)
    for v in it['values']:
        vv = v['value']
        if vv == cur or nm('nm_value_available', i, vv) not in (-1, 4) or call(SYM['nm_value_info'], i, vv) == 0: continue
        if NEW and call(SYM['nm_value_opens_screen'], i, vv): continue
        return vv, cur
    return None, cur
def commit(key, tag):
    i = IX[key]; it, uo = item_info(key); v, cur = pick(key)
    if v is None: return False, '%s: no other selectable value' % it['title_en']
    rs0 = row_state(key)
    if rs0 != 4:                                    # greyed by an earlier change (e.g. Silent Mode ON greys Shutter Type): must refuse
        t = nm('nm_set', i, v); ui_task(); rr = nm('nm_last_reason') if NEW else 0
        good = t == -4 and nm('nm_get', i) == cur and rr == 13
        return good, '%s refused (row state %d, E%d)%s' % (it['title_en'], rs0, rr, '' if good else ' FAIL')
    g0 = rd(GB, 0x28); a0 = u32(APP); u0 = u8(0x40000 + uo) if uo is not None else None
    t = nm('nm_set', i, v); ui_task()
    got = nm('nm_get', i); u1 = u8(0x40000 + uo) if uo is not None else None; m1 = u8(0x1f601b0 + uo) if uo is not None else None
    pr = nm('nm_poll', 0) if NEW else 1
    g1 = rd(GB, 0x28)
    mask = int(it['get']['mask'], 16) if uo is not None and isinstance(it['get'].get('mask'), str) else 0xff
    good = t > 0 and got == v and g1 == g0 and u32(APP) == a0 and pr == 1 and (uo is None or ((u1 ^ m1) & mask) == 0)
    why = '' if good else ' FAIL(t=%d poll=%d app %d->%d globals %s mirror %s last %s)' % (t, pr, a0, u32(APP), 'same' if g1 == g0 else g0.hex() + '->' + g1.hex(), m1, diag_last() if NEW else '')
    return good, '%s %s->%s%s%s' % (it['title_en'], cur, got, '' if uo is None else ' U+%#x %s->%s' % (uo, u0, u1), why)

def commit_block(tag):
    res = [commit(k, tag) for k in COMMITS]; n = sum(1 for g, _ in res if g)
    check('%s: %d/%d native settings committed through natmenu\'s UI-task job (firmware level-2 commit), read back from the settings working copy (nm_get, U == mirror), menu globals + app unchanged: %s' % (tag, n, len(res), '; '.join(d for _, d in res)), n == len(res))
    return n
fl0 = E.S9['flash']
commit_block('A (firmware menu open behind, app 2)')

# greyed row / hidden value / class refusals with reason codes
def refusal(key, v, exp_err, exp_reason, what):
    i = IX[key]; got0 = nm('nm_get', i); r = nm('nm_set', i, v); ui_task()
    rs = nm('nm_last_reason') if NEW else -1
    check('A: %s: nm_set refused %d (reason E%d), value unchanged (%d)' % (what, r, rs, nm('nm_get', i)), r == exp_err and nm('nm_get', i) == got0 and (not NEW or rs == exp_reason))
refusal('M:0x057', 1, -4, 13, 'greyed row iHandheld Night Shot (state %d)' % row_state('M:0x057'))
refusal('M:0x003', 6, -4, 14, 'hidden value Quality 3D FINE (value state %d)' % nm('nm_value_available', IX['M:0x003'], 6))
refusal('M:0x032', 1, -2, 11, 'screen item Photo Style via nm_set')
refusal('M:0x024', 0x10, -4, 13, 'state-3 row MP Exposure Mode (state %d; b3 accepted state 3)' % row_state('M:0x024'))

# a value whose commit opens a firmware screen (Guide Line 3 = custom position): the firmware's own behaviour; NOVA hands over
if NEW:
    i = IX['M:0x0e7']; a0 = u32(APP); t = nm('nm_set', i, 3); ui_task(); a1 = u32(APP); pr = nm('nm_poll', 0)
    check('A: Guide Line "custom" (opens-screen value, %d): its commit opens the firmware screen (app %d -> %d) as in the firmware menu; expected, nm_poll %d (the S9 menu hands over at once)' % (call(SYM['nm_value_opens_screen'], i, 3), a0, a1, pr),
          t > 0 and a1 not in (1, 2) and pr == 1 and call(SYM['nm_value_opens_screen'], i, 3) == 1)
    fw(0x3cf4e4); fw(0x2308ec, 1)                   # leave the screen the firmware way, camera menu open behind again
# hand-over: the row's own level-1 handler opens the firmware screen; the menu-exit path brings the camera back
def handover(key, action=False):
    i = IX[key]; a0 = u32(APP)
    t = nm('nm_action' if action else 'nm_open_native', i); ui_task(); a1 = u32(APP)
    e = diag_last() if NEW else {}
    fw(0x3cf4e4); a2 = u32(APP)
    return t > 0 and a1 not in (1, 2) and a2 == 1, '%s %d: app %d -> %d -> exit %d%s' % (MODEL[key]['title_en'], t, a0, a1, a2, (' (log op %d app-after %d)' % (e['op'], e['extra'])) if e else '')
HO = []
for k, act in (('M:0x032', False), ('M:0x002', False), ('M:0x01f', False), ('M:0x008', False), ('M:0x0ad', True)):
    fw(0x2308ec, 1); HO.append(handover(k, act))
check('A: hand-over with the camera menu open behind: Photo Style, Picture Size (now Quality FINE), Filter Settings + Rec Quality (list screens), Format (action + confirmation): the row handler opens the firmware screen, 0x3cf4e4 returns to the shooting screen: %s' % '; '.join(d for _, d in HO), all(g for g, _ in HO))

# ---------------- B. plain shooting screen (firmware menu closed), Italian
fw(0x3cf4e4)
w32(0x51dca68, 0xffffffff); call(0xa3c17c, 5); w8(0x3c64e70, 5)
check('B: camera back on the shooting screen (app %d, screen %#x), language Italian (%d)' % (u32(APP), u16(0x01d6dba0), nm('nm_language')), u32(APP) == 1 and nm('nm_language') == 5)
commit_block('B (plain shooting screen, app 1, Italian)')
HO = []
for k, act in (('M:0x032', False), ('M:0x002', False), ('M:0x01f', False), ('M:0x0ad', True)): HO.append(handover(k, act))
check('B: hand-over from the plain shooting screen: %s' % '; '.join(d for _, d in HO), all(g for g, _ in HO))
# a firmware screen that ends through its own menu_return 0x230a22 (16 screens do): back to the firmware menu (app 2) with the
# context natmenu set (the page / row of the item); s9_native_poll then sees app 2 and NOVA closes it with 0x3cf4e4
i = IX['M:0x032']; t = nm('nm_open_native', i); ui_task(); a1 = u32(APP)
try: fw(0x230a22); mr = True
except UcError as e: mr = False; print('  menu_return error', e)
a2 = u32(APP); pg, itm, lv = u8(GB), u16(GB + 2), u8(GB + 0xa); fw(0x3cf4e4); a3 = u32(APP)
check('B: Photo Style screen ends via menu_return 0x230a22: app %d -> %d (firmware menu, page %d item %#x level %d) -> 0x3cf4e4 -> %d' % (a1, a2, pg, itm, lv, a3),
      t > 0 and mr and a1 not in (1, 2) and a2 == 2 and itm == 0x32 and a3 == 1)
check('no flash / EEPROM routine reached (%d)' % (E.S9['flash'] - fl0), E.S9['flash'] == fl0)
if NEW:
    d = SYM['nm_diag']; magic, n, last, sigf, jobs, refu, okc = struct.unpack('<7I', rd(d, 28))
    check('nm_diag ring: magic %#x, %d entries, %d jobs run, %d ok commits, %d refusals, last reason E%d' % (magic, n, jobs, okc, refu, last), magic == 0x47444d4e and okc >= 45 and sigf == 0)
print('%d passed, %d failed' % tuple(npass)); print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)
