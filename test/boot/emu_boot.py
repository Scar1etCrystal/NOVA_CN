#!/usr/bin/env python3
"""slim phase 2: NOVA's start-up and its settings file, in the emulator (emu.py's machine: v1.2 image + live RAM dumps).

Boots the SD payload (out/test/GX80LDR_nova.BIN, linked at 0x800000) the way loader v6 does it: the file is copied to
0x800000 and the entry at 0x800009 is called from the "media task" right after the card mounted, i.e. while the camera is
NOT ready yet (UI app 0, live-view memory mode not set). A "fresh boot" re-creates the firmware side (program + postboot1
image, no NOVA task) and copies the file again. Scenarios:
  A boot-time entry does nothing but create the task; NOVA waits; comes up once the camera is ready; NOVA.RUN starting/ready
  B PC mailbox (call, file load) served by the payload itself, also while waiting
  C card re-inserted while NOVA runs: the loader copies the file over the running image: live variables survive
  D automatic NOVA.CFG: debounce, exactly one write, NOVA.NEW removed, no write while a menu is open / while recording
  E fresh boot restores the settings; damaged file -> defaults; NOVA.NEW fallback; out-of-range / unknown keys; legacy file
  F video options at start-up only with their preconditions (open gate refused + note, 4K bitrate applied)
  G crash-loop breaker (NOVA.RUN "starting" from the previous start): start skipped, nothing patched, next start normal
  H safe start: DISP. held while NOVA waits (and at the entry)
  I Reset NOVA settings: files removed, defaults, nothing re-written
usage (from mod/): ../.venv/bin/python test/boot/emu_boot.py [NOVA.BIN instead of the payload: --bin]"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); MOD = os.path.abspath(HERE + '/../..')
PAY = '--bin' not in sys.argv
if PAY: os.environ['NOVA_PAYLOAD'] = '1'
sys.argv = [MOD + '/emu.py', MOD + '/../tmp/slim2/emu_boot']; sys.path.insert(0, MOD)
import emu as E
from emu import call, scan, schedule, u8, u32, w8, w32, rd, files, log, SYM, K, cfgv, setcfg, prog, APP, S2, boot_stage

ok = True; npass = [0, 0]
def check(what, cond):
    global ok; print(('PASS ' if cond else 'FAIL ') + what, flush=True); ok &= bool(cond); npass[0 if cond else 1] += 1
MEMMODE = 0x03c5b1f4; KEYW = 0x01fc88bc; MB = 0x3f180
def boot_t(): return struct.unpack('<13I', rd(SYM['nova_boot'], 52))
def secs(s): scan(0, int(s * 100))                                   # scan = 10 ms of camera time (+ NOVA task, presents)
def writes(path): return sum(1 for l in log if l == 'open-w ' + path)
def not_ready(): w32(APP, 0); w32(MEMMODE, 0x10)
def make_ready(): w32(APP, 1); w32(MEMMODE, 0x18)
SITES = [(0x1651da, 4), (0x182408, 4), (0x964408, 4), (0x2b583c, 4), (0xa355c, 4), (0xe6842, 4)]
def site_bytes(): return [rd(a, n) for a, n in SITES]
def orig_bytes(): return [prog(a, n) if a < 0x920000 else E.PB1[a - 0x920000:a - 0x920000 + n] for a, n in SITES]
def fresh_boot(ready=False, keys=0, prev_ok=True):
    """camera switched off and on: firmware image and tasks fresh, the loader copies the file and calls the entry.
    prev_ok: the previous start got to "ready" (else the crash-loop breaker skips this one: scenario G)"""
    if prev_ok and files.get('a:\\NOVA.RUN') == b'starting\n': files['a:\\NOVA.RUN'] = b'ready\n'
    for t in E.tasks: w32(0x01d004b4 + (t['id'] - 1) * 0x144, 0)
    E.tasks.clear(); E.task_base[0] += 1
    E.mu.mem_write(0x20000, E.PROG); E.mu.mem_write(0x920000, E.PB1)
    E.mu.mem_write(E.LOADADDR, E.BIN)
    E.keys[0] = keys; w32(KEYW, keys); w32(KEYW + 4, keys)
    if ready: make_ready()
    else: not_ready()
    return E.s32(call(E.BASE, 0, stack=0x30060000))

# ---------------- A: boot-time entry, wait, bring-up, ready
not_ready(); log.clear()
r = call(E.BASE, 0)
check('A: entry at mount returns the task id (%d) and patches nothing, opens no file' % r, r >= 217 and site_bytes() == orig_bytes() and not [l for l in log if l.startswith('open')] and boot_stage() == 1)
secs(3)
check('A: camera not ready (app 0, memory mode 0x10): NOVA waits 3 s (stage %d), nothing patched, no NOVA.RUN' % boot_stage(), boot_stage() == 2 and site_bytes() == orig_bytes() and 'a:\\NOVA.RUN' not in files)
make_ready(); st = E.wait_ready()
b = boot_t()
check('A: camera ready -> NOVA up within %d ms of the condition (stage %d), key hook in, NOVA.RUN = starting' % (b[6] - b[4], st),
      st == 4 and rd(0x1651da, 4) != prog(0x1651da, 4) and files.get('a:\\NOVA.RUN') == b'starting\n' and b[6] - b[4] < 3000)
secs(10.5)
check('A: 10 s later the start counts as good: stage 5, NOVA.RUN = ready (timestamps entry %d / task %d / camera ready %d / running %d / ready %d ms)' % (b[2], b[3], b[4], b[6], boot_t()[7]),
      boot_stage() == 5 and files.get('a:\\NOVA.RUN') == b'ready\n')

# ---------------- B: mailbox
def mb(cmd, *a):
    req = u32(MB); w32(MB + 8, cmd); [w32(MB + 12 + 4 * i, v) for i, v in enumerate(list(a) + [0] * (4 - len(a)))]; w32(MB, req + 1)
    for _ in range(100):
        scan(0, 1)
        if u32(MB + 4) == req + 1: return E.s32(u32(MB + 0x1c))
    return None
check('B: payload owns the monitor block (DOOM magic at 0x3f140)', u32(0x3f140) == 0x4d4f4f44 if PAY else True)
if PAY:
    r1 = mb(1, SYM['nova_running'] | 1); E.mu.mem_write(0x3f300, b'a:\\NOVA.RUN\0'); r5 = mb(5, 0x3f300, 0x30200000, 0x100)
    check('B: mailbox cmd 1 (call) -> %s, cmd 5 (file load) -> %s bytes "%s", unknown cmd -> -1 (%s)' % (r1, r5, rd(0x30200000, 6), mb(2)),
          r1 == 1 and r5 == 6 and rd(0x30200000, 6) == b'ready\n')

# ---------------- C: card re-inserted: the loader copies the file again while NOVA runs
mt = SYM['menu_touch_on']; w32(mt, 0); setcfg('guides', 2); secs(5)
tid = E.state()['task_id']; E.mu.mem_write(E.LOADADDR, E.BIN); r = call(E.BASE, 0, stack=0x30060000)
check('C: re-insertion: entry -> %d (task alive), live .data kept (Touch control still 0), cfg kept, hooks kept' % r,
      r == 1 and u32(mt) == 0 and cfgv('guides') == 2 and rd(0x1651da, 4) != prog(0x1651da, 4) and boot_stage() == 5)
w32(mt, 1); secs(5)

# ---------------- D: automatic NOVA.CFG
files.pop('a:\\NOVA.CFG', None); log.clear(); setcfg('guides', 3); setcfg('look_strength', 70)
secs(1); w0 = writes('a:\\NOVA.CFG')
secs(3); C = files.get('a:\\NOVA.CFG', b''); w1 = writes('a:\\NOVA.CFG')
check('D: change -> nothing written within 1 s (debounce), then exactly one write (%d, %d), NOVA.NEW written first and removed' % (w0, w1),
      w0 == 0 and w1 == 1 and writes('a:\\NOVA.NEW') == 1 and 'a:\\NOVA.NEW' not in files and ('remove a:\\NOVA.NEW') in log)
check('D: the file is complete and readable (v2 header, guides=3, look_strength=70, s9.on, g9_ keys, end)', C.startswith(b'# NOVA settings v2') and b'\nguides=3\n' in C and b'\nlook_strength=70\n' in C and b'\ns9.on=' in C and b'\ng9_boot=' in C and C.endswith(b'\nend\n'))
secs(5); check('D: nothing changed -> no further write in 5 s (%d)' % writes('a:\\NOVA.CFG'), writes('a:\\NOVA.CFG') == 1)
E.open_menu(); log.clear(); setcfg('safe', 1); secs(4); wm = writes('a:\\NOVA.CFG')
E.press('FN2'); E.press('FN2'); E.press('FN2'); secs(1)
if E.nova_open(): E.press('HALF')
secs(6)
check('D: no write while NOVA\'s menu is open (%d); written after it closed (%d, safe=1)' % (wm, writes('a:\\NOVA.CFG')), wm == 0 and writes('a:\\NOVA.CFG') == 1 and b'\nsafe=1\n' in files.get('a:\\NOVA.CFG', b''))
log.clear(); w8(S2 + 0x3d1, 1); setcfg('safe', 2); d0 = u32(SYM['cfg_stats'] + 12); secs(5); wr = writes('a:\\NOVA.CFG'); d1 = u32(SYM['cfg_stats'] + 12)
w8(S2 + 0x3d1, 0); secs(3)
check('D: recording -> write deferred (%d writes, %d deferrals); written once recording stopped (%d)' % (wr, d1 - d0, writes('a:\\NOVA.CFG')), wr == 0 and d1 > d0 and writes('a:\\NOVA.CFG') == 1 and b'\nsafe=2\n' in files['a:\\NOVA.CFG'])
log.clear(); E.press('HALF'); setcfg('guides', 4); secs(3); wk = writes('a:\\NOVA.CFG'); secs(3)
check('D: half-press -> no write for 4 s (camera may be writing the picture) (%d), then written (%d)' % (wk, writes('a:\\NOVA.CFG')), wk == 0 and writes('a:\\NOVA.CFG') == 1)
SAVED = files['a:\\NOVA.CFG']

# ---------------- E: restart restores; damaged / fallback / ranges / legacy
r = fresh_boot(ready=True); E.wait_ready()
check('E: fresh boot (%d): settings restored from NOVA.CFG (guides %d, safe %d, look_strength %d), load result %d' % (r, cfgv('guides'), cfgv('safe'), cfgv('look_strength'), u32(SYM['cfg_load_result'])),
      cfgv('guides') == 4 and cfgv('safe') == 2 and cfgv('look_strength') == 70 and u32(SYM['cfg_load_result']) == 1)
secs(4); check('E: restoring is not a change: no write after the boot (%d)' % writes('a:\\NOVA.CFG'), writes('a:\\NOVA.CFG') == 1)
files['a:\\NOVA.CFG'] = SAVED[:-4]; files.pop('a:\\NOVA.NEW', None)          # power cut: the "end" line is missing
fresh_boot(ready=True); E.wait_ready(); secs(0.5)
check('E: damaged NOVA.CFG (no end line) -> defaults (guides %d, look_strength %d), result %d, note "%s"' % (cfgv('guides'), cfgv('look_strength'), E.s32(u32(SYM['cfg_load_result'])), E.cstr(SYM['note_txt']) if 'note_txt' in SYM else '?'),
      cfgv('guides') == 0 and cfgv('look_strength') == 100 and E.s32(u32(SYM['cfg_load_result'])) == -1)
files['a:\\NOVA.CFG'] = SAVED[:200]; files['a:\\NOVA.NEW'] = SAVED.replace(b'\nguides=4\n', b'\nguides=5\n')
fresh_boot(ready=True); E.wait_ready()
check('E: NOVA.CFG cut off + valid NOVA.NEW -> NOVA.NEW used (guides %d, result %d)' % (cfgv('guides'), u32(SYM['cfg_load_result'])), cfgv('guides') == 5 and u32(SYM['cfg_load_result']) == 2)
files.pop('a:\\NOVA.NEW', None)
files['a:\\NOVA.CFG'] = b'# NOVA settings v2 test\nguides=99\nsafe=x\ntheme=2\nfoo=1\nopacity=10\nend\n'
fresh_boot(ready=True); E.wait_ready()
check('E: out-of-range / malformed values -> that key\'s default (guides %d, safe %d, opacity %d), unknown key ignored, theme=2 kept' % (cfgv('guides'), cfgv('safe'), cfgv('opacity')),
      cfgv('guides') == 0 and cfgv('safe') == 0 and cfgv('opacity') == 100 and cfgv('theme') == 2)
files['a:\\NOVA.CFG'] = b'look=0\nguides=6\ns9.on=1\n'                  # a build-16 file (no header, no end line)
fresh_boot(ready=True); E.wait_ready()
check('E: older NOVA.CFG without header is accepted (guides %d, S9 on %d)' % (cfgv('guides'), u32(SYM['s9_enabled'])), cfgv('guides') == 6 and u32(SYM['s9_enabled']) == 1)
w32(SYM['s9_enabled'], 0); secs(4)

# ---------------- F: video options at start-up
ENT24 = 0x01d69b38 + 0x68 * 24
files['a:\\NOVA.CFG'] = SAVED.replace(b'\nopen_gate=0\n', b'\nopen_gate=1\n').replace(b'\nbr4k=0\n', b'\nbr4k=3\n')
q0 = u8(0x01f600c8 + 0x1db); fresh_boot(ready=True); E.wait_ready(); secs(0.5)
note = E.cstr(SYM['boot_note']) if 'boot_note' in SYM else ''
check('F: open gate saved but Rec Quality is not 4K 24p (qid %#x): not applied, left off, note "%s"' % (q0, note), cfgv('open_gate') == 0 and 'Open gate' in note and all(rd(a, 2) == prog(a, 2) for a in (0x2809fc, 0x32b4b4, 0x2d7404)))
check('F: 4K bitrate 200 Mbps restored and applied through its own checks (entry 24 peak %d)' % u32(ENT24 + 0x14), cfgv('br4k') == 3 and u32(ENT24 + 0x14) == 200000000)
files['a:\\NOVA.CFG'] = SAVED

# ---------------- G: crash-loop breaker
files['a:\\NOVA.RUN'] = b'starting\n'; log.clear()
fresh_boot(ready=True, prev_ok=False); secs(3)
check('G: previous start never reached ready -> this start is skipped (stage %d), nothing patched, NOVA.RUN = skipped' % boot_stage(),
      boot_stage() == 8 and site_bytes() == orig_bytes() and files.get('a:\\NOVA.RUN') == b'skipped\n')
setcfg('guides', 7); secs(5)
check('G: skipped start: no settings applied or written (%d writes of NOVA.CFG), key presses reach the camera' % writes('a:\\NOVA.CFG'),
      writes('a:\\NOVA.CFG') == 0 and E.scan(K['MENU'], 3) == K['MENU'])
if PAY: check('G: skipped start still serves the PC mailbox', mb(1, SYM['nova_running'] | 1) == 0)
fresh_boot(ready=True); st = E.wait_ready()
check('G: the next start runs normally (stage %d, NOVA.RUN starting)' % st, st == 4 and files.get('a:\\NOVA.RUN') == b'starting\n')
secs(10.5)

# ---------------- H: safe start
r = fresh_boot(ready=False, keys=K['DISP'])
check('H: DISP. held at the entry -> -100, no task (%d)' % r, r == -100)
r = fresh_boot(ready=False); secs(0.5); scan(K['DISP'], 150); make_ready(); secs(2)
check('H: DISP. held 1.5 s while NOVA waits -> safe start (stage %d), nothing patched, NOVA.RUN untouched' % boot_stage(),
      boot_stage() == 9 and site_bytes() == orig_bytes() and files.get('a:\\NOVA.RUN') == b'ready\n')
scan(0, 10); fresh_boot(ready=False); secs(0.3); scan(K['DISP'], 30); scan(0, 10); make_ready(); st = E.wait_ready()
check('H: a short DISP. press while waiting (0.3 s) does not count (stage %d)' % st, st == 4)
secs(10.5)

# ---------------- I: Reset NOVA settings
setcfg('guides', 2); secs(4); has = 'a:\\NOVA.CFG' in files; log.clear()
call(SYM['feat_reset_all'], stack=0x30060000); secs(5)
check('I: Reset NOVA settings: NOVA.CFG removed (was %s), defaults (guides %d), not written again (%d)' % (has, cfgv('guides'), writes('a:\\NOVA.CFG')),
      has and 'a:\\NOVA.CFG' not in files and cfgv('guides') == 0 and writes('a:\\NOVA.CFG') == 0)

# ---------------- J (phase 3): start-up indicator Off / LED / Screen / LED + Screen
def chip_on(): e = E.elem(0); return e['want'] and (e['w'], e['h']) == (176, 28)
def boot_with(mode):
    files['a:\\NOVA.CFG'] = SAVED.replace(b'\nsplash=3\n', b'\nsplash=%d\n' % mode); files['a:\\NOVA.RUN'] = b'ready\n'
    fresh_boot(ready=True); E.LED.clear(); seen = []; led = []
    for i in range(500):                                            # 5 s from the camera being ready
        scan(0, 1)
        if i % 10 == 0: seen.append((i, chip_on()))
    return seen, list(E.LED)
LEDPREV = u8(0x1d7ce21) if u8(0x1d7ce21) <= 5 else 0                   # the firmware's cached state of lamp id 0 (put back after the blink)
for mode in (3, 2, 1, 0):
    seen, led = boot_with(mode)
    shown = [i for i, c in seen if c]; on = [c for c in led if c[0] == 0 and c[1] == 1]; last = led[-1] if led else None
    want_led, want_chip = mode in (1, 3), mode >= 2
    check('J: indicator mode %d: chip shown %s (%s..%s ms), gone by %s ms; LED calls %d (on %d), last %s' % (mode, bool(shown), shown[0] * 10 if shown else '-', shown[-1] * 10 if shown else '-', (shown[-1] + 10) * 10 if shown else '-', len(led), len(on), last),
          (bool(shown) == want_chip) and (not want_chip or shown[-1] * 10 < 4000) and (bool(on) == want_led) and (not want_led or (last[0] == 0 and last[1] == LEDPREV)) and all(c[0] == 0 for c in led))
files['a:\\NOVA.CFG'] = SAVED

# ---------------- K (phase 4): languages from NOVALANG.BIN
LANGBIN = open(MOD + '/out/NOVALANG.BIN', 'rb').read(); STR = 0x30210000
def tr(en):
    E.mu.mem_write(STR, en.encode() + b'\0'); r = call(SYM['tr'], STR, stack=0x30060000); return E.cstr(r) if r != STR else None
def utf8(a):
    b = b''
    while True:
        c = rd(a, 1)
        if c == b'\0': return b.decode('utf-8', 'replace')
        b += c; a += 1
def tr8(en):
    E.mu.mem_write(STR, en.encode() + b'\0'); r = call(SYM['tr'], STR, stack=0x30060000); return utf8(r) if r != STR else None
files.pop('a:\\NOVALANG.BIN', None); setcfg('lang', 2); secs(1.2)
check('K: Italian chosen but no NOVALANG.BIN: English stays (tr -> %s, loaded %d)' % (tr('Open NOVA with'), call(SYM['i18n_lang'])), tr('Open NOVA with') is None and call(SYM['i18n_lang']) == 1)
files['a:\\NOVALANG.BIN'] = LANGBIN; setcfg('lang', 3); secs(1.2)
check('K: Language Deutsch: "Open NOVA with" -> "%s", untranslated text unchanged' % tr8('Open NOVA with'), tr8('Open NOVA with') == 'NOVA öffnen mit' and tr('Kodak Portra 400') is None and call(SYM['i18n_lang']) == 3)
arena = u32(SYM['i18n_stats'] + 12); setcfg('lang', 17); secs(1.2); ru = tr8('Language')
fr = SYM['F_ROW']; gl = call(SYM['i18n_glyph'], fr, ord('Я'), 0x30220000, stack=0x30060000)
check('K: Russian (Cyrillic glyph packs, block %d B in %d B of free RAM): "Language" -> "%s", glyph Я in F_ROW from the pack (%#x)' % (u32(SYM['i18n_stats'] + 16), arena, ru, gl),
      (ru == 'Язык' and gl != 0) if u32(SYM['i18n_stats'] + 16) <= arena and arena > 74292 else ru is None)
setcfg('lang', 0); w8(0x3c64e70, 5); secs(1.2)
check('K: Auto + camera language Italian (byte 0x3c64e70 = 5): NOVA in Italian ("%s"), S9 names from it.txt ("%s")' % (tr8('Language'), tr8('Aspect Ratio')), tr8('Language') == 'Lingua' and tr8('Aspect Ratio') == 'Formato')
w8(0x3c64e70, 1); secs(1.2)
check('K: camera back to English: NOVA follows (loaded %d)' % call(SYM['i18n_lang']), call(SYM['i18n_lang']) == 1 and tr('Language') is None)
secs(4); C = files.get('a:\\NOVA.CFG', b'')
check('K: the language choice is a setting like the others (lang=0 in NOVA.CFG)', b'\nlang=0\n' in C)

print('%d passed, %d failed' % tuple(npass)); print('ALL PASS' if ok else 'SOME FAILED')
sys.exit(0 if ok else 1)
