#!/usr/bin/env python3
"""mk13env.py MOD_DIR G13_DIR [--shift] -- a mirror project root in which every test script of the v1.3 NOVA tree runs
unchanged against firmware v1.3.

The test scripts find the project root by walking up to the directory holding 'decrypted_v12/' and read
decrypted_v12/, decrypted_v12loader/, dumps/ and tmp/ from it. G13_DIR is such a root, with v1.3 contents:
  G13/decrypted_v12/*        -> symlinks to decrypted_v13/* (same file names)
  G13/decrypted_v12loader/program.plaintext.bin = v1.3 program + the loader block 0x3f000..0x3f120 (mkemu13.py)
  G13/decrypted_v13          -> decrypted_v13
  G13/dumps/                 the four RAM dumps the emulator loads, adjusted for v1.3 (mkemu13.py, hybrid by default:
                             .data words never written at run time take their v1.3 initial value from the v1.3 image);
                             everything else (shots/ ...) symlinked
  G13/tmp/                   symlinks to tmp/*, except: eveMENU/ (menu_model.json with every firmware address relocated
                             through fwreloc, refusing unverified ones), and fresh output directories slim2/, night4/natm/scratch
  G13/mod/                   the v1.3 tree (MOD_DIR/out/v13/tree, i.e. FW=13 ./build.sh output, with its out/ builds) plus
                             the data assets from MOD_DIR/out (NOVALUTS.BIN, NOVALANG.BIN, THEME*.BIN, *.GXL)
Run the v1.3 suite as  cd G13/mod && ../../.venv/... emu.py ...   (any path that resolves inside G13)."""
import os, sys, shutil, json, re, subprocess
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from fwreloc import Reloc
ROOT = os.path.abspath(os.environ.get('GX80_ROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))); PY = ROOT + '/.venv/bin/python' if os.path.exists(ROOT + '/.venv/bin/python') else sys.executable   # ROOT: firmware workspace (bring your own, see developer/DEVELOPERS.md)
mod, g = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]); shift = '--shift' in sys.argv
tree = mod + '/out/v13/tree'
if not os.path.isdir(tree + '/out/test'): sys.exit('no v1.3 build: run FW=13 ./build.sh first')
os.makedirs(g, exist_ok=True)
def link(src, dst):
    if os.path.lexists(dst): os.remove(dst) if not os.path.isdir(dst) or os.path.islink(dst) else shutil.rmtree(dst)
    os.symlink(src, dst)
# images
d = g + '/decrypted_v12'; shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
for f in os.listdir(ROOT + '/decrypted_v13'): link(ROOT + '/decrypted_v13/' + f, d + '/' + f)
link(ROOT + '/decrypted_v13', g + '/decrypted_v13')
subprocess.check_call([PY, HERE + '/mkemu13.py', '-', g + '/work'] + (['--shift'] if shift else []))
d = g + '/decrypted_v12loader'; shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
link(g + '/work/img13/program.plaintext.bin', d + '/program.plaintext.bin')
# dumps
d = g + '/dumps'; shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
adj = set(os.listdir(g + '/work/dumps13'))
for f in os.listdir(ROOT + '/dumps'): link((g + '/work/dumps13/' if f in adj else ROOT + '/dumps/') + f, d + '/' + f)
# tmp
d = g + '/tmp'; shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
for f in os.listdir(ROOT + '/tmp'):
    if f in ('eveMENU', 'slim2', 'night4', 'port13'): continue
    link(ROOT + '/tmp/' + f, d + '/' + f)
os.makedirs(d + '/slim2'); os.makedirs(d + '/night4/natm/scratch')
for f in os.listdir(ROOT + '/tmp/night4'):
    if f != 'natm': link(ROOT + '/tmp/night4/' + f, d + '/night4/' + f)
for f in os.listdir(ROOT + '/tmp/night4/natm'):
    if f != 'scratch': link(ROOT + '/tmp/night4/natm/' + f, d + '/night4/natm/' + f)
os.makedirs(d + '/eveMENU')
R = Reloc(); stats = {'relocated': 0, 'same': 0, 'refused': []}
def reloc_str(m):
    s = m.group(0); v = int(s, 16)
    reg = R.region(v)
    if reg in (None, 'nova_own', 'mmio') or len(s) < 7: return s
    r = R.reloc(v)
    if r['conf'] != 'high': stats['refused'].append(s); return s
    if r['new'] == v: stats['same'] += 1; return s
    stats['relocated'] += 1; return f'0x{r["new"]:0{len(s) - 2}x}'
for f in os.listdir(ROOT + '/tmp/eveMENU'):
    src = ROOT + '/tmp/eveMENU/' + f
    if f.endswith('.json'):
        t = open(src).read(); t = re.sub(r'(?<=")0x[0-9a-fA-F]{5,8}(?=")', reloc_str, t); open(d + '/eveMENU/' + f, 'w').write(t)
    else: link(src, d + '/eveMENU/' + f)
print(f"tmp/eveMENU/*.json: {stats['relocated']} firmware addresses relocated, {stats['same']} unchanged, {len(stats['refused'])} refused {stats['refused'][:10]}")
if stats['refused']: sys.exit('refused addresses in the menu model: resolve them first')
# the v1.3 tree
m = g + '/mod'; shutil.rmtree(m, ignore_errors=True)
shutil.copytree(tree, m, symlinks=True)
for f in os.listdir(mod + '/out'):
    if re.fullmatch(r'(NOVALUTS|NOVALANG|THEME\w*)\.BIN|\w+\.GXL', f): shutil.copy(mod + '/out/' + f, m + '/out/' + f)
for sub in ('lang',):
    if os.path.isdir(mod + '/' + sub) and not os.path.exists(m + '/' + sub): shutil.copytree(mod + '/' + sub, m + '/' + sub)
print('G13 ready:', g)
