#!/usr/bin/env python3
"""cube2gx3.py - convert a .cube 3D LUT (RGB->RGB, display-referred) into the GX80 9x9x9 YCbCr table.

Pass nightLUT (19 Nov 2026). Table format and conventions: map/lut3d-and-sections.md
and lut3d.h:
  * 729 entries x {Y, Cb, Cr}, 6 bit each (0..63), index (iy*9 + icb)*9 + icr.
  * lattice input of index n (all three channels): 8-bit code min(255, 32*n); chroma neutral = index 4 = 128.
  * output 6-bit value v6 = round(v8 / 4) clipped to 0..63 (identity: node n -> 8n, clipped 63).
  * colour space assumption: BT.601 full range (JPEG) YCbCr <-> gamma-encoded RGB (the same convention as the
    owner-confirmed GM5 converter: Q10 BT.601 full range, neutral 128).  LIKELY, not proven for the GX80 pipeline.

.GX3 file = 16-byte header {'GX3L', u16 version = 1, char name[10]} + 2187 bytes table = 2203 bytes.

Usage:
  cube2gx3.py in.cube out.GX3 [--name NAME] [--clip | --fit]
  cube2gx3.py --identity out.GX3
  cube2gx3.py in.cube out.GX3 --preview in.png out.png [--preview-exact exact.png]
  cube2gx3.py --check out.GX3            (decode and print summary)

Out-of-gamut lattice nodes (most YCbCr nodes are outside the RGB cube) get the LUT's colour DELTA at the
gamut-clipped point added to their own unclipped colour, so the table stays smooth across the gamut border and
an identity cube gives the exact identity table. --clip instead stores the clipped result (GM5 behaviour).
"""
import sys, struct, argparse
import numpy as np

KR, KB = 0.299, 0.114
KG = 1.0 - KR - KB

def ycc_to_rgb(y, cb, cr):
    """8-bit full-range BT.601 -> RGB in 8-bit units (float, unclipped)"""
    cb = cb - 128.0; cr = cr - 128.0
    r = y + 1.402 * cr
    g = y - 0.344136 * cb - 0.714136 * cr
    b = y + 1.772 * cb
    return np.stack([r, g, b], axis=-1)

def rgb_to_ycc(rgb):
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    y = KR * r + KG * g + KB * b
    cb = 128.0 + (b - y) / 1.772
    cr = 128.0 + (r - y) / 1.402
    return np.stack([y, cb, cr], axis=-1)

def read_cube(path):
    size = None; dmin = np.zeros(3); dmax = np.ones(3); data = []
    for line in open(path, 'r', errors='replace'):
        s = line.strip()
        if not s or s.startswith('#'): continue
        t = s.split()
        k = t[0].upper()
        if k == 'LUT_3D_SIZE': size = int(t[1]); continue
        if k == 'DOMAIN_MIN': dmin = np.array([float(x) for x in t[1:4]]); continue
        if k == 'DOMAIN_MAX': dmax = np.array([float(x) for x in t[1:4]]); continue
        if k in ('TITLE', 'LUT_1D_SIZE', 'LUT_3D_INPUT_RANGE', 'LUT_1D_INPUT_RANGE'):
            if k.startswith('LUT_1D'): raise SystemExit('1D LUTs are not supported')
            if k == 'LUT_3D_INPUT_RANGE': dmin[:] = float(t[1]); dmax[:] = float(t[2])
            continue
        try:
            data.append([float(x) for x in t[:3]])
        except ValueError:
            continue
    if size is None: raise SystemExit('no LUT_3D_SIZE')
    a = np.array(data, dtype=np.float64)
    if len(a) != size ** 3: raise SystemExit('expected %d entries, got %d' % (size ** 3, len(a)))
    # .cube order: R changes fastest -> index [b][g][r]
    return a.reshape(size, size, size, 3), dmin, dmax

def apply_cube(cube, dmin, dmax, rgb01):
    """trilinear; rgb01 (...,3) in 0..1 (display-referred), returns (...,3) 0..1"""
    n = cube.shape[0]
    x = (rgb01 - dmin) / (dmax - dmin)
    x = np.clip(x, 0.0, 1.0) * (n - 1)
    i0 = np.minimum(np.floor(x).astype(int), n - 2); f = x - i0
    r0, g0, b0 = i0[..., 0], i0[..., 1], i0[..., 2]
    fr, fg, fb = f[..., 0:1], f[..., 1:2], f[..., 2:3]
    def c(db, dg, dr): return cube[b0 + db, g0 + dg, r0 + dr]
    c00 = c(0, 0, 0) * (1 - fr) + c(0, 0, 1) * fr
    c01 = c(0, 1, 0) * (1 - fr) + c(0, 1, 1) * fr
    c10 = c(1, 0, 0) * (1 - fr) + c(1, 0, 1) * fr
    c11 = c(1, 1, 0) * (1 - fr) + c(1, 1, 1) * fr
    c0 = c00 * (1 - fg) + c01 * fg
    c1 = c10 * (1 - fg) + c11 * fg
    return c0 * (1 - fb) + c1 * fb

def lattice_inputs():
    n = np.arange(9)
    v = np.minimum(255.0, 32.0 * n)
    Y, CB, CR = np.meshgrid(v, v, v, indexing='ij')      # index [iy][icb][icr]
    return Y, CB, CR

def build_table(cube, dmin, dmax, clip=False):
    Y, CB, CR = lattice_inputs()
    rgb = ycc_to_rgb(Y, CB, CR)                         # 8-bit units, unclipped
    rgbc = np.clip(rgb, 0, 255)
    out01 = apply_cube(cube, dmin, dmax, rgbc / 255.0)
    out = out01 * 255.0 if clip else rgb + (out01 * 255.0 - rgbc)
    ycc = rgb_to_ycc(out)
    t = np.clip(np.floor(ycc / 4.0 + 0.5), 0, 63).astype(np.uint8)   # (9,9,9,3) {Y,Cb,Cr}
    return t

# ---- runtime decoding (build 2, agreed with mod/src/lutc.c) ------------------------------------------------------
# Node positions on every axis: 0, 32, .., 224, 255. A 6-bit node VALUE v maps to the 8-bit code 4v for v <= 56 and
# 224 + (v - 56) * 31 / 7 above (63 -> 255; identity exact at every node). apply_table() above (4v, nodes 32 apart)
# is kept for the old tools; apply_table_hw() is the model used for fitting and verification.
NODE_CODES = np.array([0, 32, 64, 96, 128, 160, 192, 224, 255], np.float64)

def v6_to_code(v):
    v = np.asarray(v, np.float64)
    return np.where(v <= 56, 4.0 * v, 224.0 + (v - 56.0) * 31.0 / 7.0)

def code_to_v6(c):
    c = np.asarray(c, np.float64)
    return np.where(c <= 224, c / 4.0, 56.0 + (c - 224.0) * 7.0 / 31.0)

def _axis_pos(x):
    x = np.clip(x, 0, 255)
    i0 = np.minimum(np.floor(x / 32.0).astype(int), 7)
    f = np.where(i0 < 7, x / 32.0 - i0, (x - 224.0) / 31.0)
    return i0, f

def hw_weights(ycc8):
    """trilinear corner indices (flat, (iy*9+icb)*9+icr) and weights on the node positions 0,32,..,224,255"""
    (ia, fa), (ib, fb), (ic, fc) = _axis_pos(ycc8[..., 0]), _axis_pos(ycc8[..., 1]), _axis_pos(ycc8[..., 2])
    idx = []; w = []
    for da in (0, 1):
        for db in (0, 1):
            for dc in (0, 1):
                idx.append(((ia + da) * 9 + (ib + db)) * 9 + (ic + dc))
                w.append((fa if da else 1 - fa) * (fb if db else 1 - fb) * (fc if dc else 1 - fc))
    return np.stack(idx, -1), np.stack(w, -1)

def apply_table_hw(t, ycc8):
    """the camera as the runtime models it: trilinear on nodes 0,32,..,224,255, node value -> code by v6_to_code"""
    tv = v6_to_code(t).reshape(729, 3)
    idx, w = hw_weights(np.asarray(ycc8, np.float64))
    return np.einsum('...k,...kc->...c', w, tv[idx])

def apply_table_rgb(t, rgb8):
    """the camera path for display RGB (8-bit units, float): RGB -> YCbCr BT.601 full range -> 9^3 table -> RGB"""
    return ycc_to_rgb(*np.moveaxis(apply_table_hw(t, rgb_to_ycc(np.asarray(rgb8, np.float64))), -1, 0))

def identity_v6():
    return identity_table()

def blend_identity(t, strength):
    """per-node blend toward the identity table {8i clipped 63} (strength 0..100), rounded half away from zero"""
    s = strength / 100.0
    return np.clip(np.floor(identity_table() * (1 - s) + t.astype(np.float64) * s + 0.5), 0, 63).astype(np.uint8)

def table_float_delta(fn01):
    """the unrounded delta-method table (as build_table) for an RGB->RGB function on 0..1 arrays, in 8-bit CODES"""
    Y, CB, CR = lattice_inputs()
    rgb = ycc_to_rgb(Y, CB, CR); rgbc = np.clip(rgb, 0, 255)
    out = rgb + (np.asarray(fn01(rgbc / 255.0)) * 255.0 - rgbc)
    return rgb_to_ycc(out)                             # (9,9,9,3)

def table_point(fn01):
    """point-sampled (delta method) table with the runtime decoding (node value from code_to_v6)"""
    return np.clip(np.floor(code_to_v6(table_float_delta(fn01)) + 0.5), 0, 63).astype(np.uint8)

# ---- fitted conversion (build 2) ------------------------------------------------------------------------------
# Point sampling puts the right value on each node, but the hardware interpolates trilinearly in YCbCr between the
# nodes, so between nodes the result follows the YCbCr lattice, not the cube. fit_table() chooses the 729x3 node
# codes so that apply_table_hw() best matches the target over a dense RGB grid of in-gamut colours (least squares),
# with mild regularisation: the correction to the delta-method table is kept small (FIT_LAMBDA) and smooth (FIT_MU,
# squared differences between neighbouring nodes), so nodes no in-gamut colour reaches keep their delta-method
# values. Bounds 0..255 by a short active-set loop; then code -> 6-bit value (code_to_v6) and rounding.
FIT_N, FIT_LAMBDA, FIT_MU = 25, 0.02, 0.1
_FIT = {}

def _fit_setup(n=None, lam=None, mu=None):
    n = n or FIT_N; lam = FIT_LAMBDA if lam is None else lam; mu = FIT_MU if mu is None else mu
    key = (n, lam, mu)
    if key in _FIT: return _FIT[key]
    g = np.linspace(0, 1, n)
    rgb01 = np.stack(np.meshgrid(g, g, g, indexing='ij'), -1).reshape(-1, 3)
    idx, w = hw_weights(rgb_to_ycc(rgb01 * 255.0))
    A = np.zeros((len(rgb01), 729))
    np.add.at(A, (np.repeat(np.arange(len(rgb01)), 8), idx.reshape(-1)), w.reshape(-1))
    D = []
    for a in range(9):
        for b in range(9):
            for c in range(9):
                i = (a * 9 + b) * 9 + c
                if a < 8: D.append((i, i + 81))
                if b < 8: D.append((i, i + 9))
                if c < 8: D.append((i, i + 1))
    Dm = np.zeros((len(D), 729))
    for k, (i, j) in enumerate(D): Dm[k, i] = 1; Dm[k, j] = -1
    M = A.T @ A + lam * np.eye(729) + mu * (Dm.T @ Dm)
    s = dict(rgb01=rgb01, A=A, M=M, Minv=np.linalg.inv(M))
    _FIT[key] = s
    return s

def _sample_matrix(rgb01):
    idx, w = hw_weights(rgb_to_ycc(np.asarray(rgb01, np.float64) * 255.0))
    A = np.zeros((len(rgb01), 729))
    np.add.at(A, (np.repeat(np.arange(len(rgb01)), 8), idx.reshape(-1)), w.reshape(-1))
    return A

def fit_table(fn01, n=None, lam=None, mu=None, return_float=False, extra=None, extra_w=1.0):
    """fitted 9^3 table (uint8, 6 bit) for an RGB->RGB function on 0..1 arrays (e.g. a cube via apply_cube).
    extra: optional (N,3) RGB 0..1 samples added to the grid with total weight extra_w x (grid size) (e.g. the colour
    distribution of real photos), so the fit favours the colours that occur in pictures."""
    s = _fit_setup(n, lam, mu)
    x0 = table_float_delta(fn01).reshape(729, 3)
    tgt = rgb_to_ycc(np.asarray(fn01(s['rgb01'])) * 255.0)
    A, M = s['A'], s['M']
    r = A.T @ (tgt - A @ x0)
    if extra is not None and len(extra):
        Ae = _sample_matrix(extra); we = extra_w * len(s['rgb01']) / len(extra)
        M = M + we * (Ae.T @ Ae)
        r = r + we * (Ae.T @ (rgb_to_ycc(np.asarray(fn01(extra)) * 255.0) - Ae @ x0))
        x = x0 + np.linalg.solve(M, r)
    else:
        x = x0 + s['Minv'] @ r
    for ch in range(3):
        fixed = np.zeros(729, bool)
        for _ in range(8):
            nf = fixed | (x[:, ch] < 0) | (x[:, ch] > 255)
            if (nf == fixed).all(): break
            fixed = nf
            xc = np.clip(x[:, ch], 0, 255)
            d = xc - x0[:, ch]; fr = ~fixed
            d[fr] = np.linalg.solve(M[np.ix_(fr, fr)], r[fr, ch] - M[np.ix_(fr, fixed)] @ d[fixed])
            x[:, ch] = x0[:, ch] + d; x[fixed, ch] = xc[fixed]
    v = code_to_v6(np.clip(x, 0, 255)).reshape(9, 9, 9, 3)
    t = np.clip(np.floor(v + 0.5), 0, 63).astype(np.uint8)
    return (t, v) if return_float else t

def fit_cube(cube, dmin, dmax, **kw):
    return fit_table(lambda c: apply_cube(cube, dmin, dmax, c), **kw)

# ---- colour difference (sRGB D65 -> CIELAB, CIEDE2000) ----
def srgb8_to_lab(rgb8):
    c = np.clip(np.asarray(rgb8, np.float64) / 255.0, 0, 1)
    lin = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    M = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
    xyz = lin @ M.T / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > (6 / 29) ** 3, np.cbrt(xyz), xyz / (3 * (6 / 29) ** 2) + 4 / 29)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)

def de2000(lab1, lab2):
    L1, a1, b1 = np.moveaxis(lab1, -1, 0); L2, a2, b2 = np.moveaxis(lab2, -1, 0)
    C1 = np.hypot(a1, b1); C2 = np.hypot(a2, b2); Cb = (C1 + C2) / 2
    G = 0.5 * (1 - np.sqrt(Cb ** 7 / (Cb ** 7 + 25.0 ** 7)))
    a1p = (1 + G) * a1; a2p = (1 + G) * a2
    C1p = np.hypot(a1p, b1); C2p = np.hypot(a2p, b2)
    h1 = np.degrees(np.arctan2(b1, a1p)) % 360; h2 = np.degrees(np.arctan2(b2, a2p)) % 360
    dL = L2 - L1; dC = C2p - C1p
    dh = h2 - h1; dh = np.where(dh > 180, dh - 360, np.where(dh < -180, dh + 360, dh)); dh = np.where(C1p * C2p == 0, 0, dh)
    dH = 2 * np.sqrt(C1p * C2p) * np.sin(np.radians(dh / 2))
    Lb = (L1 + L2) / 2; Cbp = (C1p + C2p) / 2
    hs = h1 + h2; hb = np.where(np.abs(h1 - h2) > 180, np.where(hs < 360, hs / 2 + 180, hs / 2 - 180), hs / 2); hb = np.where(C1p * C2p == 0, hs, hb)
    T = 1 - 0.17 * np.cos(np.radians(hb - 30)) + 0.24 * np.cos(np.radians(2 * hb)) + 0.32 * np.cos(np.radians(3 * hb + 6)) - 0.20 * np.cos(np.radians(4 * hb - 63))
    dth = 30 * np.exp(-((hb - 275) / 25) ** 2); RC = 2 * np.sqrt(Cbp ** 7 / (Cbp ** 7 + 25.0 ** 7))
    SL = 1 + 0.015 * (Lb - 50) ** 2 / np.sqrt(20 + (Lb - 50) ** 2); SC = 1 + 0.045 * Cbp; SH = 1 + 0.015 * Cbp * T
    RT = -np.sin(np.radians(2 * dth)) * RC
    return np.sqrt((dL / SL) ** 2 + (dC / SC) ** 2 + (dH / SH) ** 2 + RT * (dC / SC) * (dH / SH))

def identity_table():
    n = np.minimum(63, 8 * np.arange(9))
    Y, CB, CR = np.meshgrid(n, n, n, indexing='ij')
    return np.stack([Y, CB, CR], axis=-1).astype(np.uint8)

def write_gx3(path, t, name):
    nm = name.encode('ascii', 'replace')[:10].ljust(10, b'\0')
    data = b'GX3L' + struct.pack('<H', 1) + nm + t.reshape(-1).tobytes()
    assert len(data) == 16 + 2187
    open(path, 'wb').write(data)

def read_gx3(path):
    d = open(path, 'rb').read()
    if d[:4] != b'GX3L' or len(d) != 2203: raise SystemExit('not a GX3 file')
    return np.frombuffer(d[16:], np.uint8).reshape(9, 9, 9, 3), d[6:16].rstrip(b'\0').decode('ascii', 'replace')

def apply_table(t, ycc8):
    """emulate the hardware: trilinear between the 9^3 nodes (LIKELY: hardware interpolates); 6-bit node value
    v -> 8-bit 4*v (node spacing 32 codes = 8 steps of 6 bit; the hardware's exact output expansion is unknown).
    ycc8 (...,3) in 0..255 -> (...,3) 0..255"""
    tv = t.astype(np.float64) * 4.0
    x = np.clip(ycc8, 0, 255) / 32.0                  # node spacing 32 codes; 255 -> 7.97
    i0 = np.minimum(np.floor(x).astype(int), 7); f = x - i0
    a0, b0, c0 = i0[..., 0], i0[..., 1], i0[..., 2]
    fa, fb, fc = f[..., 0:1], f[..., 1:2], f[..., 2:3]
    def c(da, db, dc): return tv[a0 + da, b0 + db, c0 + dc]
    v00 = c(0, 0, 0) * (1 - fc) + c(0, 0, 1) * fc
    v01 = c(0, 1, 0) * (1 - fc) + c(0, 1, 1) * fc
    v10 = c(1, 0, 0) * (1 - fc) + c(1, 0, 1) * fc
    v11 = c(1, 1, 0) * (1 - fc) + c(1, 1, 1) * fc
    v0 = v00 * (1 - fb) + v01 * fb
    v1 = v10 * (1 - fb) + v11 * fb
    return v0 * (1 - fa) + v1 * fa

def error_report(t, cube, dmin, dmax):
    """compare the 9^3 6-bit table with the original cube at the lattice cell centres that lie inside
    the RGB gamut; error in 8-bit RGB codes"""
    c = 16.0 + 32.0 * np.arange(8)
    Y, CB, CR = np.meshgrid(c, c, c, indexing='ij')
    rgb = ycc_to_rgb(Y, CB, CR)
    ing = np.all((rgb >= 0) & (rgb <= 255), axis=-1)
    exact = apply_cube(cube, dmin, dmax, rgb[ing] / 255.0) * 255.0
    ycc = np.stack([Y, CB, CR], axis=-1)[ing]
    approx = ycc_to_rgb(*np.moveaxis(apply_table(t, ycc), -1, 0))
    err = np.abs(np.clip(approx, 0, 255) - np.clip(exact, 0, 255))
    e = err.max(axis=-1)
    return int(ing.sum()), float(e.max()), float(e.mean())

def error_report_hw(t, cube, dmin, dmax):
    """as error_report, with the runtime decoding (apply_table_hw)"""
    c = 16.0 + 32.0 * np.arange(8)
    Y, CB, CR = np.meshgrid(c, c, c, indexing='ij')
    rgb = ycc_to_rgb(Y, CB, CR); ing = np.all((rgb >= 0) & (rgb <= 255), axis=-1)
    exact = apply_cube(cube, dmin, dmax, rgb[ing] / 255.0) * 255.0
    e = np.abs(np.clip(apply_table_rgb(t, rgb[ing]), 0, 255) - np.clip(exact, 0, 255)).max(axis=-1)
    return int(ing.sum()), float(e.max()), float(e.mean())

def preview(t, cube, dmin, dmax, src, dst, dst_exact=None):
    from PIL import Image
    im = np.asarray(Image.open(src).convert('RGB')).astype(np.float64)
    ycc = rgb_to_ycc(im)
    out = ycc_to_rgb(*np.moveaxis(apply_table(t, ycc), -1, 0))
    Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8)).save(dst)
    if cube is not None:
        ex = apply_cube(cube, dmin, dmax, im / 255.0) * 255.0
        d = np.abs(np.clip(out, 0, 255) - ex).max(axis=-1)
        print('preview: per-pixel max |9^3 table - cube| = %.1f, mean %.2f (8-bit RGB codes)' % (d.max(), d.mean()))
        if dst_exact:
            Image.fromarray(np.clip(ex + 0.5, 0, 255).astype(np.uint8)).save(dst_exact)

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('inp', nargs='?'); ap.add_argument('out', nargs='?')
    ap.add_argument('--identity', metavar='OUT')
    ap.add_argument('--name', default=None)
    ap.add_argument('--clip', action='store_true')
    ap.add_argument('--fit', action='store_true', help='fitted conversion (fit_table) instead of point sampling')
    ap.add_argument('--preview', nargs=2, metavar=('IN_PNG', 'OUT_PNG'))
    ap.add_argument('--preview-exact', metavar='PNG')
    ap.add_argument('--check', metavar='GX3')
    a = ap.parse_args()
    if a.check:
        t, nm = read_gx3(a.check)
        print('name %r, Y range %d..%d, Cb %d..%d, Cr %d..%d, identity=%s' % (nm, t[..., 0].min(), t[..., 0].max(),
              t[..., 1].min(), t[..., 1].max(), t[..., 2].min(), t[..., 2].max(), bool((t == identity_table()).all())))
        return
    if a.identity:
        write_gx3(a.identity, identity_table(), a.name or 'IDENTITY')
        print('wrote identity table to', a.identity); return
    if not (a.inp and a.out): ap.error('need in.cube out.GX3')
    cube, dmin, dmax = read_cube(a.inp)
    t = fit_cube(cube, dmin, dmax) if a.fit else build_table(cube, dmin, dmax, a.clip)
    name = a.name or a.inp.replace('\\', '/').split('/')[-1].rsplit('.', 1)[0]
    write_gx3(a.out, t, name)
    n, emax, emean = (error_report_hw if a.fit else error_report)(t, cube, dmin, dmax)
    print('wrote %s (%s, cube %d^3): error vs cube at %d in-gamut cell centres: max %.1f, mean %.2f (8-bit RGB)'
          % (a.out, name[:10], cube.shape[0], n, emax, emean))
    if a.preview:
        preview(t, cube, dmin, dmax, a.preview[0], a.preview[1], a.preview_exact)

if __name__ == '__main__':
    main()
