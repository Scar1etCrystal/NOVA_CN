#!/usr/bin/env python3
"""fix_pstyle_v12.py -- 把 src/ 里 b139 误写成 v1.3 值的 pstyle 地址改回 v1.2 值。

背景：b139 修复「胶片架子全黑白」时，把 pstyle 的地址（描述符表/族表/rom_desc 45 行）
直接写成了 v1.3 运行时真值。但 mkv13.py 的约定是「src/ = v1.2 树，地址是 v1.2 值」，
于是重建 tree 时把这些 v1.3 真值又 +0x100 重写了一遍 → 曲线数据区再次错位 0x100 →
取景全黑白（b138 复发，见 b147d/b148 真机）。

本脚本读取 mkv13.py 生成的 V13_REWRITE.tsv（其中 old=src 当前值=v1.3 值，
new=被错误 +0x100 的值），把 src/ 里这些 old 值 -0x100 改回 v1.2 值。
这样 mkv13.py 下次会按 shift-map 正确 +0x100 还原成 v1.3 值。
"""
import re, sys, os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
REWRITE = os.path.join(ROOT, 'out', 'v13', 'tree', 'V13_REWRITE.tsv')
TARGETS = {'src/feat.h', 'src/pstyle.h', 'src/pstyle.c'}

def fmt(old, v):
    m = re.fullmatch(r'(0[xX])([0-9a-fA-F]+)([uUlL]*)', old)
    pre, dig, suf = m.groups(); w = len(dig)
    s = f'{v:0{w}x}'
    if dig.isupper(): s = s.upper()
    return pre + s + suf

def main():
    records = []
    for line in open(REWRITE):
        line = line.rstrip('\n')
        if line.startswith('file') or not line.strip(): continue
        f = line.split('\t')
        if len(f) < 4: continue
        if f[0] in TARGETS:
            records.append((f[0], f[2], f[3]))  # file, old, new
    # 去重，保留每个 file 的 old 集合
    byfile = {}
    for file, old, new in records:
        byfile.setdefault(file, set()).add(old)
    total = 0
    for file, olds in byfile.items():
        p = os.path.join(ROOT, file)
        t = open(p, encoding='utf-8').read()
        for old in sorted(olds, key=lambda s: -len(s)):
            m = re.fullmatch(r'0[xX]([0-9a-fA-F]+)[uUlL]*', old)
            if not m:
                print(f'ERROR 无法解析 {old}'); continue
            v12 = int(m.group(1), 16) - 0x100
            nt = fmt(old, v12)
            c = t.count(old)
            if c == 0:
                print(f'WARN {file}: {old} 未找到（可能已改）'); continue
            t = t.replace(old, nt)
            total += c
        open(p, 'w', encoding='utf-8').write(t)
        print(f'{file}: 替换 {len(olds)} 个不同地址')
    print(f'共替换 {total} 处（应为 88：feat.h 2 + pstyle.h 2 + pstyle.c 84）')

if __name__ == '__main__':
    main()
