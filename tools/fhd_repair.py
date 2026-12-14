#!/usr/bin/env python3
"""fhd_repair.py IN.MP4 OUT.MP4 -- PC repair of a hidden-FHD (LPCM "pro") clip from the GX80, the layout the camera
expects (NOVA b33 does the same in camera).

The camera's muxer writes, in the audio track's sample table, N stray bytes after a 'free' box declared 11 bytes; the
box sizes AND the absolute offsets in the PANA box both describe the file without those bytes. Repair: move the audio
tables + udta back by N and grow the top-level 'free' box after moov by N (mdat and chunk offsets unchanged).
Also accepts a clip already 'repaired' by NOVA b32 (sizes +N, PANA offsets left wrong): the six sizes are put back
first. Prints what it did; refuses anything else."""
import struct, sys
src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
def box(o): return struct.unpack('>I4s', d[o:o + 8])
def pr(t): return all(32 <= c < 127 for c in t)
ft, _ = box(0); moov = ft; msz, t = box(moov); assert t == b'moov'
def find_audio():
    tr = moov + 8
    while tr + 8 <= moov + msz:
        tsz, t = box(tr)
        if t == b'trak':
            lv = []; p = tr + 8; e = tr + tsz
            for nm in (b'mdia', b'minf', b'stbl'):
                while p + 8 <= e:
                    bs, t2 = box(p)
                    if t2 == nm: lv.append((p, bs)); e = p + bs; p += 8; break
                    p += bs
            if len(lv) == 3 and d.find(b'twos', lv[2][0], lv[2][0] + lv[2][1]) > 0: return tr, tsz, lv
        tr += tsz
    sys.exit('no LPCM (twos) audio track')
tr, tsz, lv = find_audio(); stbl, ssz = lv[2]
fr = d.find(b'free', stbl, stbl + ssz) - 4; fsz, _ = box(fr)
nxt = d.find(b'stts', fr + 8, fr + 200) - 4
N = nxt - (fr + 11)
if N <= 0: sys.exit('no gap after the free box: not this defect (or already repaired)')
if fsz == 11 + N:                                   # b32 repair: put the six sizes back
    for o in (fr, stbl, lv[1][0], lv[0][0], tr, moov): s, t = box(o); d[o:o + 4] = struct.pack('>I', s - N)
    print('b32-repaired file: six sizes put back (-%#x)' % N)
    msz, _ = box(moov)
elif fsz != 11: sys.exit('free box size %d unexpected' % fsz)
M_end = moov + msz; top = M_end + N; tfz, tt = box(top)
if tt != b'free': sys.exit('no free box after moov at %#x' % top)
blk = bytes(d[fr + 11 + N:M_end + N]); d[fr + 11:fr + 11 + len(blk)] = blk
d[M_end:M_end + 8] = struct.pack('>I4s', tfz + N, b'free')
open(dst, 'wb').write(d)
p = d.find(b'PANA'); offs = [struct.unpack('>I', d[p + 0x40 + 4 * i:p + 0x44 + 4 * i])[0] for i in range(9)]
print('gap %#x removed; PANA offsets now ->' % N, [box(o)[1].decode('latin1') for o in offs])
