#!/usr/bin/env python3
"""Build 3: film sources from t3mujinpack (MIT, (c) 2017 Joao Almeida, github.com/t3mujinpack/t3mujinpack), stored
unmodified in gen/films_src/t3mujinpack/ (LICENSE.txt there).

  hald_fn(file)    the pack's HaldCLUT PNG (level 12 = 144^3, exported by its author from the darktable style with
                   darktable-cli), trilinear like a .cube (index [b][g][r])
  dtstyle_fn(file) a darktable style that is one 'tonecurve' module (v5 params: Lab, independent channels,
                   monotone Hermite splines) evaluated here: sRGB -> Lab D50 (Bradford) -> L/a/b curves -> sRGB.
                   Used for the stocks the pack ships only as styles (CineStill 50D / 800T). Checked against the
                   pack's own HaldCLUT for Kodak Gold 200 (same style, exported by darktable): see main().
Files are read as data only (PIL / XML text + zlib); nothing from the pack is executed.
"""
import os, re, base64, zlib, struct
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
SRC_DIR = os.path.join(HERE, 'films_src', 't3mujinpack')
_cache = {}


def read_hald(path):
    from PIL import Image
    im = Image.open(path).convert('RGB'); w, h = im.size; assert w == h
    n = int(round((w * h) ** (1 / 3))); assert n ** 3 == w * h, (w, n)
    return np.asarray(im, np.float64).reshape(n, n, n, 3) / 255.0      # [b][g][r]


def hald_fn(name):
    import cube2gx3 as C
    p = os.path.join(SRC_DIR, name)
    if p not in _cache: _cache[p] = read_hald(p)
    cube = _cache[p]
    return lambda rgb: C.apply_cube(cube, np.zeros(3), np.ones(3), rgb)


# ---- darktable tonecurve (src/iop/tonecurve.c v5, src/common/curve_tools.c MONOTONE_HERMITE) ----
def read_tonecurve(path):
    s = open(path, encoding='utf-8').read()
    ops = re.findall(r'<operation>(\w+)</operation><op_params>([^<]+)</op_params><enabled>(\d)</enabled>', s)
    assert len(ops) == 1 and ops[0][0] == 'tonecurve' and ops[0][2] == '1', ops
    assert re.search(r'<module>5</module>', s)
    p = ops[0][1]
    b = zlib.decompress(base64.b64decode(p[4:])) if p.startswith('gz') else bytes.fromhex(p)
    assert len(b) == 520, len(b)
    nodes = np.array(struct.unpack_from('<120f', b, 0)).reshape(3, 20, 2)
    n = struct.unpack_from('<3i', b, 480); typ = struct.unpack_from('<3i', b, 492)
    autoscale, preset, unbound, preserve = struct.unpack_from('<4i', b, 504)
    assert typ == (2, 2, 2) and autoscale == 0, (typ, autoscale)        # monotone Hermite, Lab independent channels
    return [nodes[c, :n[c]] for c in range(3)]


def hermite(nodes):
    x = nodes[:, 0].astype(np.float64); y = nodes[:, 1].astype(np.float64); k = len(x)
    d = np.diff(y) / np.diff(x)
    m = np.empty(k); m[0] = d[0]; m[-1] = d[-1]; m[1:-1] = (d[:-1] + d[1:]) / 2
    for i in range(k - 1):
        if d[i] == 0: m[i] = m[i + 1] = 0; continue
        a, bb = m[i] / d[i], m[i + 1] / d[i]; t = a * a + bb * bb
        if t > 9: s = 3 / np.sqrt(t); m[i] = s * a * d[i]; m[i + 1] = s * bb * d[i]

    def f(v):
        v = np.asarray(v, np.float64); out = np.empty_like(v)
        i = np.clip(np.searchsorted(x, v, side='right') - 1, 0, k - 2)
        h = x[i + 1] - x[i]; t = (v - x[i]) / h
        h00 = 2 * t ** 3 - 3 * t ** 2 + 1; h10 = t ** 3 - 2 * t ** 2 + t; h01 = -2 * t ** 3 + 3 * t ** 2; h11 = t ** 3 - t ** 2
        out = h00 * y[i] + h10 * h * m[i] + h01 * y[i + 1] + h11 * h * m[i + 1]
        out = np.where(v < x[0], y[0], np.where(v > x[-1], y[-1], out))
        return np.clip(out, 0, 1)
    return f


_M = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
_BR = np.array([[1.0478112, 0.0228866, -0.0501270], [0.0295424, 0.9904844, -0.0170491], [-0.0092345, 0.0150436, 0.7521316]])
_W50 = np.array([0.96422, 1.0, 0.82521])


def srgb_to_lab50(rgb):
    c = np.clip(rgb, 0, 1); lin = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    xyz = lin @ (_BR @ _M).T / _W50
    f = np.where(xyz > (6 / 29) ** 3, np.cbrt(np.maximum(xyz, 0)), xyz / (3 * (6 / 29) ** 2) + 4 / 29)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def lab50_to_srgb(lab):
    fy = (lab[..., 0] + 16) / 116; fx = fy + lab[..., 1] / 500; fz = fy - lab[..., 2] / 200
    f = np.stack([fx, fy, fz], -1)
    xyz = np.where(f > 6 / 29, f ** 3, 3 * (6 / 29) ** 2 * (f - 4 / 29)) * _W50
    lin = xyz @ np.linalg.inv(_BR @ _M).T
    lin = np.clip(lin, 0, 1)
    return np.where(lin <= 0.0031308, 12.92 * lin, 1.055 * np.power(lin, 1 / 2.4) - 0.055)


def dtstyle_fn(name):
    p = os.path.join(SRC_DIR, name)
    if p not in _cache:
        cL, ca, cb = [hermite(n) for n in read_tonecurve(p)]; _cache[p] = (cL, ca, cb)
    cL, ca, cb = _cache[p]

    def fn(rgb):
        lab = srgb_to_lab50(rgb)
        out = np.stack([100 * cL(lab[..., 0] / 100), 256 * ca((lab[..., 1] + 128) / 256) - 128, 256 * cb((lab[..., 2] + 128) / 256) - 128], -1)
        return lab50_to_srgb(out)
    return fn


GOLD_HALD = 't3mujinpack - Color Negative - Kodak Gold 200.png'
GOLD_STYLE = 't3mujinpack - Color Negative_Kodak Gold 200 @a93c580a.dtstyle'   # the style version the HaldCLUT was exported from
UMAX_HALD = 't3mujinpack - Color Negative - Kodak Ultra Max 400.png'
UMAX_STYLE = 't3mujinpack - Color Negative_Kodak Ultra Max 400 @a93c580a.dtstyle'


def check_gold(px01, style=GOLD_STYLE, hald=GOLD_HALD):
    """dE2000 between the style evaluated here and darktable's own export of the same style (HaldCLUT)"""
    import cube2gx3 as C
    a = dtstyle_fn(style)(px01) * 255; b = hald_fn(hald)(px01) * 255
    d = C.de2000(C.srgb8_to_lab(a), C.srgb8_to_lab(b)); return d.mean(), np.percentile(d, 95)


if __name__ == '__main__':
    import sys
    sys.path.insert(0, os.path.join(HERE, '..', 'tools')); sys.path.insert(0, HERE)
    import mkluts
    g = np.linspace(0, 1, 17); grid = np.stack(np.meshgrid(g, g, g, indexing='ij'), -1).reshape(-1, 3)
    for nm, st, hd in (('Gold 200', GOLD_STYLE, GOLD_HALD), ('UltraMax 400', UMAX_STYLE, UMAX_HALD)):
        print('%-12s style evaluated here vs darktable HaldCLUT: 17^3 grid dE00 mean %.2f p95 %.2f; photo samples mean %.2f p95 %.2f' % (
            (nm,) + check_gold(grid, st, hd) + check_gold(mkluts.photo_samples(), st, hd)))
