#!/usr/bin/env python3
"""fndiff.py V12_START [V12_END] -- instruction diff of one program function, v1.2 vs v1.3 (relocation-normalised:
branch targets and literal values shown as v1.2 addresses mapped through fwreloc, so only real changes remain)."""
import sys, os, struct, difflib, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import capstone
from fwreloc import Reloc, BASE
R = Reloc(); md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB)
s12 = int(sys.argv[1], 0)
import bisect
i = bisect.bisect_right(R.F12, s12 - BASE) - 1
e12 = int(sys.argv[2], 0) if len(sys.argv) > 2 else (R.F12[i + 1] + BASE if R.F12[i] + BASE == s12 else s12 + 0x200)
s13 = R.fmap.get(s12 - BASE)
s13 = s13 + BASE if s13 is not None else (R.reloc(s12)['new'] or s12)
inv = {}
def norm(b, base, s, n, v):
    out = []
    for ins in md.disasm(b[s - base:s - base + n], s):
        t = f'{ins.mnemonic} {ins.op_str}'
        m = re.search(r'#(0x[0-9a-f]+)$', ins.op_str)
        if m and re.match(r'^(bl|blx|b|b\.w|cbn?z|b..(\.w)?)$', ins.mnemonic):
            tv = int(m.group(1), 16)
            rel = tv - s
            if 0 <= rel < n + 0x40: t = t.replace(m.group(1), f'+{rel:#x}')
            elif v == 13:
                t = t.replace(m.group(1), 'fn13:' + m.group(1))
            else:
                r = R.reloc(tv); t = t.replace(m.group(1), 'fn13:' + (hex(r['new']) if r['new'] else '?' + m.group(1)))
        if '[pc' in ins.op_str and ins.mnemonic.startswith('ldr'):
            mm = re.search(r'#(-?0x[0-9a-f]+|\d+)\]', ins.op_str)
            if mm:
                pa = ((ins.address + 4) & ~3) + int(mm.group(1), 0)
                try: lv = struct.unpack_from('<I', b, pa - base)[0]
                except struct.error: lv = None
                if lv is not None and v == 12 and R.region(lv) not in (None, 'mmio', 'nova_own'):
                    r = R.reloc(lv); lv = r['new'] if r['new'] is not None else lv
                t = re.sub(r'\[pc, #[^\]]+\]', f'=lit {lv:#x}' if lv is not None else '=lit ?', t)
        out.append(t)
    return out
n = e12 - s12
a = norm(R.img12, BASE, s12, n, 12); b = norm(R.img13, BASE, s13, n + 0x100, 13)
print(f'v1.2 {s12:#x}..{e12:#x} ({len(a)} insns)   v1.3 {s13:#x}')
for l in difflib.unified_diff(a, b[:len(a) + 40], lineterm='', n=2):
    if l.startswith(('---', '+++')): continue
    print(l)
