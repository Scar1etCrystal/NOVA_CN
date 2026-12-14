#!/usr/bin/env python3
"""Re-lay an existing NOVAZH*.BIN string pool from zh.txt without touching the glyph blobs.

The glyph formats differ between pack versions (v1 reference, v3 stride) and only the v1 writer
still exists, so instead of regenerating the pack we rebuild the string table + pool and shift
everything behind it, patching the absolute offsets in the header and the 7 font records.

usage: repool.py PACK ZH.TXT [-w OUT]
Without -w it only reports what would change.
"""
import argparse, os, struct, sys, zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__))))
from mkzh import fnv, parse_zh  # noqa: E402


def pad4(b):
    return b + b'\0' * ((-len(b)) % 4)


def build_pool(zh):
    tr = parse_zh(zh)
    ents = sorted((fnv(k.encode()), v.encode()) for k, v in tr.items())
    if len({e[0] for e in ents}) != len(ents):
        sys.exit('id collision')
    tab = bytearray(); pool = bytearray()
    for h, v in ents:
        tab += struct.pack('<IH', h, len(pool)); pool += v + b'\0'
    return bytes(tab), pad4(bytes(pool)), len(ents)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pack'); ap.add_argument('zh'); ap.add_argument('-w', '--write')
    a = ap.parse_args()

    d = bytearray(open(a.pack, 'rb').read())
    magic, ver, nf, pad, ncp, nstr, soff, poff, plen, cpoff, foff, flen, crc = \
        struct.unpack('<4sHBBHHIIIIIII', d[:40])
    assert magic == b'NZH1', magic
    assert flen == len(d), (flen, len(d))

    tab, pool, ns = build_pool(a.zh)
    if ns != nstr:
        sys.exit('string count changed: %d -> %d' % (nstr, ns))
    if bytes(d[soff:poff]) != tab[:len(tab)] and len(tab) == poff - soff:
        pass  # keys differ only if zh.txt keys were edited; lengths must still match
    delta = len(pool) - plen
    print('%s: ver %d, nstr %d, pool %d -> %d (delta %+d)' % (os.path.basename(a.pack), ver, nstr, plen, len(pool), delta))

    # font records live at foff, 20 B each; their idx_off/blob_off are absolute file offsets
    recs = []
    for i in range(nf):
        o = foff + 20 * i
        fid, px, n, ido, blo, blen, hot, p2 = struct.unpack('<BBHIIIHH', d[o:o + 20])
        recs.append([fid, px, n, ido + delta, blo + delta, blen, hot, p2])

    tail = bytes(d[cpoff:])
    body = bytearray(tail)
    # re-patch the font records inside the shifted body: their position inside the tail is unchanged,
    # only the absolute values they store move by delta
    for i, r in enumerate(recs):
        o = foff + 20 * i              # old absolute offset
        b = o - cpoff                  # same slot inside the tail
        body[b:b + 20] = struct.pack('<BBHIIIHH', *r)

    data = tab + pool + bytes(body)
    total = 40 + len(data)
    newfoff = foff + delta
    hdr = bytearray(b'NZH1' + struct.pack('<HBBHHIIIIIII', ver, nf, pad, ncp, nstr,
                                          soff, poff, len(pool), cpoff + delta, newfoff, total, 0))
    assert len(hdr) == 40
    if ver == 1:
        crc_new = zlib.crc32(bytes(hdr) + data) & 0xffffffff
    else:
        crc_new = zlib.crc32(bytes(hdr[:36]) + data) & 0xffffffff
    hdr[36:40] = struct.pack('<I', crc_new)
    out = bytes(hdr) + data
    print('   len %d -> %d, crc %08x -> %08x' % (len(d), len(out), crc, crc_new))
    if a.write:
        open(a.write, 'wb').write(out)
        print('   wrote', a.write)


if __name__ == '__main__':
    main()
