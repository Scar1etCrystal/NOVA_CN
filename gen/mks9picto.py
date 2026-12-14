#!/usr/bin/env python3
"""Firmware value pictograms for the S9 menu (pass eveS9UI).

The GX80 draws most menu values as vector glyphs (glyph set 2, type 11) rather than text. Where the S9 shows the same
pictogram (metering, self timer, photo style spark, grid lines, monitor style, USB devices, rec-quality boxes ...) NOVA
reuses the camera's own glyph: this script renders those glyphs from the decrypted osddata with the night3THEME decoder
and writes gen/s9picto.png (one row per glyph, 8-bit coverage) + gen/s9picto.json (glyph code, width). mkassets.py packs
them into the F_S9P font (code point 0xE000 + index), which s9menu.c draws like text.

Needs the project venv (capstone for tmp/agentB/m.py) and decrypted_v12/osddata.plaintext.bin:
    python3 gen/mks9picto.py
"""
import sys, os, json
sys.path.insert(0, os.path.join(os.environ.get('GX80_ROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')), 'tmp', 'night3THEME'))
import res
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
H = 24                     # stored canvas height (= the firmware's 24 logical units); s9menu.c scales on drawing (x1.25 normal, x1.67 metering ...)
CODES = [0x6a7, 0x6a8, 0x6a9,                      # guide line grids
         0x6dc, 0x6dd,                             # LVF / monitor display style
         0x73c, 0x73d, 0x73e,                      # metering
         0x750, 0x751, 0x752,                      # self timer
         0x759, 0x75a,                             # world time destination / home
         0x77f, 0x780, 0x781, 0x14b7,              # USB: camera, PC, PictBridge, remote
         0x7da, 0x9a1,                             # favourite
         0x99d, 0x99e, 0x99f, 0x9d1, 0x9d2, 0xa1d,  # playback mode, rec area, remaining display
         0xb1c, 0xb1d, 0xb1f,                      # 3D / video / still
         0xb5a, 0xb5b, 0xb5c, 0xb5d,               # monitor luminance
         0xd0a, 0xd0c, 0xd0d, 0xd0e, 0xd0f, 0xd10, 0xd12, 0x1583,   # photo styles (S9 spark + name)
         0x104a, 0x104b, 0x104c,                   # MF assist
         0x12ed, 0x12ef, 0x12f7, 0x12fe, 0x12ff, 0x1303, 0x130a, 0x1310, 0x131d,   # rec quality boxes
         0x14fb, 0x154a, 0x156c, 0x156d,           # 4K burst, scene, bracket F, bracket +/-
         0xb03, 0xb05, 0xb07, 0xb08, 0xb09, 0xb0a, 0xb0b, 0xb0e, 0xb0f, 0xb10, 0xb11, 0xb12, 0xb13, 0xb16, 0xb17,   # picture sizes (S9: big L + small 24M)
         0xcef, 0xcf5, 0xcf6, 0x14eb]
BIG = {}  # sizes are applied at draw time now (s9menu.c picto_scale)
_unused = {0x73c: 40, 0x73d: 40, 0x73e: 40, 0x6a7: 34, 0x6a8: 34, 0x6a9: 34, 0x6dc: 34, 0x6dd: 34, 0x750: 34, 0x751: 34, 0x752: 34}
rows = []; meta = []
for c in CODES:
    hd = res.hdr(c, 2)
    if not hd: print('missing', hex(c)); continue
    w, h = hd[1], hd[2]
    hh = BIG.get(c, H); sc = hh / float(h)
    m = res.glyph_mask(c, 2, sc)
    if not m: print('undrawable', hex(c)); continue
    im = m[0].convert('L')
    if im.height != hh: im = im.resize((im.width, hh), Image.LANCZOS)
    bb = im.getbbox()
    if bb: im = im.crop((bb[0], 0, bb[2], hh))
    if hh > H:   # keep the sheet row height: centre vertically in an HMAX canvas
        pass
    rows.append(im); meta.append({'code': c, 'w': im.width, 'h': hh})
W = max(r.width for r in rows); HM = max(r.height for r in rows)
sheet = Image.new('L', (W, HM * len(rows)), 0)
for i, r in enumerate(rows): sheet.paste(r, (0, i * HM + (HM - r.height) // 2))
sheet.save(os.path.join(HERE, 's9picto.png'))
json.dump({'height': HM, 'glyphs': meta}, open(os.path.join(HERE, 's9picto.json'), 'w'), indent=0)
print('s9picto: %d glyphs, sheet %dx%d' % (len(rows), sheet.width, sheet.height))
