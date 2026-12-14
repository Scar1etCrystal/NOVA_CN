#!/usr/bin/env python3
"""cn/tools/subset_font.py -- cut the Dream Han Sans CN faces down to the characters NOVA-CN actually shows.

The full face is 11 MB; the Chinese UI uses about 600 hanzi plus full-width punctuation, so the subset kept in
cn/fonts/ is a few hundred KB. Run this again after cn/lang/zh.txt grows.

    python3 cn/tools/subset_font.py                 # both faces, from the system Dream Han Sans CN
    python3 cn/tools/subset_font.py --src DIR       # another directory holding DreamHanSansCN-W*.ttf

The two weights are the ones NOVA's type scale needs (see cn/tools/mkzh.py):
    W16  ~ Medium      F_SM F_MD F_ROW (Barlow Medium in the Latin fonts)
    W19  ~ SemiBold    F_XS F_MDB F_LG (Barlow SemiBold)

Dream Han Sans CN (梦源黑体) is a Source Han Sans derivative, SIL OFL 1.1 -- see cn/fonts/LICENSE.txt.
"""
import argparse, os, sys, glob
from fontTools import subset
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__)); CN = os.path.dirname(HERE)
FACES = [('W16', 'dream-han-sans-cn-w16-subset.ttf'), ('W19', 'dream-han-sans-cn-w19-subset.ttf')]
# CJK punctuation and symbols the translation uses, kept even when a future revision drops them
ALWAYS = '，。、；：？！“”‘’（）【】《》〈〉…—·％＋－×÷＝／　'


def chars_from_zh():
    out = set(ALWAYS)
    for line in open(os.path.join(CN, 'lang', 'zh.txt'), encoding='utf-8'):
        if line.startswith('= '):
            out |= {c for c in line[2:].rstrip('\n') if ord(c) >= 0x2e80}
    return out


def chars_from_extra():
    """Characters the firmware's own menu titles need -- see cn/lang/extra_chars.txt for why they are here."""
    path = os.path.join(CN, 'lang', 'extra_chars.txt')
    if not os.path.exists(path):
        return set()
    out = set()
    for line in open(path, encoding='utf-8'):
        if not line.startswith('#'):
            out |= {c for c in line if ord(c) >= 0x2e80}
    return out


def find_face(src, w):
    for pat in ('DreamHanSansCN-%s.ttf' % w, 'DreamHanSansCN-%s.otf' % w, '*%s*.ttf' % w, '*%s*.otf' % w):
        hits = sorted(glob.glob(os.path.join(src, pat)))
        if hits:
            return hits[0]
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--src', default=os.environ.get('DREAM_HAN_SANS_DIR', 'C:/Windows/Fonts'))
    ap.add_argument('--out', default=os.path.join(CN, 'fonts'))
    a = ap.parse_args()
    chars = chars_from_zh() | chars_from_extra()
    print('%d characters (hanzi + full-width punctuation)' % len(chars))
    os.makedirs(a.out, exist_ok=True)
    for w, name in FACES:
        src = find_face(a.src, w)
        if not src:
            sys.exit('%s not found in %s (set --src)' % (w, a.src))
        f = TTFont(src)
        have = set(f.getBestCmap())
        missing = sorted(c for c in chars if ord(c) not in have)
        if missing:
            print('  %s: %d characters not in the face: %s' % (w, len(missing), ''.join(missing[:20])))
        opt = subset.Options()
        opt.layout_features = []            # no GSUB/GPOS needed: one glyph per hanzi, no shaping
        opt.hinting = True              # keep the instructions: they matter at 13-27 px
        opt.desubroutinize = True
        opt.name_IDs = ['*']; opt.name_legacy = True
        # the Dream Han Sans faces carry a GDEF/VarStore from their variable origin that fontTools cannot decompile
        # once the outlines have been reduced; nothing here needs them (no shaping, no vertical layout)
        opt.drop_tables += ['GDEF', 'GSUB', 'GPOS', 'BASE', 'JSTF', 'MATH', 'vhea', 'vmtx', 'VORG', 'DSIG', 'kern']
        s = subset.Subsetter(options=opt)
        s.populate(text=''.join(sorted(chars)))
        s.subset(f)
        dst = os.path.join(a.out, name)
        f.save(dst)
        print('  %-40s %8.1f KB  ->  %-40s %6.1f KB' % (os.path.basename(src), os.path.getsize(src) / 1024,
                                                        name, os.path.getsize(dst) / 1024))


if __name__ == '__main__':
    main()
