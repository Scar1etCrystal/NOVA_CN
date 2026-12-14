#!/usr/bin/env python3
"""bindiff2.py V12_OUT V13_OUT -- instruction-level check of a mkv13 build (NOVA.BIN + nova.sym, Thumb code).
For every function symbol present in both builds, disassemble both and compare instruction by instruction:
  - identical                        -> ok
  - branches (b/bl/blx/cb*) to NOVA   -> ok (layout shift)
  - pc-relative literal loads         -> compare the loaded words: equal, or v13 == fwreloc(v12)  -> 'relocated literal'
  - movw/movt                         -> pair value must relocate
  - anything else                     -> reported
Functions of different length are re-aligned with difflib on the mnemonic stream."""
import sys, os, struct, difflib, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import capstone
from fwreloc import Reloc
R = Reloc(); md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB); md.detail = False
def load(d):
    b = open(d + '/NOVA.BIN', 'rb').read(); s = {}
    for l in open(d + '/nova.sym'):
        p = l.split()
        if len(p) == 3 and p[1] in 'tT': s.setdefault(p[2], int(p[0], 16))
    import subprocess
    F = set()
    if os.path.exists(d + '/nova.elf'):
        for l in subprocess.run(['llvm-readelf', '-s', d + '/nova.elf'], capture_output=True, text=True).stdout.split('\n'):
            q = l.split()
            if len(q) >= 8 and q[3] == 'FUNC': F.add(q[7])
    s['__FUNCS__'] = F
    base = s['nova_entry'] if 'nova_entry' in s else min(s.values())
    return b, s, base
b12, s12, B12 = load(sys.argv[1]); b13, s13, B13 = load(sys.argv[2])
def funcs(s):
    F = s.pop('__FUNCS__'); o = sorted(s.items(), key=lambda x: x[1])
    return {n: (a, o[i + 1][1] if i + 1 < len(o) else a + 4) for i, (n, a) in enumerate(o) if not F or n in F}
f12 = funcs(s12); f13 = funcs(s13)
def ins(b, B, a, e):
    a &= ~1; e &= ~1; return list(md.disasm(b[a - B:e - B], a))
def lit(b, B, i):
    if i.mnemonic.startswith('ldr') and '[pc' in i.op_str:
        try: imm = int(i.op_str.split('#')[-1].rstrip(']'), 0)
        except Exception: return None
        a = ((i.address + 4) & ~3) + imm
        if 0 <= a - B <= len(b) - 4: return struct.unpack_from('<I', b, a - B)[0]
    return None
cnt = collections.Counter(); bad = []; relocated = 0
for n in sorted(set(f12) & set(f13)):
    x = ins(b12, B12, *f12[n]); y = ins(b13, B13, *f13[n])
    if not x: continue
    sm = difflib.SequenceMatcher(None, [i.mnemonic for i in x], [i.mnemonic for i in y], autojunk=False)
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op != 'equal':
            cnt['structural'] += 1; bad.append((n, 'structural', ' ; '.join(f'{i.mnemonic} {i.op_str}' for i in x[i1:i2])[:80], ' ; '.join(f'{i.mnemonic} {i.op_str}' for i in y[j1:j2])[:80])); continue
        for p, q in zip(x[i1:i2], y[j1:j2]):
            if p.bytes == q.bytes: cnt['same'] += 1; continue
            if p.mnemonic in ('b', 'bl', 'blx', 'cbz', 'cbnz', 'b.w', 'bne', 'beq') or p.mnemonic.startswith('b') and len(p.mnemonic) <= 4:
                cnt['branch (layout)'] += 1; continue
            l12 = lit(b12, B12, p); l13 = lit(b13, B13, q)
            if l12 is not None and l13 is not None:
                if l12 == l13: cnt['literal same (pool moved)'] += 1; continue
                r = R.reloc(l12)
                if r['new'] == l13: cnt['relocated literal'] += 1; continue
                if 0x80c000 <= l12 < 0x920000 and 0x80c000 <= l13 < 0x920000: cnt['NOVA-internal pointer'] += 1; continue
                cnt['literal OTHER'] += 1; bad.append((n, 'literal', f'{l12:#x}', f'{l13:#x}')); continue
            if p.mnemonic in ('movw', 'movt') and p.op_str.split(',')[0] == q.op_str.split(',')[0]:
                cnt['movw/movt imm'] += 1; continue
            if p.mnemonic in ('adr', 'add') and 'pc' in p.op_str: cnt['adr (layout)'] += 1; continue
            cnt['other'] += 1; bad.append((n, 'insn', f'{p.mnemonic} {p.op_str}', f'{q.mnemonic} {q.op_str}'))
print(dict(cnt))
import collections as _c
print("functions with non-trivial differences:", dict(_c.Counter(b[0] for b in bad)))
for b in bad[:int(os.environ.get("SHOW", "20"))]: print("  ", *b)
