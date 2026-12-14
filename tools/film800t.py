#!/usr/bin/env python3
"""Deep-tune the CineStill 800T film: new 42-byte tone record + new 9x9x9 table.

The film is a LUT film (looks.c: lut=63, name 'CineStill 800T'):

    camera Photo Style --(42-byte tone record, 28 knots)--> YCbCr --> 9x9x9 table (6 bit) --> screen

so tone lives in `rec` (smooth, 28 knots) and colour lives in the table (729 nodes),
which is the opposite of the old emulation (it baked a flat tone into the table).

Run:  python tools/film800t.py preview   -> D:/19426/桌面/800T预览/*.png
      python tools/film800t.py stats
      python tools/film800t.py write <NOVALUTS.BIN>
"""
import os, sys, math, struct
import numpy as np

# ---------------------------------------------------------------- tone record

def rec_decode(r):
    x, y = [0], [0]
    for i in range(28):
        n = (r[i // 2] >> (4 * (i & 1))) & 15
        x.append(x[-1] + (1 << n))
        y.append(y[-1] + 32 * r[14 + i])
    return np.array(x, float), np.array(y, float)

# The 42-byte record is applied to the ISP signal, not to display values: row 1 (Standard) uses
# REC_STD, so `y = REC_STD(x)` IS the camera's standard rendering. A film record therefore has to be
#   REC_NEW(x) = D(REC_STD(x))
# where D is the tone curve we actually want to see. Writing D straight into the record (as this
# script first did) turns a -1 stop S-curve into a +3 stop lift.
REC_STD = bytes([102,119,119,119,119,119,119,136,136,136,153,153,186,204,
                 10,13,33,30,26,23,20,19,17,15,14,13,12,12,22,20,18,14,13,11,19,16,14,11,17,23,35,26])

def _layout(r):
    exp = []
    for i in range(14):
        exp.append(r[i] & 15); exp.append(r[i] >> 4)
    return exp

def rec_curve(r, n=256):
    """record -> display value for every 8-bit input code (the record's own domain)"""
    xs, ys = rec_decode(r)
    out = np.zeros(n)
    for i in range(n):
        x = i * 64.0
        if x <= xs[-1]:
            j = min(max(np.searchsorted(xs, x, 'right') - 1, 0), 27)
            t = (x - xs[j]) / (xs[j + 1] - xs[j])
            out[i] = ys[j] + (ys[j + 1] - ys[j]) * t
        else:
            out[i] = ys[-1] + (x - xs[-1]) * (ys[-1] - ys[-2]) / (xs[-1] - xs[-2])
    return np.clip(out / 64.0, 0, 255)

STD_DISPLAY = rec_curve(REC_STD)          # display value the camera produces for each sensor code

def make_rec(D, verbose=True):
    """D: display -> display. Returns the 42 bytes that make the camera render D(STD(x))."""
    exp = _layout(REC_STD)
    xs, x = [], 0
    for e in exp:
        xs.append(x); x += 1 << e
    xs.append(x)
    ys = np.array([D(STD_DISPLAY[min(int(v / 64), 255)]) * 64.0 for v in xs])   # D sees display, not sensor
    out = bytearray(42)
    for i in range(14):
        out[i] = exp[2 * i] | (exp[2 * i + 1] << 4)
    acc = 0.0
    for i in range(28):
        d = int(round((ys[i + 1] - acc) / 32.0))
        d = max(0, min(255, d))
        out[14 + i] = d
        acc += 32 * d
    # what the encoded record really renders, and how far it is from D
    real = rec_curve(bytes(out))[:256]
    inv = np.interp(np.arange(256), STD_DISPLAY, np.arange(256) * 1.0)
    err = 0.0
    for d in range(256):
        x = inv[d]
        j = min(max(np.searchsorted(xs, x * 64.0, 'right') - 1, 0), 27)
        t = (x * 64.0 - xs[j]) / (xs[j + 1] - xs[j])
        yy = rec_decode(bytes(out))[1]
        y = (yy[j] + (yy[j + 1] - yy[j]) * t) / 64.0
        err = max(err, abs(y - D(d)))
    if verbose:
        print('  rec: 28 knots on the Standard layout, worst deviation from the wanted curve %.2f code8' % err)
    return bytes(out)

def D_lut(D):
    return np.array([D(v) for v in range(256)])

def tone_func(pts):
    """monotone interpolation through (display in, display out) points"""
    px = np.array([p[0] for p in pts], float)
    py = np.array([p[1] for p in pts], float)
    def f(x):
        x = float(min(max(x, 0.0), 255.0))
        if x <= px[0]:
            return py[0]
        for i in range(len(px) - 1):
            if x <= px[i + 1]:
                t = (x - px[i]) / (px[i + 1] - px[i])
                return py[i] + (py[i + 1] - py[i]) * (t * t * (3 - 2 * t) * 0.3 + t * 0.7)
        return py[-1]
    return f

# ---------------------------------------------------------------- table build

YV = np.array([0, 32, 64, 96, 128, 160, 192, 224, 255], float)   # lattice input codes
CV = np.array([0, 32, 64, 96, 128, 160, 192, 224, 255], float)

def ycc2rgb(Y, Cb, Cr):
    cb, cr = Cb - 128.0, Cr - 128.0
    R = Y + 1.402 * cr
    G = Y - 0.344136 * cb - 0.714136 * cr
    B = Y + 1.772 * cb
    return np.stack([R, G, B], -1)

def rgb2ycc(rgb):
    R, G, B = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    Y = 0.299 * R + 0.587 * G + 0.114 * B
    Cb = 128 + (B - Y) / 1.772
    Cr = 128 + (R - Y) / 1.402
    return np.stack([Y, Cb, Cr], -1)

def smooth(x):
    x = np.clip(x, 0.0, 1.0)
    return x * x * (3 - 2 * x)

def rgb2hsv(rgb):
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    mx = np.max(rgb, -1); mn = np.min(rgb, -1)
    d = mx - mn
    h = np.zeros_like(mx)
    m = d > 1e-6
    idx = m & (mx == r); h[idx] = ((g[idx] - b[idx]) / d[idx]) % 6
    idx = m & (mx == g); h[idx] = (b[idx] - r[idx]) / d[idx] + 2
    idx = m & (mx == b); h[idx] = (r[idx] - g[idx]) / d[idx] + 4
    h = h * 60.0
    s = np.where(mx > 1e-6, d / np.maximum(mx, 1e-6), 0.0)
    return h, s, mx

def hsv2rgb(h, s, v):
    h = (h % 360.0) / 60.0
    c = v * s
    x = c * (1 - np.abs(h % 2 - 1))
    m = v - c
    z = np.zeros_like(c)
    r = np.select([h < 1, h < 2, h < 3, h < 4, h < 5, True], [c, x, z, z, x, c])
    g = np.select([h < 1, h < 2, h < 3, h < 4, h < 5, True], [x, c, c, x, z, z])
    b = np.select([h < 1, h < 2, h < 3, h < 4, h < 5, True], [z, z, x, c, c, x])
    return np.stack([r + m, g + m, b + m], -1)

# ---- the look -----------------------------------------------------------------
P = dict(
    # tone (8-bit code in -> out); medium-low contrast, soft shoulder. y(0) must be 0 (record format)
    tone=[(0, 0), (8, 9), (16, 18), (32, 37), (48, 55), (64, 73), (96, 109),
          (128, 136), (160, 161), (192, 186), (224, 210), (240, 224), (255, 236)],
    black_lift=6.0,             # faded toe, added in the table because the record cannot lift black
    sh_tint=(13.0, -5.0),       # dCb, dCr at black: cyan-blue shadows
    hi_tint=(-5.0, 20.0),       # dCb, dCr in the bloom band: rose / orange-red highlights (b147: 14->20)
    sh_end=120.0,               # shadow tint fades out by this Y
    hi_start=172.0,             # highlight tint starts here (b147: 185->172, wider bloom band)
    hi_fade=0.45,               # how much of it is given back at clipping white
    glow_start=200.0,           # halation bloom region
    glow_desat=0.20,            # chroma pulled down inside the bloom
    glow_lift=10.0,             # extra Y for saturated warm highlights (light spill) (b147: 7->10)
    red_sat=1.22,               # red / orange saturation
    blue_sat=0.96,
    green_sat=0.94,
    red_hue=5.0,                # reds rotated toward orange (deg)
    base_sat=1.02,
)

def clamp_chroma(Y, Cb, Cr):
    """keep the tint but never let a channel leave 0..255 (chroma is scaled toward neutral, luma kept)"""
    cb, cr = Cb - 128.0, Cr - 128.0
    dR, dG, dB = 1.402 * cr, -0.344136 * cb - 0.714136 * cr, 1.772 * cb
    k = np.ones_like(Y)
    for d in (dR, dG, dB):
        pos = d > 1e-6
        neg = d < -1e-6
        k = np.where(pos, np.minimum(k, (255.0 - Y) / np.where(pos, d, 1.0)), k)
        k = np.where(neg, np.minimum(k, Y / np.where(neg, -d, 1.0)), k)
    k = np.clip(k, 0.0, 1.0)
    return 128.0 + cb * k, 128.0 + cr * k

def look_transform(Y, Cb, Cr, p=P):
    """pure YCbCr domain: the lattice nodes are often outside the RGB cube, so RGB clipping there
    would wreck the hue of every dark saturated colour. Chroma is only clamped at the very end."""
    Y = np.array(Y, float); Cb = np.array(Cb, float); Cr = np.array(Cr, float)
    dcb, dcr = Cb - 128.0, Cr - 128.0
    sat = np.hypot(dcb, dcr) / 127.0
    th = np.degrees(np.arctan2(dcr, dcb))                 # red 109, orange 139, yellow 171, blue -9

    w_red = np.exp(-(((th - 125.0) / 38.0) ** 2))
    w_blue = np.exp(-(((th + 12.0) / 28.0) ** 2))
    w_green = np.exp(-(((th + 131.0) / 30.0) ** 2))
    w_glow = smooth((Y - p['glow_start']) / 55.0)

    gain = (p['base_sat'] + (p['red_sat'] - 1.0) * w_red
            + (p['blue_sat'] - 1.0) * w_blue + (p['green_sat'] - 1.0) * w_green)
    gain = gain * (1.0 - p['glow_desat'] * w_glow)

    # rotate the chroma vector (reds a little toward orange), then scale
    dth = np.radians(p['red_hue'] * w_red)
    ca, sa_ = np.cos(dth), np.sin(dth)
    rcb = dcb * ca - dcr * sa_
    rcr = dcb * sa_ + dcr * ca
    dcb, dcr = rcb * gain, rcr * gain

    # split tone: cyan-blue shadows, rose / orange-red highlights
    w_sh = smooth((p['sh_end'] - Y) / p['sh_end'])
    w_hi = smooth((Y - p['hi_start']) / 60.0) * (1.0 - p['hi_fade'] * smooth((Y - 228.0) / 27.0))
    dcb += p['sh_tint'][0] * w_sh + p['hi_tint'][0] * w_hi
    dcr += p['sh_tint'][1] * w_sh + p['hi_tint'][1] * w_hi

    # the 42-byte record cannot lift black (its first knot is always 0), so the lift lives here
    Y = Y + p['black_lift'] * (1.0 - Y / 255.0) ** 2
    # light spill: saturated warm highlights read brighter, like halation bleeding into the emulsion
    Y = Y + p['glow_lift'] * w_glow * np.clip(dcr / 40.0, 0, 1)
    Y = np.clip(Y, 0, 255)
    cb, cr = clamp_chroma(Y, 128.0 + dcb, 128.0 + dcr)
    return np.stack([Y, cb, cr], -1)

def build_table(p=P):
    tab = np.zeros((9, 9, 9, 3), float)
    for iy in range(9):
        for icb in range(9):
            for icr in range(9):
                Y = YV[iy]; Cb = CV[icb]; Cr = CV[icr]
                tab[iy, icb, icr] = look_transform(Y, Cb, Cr, p)
    return np.clip(np.floor(tab / 4.0 + 0.5), 0, 63).astype(np.uint8)

def _interp_weights(Y, Cb, Cr):
    def seg(v, knots):
        i = np.clip(np.searchsorted(knots, v, 'right') - 1, 0, 7)
        t = np.clip((v - knots[i]) / (knots[i + 1] - knots[i]), 0, 1)
        return i, t
    iy, ty = seg(Y, YV); ib, tb = seg(Cb, CV); ir, tr = seg(Cr, CV)
    out = []
    for dy in (0, 1):
        for db in (0, 1):
            for dr in (0, 1):
                w = (ty if dy else 1 - ty) * (tb if db else 1 - tb) * (tr if dr else 1 - tr)
                out.append((iy + dy, ib + db, ir + dr, w))
    return out

def _grid(n):
    g = np.linspace(0, 255, n)
    Y, CB, CR = [a.reshape(-1) for a in np.meshgrid(g, g, g, indexing='ij')]
    return Y, CB, CR

def _ideal(Y, CB, CR, p, chunk=400):
    out = [np.atleast_2d(look_transform(Y[i:i + chunk], CB[i:i + chunk], CR[i:i + chunk], p))
           for i in range(0, len(Y), chunk)]
    return np.concatenate(out, 0).reshape(-1, 3)

def refine(tab, p=P, iters=6, n=17, damp=0.8):
    """The transform is convex in chroma, so plain node sampling under-saturates between nodes.
    Iteratively splat the residual of a dense grid back onto the 8 neighbouring nodes."""
    Y, CB, CR = _grid(n)
    tgt = _ideal(Y, CB, CR, p)
    W = _interp_weights(Y, CB, CR)
    v = tab.astype(float)
    for it in range(iters):
        cur = np.zeros_like(tgt)
        for iy, ib, ir, w in W:
            cur += w[:, None] * v[iy, ib, ir]
        res = tgt / 4.0 - cur
        num = np.zeros_like(v); den = np.zeros(v.shape[:3])
        for iy, ib, ir, w in W:
            num[iy, ib, ir] += w[:, None] * res
            den[iy, ib, ir] += w
        v += damp * num / np.maximum(den, 1e-9)[..., None]
        v = np.clip(v, 0, 63)
        print('    fit pass %d: mean |error| %.2f code8' % (it + 1, np.abs(res * 4.0).mean()))
    return np.clip(np.floor(v + 0.5), 0, 63).astype(np.uint8)

def error_vs_ideal(tab, p=P, n=25):
    Y, CB, CR = _grid(n)
    tgt = _ideal(Y, CB, CR, p)
    got = apply_table(Y, CB, CR, tab)
    d = np.abs(got - tgt)
    return d.mean(), np.percentile(d, 99), d.max()

def identity_table():
    t = np.zeros((9, 9, 9, 3), np.uint8)
    for iy in range(9):
        for icb in range(9):
            for icr in range(9):
                t[iy, icb, icr] = (min(63, 8 * iy), min(63, 8 * icb), min(63, 8 * icr))
    return t

# ---------------------------------------------------------------- simulation

def rec_lut(rec):
    """display in -> display out, i.e. the record seen through the Standard curve it replaces"""
    curve = rec_curve(rec)                       # sensor code -> display
    inv = np.interp(np.arange(256.0), STD_DISPLAY, np.arange(256.0))
    return np.interp(inv, np.arange(256.0), curve)

def apply_table(Y, Cb, Cr, tab):
    tab = tab.astype(float)
    def seg(v, knots):
        i = np.clip(np.searchsorted(knots, v, 'right') - 1, 0, 7)
        t = (v - knots[i]) / (knots[i + 1] - knots[i])
        return i, np.clip(t, 0, 1)
    iy, ty = seg(Y, YV); ib, tb = seg(Cb, CV); ir, tr = seg(Cr, CV)
    out = np.zeros(Y.shape + (3,))
    for dy in (0, 1):
        wy = ty if dy else 1 - ty
        for db in (0, 1):
            wb = tb if db else 1 - tb
            for dr in (0, 1):
                wr = tr if dr else 1 - tr
                w = wy * wb * wr
                out += w[..., None] * tab[iy + dy, ib + db, ir + dr]
    return out * 4.0        # 6 bit -> 8 bit

def chain(rgb8, rec, tab):
    toned = rec_lut(rec)[rgb8.astype(int)]
    ycc = rgb2ycc(toned)
    ycc[..., 0] = np.clip(ycc[..., 0], 0, 255)
    ycc[..., 1] = np.clip(ycc[..., 1], 0, 255)
    ycc[..., 2] = np.clip(ycc[..., 2], 0, 255)
    o = apply_table(ycc[..., 0], ycc[..., 1], ycc[..., 2], tab)
    return np.clip(ycc2rgb(o[..., 0], o[..., 1], o[..., 2]), 0, 255)

# ---------------------------------------------------------------- test image

def test_image(w=1120, h=760):
    img = np.zeros((h, w, 3), float)
    # 1. ramp
    img[0:120] = np.linspace(0, 255, w)[None, :, None]
    # 2. hue sweep at two levels
    hue = np.linspace(0, 360, w, endpoint=False)[None, :]
    top = hsv2rgb(hue, 0.62 * np.ones((1, w)), 0.80 * np.ones((1, w))) * 255
    bot = hsv2rgb(hue, 0.85 * np.ones((1, w)), 0.42 * np.ones((1, w))) * 255
    img[120:210] = top
    img[210:290] = bot
    # 3. patches
    pats = [(245, 205, 180), (212, 165, 135), (150, 100, 78), (250, 248, 242),
            (255, 214, 170), (120, 170, 215), (58, 78, 108), (70, 100, 60),
            (190, 40, 45), (60, 180, 190), (200, 80, 140), (118, 118, 118)]
    pw = w // len(pats)
    for i, c in enumerate(pats):
        img[290:410, i * pw:(i + 1) * pw] = c
    # 4. tungsten night: dark street + lamp bulb with soft falloff
    yy, xx = np.mgrid[0:h - 410, 0:w]
    base = 18 + 60 * (yy / (h - 410.0))
    img[410:] = np.stack([base * 1.05, base * 0.92, base * 0.78], -1)
    cx, cy = w * 0.5, 150.0
    r = np.hypot(xx - cx, yy - cy)
    bulb = np.clip(1.0 - r / 70.0, 0, 1)
    halo = np.exp(-(r / 190.0) ** 2)
    add = 255 * bulb[..., None] + 55 * halo[..., None] * np.array([1.0, 0.72, 0.55])
    img[410:] = np.clip(img[410:] + add, 0, 255)
    # 5. warm wall on the right, blue window on the left
    img[430:700, 40:260] = np.clip(img[430:700, 40:260] * 0.5 + np.array([30, 55, 95]), 0, 255)
    img[430:700, w - 300:w - 40] = np.clip(img[430:700, w - 300:w - 40] * 0.4 + np.array([150, 105, 55]), 0, 255)
    return np.clip(img, 0, 255)

def png(arr, path):
    from PIL import Image
    Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8)).save(path)

def run_preview(outdir):
    os.makedirs(outdir, exist_ok=True)
    src = test_image()
    D = tone_func(P['tone']); rec = make_rec(D)
    tab = build_table()
    print('  grid error vs ideal: mean %.2f  p99 %.2f code8' % error_vs_ideal(tab)[:2])
    a = chain(src, REC_STD, identity_table())
    b = chain(src, rec, tab)
    gap = np.full((src.shape[0], 12, 3), 255.0)
    png(np.concatenate([src, gap, b], 1), os.path.join(outdir, '800T-before-after.png'))
    png(np.concatenate([a, gap, b], 1), os.path.join(outdir, '800T-identity-vs-new.png'))
    png(np.abs(b - a) * 3.2, os.path.join(outdir, '800T-diff.png'))
    # grey ramp through the real chain, magnified 4x vertically for banding inspection
    ramp = np.tile(np.linspace(0, 255, 1024)[None, :, None], (60, 1, 3))
    d = chain(ramp, rec, tab)
    png(np.repeat(d, 4, 0), os.path.join(outdir, '800T-ramp-x4.png'))
    return rec, tab

# ---------------------------------------------------------------- stats

def stats(P_, rec, tab):
    g = np.linspace(0, 255, 256)[:, None] * np.ones((1, 3))
    o = chain(g, rec, tab)
    lum = 0.299 * o[:, 0] + 0.587 * o[:, 1] + 0.114 * o[:, 2]
    print('  contrast: slope 64-192 = %.3f   black %.1f   white %.1f   mid-18%% %.1f' %
          ((lum[192] - lum[64]) / 128.0, lum[0], lum[255], lum[118]))
    print('  grey ramp neutral axis (Y -> Cb,Cr):')
    for y8 in (0, 16, 32, 64, 96, 128, 160, 192, 224, 255):
        ycc = rgb2ycc(o[y8][None, :])[0]
        print('    in %3d -> out Y %5.1f  Cb %+6.1f  Cr %+6.1f' % (y8, ycc[0], ycc[1] - 128, ycc[2] - 128))
    # saturated patches
    print('  patches (in -> out, saturation %):')
    for name, c in [('skin', (212, 165, 135)), ('red', (190, 40, 45)), ('sky', (120, 170, 215)),
                    ('shadowblue', (58, 78, 108)), ('white', (250, 248, 242)), ('tungsten', (255, 214, 170))]:
        px = np.array(c, float)[None, None, :]
        a = chain(px, REC_STD, identity_table())[0, 0]
        b = chain(px, rec, tab)[0, 0]
        ha, sa, va = rgb2hsv((a / 255.0)[None, None, :]); hb, sb, vb = rgb2hsv((b / 255.0)[None, None, :])
        print('    %-11s %s -> %s  S %3.0f%% -> %3.0f%%  V %3.0f -> %3.0f  hue %3.0f -> %3.0f'
              % (name, tuple(int(v) for v in c), tuple(int(round(v)) for v in b),
                 sa[0, 0] * 100, sb[0, 0] * 100, va[0, 0] * 255, vb[0, 0] * 255, ha[0, 0], hb[0, 0]))

# ---------------------------------------------------------------- pack

REC = 2212
def write_pack(path, tab, name='CineStill 800T'):
    d = bytearray(open(path, 'rb').read())
    magic, n, reclen = struct.unpack('<4sHH', bytes(d[:8]))
    assert magic == b'NLUT' and reclen == REC
    idx = [i for i in range(n) if bytes(d[8 + i * REC:8 + i * REC + 19]).split(b'\0')[0].decode('ascii', 'replace') == name]
    assert len(idx) == 1, idx
    i = idx[0]
    base = 8 + i * REC + 24
    d[base:base + 2187] = tab.reshape(-1).tobytes()
    open(path, 'wb').write(bytes(d))
    print('  record %d of %d updated (%s), file %d bytes' % (i, n, name, len(d)))

if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'preview'
    if cmd == 'preview':
        out = sys.argv[2] if len(sys.argv) > 2 else r'D:/19426/桌面/800T预览'
        rec, tab = run_preview(out)
        print('  written to', out)
        stats(P, rec, tab)
    elif cmd == 'stats':
        rec, tab = make_rec(tone_func(P['tone']), verbose=False), build_table()
        stats(P, rec, tab)
    elif cmd == 'write':
        tab = build_table()
        write_pack(sys.argv[2], tab)
