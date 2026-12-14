"""Build a 1-bit (dot matrix) stride pack -- NOVAZH3.BIN -- from the reference pack and the subset faces.

Why: the reference pack stores every glyph as 4-bit anti-aliased RLE, ~110-320 B per character depending on the size.
The glyph arena is ~12 KB, so a screen of menu rows (60 chars at 24 px + 40 values at 20 px + 40 hints at 13 px) does
not fit and every frame throws glyphs away -- that is the 23 SD reads a frame b40 still pays. A 1-bit bitmap of the
same size is wb*h bytes: 72 B at 24 px instead of 248 B, 60 B at 20 px, 26 B at 13 px. Same arena, ~3.4x the glyphs.

Format (version 3) is the version 2 stride layout with a 1-bit bitmap and one flag:

    cell   {u16 len, u8 by, u8 h|0x80, u32 pad} then the bitmap, at a fixed per-font stride
           h bit 7 set = the bitmap is 1 bit per pixel, rows of (px+7)/8 bytes, MSB = leftmost pixel
           len = (px+7)/8 * h

Everything before the font records (header, strtab, pool, code points) is copied from the reference pack verbatim, so
cn.c's loader needs no change beyond accepting version 3.

    python mkzh3.py NOVAZH.BIN NOVAZH3.BIN [--th 110]
"""
import argparse
import os
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
CN = os.path.dirname(HERE)
FONTS = {  # id -> (face, px), same table as cn/tools/mkzh.py
    0: ('w19', 13), 1: ('w16', 16), 2: ('w16', 20), 3: ('w19', 20),
    4: ('w19', 27), 5: ('w16', 24), 7: ('w16', 30),
}


def pad4(b):
    return b + b'\0' * (-len(b) % 4)


def decode_rle(blob, w, h):
    out = []; col = row = 0; i = 0
    while row < h:
        if i >= len(blob):
            sys.exit('RLE underrun decoding %dx%d' % (w, h))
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
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('dst')
    ap.add_argument('--th', type=int, default=110, help='threshold 0-255, pixel >= th becomes ink')
    a = ap.parse_args()
    d = open(a.src, 'rb').read()
    if d[0:4] != b'NZH1' or struct.unpack_from('<H', d, 4)[0] != 1:
        sys.exit('%s is not a version 1 pack' % a.src)
    nf = d[6]
    nc, ns = struct.unpack_from('<HH', d, 8)
    so, po, pl, co, fo = struct.unpack_from('<IIIII', d, 12)
    cps = list(struct.unpack_from('<%dH' % nc, d, co))
    chars = [chr(c) for c in cps]
    head = d[40:fo]                                       # strtab + pool + code points, copied as is

    body = bytearray(); recs = bytearray(); stats = []
    pos = fo + nf * 20
    fallback_chars = set()
    for i in range(nf):
        fid, px, n, idx, blob, blen, hot, pad = struct.unpack_from('<BBHIIIHH', d, fo + i * 20)
        face, want = FONTS[fid]
        assert want == px and n == nc, 'font %d: pack says px %d n %d' % (fid, px, n)
        f = ImageFont.truetype(os.path.join(CN, 'fonts', 'dream-han-sans-cn-%s-subset.ttf' % face), px)
        nd_bb = f.getbbox('\ufffd')
        nd_bytes = None
        if nd_bb:
            nd_im = Image.new('L', (nd_bb[2] - nd_bb[0], nd_bb[3] - nd_bb[1]), 0)
            ImageDraw.Draw(nd_im).text((-nd_bb[0], -nd_bb[1]), '\ufffd', font=f, fill=255)
            nd_bytes = nd_im.tobytes()
        wb = (px + 7) // 8
        glyphs = []; max_h = px
        for gi, c in enumerate(chars):
            bb = f.getbbox(c)
            is_ttf = False
            if bb and bb[2] - bb[0] == px and bb[3] - bb[1] > 0:
                w, h = bb[2] - bb[0], bb[3] - bb[1]
                im = Image.new('L', (w, h), 0)
                ImageDraw.Draw(im).text((-bb[0], -bb[1]), c, font=f, fill=255)
                raw = im.tobytes()
                if nd_bytes is None or raw != nd_bytes:
                    is_ttf = True
                    src = raw
                    by = bb[1]
            if not is_ttf:
                off4, ln_rle, by_val, h_val = struct.unpack_from('<IHBB', d, idx + 8 * gi)
                if ln_rle == 0 or h_val == 0:
                    sys.exit('font %d: missing glyph %s (U+%04X) in both subset TTF and %s' % (fid, c, ord(c), a.src))
                vals = decode_rle(d[blob + off4 * 4 : blob + off4 * 4 + ln_rle], px, h_val)
                if len(vals) != px * h_val:
                    sys.exit('font %d: bad RLE length for %s' % (fid, c))
                src = bytes(v * 17 for v in vals)
                by = by_val
                h = h_val
                fallback_chars.add(c)
            bit = bytearray(wb * h)
            for row in range(h):
                base = row * px; out = row * wb
                for x in range(px):
                    if src[base + x] >= a.th:
                        bit[out + (x >> 3)] |= 0x80 >> (x & 7)
            ln = wb * h
            if ln <= 0 or h <= 0 or h >= 128 or (ord(c) != 0x3000 and not any(bit)):
                sys.exit('font %d: empty/invalid glyph %s (U+%04X, ln=%d, h=%d)' % (fid, c, ord(c), ln, h))
            if h > max_h:
                max_h = h
            glyphs.append((c, ln, by, h, bytes(bit)))
        stride = (8 + wb * max_h + 3) & ~3                  # fixed for the whole face: the reader does base + gi*stride
        store = bytearray()
        for (c, ln, by, h, bit) in glyphs:
            if ln > 1023 or 8 + ln > stride:
                sys.exit('font %d: glyph %s is %d B, does not fit stride %d' % (fid, c, ln, stride))
            cell = struct.pack('<HBB', ln, by, h | 0x80) + b'\0' * 4 + bit
            store += cell + b'\0' * (stride - len(cell))
        stats.append((fid, px, n, stride, len(store)))
        recs += struct.pack('<BBHIIIHH', fid, px, n, pos, pos, len(store), hot, stride)
        pos += len(store); body += store

    out = bytearray(head) + bytes(recs) + bytes(body)
    hdr = bytearray(d[:40])
    struct.pack_into('<H', hdr, 4, 3)                     # version 3
    struct.pack_into('<I', hdr, 32, 40 + len(out))        # total size
    struct.pack_into('<I', hdr, 36, zlib.crc32(bytes(hdr[:36]) + bytes(out)) & 0xffffffff)
    open(a.dst, 'wb').write(bytes(hdr) + bytes(out))
    if fallback_chars:
        print('  RLE fallback glyphs decoded from %s: %d (%s)' % (
            os.path.basename(a.src), len(fallback_chars), ''.join(sorted(fallback_chars))))
    print('wrote %s: %d bytes (reference %d), threshold %d' % (a.dst, 40 + len(out), len(d), a.th))
    print('  font  px    n  stride     bytes   glyphs in 12032 / 11008 B')
    for (fid, px, n, stride, sz) in stats:
        print('  %4d %3d %5d %7d %7d   %5d %5d' % (fid, px, n, stride, sz, 12032 // stride, 11008 // stride))


if __name__ == '__main__':
    main()
