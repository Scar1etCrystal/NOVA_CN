#!/usr/bin/env python3
"""changes13.py [OUT.txt] -- every place where v1.3 code really differs from v1.2 (bytes not explained by relocation, and
insertion / deletion gaps), shown as a relocation-normalised instruction diff between the anchors around it."""
import sys, os, struct, difflib, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np, capstone
from fwreloc import Reloc, BASE, CODE_END
R = Reloc(); md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB)
out = open(sys.argv[1], 'w') if len(sys.argv) > 1 else sys.stdout
pts = sorted(set((np.nonzero(R.real[:CODE_END - BASE])[0]).tolist()) | set(np.nonzero(~R.mapped[:CODE_END - BASE])[0].tolist()))
cl = []
for p in pts:
    if cl and p - cl[-1][1] <= 0x40: cl[-1][1] = p
    else: cl.append([p, p])
def norm(b, s, e, v, s_other):
    res = []
    for ins in md.disasm(b[s:e], s + BASE):
        t = f'{ins.mnemonic} {ins.op_str}'
        m = re.search(r'#(0x[0-9a-f]+)$', ins.op_str)
        if m and re.match(r'^(bl|blx|b|b\.w|cbn?z|b..(\.w)?)$', ins.mnemonic):
            tv = int(m.group(1), 16)
            if v == 12:
                r = R.reloc(tv); tv = r['new'] if r['new'] is not None else tv
            t = t.replace(m.group(1), f'{tv:#x}')
        if '[pc' in ins.op_str and ins.mnemonic.startswith('ldr'):
            mm = re.search(r'#(-?0x[0-9a-f]+|\d+)\]', ins.op_str)
            if mm:
                pa = ((ins.address + 4) & ~3) + int(mm.group(1), 0) - BASE
                lv = struct.unpack_from('<I', b, pa)[0] if 0 <= pa < len(b) - 4 else None
                if lv is not None and v == 12 and R.region(lv) not in (None, 'mmio', 'nova_own'):
                    r = R.reloc(lv); lv = r['new'] if r['new'] is not None else lv
                t = re.sub(r'\[pc, #[^\]]+\]', f'=lit {lv:#x}' if lv is not None else '=lit ?', t)
        res.append((ins.address, t))
    return res
n_real = 0
for lo, hi in cl:
    a = lo - 0x30
    while a > 0 and not (R.mapped[a] and R.mapped[a - 0x10:a].all()): a -= 2
    z = hi + 0x30
    while z < R.END - 0x10 and not (R.mapped[z] and R.mapped[z:z + 0x10].all()): z += 2
    a13 = a + int(R.dl[a]); z13 = z + int(R.dl[z])
    A = norm(R.img12, a, z, 12, a13); B = norm(R.img13, a13, z13, 13, a)
    d = [l for l in difflib.unified_diff([t for _, t in A], [t for _, t in B], lineterm='', n=1) if not l.startswith(('---', '+++'))]
    ch = [l for l in d if l[:1] in '+-']
    if not ch: continue
    n_real += 1
    out.write(f'=== v1.2 {a + BASE:#x}..{z + BASE:#x}  (v1.3 {a13 + BASE:#x}..{z13 + BASE:#x}, net {(z13 - a13) - (z - a):+d} B)\n')
    for l in d[:60]: out.write('   ' + l + '\n')
out.write(f'{n_real} real change sites (after relocation normalisation)\n')
print(f'{n_real} real change sites', file=sys.stderr)
