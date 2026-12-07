import sys, os, subprocess, shutil, glob, re
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.abspath(sys.argv[1])
CFGS = (sys.argv[2] if len(sys.argv) > 2 else 'R169,R43').split(',')
ONLY = sys.argv[3:]
AK = [ROOT + '/build/bin/akrun', '--rom', ROOT + '/build/disasm/rev1.sms']
PACK = ROOT + '/build/pack/alexkidd16.pack'
E2 = ROOT + '/build/route16/e2'
GO = os.path.join(OUT, 'gameover.state')
TITLE = ['--title-press', '200', '--front-menu', '0']
SCEN = [
    ('classic', 700, '390-470,600-640', TITLE + ['--pick', '400:0'], {}),
    ('miracle', 700, '390-470,595-640', ['--title-press', '200', '--front-menu', '1', '--pick', '400:1:777'], {}),
    ('arena', 600, '390-560', ['--title-press', '200', '--front-menu', '2', '--pick', '400:2:5'], {}),
    ('idle', 2150, '40-140,540-600,1580-1680,2070-2140', [], {}),
    ('demo', 1260, '990-1060,1140-1240', ['--title-press', '800', '--front-menu', '0', '--pick', '1000:0'], {}),
    ('pause', 1100, '790-830,1010-1050', TITLE + ['--pick', '400:0', '--press', '800:P:1', '--press', '1000:P:1'], {}),
    ('reset', 1100, '890-1000', TITLE + ['--pick', '400:0', '--reset-at', '900'], {}),
    ('modes', 910, '290-900', TITLE + ['--pick', '2000:0'],
     {'AK_FRONT_SEQ': '300:1,360:2,420:3,480:4,540:0,600:4,660:3,720:2,780:1,840:0'}),
    ('toggle', 1060, '296-330,396-430,496-530,608-640,796-830,1016-1050',
     TITLE + ['--pick', '400:0', '--press', '1000:P:1'] + sum((['--art-toggle', str(f)] for f in (300, 400, 500, 612, 800, 1020)), []), {}),
    ('gameover', 1000, '220-300,590-700,760-830', ['--state', GO, '--press', '600:D:1', '--press', '620:1:1'], {}),
    ('continue', 1000, '220-300,590-640,770-830', ['--state', GO, '--press', '600:1:1'], {}),
    ('ending', 3210, '1-3200', ['--state', E2 + '/ending.state'], {}),
    ('endtitle', 9600, '3030-3080,8990-9100,9470-9520', ['--state', E2 + '/ending.state', '--press', '9000:1:5'], {}),
    ('arenanext', 6430, '5380-5700,6330-6420', ['--arena', '5'], {'AK_ARENA_TARGET': '1'}),
    ('arenaend', 2490, '1985-2060,2310-2480', ['--arena', '5', '--arena-who', 'HCCC', '--press', '2300:D:1', '--press', '2320:1:1'], {'AK_ARENA_TARGET': '1'}),
    ('arenaagain', 2430, '2310-2420', ['--arena', '5', '--arena-who', 'HCCC', '--press', '2320:1:1'], {'AK_ARENA_TARGET': '1'}),
]


def load(D, f): return np.array(Image.open('%s/gl_%05d.png' % (D, f)).convert('RGB')).astype(int)
def diff(p, q): return (np.abs(p - q).max(axis=2) > 48).mean() * 100
def stats(x):
    q = x[::2, ::2].reshape(-1, 3); u, n = np.unique(q, axis=0, return_counts=True); k = n.argmax()
    return (x @ [0.299, 0.587, 0.114]).mean(), n[k] / len(q), float(u[k] @ [0.299, 0.587, 0.114])


def check(D, name):
    fs = sorted(int(re.search(r'gl_(\d+)\.png$', p).group(1)) for p in glob.glob(D + '/gl_*.png'))
    runs = []
    for f in fs:
        if runs and f == runs[-1][-1] + 1: runs[-1].append(f)
        else: runs.append([f])
    H = os.path.join(OUT, 'hits_' + name)
    hits = 0
    for r in runs:
        ims = [load(D, f) for f in r]; st = [stats(x) for x in ims]; L = [s[0] for s in st]
        last = -99
        for k in range(1, len(r) - 1):
            why = []
            if diff(ims[k-1], ims[k]) > 3 and diff(ims[k], ims[k+1]) > 3 and diff(ims[k-1], ims[k+1]) < diff(ims[k-1], ims[k]) / 3: why.append('UNLIKE')
            if st[k][1] > max(st[k-1][1], st[k+1][1]) + 0.25: why.append('FLAT')
            for n in (1, 2, 3):
                if k + n < len(r) and min(L[k:k+n]) > max(L[k-1], L[k+n]) + 30: why.append('BRIGHT%d' % n); break
            if st[k][1] > 0.5 and st[k][2] > 160 and not (st[k-1][1] > 0.5 and abs(st[k-1][2] - st[k][2]) < 20): why.append('BRIGHTFLAT')
            if not why: continue
            hits += 1
            print('%s frame %d: %s (luma %s)' % (name, r[k], ','.join(why), ' '.join('%.0f' % L[j] for j in range(max(0, k-2), min(len(r), k+4)))), flush=True)
            if r[k] - last > 6:
                os.makedirs(H, exist_ok=True)
                js = list(range(max(0, k-2), min(len(r), k+4))); h, w = ims[0].shape[:2]
                im = Image.new('RGB', (w * len(js), h))
                for i, j in enumerate(js): im.paste(Image.fromarray(ims[j].astype('uint8')), (i * w, 0))
                im.save('%s/strip_%d.png' % (H, r[k]))
            last = r[k]
    return hits


os.makedirs(OUT, exist_ok=True)
if not os.path.exists(GO):
    subprocess.run(AK + ['--movie', E2 + '/play.movie'] + open(E2 + '/play.args').read().split() +
                   ['--frames', '177301', '--fast', '--poke', '177000:c025:01', '--save-at', '177300:' + GO],
                   cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
total = 0
for name, frames, shots, args, env in SCEN:
    if ONLY and name not in ONLY: continue
    for c in CFGS:
        D = os.path.join(OUT, 'pics'); shutil.rmtree(D, ignore_errors=True); os.makedirs(D)
        e = dict(os.environ); e.update(env); x = []
        if c[0] == 'R': x += ['--art', PACK]
        if c.endswith('43'): e['AK_43'] = '1'; x += ['--aspect', '1.3333', '--size', '240x180']
        else: x += ['--aspect', '1.7778', '--size', '320x180']
        rs = [list(map(int, s.split('-'))) if '-' in s else [int(s), int(s)] for s in shots.split(',')]
        pieces = []
        for a, b in rs:
            while b - a + 1 > 600: pieces.append((a, a + 599)); a += 597
            pieces.append((a, b))
        n = 0
        for a, b in pieces:
            shutil.rmtree(D, ignore_errors=True); os.makedirs(D)
            subprocess.run(AK + args + x + ['--frames', str(min(frames, b + 2)), '--gl', '--out', D, '--shot', '%d-%d' % (a, b)],
                           cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=e)
            n += check(D, name + '_' + c)
        shutil.rmtree(D, ignore_errors=True)
        print('%s %s: %d hits' % (name, c, n), flush=True)
        total += n
print('flashes: %d hits' % total)
