#!/usr/bin/env python3
"""Numerical test of mod/src/lutc.c (9x9x9 integer LUT maths) against a float reference.
 - compose: out(node) = b(a(node)), float trilinear on the hardware lattice (nodes 0,32,..,224,255; value v = code 4v,
   63 = 255), rounded to 6 bit: random tables, pack film LUTs (out/NOVALUTS.BIN), identity laws
 - strength / blend: exact rounding of t + (s - t) * k / 100
 - luma curve and pixel apply
usage: compose_check.py   (needs cc)   -> exit 0 = all pass"""
import os, sys, subprocess, tempfile, struct, numpy as np
H = os.path.dirname(os.path.abspath(__file__)); M = H + '/../..'
D = tempfile.mkdtemp(dir=os.environ.get('TMPDIR')); EXE = D + '/lc'
HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include "lutc.h"
int main(int argc, char **argv) {
    static lu8 a[2187], b[2187], o[2187];
    char op = argv[1][0]; int s = argc > 2 ? atoi(argv[2]) : 0;
    if (fread(a, 1, 2187, stdin) != 2187) return 2;
    if (op == 'c' || op == 'b') { if (fread(b, 1, 2187, stdin) != 2187) return 2; }
    if (op == 'c') lut9_compose(a, b, o);
    else if (op == 'b') lut9_blend(a, b, o, s);
    else if (op == 's') lut9_strength(a, o, s);
    else if (op == 'i') { lut9_identity(o); }
    else if (op == 'l') { for (int y = 0; y < 256; y++) { int v = lut9_luma_q4(a, y); fwrite(&v, 4, 1, stdout); } return 0; }
    else if (op == 'p') { for (int k = 0; k < 4096; k++) { int y = (k * 37) & 255, cb = (k * 91 + 7) & 255, cr = (k * 53 + 3) & 255, r[3]; lut9_apply_ycc(a, y, cb, cr, r, r + 1, r + 2); fwrite(r, 4, 3, stdout); } return 0; }
    fwrite(o, 1, 2187, stdout); return 0; }
'''
open(D + '/h.c', 'w').write(HARNESS)
subprocess.run(['cc', '-O2', '-Wall', '-Wno-parentheses', '-I' + M + '/src', '-o', EXE, D + '/h.c', M + '/src/lutc.c'], check=True)
def run(op, *tabs, s=0, n=2187):
    r = subprocess.run([EXE, op, str(s)], input=b''.join(bytes(t) for t in tabs), capture_output=True, check=True).stdout
    return np.frombuffer(r, np.uint8 if n == 2187 else np.int32)
NODES = np.minimum(255.0, 32.0 * np.arange(9))
def code(v): v = np.asarray(v, float); return np.where(v <= 56, 4.0 * v, 224 + (v - 56) * 31 / 7)
def sample(t, y, cb, cr):                     # float trilinear, inputs in 8-bit codes
    t = np.asarray(t, float).reshape(9, 9, 9, 3); out = []
    def cellf(x):
        x = np.clip(x, 0, 255); k = np.minimum(7, np.searchsorted(NODES, x, side='right') - 1); f = (x - NODES[k]) / (NODES[k + 1] - NODES[k]); return k, f
    (ky, fy), (kb, fb), (kr, fr) = cellf(y), cellf(cb), cellf(cr)
    acc = 0
    for a in (0, 1):
        for b in (0, 1):
            for d in (0, 1):
                w = (fy if a else 1 - fy) * (fb if b else 1 - fb) * (fr if d else 1 - fr)
                acc = acc + w[..., None] * t[ky + a, kb + b, kr + d]
    return acc
def ref_compose(a, b):
    a = np.asarray(a, float).reshape(-1, 3); o = sample(b, code(a[:, 0]), code(a[:, 1]), code(a[:, 2]))
    return np.clip(np.floor(o + 0.5), 0, 63).astype(np.uint8).reshape(-1)
IDENT = np.stack(np.meshgrid(*(np.minimum(63, 8 * np.arange(9)),) * 3, indexing='ij'), -1).astype(np.uint8).reshape(-1)
rng = np.random.default_rng(11)
def rand_tab(scale):
    return np.clip(IDENT.astype(int) + rng.integers(-scale, scale + 1, 2187), 0, 63).astype(np.uint8)
tabs = {'rand4': rand_tab(4), 'rand12': rand_tab(12), 'rand30': rand_tab(30)}
pk = M + '/out/NOVALUTS.BIN'
if os.path.exists(pk):
    d = open(pk, 'rb').read(); n, rs = struct.unpack_from('<HH', d, 4)
    names = [d[8 + i * rs:8 + i * rs + 20].split(b'\0')[0].decode('latin1') for i in range(n)]
    for want in ('Portra 400', 'Gold 200', 'Velvia', 'Tri-X', 'Superia'):
        for i, nm in enumerate(names):
            if want.lower() in nm.lower(): tabs['pack:' + nm] = np.frombuffer(d[8 + i * rs + 24:8 + i * rs + 24 + 2187], np.uint8); break
ok = True
def report(name, got, exp, maxd=1, frac=0.03):
    global ok
    dd = np.abs(got.astype(int) - exp.astype(int)); good = dd.max() <= maxd and (dd > 0).mean() <= frac
    print('%s %-44s %4d of %d differ, max %d' % ('PASS' if good else 'FAIL', name, (dd > 0).sum(), dd.size, dd.max())); ok &= good
report('identity table', run('i', IDENT), IDENT, 0, 0)
keys = list(tabs)
for k in keys:
    report('compose identity o %s == %s (exact)' % (k, k), run('c', IDENT, tabs[k]), tabs[k], 0, 0)
    report('compose %s o identity == %s (exact)' % (k, k), run('c', tabs[k], IDENT), tabs[k], 0, 0)
for i, k1 in enumerate(keys):
    for k2 in keys[i:i + 3]:
        report('compose %s then %s vs float' % (k1[:20], k2[:20]), run('c', tabs[k1], tabs[k2]), ref_compose(tabs[k1], tabs[k2]))
for k in keys[:4]:
    for s in (0, 30, 50, 100):
        exp = np.clip(np.floor(IDENT + (tabs[k].astype(float) - IDENT) * s / 100 + 0.5), 0, 63).astype(np.uint8)
        report('strength %3d %% of %s' % (s, k[:24]), run('s', tabs[k], s=s), exp, 1, 0.01)
    exp = np.clip(np.floor(tabs[keys[0]] + (tabs[k].astype(float) - tabs[keys[0]]) * 0.6 + 0.5), 0, 63).astype(np.uint8)
    report('blend 60 %% %s over %s' % (k[:20], keys[0]), run('b', tabs[keys[0]], tabs[k], s=60), exp, 1, 0.01)
for k in keys[-3:]:
    got = run('l', tabs[k], n=0) / 16.0; y = np.arange(256.0)
    exp = code(sample(tabs[k], y, np.full(256, 128.0), np.full(256, 128.0))[:, 0])
    d = np.abs(got - np.clip(exp, 0, 255)).max(); g = d <= 0.5
    print('%s luma curve of %-34s max %.3f code' % ('PASS' if g else 'FAIL', k[:34], d)); ok &= g
    got = run('p', tabs[k], n=0).reshape(-1, 3); kk = np.arange(4096)
    yy, cb, cr = (kk * 37) & 255, (kk * 91 + 7) & 255, (kk * 53 + 3) & 255
    e = sample(tabs[k], yy.astype(float), cb.astype(float), cr.astype(float)); e = np.clip(np.floor(code(e) + 0.5), 0, 255)
    d = np.abs(got - e).max(); g = d <= 1
    print('%s pixel apply %-35s max %d code' % ('PASS' if g else 'FAIL', k[:35], d)); ok &= g
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)
