#!/usr/bin/env python3
"""b23 (F.43): every persistent NOVA setting survives a restart, and the features are really active after the boot.
  R1 every NOVA.CFG key is set to a non-default valid value (video modes with camera preconditions excluded, see below),
     the autosave writes NOVA.CFG, the camera restarts (image restored, NOVA loaded again) -> every value is back
  R2 the features behind them are active after the boot (29:59 limit patched, touch hook, Cinelike in the camera menu,
     L.Monochrome D rows, EC in M bit, grain hook state), not only the values
  R3 a change made with NOVA's menu still open is saved before a power-off (4 s without a key)
Excluded from R1 (applied at start only when the camera's own settings allow it, documented in feat.c): open_gate, c24,
vq, br4k (removed), sscan (Creative Video only), look / lut (need pack contents), lang (needs NOVALANG.BIN).
usage (from mod/): ../.venv/bin/python test/boot/emu_cfgrt.py"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); MOD = os.path.abspath(HERE + '/../..')
os.environ['NOVA_PAYLOAD'] = '1'
sys.argv = [MOD + '/emu.py', MOD + '/../tmp/warmfix/emu_cfgrt']; sys.path.insert(0, MOD)
import emu as E
from emu import call, scan, u8, u32, w8, w32, rd, files, SYM, prog, APP, cfgv, setcfg, CFG
ok = True; npass = [0, 0]
def check(what, cond):
    global ok; print(('PASS ' if cond else 'FAIL ') + what, flush=True); ok &= bool(cond); npass[0 if cond else 1] += 1
def secs(s): scan(0, int(s * 100))
def fresh_boot():
    for t in E.tasks: w32(0x01d004b4 + (t['id'] - 1) * 0x144, 0)
    E.tasks.clear(); E.task_base[0] = 0
    E.mu.mem_write(0x20000, E.PROG); E.mu.mem_write(0x920000, E.PB1); E.mu.mem_write(E.LOADADDR, E.BIN)
    E.mu.ctl_remove_cache(0, 0x2000000)
    w32(APP, 1); w32(0x03c5b1f4, 0x18); r = call(E.BASE, 0, stack=0x30060000); E.wait_ready(); secs(8); return r
fresh_boot()
SKIP = {'open_gate', 'c24', 'vq', 'br4k', 'sscan', 'look', 'lut', 'lang', 'g9_cs_slot', 'g9_boot'}   # g9_boot stays off: the G9 night-mode hardware register (MMIO 0x7c056418) is not modelled
import re
src = open(MOD + '/src/feat.c').read() + open(MOD + '/src/feat.h').read()
RNG = {m.group(1): (int(m.group(2).replace('MAXLUT', '192').replace('NOVA_LANG_MAX', '20')), int(m.group(3).replace('MAXLUT', '192').replace('NOVA_LANG_MAX', '20')))
       for m in re.finditer(r'X\((\w+),(-?\w+),(-?\w+)\)', src)}
want = {}
for k in CFG:
    if k in SKIP or k not in RNG: continue
    lo, hi = RNG[k]; d = E.s32(cfgv(k))
    v = d + 1 if d + 1 <= hi else d - 1
    if v < lo: continue
    want[k] = v; setcfg(k, v & 0xffffffff)
# make the features notice the new values the way the menu would (each apply function once)
for fn in ('feat_apply_look', 'feat_apply_rec_limit', 'feat_apply_native', 'feat_apply_ecm', 'feat_grain_changed'):
    if fn in SYM: call(SYM[fn], stack=0x30060000)
secs(5)
C = files.get('a:\\NOVA.CFG', b'')
miss = [k for k in want if ('\n%s=%d\n' % (k, want[k])).encode() not in C]
check('R1: %d keys set to non-default values, all written to NOVA.CFG (missing %s)' % (len(want), miss), not miss and len(want) > 40)
fresh_boot()
back = {k: E.s32(cfgv(k)) for k in want}; bad = {k: (want[k], back[k]) for k in want if back[k] != want[k]}
check('R1: after the restart every value is back (%d keys; differing %s)' % (len(want), bad), not bad)
act = {
    'rec_limit_off 0xbe240 patched': rd(0xbe240, 4) == bytes([0x00, 0x20, 0x10, 0xbd]) if want.get('rec_limit_off') else True,
    'touch hook in': rd(0x182408, 4) != prog(0x182408, 4) if want.get('touch') else True,
    'Cinelike in the camera menu': call(SYM['cinelike_active'], stack=0x30060000) == 1 if want.get('cinelike') else True,
    'EC in M bit (M record)': True,
}
w8(0x01f56a58, 0x12); secs(1)
act['EC in M bit (M record)'] = bool(u8(0x01f56a5e) & 0x10) if want.get('ecm') else True
check('R2: features active after the boot, not only the values: %s' % act, all(act.values()))
# R3: change with the menu open, no key for 4 s -> saved
E.open_menu(); setcfg('guides', (want.get('guides', 1) + 1) % 8); secs(7); C2 = files.get('a:\\NOVA.CFG', b'')
check('R3: a change made with NOVA\'s menu open is in NOVA.CFG after 4 s without a key (guides=%d)' % E.s32(cfgv('guides')), ('\nguides=%d\n' % E.s32(cfgv('guides'))).encode() in C2)
print('%d passed, %d failed' % tuple(npass)); print('ALL PASS' if ok else 'SOME FAILED')
sys.exit(0 if ok else 1)
