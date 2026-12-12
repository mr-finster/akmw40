#!/usr/bin/env python3

import argparse, os, subprocess, sys, concurrent.futures as cf
from PIL import Image, ImageDraw
R = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
ap = argparse.ArgumentParser()
ap.add_argument('movie'); ap.add_argument('args'); ap.add_argument('out')
ap.add_argument('--every', type=int, default=600); ap.add_argument('--art'); ap.add_argument('--jobs', type=int, default=3)
ap.add_argument('--from', dest='f0', type=int, default=0); ap.add_argument('--to', type=int, default=0)
ap.add_argument('--frames', default='')
o = ap.parse_args()
n = o.to or (os.path.getsize(o.movie) if o.movie != '-' else 0)
frames = [int(x) for x in o.frames.split(',')] if o.frames else list(range(max(o.f0, o.every // 2), n, o.every))
os.makedirs(o.out + '/pics', exist_ok=True)
args = open(o.args).read().split()
def run(chunk):
    cmd = [R + '/build/bin/akrun', '--rom', R + '/build/disasm/rev1.sms'] + (['--movie', o.movie] if o.movie != '-' else []) + args + ['--frames', str(chunk[-1] + 1), '--gl', '--aspect', '3.5556',
           '--size', '688x192', '--shot', ','.join(map(str, chunk)), '--out', o.out + '/pics']
    if o.art: cmd += ['--art', o.art, '--fx', 'shadows']
    subprocess.run(cmd, capture_output=True, cwd=R, env=dict(os.environ, AK_NO_HUD='1') if os.environ.get('NOHUD') else None)
k = max(1, (len(frames) + o.jobs - 1) // o.jobs)
with cf.ThreadPoolExecutor(o.jobs) as ex: list(ex.map(run, [frames[i:i + k] for i in range(0, len(frames), k)]))
per = 12
for s in range(0, len(frames), per):
    part = frames[s:s + per]
    sheet = Image.new('RGB', (2 * 692, 6 * 204), (40, 40, 40))
    d = ImageDraw.Draw(sheet)
    for i, f in enumerate(part):
        p = f'{o.out}/pics/gl_{f:05d}.png'
        x, y = (i % 2) * 692 + 2, (i // 2) * 204 + 10
        if os.path.exists(p): sheet.paste(Image.open(p).convert('RGB').resize((688, 192), Image.NEAREST), (x, y))
        d.text((x + 2, y - 10), str(f), fill=(255, 255, 0))
    sheet.save(f'{o.out}/sheet_{part[0]:06d}.png')
for f in frames:
    try: os.remove(f'{o.out}/pics/gl_{f:05d}.png'); os.remove(f'{o.out}/pics/shot_{f:05d}.png')
    except OSError: pass
print(len(frames), 'pictures,', (len(frames) + per - 1) // per, 'sheets in', o.out)
