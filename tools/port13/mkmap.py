#!/usr/bin/env python3
"""mkmap.py MOD_DIR [out.tsv] -- address map v1.2 -> v1.3 for every firmware address a NOVA tree uses (see extract_addrs.py)."""
import sys, os, collections
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import extract_addrs as X
from fwreloc import Reloc
mod = sys.argv[1]; out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, 'addrmap_v12_v13.tsv')
R = Reloc(); rows, texts, files = X.collect(mod)
enc = X.find_encodings([r for r in rows if not r['file'].endswith('.py')], texts, R)
encsites = collections.defaultdict(list)
for e in enc: encsites[e['site'] & ~1].append(f"{e['file']}:{e['line']}")
A = {}
for r in rows:
    if not r['kind'].startswith('addr:'): continue
    key = r['value'] & ~1 if r['region'].startswith(('program', 'postboot')) else r['value']
    d = A.setdefault(key, dict(kinds=set(), users=set(), thumb=False)); d['kinds'].add(r['kind'][5:]); d['users'].add(f"{r['file']}:{r['line']}")
    d['thumb'] |= bool(r['value'] & 1)
lines = ['v12\tkind\tv13\tdelta\tconfidence\tregion\tbytes_v12\tbytes_v13\tbytes_same\torig_checks_in_source\tusers\tevidence']
cnt = collections.Counter(); diffsites = []
for a in sorted(A):
    d = A[a]; r = R.reloc(a); cnt[r['conf']] += 1
    b12 = b13 = ''; same = ''
    if r['region'] in ('program_code', 'program_data', 'postboot1', 'postboot2', 'postboot5') and r['new'] is not None:
        x = R.bytes12(a, 8); y = R.bytes13(r['new'], 8)
        b12, b13 = x.hex(), y.hex(); same = 'same' if x[:4] == y[:4] else 'DIFF'
        if same == 'DIFF' and ('patch' in d['kinds'] or encsites.get(a)): diffsites.append(a)
    us = sorted(d['users']); ustr = ','.join(us[:6]) + (f',+{len(us)-6}' if len(us) > 6 else '')
    lines.append('\t'.join([f'{a:#x}', '|'.join(sorted(d['kinds'])), f"{r['new']:#x}" if r['new'] is not None else '-',
                            f"{r['new']-a:+#x}" if r['new'] is not None else '-', r['conf'], r['region'] or '', b12, b13, same,
                            ','.join(encsites.get(a, [])), ustr, r['evidence']]))
open(out, 'w').write('\n'.join(lines) + '\n')
print(f'{len(A)} addresses: {dict(cnt)}; patch/checked sites whose first 4 bytes differ in v1.3: {[hex(x) for x in diffsites]} -> {out}')
