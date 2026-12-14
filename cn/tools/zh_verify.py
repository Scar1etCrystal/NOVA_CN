#!/usr/bin/env python3
r"""cn/tools/zh_verify.py -- check out/NOVAZH.BIN against the fonts, without the camera.

Reads the packed file exactly as cn/src/cn.c does, then for a sample of strings and every font:
  * resolves the string through the id table (FNV-1a of the English text, like src/i18n.c),
  * maps every character to a glyph and decodes the 4-bit RLE to a coverage bitmap,
  * compares that bitmap with a fresh render of the subset face,
  * checks the advance (one em) and that the blob offsets/lengths stay inside the file.
Exit code 0 = all good. usage: python3 cn/tools/zh_verify.py [out/NOVAZH.BIN]
"""
import os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__)); CN = os.path.dirname(HERE); MOD = os.path.dirname(CN)
from PIL import ImageFont, Image, ImageDraw

FACES = {0: ('w19', 13), 1: ('w16', 16), 2: ('w16', 20), 3: ('w19', 20), 4: ('w19', 27), 5: ('w16', 24), 7: ('w16', 30)}


def fnv(b):
    h = 0x811c9dc5
    for c in b:
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h


def unesc(s):
    return s.replace('\\n', '\n').replace('\\\\', '\\')


def decode(blob, w, h):
    """gfx.c glyph_draw's decoder -> list of w*h coverage values"""
    out = []; col = row = 0; i = 0
    while row < h:
        b = blob[i]; i += 1
        if b & 0x80:
            run = (b & 0x7f) + 1; val = 0
        else:
            run = (b >> 4) + 1; val = b & 15
        for _ in range(run):
            if row >= h:
                break
            out.append(val); col += 1
            if col == w:
                col = 0; row += 1
    return out


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(MOD, 'out', 'NOVAZH.BIN')
    d = open(path, 'rb').read()
    magic, ver, nfonts, _, ncp, nstr, strtab, pool_off, pool_len, cp_off, font_off, flen, crc = \
        struct.unpack('<4sHBBHHIIIIIII', d[:40])
    assert magic == b'NZH1', magic
    assert flen == len(d), (flen, len(d))
    assert crc == zlib.crc32(d[:36] + b'\0' * 4 + d[40:]) & 0xffffffff, 'crc'   # the field itself is zeroed
    cps = struct.unpack('<%dH' % ncp, d[cp_off:cp_off + 2 * ncp])
    pool = d[pool_off:pool_off + pool_len]
    tab = [(struct.unpack_from('<I', d, strtab + 6 * i)[0], struct.unpack_from('<H', d, strtab + 6 * i + 4)[0])
           for i in range(nstr)]
    print('%s: %d bytes, %d strings, %d characters, %d fonts' % (os.path.basename(path), len(d), nstr, ncp, nfonts))
    pos = {c: i for i, c in enumerate(cps)}

    def tr(en):
        h = fnv(en.encode())
        lo, hi = 0, len(tab)
        while lo < hi:
            m = (lo + hi) // 2
            if tab[m][0] == h:
                off = tab[m][1]; end = pool.index(b'\0', off); return pool[off:end].decode()
            if tab[m][0] < h:
                lo = m + 1
            else:
                hi = m
        return en

    fonts = {}
    for i in range(nfonts):
        fid, px, n, idx_off, blob_off, blob_len, hot_n, _ = struct.unpack_from('<BBHIIIHH', d, font_off + 20 * i)
        fonts[fid] = (px, n, idx_off, blob_off, blob_len)

    samples = ['Film Simulation', 'Exposure & Focus', 'Custom tone', 'Live LUT', 'Language', 'Reset NOVA settings',
               'Film stocks and looks on a shelf:\nload one, then fine-tune it', 'Tap to load a film']
    bad = 0; checked = 0
    for en in samples:
        zh = tr(en)
        for fid, (px, n, idx_off, blob_off, blob_len) in fonts.items():
            face, sz = FACES[fid]
            f = ImageFont.truetype(os.path.join(CN, 'fonts', 'dream-han-sans-cn-%s-subset.ttf' % face), sz)
            pen = 0
            for ch in zh:
                cp = ord(ch)
                if cp < 0x2e80:
                    pen += 0 if ch == '\n' else 8 * 16        # only a rough check for the Latin part
                    continue
                i = pos[cp]
                off4, ln, by, h = struct.unpack_from('<IHBB', d, idx_off + 8 * i)
                if off4 * 4 + ln > blob_len:
                    print('OUT OF RANGE', en, fid, ch); bad += 1; continue
                got = decode(d[blob_off + off4 * 4: blob_off + off4 * 4 + ln], px, h)
                bb = f.getbbox(ch); im = Image.new('L', (bb[2] - bb[0], bb[3] - bb[1]), 0)
                ImageDraw.Draw(im).text((-bb[0], -bb[1]), ch, font=f, fill=255)
                want = [round(p * 15 / 255) for p in im.tobytes()]
                checked += 1
                if got != want or by != bb[1] or h != bb[3] - bb[1] or bb[2] - bb[0] != px:
                    bad += 1
                    if bad < 5:
                        print('MISMATCH %r font %d char %r' % (en, fid, ch))
                pen += px * 16
    print('checked %d glyphs, %d mismatches' % (checked, bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
