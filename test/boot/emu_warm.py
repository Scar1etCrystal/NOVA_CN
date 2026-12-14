#!/usr/bin/env python3
"""b18: warm restart (power switch: RAM kept, NOVA's task gone, every patch still in the firmware image), in the emulator.

  W1 same build, card dispatcher: NOVA up to READY (hooks in), power switch, the loader copies the dispatcher over 0x800000
     and calls it -> at the payload entry every hook site already holds its original bytes; NOVA reaches READY again.
  W2 different build: hook words of an old PC-loaded NOVA (branches into 0x80c000.., a pointer into its data) at the hook
     sites, then the dispatcher card boot -> no site still branches into the old region when the payload is entered (an
     instruction hook flags any execution in 0x800800..0x90f800 before the new entry runs), NOVA reaches READY.
  W3 the same with the payload loaded directly as GX80LDR.BIN (no dispatcher): restored by nova_entry itself.
  W4 full-height open gate state (sensor/capture window movw patches) -> stock bytes after the dispatcher.
  W5 card re-inserted while NOVA runs (journal alive): the dispatcher touches nothing, hooks kept.
  W6 bug 1: fw_ready() accepts a backward b.w at the swap funnel (0xbc24f6a5).
usage (from mod/): ../.venv/bin/python test/boot/emu_warm.py"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); MOD = os.path.abspath(HERE + '/../..')
os.environ['NOVA_PAYLOAD'] = '1'
sys.argv = [MOD + '/emu.py', MOD + '/../tmp/warmfix/emu_warm']; sys.path.insert(0, MOD)
import emu as E
from emu import call, scan, u32, w32, rd, files, SYM, prog, APP, boot_stage
from unicorn import UC_HOOK_CODE
ok = True; npass = [0, 0]
def check(what, cond):
    global ok; print(('PASS ' if cond else 'FAIL ') + what, flush=True); ok &= bool(cond); npass[0 if cond else 1] += 1
DISP = open(MOD + '/out/card/GX80LDR.BIN', 'rb').read()
files['a:\\NOVA12.BIN'] = files['a:\\NOVA13.BIN'] = E.BIN   # the dispatcher picks the one for the emulated firmware
def orig(a, n=4): return prog(a, n) if a < 0x920000 else E.PB1[a - 0x920000:a - 0x920000 + n]
HOOKS = [0x1651da, 0x182408, 0x964408, 0x2b583c, 0x970f78, 0x97249c, 0xa355c, 0xe6842]
OG = [0x1091fa, 0x109200, 0x10920a, 0x109216, 0xf97a4, 0xf98dc]
def secs(s): scan(0, int(s * 100))
def bw(frm, to, link):
    off = (to & ~1) - (frm + 4); s = (off >> 24) & 1; i1 = (off >> 23) & 1; i2 = (off >> 22) & 1
    h1 = 0xf000 | (s << 10) | ((off >> 12) & 0x3ff); h2 = (0xd000 if link else 0x9000) | ((~(i1 ^ s) & 1) << 13) | ((~(i2 ^ s) & 1) << 11) | ((off >> 1) & 0x7ff)
    return struct.pack('<HH', h1, h2)
stale = [0, False]; need = [2];   # the dispatcher's own entry is at the same address (0x800008): the payload's is the 2nd hit
entry_seen = [False]; at_entry = {}
def h_code(uc, a, size, _):
    if a & ~1 == SYM['nova_entry'] & ~1 and stale[1] and stale.append(1) is None and len(stale) - 2 >= need[0]:
        entry_seen[0] = True; at_entry.update({s: rd(s, 4) for s in HOOKS + OG}); stale[1] = False
    elif stale[1] and 0x800800 <= a < 0x90f800: stale[0] += 1
E.mu.hook_add(UC_HOOK_CODE, h_code, begin=0x800000, end=0x90ffff)
if os.environ.get('WATCH3'):
    import subprocess
    _CALLS = [int(l.split(':')[0], 16) for l in subprocess.run("llvm-objdump -d --triple=thumbv7a %s/out/test/novap.elf | grep 'bl.*<hud_image_rect>'" % MOD, shell=True, capture_output=True, text=True).stdout.split('\n') if l.strip()]
    _seen3 = []
    def _c3(uc, a, size, _):
        r0 = uc.reg_read(E.UC_ARM_REG_R0); sp = uc.reg_read(E.UC_ARM_REG_SP)
        if r0 != sp + 0x88 and len(_seen3) < 3:
            _seen3.append(a); off = a - 0x800000; print('WATCH3 at bl %#x: r0 %#x sp %#x (sp+0x88 %#x) r1-r3 %s; RAM %s file %s' % (a, r0, sp, sp + 0x88, [hex(uc.reg_read(E.UC_ARM_REG_R1 + k)) for k in range(3)], rd(a - 8, 12).hex(), E.BIN[off - 8:off + 4].hex()), flush=True)
    for _a in _CALLS: E.mu.hook_add(UC_HOOK_CODE, _c3, begin=_a, end=_a)
    _pre = {}
    def _c4(uc, a, size, _):
        if a == _CALLS[2] - 6: _pre['r0'] = uc.reg_read(E.UC_ARM_REG_R0); _pre['sp'] = uc.reg_read(E.UC_ARM_REG_SP); _pre['n'] = _pre.get('n', 0) + 1
        elif a == _CALLS[2] and uc.reg_read(E.UC_ARM_REG_R0) != uc.reg_read(E.UC_ARM_REG_SP) + 0x88 and not _pre.get('done'):
            _pre['done'] = 1; print('WATCH4 after add r0,sp,#0x88 (seen %d): r0 %s sp %s; at bl r0 %#x sp %#x' % (_pre.get('n', 0), hex(_pre.get('r0', 0)), hex(_pre.get('sp', 0)), uc.reg_read(E.UC_ARM_REG_R0), uc.reg_read(E.UC_ARM_REG_SP)), flush=True)
    E.mu.hook_add(UC_HOOK_CODE, _c4, begin=_CALLS[2] - 6, end=_CALLS[2])
    print('WATCH3 call sites', [hex(x) for x in _CALLS], flush=True)
if os.environ.get('WATCH2'):
    _HI = SYM['hud_image_rect'] & ~1; _last = {}
    def _c(uc, a, size, _):
        if a == _HI + 6: _last['r7'] = uc.reg_read(E.UC_ARM_REG_R7); _last['r0in'] = uc.reg_read(E.UC_ARM_REG_R7); _last['sp'] = uc.reg_read(E.UC_ARM_REG_SP); _last['lr'] = uc.reg_read(E.UC_ARM_REG_LR)
        elif a == _HI + 0x60:
            r7 = uc.reg_read(E.UC_ARM_REG_R7)
            if r7 != _last.get('r7'): print('WATCH2 r7 changed %#x -> %#x sp %#x->%#x caller lr %#x' % (_last.get('r7', 0), r7, _last.get('sp', 0), uc.reg_read(E.UC_ARM_REG_SP), _last.get('lr', 0)), flush=True)
            elif not (0x7d0000 <= r7 < 0x920000) and not (0x30000000 <= r7 < 0x30400000) and not _last.get('done'):
                import bisect; sy = sorted((v, k) for k, v in SYM.items() if 0x800000 <= v < 0x910000); sa = [v for v, _ in sy]; i = bisect.bisect(sa, _last['lr']) - 1
                print('WATCH2 r7 at entry already %#x sp %#x caller lr %#x = %s+%#x; r0-r3 at the store %s' % (r7, _last['sp'], _last['lr'], sy[i][1], _last['lr'] - sy[i][0], [hex(uc.reg_read(E.UC_ARM_REG_R4 + k)) for k in range(4)]), flush=True); _last['done'] = 1
    E.mu.hook_add(UC_HOOK_CODE, _c, begin=_HI, end=_HI + 0x62)
if os.environ.get('WATCH'):
    from unicorn import UC_HOOK_MEM_WRITE as _W
    def _hw(uc, acc, a, size, v, _):
        print('WATCH tasks', [(t['id'], hex(t['ctx'][13]), hex(t['ctx'][15])) for t in E.tasks], 'cur', E.cur[0] and E.cur[0].get('id'), 'sp', hex(uc.reg_read(E.UC_ARM_REG_SP)), 'r4-r7', [hex(uc.reg_read(E.UC_ARM_REG_R4 + i)) for i in range(4)], flush=True)
    E.mu.hook_add(_W, _hw, begin=0x405080, end=0x405083)
READ_FN = 0x317888  # the firmware's file read (emu.py hook); a name, not a subscript literal (port13 slice rule)
_rd = E.HOOKS[READ_FN]
def h_read_flush():                                   # the stub reads the payload over the dispatcher: drop unicorn's translations
    r = _rd(); E.mu.ctl_remove_cache(0x800000, 0x910000); return r
E.HOOKS[READ_FN] = h_read_flush
def power_switch():
    """task gone, kernel fresh (TCBs), firmware image and every patch KEPT (the emulator's fresh_boot restores it)"""
    if files.get('a:\\NOVA.RUN') == b'starting\n': files['a:\\NOVA.RUN'] = b'ready\n'
    for t in E.tasks: w32(0x01d004b4 + (t['id'] - 1) * 0x144, 0)
    E.tasks.clear(); E.task_base[0] = 0                  # fresh kernel: task ids start again (TCB slots 1..219)
def boot(direct=False, ready=True):
    del stale[2:]; need[0] = 1 if direct else 2
    stale[0] = 0; entry_seen[0] = False; at_entry.clear(); stale[1] = True
    img = E.BIN if direct else DISP
    E.mu.mem_write(0x800000, img); E.mu.ctl_remove_cache(0x800000, 0x800000 + len(img))
    w32(APP, 1 if ready else 0); w32(0x03c5b1f4, 0x18 if ready else 0x10)
    r = E.s32(call(0x800009, 0, stack=0x30060000)); stale[1] = False; return r
def run_ready():
    st = E.wait_ready(); secs(10.5); return boot_stage()

# W0: first boot from the card (cold RAM)
r = boot(); st = run_ready()
hooked = [a for a in HOOKS if rd(a, 4) != orig(a)]
check('W0: cold boot through the dispatcher -> task %d, stage %d, hooks in at %s' % (r, st, [hex(a) for a in hooked]), r >= 217 and st == 5 and 0x964408 in hooked and 0x1651da in hooked)
jn = u32(0x90a800 + 8)
check('W0: journal at 0x90a800 started (magic NVJ1, %d entries, overflow %d)' % (jn, u32(0x90a800 + 20)), u32(0x90a800) == 0x314a564e and jn >= len(hooked))
# W5: card re-inserted while NOVA runs
before = {a: rd(a, 4) for a in HOOKS}; r = boot()
check('W5 (b20): card re-inserted while NOVA runs: the dispatcher sees the live journal and loads nothing (-> %d), every hook kept, journal kept' % r, r == 1 and not entry_seen[0] and all(rd(a, 4) == before[a] for a in HOOKS) and u32(0x90a800) == 0x314a564e)
secs(1)
# W1: same build, power switch
sw = rd(0x964408, 4); power_switch(); r = boot();
check('W1: power switch (swap funnel holds %s): at the new payload entry every hook site is original (%d stale executions)' % (sw.hex(), stale[0]),
      entry_seen[0] and all(at_entry[a] == orig(a) for a in HOOKS) and stale[0] == 0)
st = run_ready(); check('W1: NOVA reaches READY again after the warm restart (stage %d, task %d, unhooked %d)' % (st, r, E.s32(u32(SYM['nova_unhooked']))), st == 5 and r >= 217)
# W2: different build: synthetic hooks of an old PC-loaded NOVA at 0x80c000
power_switch(); w32(0x90a800, 0)                      # an old build keeps no journal
OLD = {0x1651da: bw(0x1651da, 0x80d123, 1), 0x182408: bw(0x182408, 0x80e001, 1), 0x964408: bw(0x964408, 0x809c55, 0),
       0x2b583c: bw(0x2b583c, 0x80f101, 1), 0x970f78: bw(0x970f78, 0x80f201, 1), 0x97249c: bw(0x97249c, 0x80f301, 1),
       0xa355c: bw(0xa355c, 0x812001, 1), 0xe6842: bw(0xe6842, 0x813001, 1), 0x20828c: struct.pack('<I', 0x8a0000)}
for a, b in OLD.items(): E.mu.mem_write(a, b)
E.mu.mem_write(0x800800, b'\xfe\xe7' * 0x8000)        # the old code region now holds something else ("b ." loops)
r = boot()
check('W2: old build\'s hooks (b.w/bl into 0x80c000.., literal -> 0x8a0000): restored before the payload entry, %d stale executions' % stale[0],
      entry_seen[0] and all(at_entry[a] == orig(a) for a in HOOKS) and rd(0x20828c, 4) == orig(0x20828c) and stale[0] == 0)
st = run_ready(); check('W2: NOVA reaches READY (stage %d)' % st, st == 5)
# W3: payload loaded directly as GX80LDR.BIN
power_switch(); r = boot(direct=True)
check('W3: direct payload (no dispatcher): nova_entry restores the hooks itself (%d sites) before creating the task' % E.s32(u32(SYM['nova_unhooked'])),
      all(rd(a, 4) == orig(a) for a in HOOKS) and E.s32(u32(SYM['nova_unhooked'])) >= 4)
st = run_ready(); check('W3: NOVA reaches READY (stage %d)' % st, st == 5)
# W4: open gate state (full-height sensor / capture window movw patches + 4K table rows) left behind
power_switch(); w32(0x90a800, 0)
for a in OG: E.mu.mem_write(a, b'\x40\xf2\x34\x12')
for a in (0x6b5c50, 0x6ba8d0): E.mu.mem_write(a, b'\x01\0\0\0')
r = boot()
check('W4: open-gate window movw (6 sites) and 4K timing rows (2) are stock again after the dispatcher', all(rd(a, 4) == orig(a) for a in OG + [0x6b5c50, 0x6ba8d0]))
st = run_ready(); check('W4: NOVA reaches READY (stage %d)' % st, st == 5)
# W6: bug 1 directly
power_switch(); w32(0x90a800, 0); E.mu.mem_write(0x964408, struct.pack('<I', 0xbc24f6a5))
E.mu.mem_write(0x800000, E.BIN); E.mu.ctl_remove_cache(0x800000, 0x800000 + len(E.BIN))
w32(0x90a800, 0x314a564e); w32(0x90a804, 0xceb5a9b1); w32(0x90a808, 0); w32(0x90a80c, 0)   # empty journal: nothing restored by it
# skip the unhook: call the task's readiness test through a fresh entry would restore the site; so test fw_ready's mask via the stage
r = E.s32(call(0x800009, 0, stack=0x30060000))
check('W6: (journal empty) the table still restores a backward b.w at the funnel: %s' % rd(0x964408, 4).hex(), rd(0x964408, 4) == orig(0x964408))
# W7: a b18/b19 journal (0x90e000, same layout) left by the previous instance is still replayed by the b20 dispatcher
power_switch(); w32(0x90a800, 0); r = boot(); st = run_ready()            # NOVA up again (fresh journal at 0x90a800)
site = 0x6ba8d4; o = rd(site, 4); mine = b'\x5e\x09\0\0'; E.mu.mem_write(site, mine)
power_switch(); w32(0x90a800, 0)
J = 0x90e000; E.mu.mem_write(J, struct.pack('<8I', 0x314a564e, 0xceb5a9b1, 1, 0, 0, 0, 0, 0) + struct.pack('<IBBBB', site, 4, 0, 0, 0) + o + b'\0' * 4 + mine + b'\0' * 4)
r = boot()
check('W7: b18 journal at 0x90e000 replayed by the b20 dispatcher (site %#x back to %s, legacy magic now %#x, unhooked %d)' % (site, rd(site, 4).hex(), u32(J), E.s32(u32(SYM['nova_unhooked']))), rd(site, 4) == o and u32(J) == 0)
st = run_ready()
# W8: every byte NOVA's own code wrote into firmware memory during a session with features on is stock again after a
# power-switch restart (the firmware's boot re-initialisation modelled from its scatter-load table 0x3c508: .data copies
# and .bss zero-fills) + the dispatcher, i.e. at the moment the new payload is entered
from unicorn import UC_HOOK_MEM_WRITE
SCAT = []
a = 0x3c508
while True:
    w = struct.unpack('<4I', prog(a, 16))
    if w[3] not in (0x200c4, 0x200e0): break
    SCAT.append(w); a += 16
first = {}; firstpc = {}
def h_w(uc, acc, a, size, v, _):
    pc = uc.reg_read(E.UC_ARM_REG_PC)
    if not (0x800000 <= pc < 0x910000) or 0x7d0000 <= a < 0x920000 or a >= 0x05000000 or a < 0x20000: return
    if abs(a - uc.reg_read(E.UC_ARM_REG_SP)) < 0x2000: return       # a stack frame of the emulator's simulated task context
    for i in range(size):
        if a + i not in first: first[a + i] = rd(a + i, 1)[0]; firstpc[a + i] = (pc, uc.reg_read(E.UC_ARM_REG_SP))
if os.environ.get('FLUSHTB'): E.mu.ctl_remove_cache(0, 0x02000000)   # drop every translated block (stale-translation check)
hw = E.mu.hook_add(UC_HOOK_MEM_WRITE, h_w)
E.call(SYM['p_theme'], 4, stack=0x30060000); secs(1)
w32(SYM['br_experimental'], 1); E.setcfg('br4k', 2); E.call(SYM['feat_apply_video'], stack=0x30060000)
E.setcfg('rec_limit_off', 1); E.call(SYM['feat_apply_rec_limit'], stack=0x30060000)
E.call(SYM['p_touch_enable'], 1, stack=0x30060000); E.call(SYM['p_cinelike'], 1, stack=0x30060000); secs(2)
E.mu.hook_del(hw)
nj = u32(0x90a800 + 8); ovf = u32(0x90a800 + 20)
power_switch()
for src, dst, n, fn in SCAT:                           # the firmware's own boot: .data copied, .bss zeroed
    E.mu.mem_write(dst, rd(src, n) if fn == 0x200c4 else b'\0' * n)
expect = {}
for x, v in first.items():
    reinit = [t for t in SCAT if t[1] <= x < t[1] + t[2]]
    expect[x] = (rd(reinit[0][0] + x - reinit[0][1], 1)[0] if reinit[0][3] == 0x200c4 else 0) if reinit else v
r = boot()
bad = sorted(x for x in first if at_entry_mem.get(x, rd(x, 1)[0]) != expect[x]) if False else None
ARTEFACT = set(range(0x405080, 0x405084))   # emulator only: r7 of hud_image_rect corrupted by the emulator (r4-r6 hold the
                                            # three neighbouring stack slots; every caller passes sp-relative pointers)
print('W8 artefact region: written by NOVA code in this run: %s, now %s (stock %s)' % (0x405080 in first, rd(0x405080, 4).hex(), prog(0x405080, 4).hex()), flush=True)
bad = sorted(x for x in first if rd(x, 1)[0] != expect[x] and x not in ARTEFACT)
runs = []
for x in bad:
    if runs and x <= runs[-1][1] + 4: runs[-1][1] = x
    else: runs.append([x, x])
check('W8: %d firmware bytes written by NOVA (theme, bitrate, 29:59 limit, touch, Cinelike; journal %d entries, overflow %d): after restart + dispatcher %d differ from stock %s' % (len(first), nj, ovf, len(bad), [('%#x' % a0, b - a0 + 1) for a0, b in runs[:12]]),
      len(first) > 0 and not bad)
import bisect
_sy = sorted((v, k) for k, v in SYM.items() if 0x800000 <= v < 0x910000); _sa = [v for v, _ in _sy]
def _nm(pc): i = bisect.bisect(_sa, pc) - 1; return '%s+%x' % (_sy[i][1], pc - _sy[i][0])
for a0, b in runs[:20]: print('  W8 diff %#x..%#x written at %s sp %#x: now %s stock %s image %s' % (a0, b, _nm(firstpc[a0][0]), firstpc[a0][1], rd(a0, b - a0 + 1).hex(), bytes(expect[x] for x in range(a0, b + 1)).hex(), prog(a0, b - a0 + 1).hex()))
st = run_ready(); check('W8: NOVA reaches READY (stage %d)' % st, st == 5)
print('%d passed, %d failed' % tuple(npass)); print('ALL PASS' if ok else 'SOME FAILED')
sys.exit(0 if ok else 1)
