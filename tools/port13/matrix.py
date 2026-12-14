#!/usr/bin/env python3
"""matrix.py OUTDIR [job-filter...] -- run the verification matrix: every suite on v1.2 (the live tree, the control) and
on v1.3 (G13 mirror root from mk13env.py), side by side, same arguments / seeds.
At most MAXMINE of these processes at once, and never more than MAXALL emulator processes on the whole machine
(pgrep), all under nice -n 19. Per job: log file, PASS / FAIL counts, exit code, wall time -> OUTDIR/summary.tsv."""
import os, sys, subprocess, time, re, json
ROOT = os.path.abspath(os.environ.get('GX80_ROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))); PY = ROOT + '/.venv/bin/python' if os.path.exists(ROOT + '/.venv/bin/python') else sys.executable   # ROOT: firmware workspace (bring your own, see developer/DEVELOPERS.md)
OUT = os.path.abspath(sys.argv[1]); FILT = sys.argv[2:]; os.makedirs(OUT, exist_ok=True)
MAXMINE = int(os.environ.get('MAXMINE', '2')); MAXALL = int(os.environ.get('MAXALL', '4'))
TREE = {'v12': os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')), 'v13': ROOT + '/tmp/port13/G13/mod'}
SUITES = [   # name, cwd-relative script + args
    ('emu', ['emu.py', '{out}/emu_{v}']),
    ('emu_payload', ['emu.py', '{out}/emup_{v}', '--payload']),
    ('boot', ['test/boot/emu_boot.py']),
    ('boot_bin', ['test/boot/emu_boot.py', '--bin']),
    ('natcommit', ['test/natm/test_natcommit.py']),
    ('s9handover', ['test/natm/test_s9handover.py']),
    ('video', ['test/video/emu_video.py', '{out}/video_{v}']),
    ('hud', ['test/hud/emu_hud.py']),
    ('disp_160', ['test/disp/emu_disp.py', 'new', '300', '160']),
    ('disp_s1', ['test/disp/emu_disp.py', 'new', '300', '160', '1']),
    ('disp_s2', ['test/disp/emu_disp.py', 'new', '300', '160', '2']),
    ('disp_s3', ['test/disp/emu_disp.py', 'new', '300', '160', '3']),
    ('disp_long', ['test/disp/emu_disp.py', 'new', '1000', '400', '7']),
]
jobs = [(n, v, a) for n, a in SUITES for v in ('v12', 'v13') if not FILT or any(f in n for f in FILT)]
def machine_count():
    r = subprocess.run(['pgrep', '-f', r'python.* (emu\.py|test/\S+\.py)'], capture_output=True, text=True).stdout.split()
    return len(r)
running = {}; done = {}
summ = OUT + '/summary.tsv'
if os.path.exists(summ):
    for l in open(summ).read().splitlines()[1:]:
        f = l.split('\t'); done[(f[0], f[1])] = f
def start(n, v, a):
    args = [x.format(out=OUT, v=v) for x in a]
    log = open(f'{OUT}/{n}_{v}.log', 'w')
    env = dict(os.environ); env.pop('NOVA_OUT', None); env.pop('GX80_ROOT', None); env.pop('NOVA_PAYLOAD', None)
    p = subprocess.Popen(['nice', '-n', '19', PY, '-u'] + args, cwd=TREE[v], stdout=log, stderr=subprocess.STDOUT, env=env)
    running[(n, v)] = (p, time.time(), log); print(time.strftime('%H:%M:%S'), 'start', n, v, ' '.join(args), flush=True)
def finish(key):
    p, t0, log = running.pop(key); log.close()
    txt = open(log.name, errors='replace').read()
    np_ = len(re.findall(r'^PASS', txt, re.M)); nf = len(re.findall(r'^FAIL', txt, re.M))
    row = [key[0], key[1], str(np_), str(nf), str(p.returncode), f'{time.time() - t0:.0f}', txt.strip().splitlines()[-1][:200] if txt.strip() else '']
    done[key] = row
    with open(summ, 'w') as f:
        f.write('suite\tver\tpass\tfail\texit\tseconds\tlast line\n')
        for k in sorted(done): f.write('\t'.join(done[k]) + '\n')
    print(time.strftime('%H:%M:%S'), 'done ', key, 'PASS', np_, 'FAIL', nf, 'exit', p.returncode, flush=True)
queue = [j for j in jobs if (j[0], j[1]) not in done]
while queue or running:
    for k in [k for k, (p, _, _) in running.items() if p.poll() is not None]: finish(k)
    while queue and len(running) < MAXMINE and machine_count() < MAXALL:
        start(*queue.pop(0)); time.sleep(3)
    time.sleep(10)
print('matrix complete', flush=True)
