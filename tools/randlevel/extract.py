#!/usr/bin/env python3

import os
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'build', 'randlevel')
AKRUN = os.path.join(ROOT, 'build', 'bin', 'akrun')
ROM = os.path.join(ROOT, 'build', 'disasm', 'rev1.sms')
DUMP = os.path.join(ROOT, 'build', 'pack', 'dump')
START = ['--press', '200:1:5', '--press', '400:1:5', '--press', '600:2:5']
LEVELS = [1, 2, 3, 5, 6, 7, 10, 11, 16]

SPRITES = {
    'alex_stand': ('pack:l1/f00420_spr.png', 87, 30, 28, 20),
    'alex_walk': ('pack:l1/f00660_spr.png', 87, 61, 28, 19),
    'alex_run': ('pack:l1/f00680_spr.png', 75, 101, 26, 20),
    'alex_jump': ('pack:l1/f01080_spr.png', 79, 224, 28, 19),
    'alex_punch': ('pack:l1/f00960_spr.png', 68, 224, 27, 27),
    'alex_swim': ('pack:l17/f00680_spr.png', 135, 68, 20, 26),
    'alex_swim_punch': ('pack:l17/f00780_spr.png', 125, 173, 20, 35),
    'alex_peticopter': ('pack:l5/f00420_spr.png', 95, 30, 36, 28),
    'alex_boat': ('pack:l9/f00420_spr.png', 143, 32, 26, 28),
    'alex_bike': ('rl:shots14/f23000_spr.png', 135, 65, 28, 28),
    'scorpion': ('pack:l10/f00840_spr.png', 81, 217, 18, 20),
    'ghost': ('pack:l14/f00940_spr.png', 47, 215, 20, 19),
    'frog': ('pack:l15/f01640_spr.png', 111, 237, 20, 19),
    'frog_jump': ('pack:l15/f01580_spr.png', 66, 237, 28, 19),
    'fish': ('pack:l17/f00780_spr.png', 174, 150, 18, 20),
    'monkey': ('pack:l12/f02000_spr.png', 128, 196, 35, 19),
    'pterodactyl': ('pack:l9/f00720_spr.png', 63, 206, 20, 28),
    'owl': ('pack:l7/f00880_spr.png', 64, 230, 20, 18),
    'riceball': ('pack:l14/f00900_spr.png', 146, 237, 17, 16),
    'chain_snake': ('pack:l3/f00860_spr.png', 123, 156, 40, 49),
    'flyer': ('pack:l5/f00800_spr.png', 162, 212, 20, 20),
    'red_bird': ('pack:l6/f00800_spr.png', 136, 201, 19, 20),
    'merman': ('pack:l9/f01700_spr.png', 114, 236, 36, 20),
    'flame': ('pack:l12/f01400_spr.png', 106, 221, 20, 18),
    'stone_head': ('rl:shots14/f23700_spr.png', 129, 180, 34, 20),
    'castle_icon': ('pack:l16/f00280_spr.png', 81, 150, 26, 35),
    'bat': ('pack:l8/f00820_spr.png', 65, 157, 12, 20),
    'monster_frog': ('pack:l15/f01680_spr.png', 69, 234, 28, 20),
}
SHOP_LEVELS = [2, 3, 7, 9, 15]


def run(args, log):
    with open(log, 'w') as f:
        subprocess.run([AKRUN, '--rom', ROM] + args, stdout=f, stderr=subprocess.STDOUT, check=False)


def maps():
    d = os.path.join(OUT, 'maps')
    os.makedirs(d, exist_ok=True)
    procs = []
    for n in LEVELS:
        png = os.path.join(d, 'l%d.png' % n)
        if os.path.exists(png + '.txt'):
            continue
        procs.append(subprocess.Popen([AKRUN, '--rom', ROM, '--level', str(n), '--frames', '800'] + START +
                                      ['--shot', '799', '--dump-map', png, '--out', d],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    for p in procs:
        p.wait()


def movie_scenes():
    movie = os.path.join(ROOT, 'build', 'play14', 'play.movie')
    if not os.path.exists(movie):
        print('extract: no build/play14/play.movie: the shop, Janken and bike pictures are skipped')
        return
    args = open(os.path.join(ROOT, 'build', 'play14', 'play.args')).read().split()
    d = os.path.join(OUT, 'shots14')
    os.makedirs(d, exist_ok=True)
    procs = []
    if not os.path.exists(os.path.join(d, 'f23700_bg.png')):
        procs.append(subprocess.Popen([AKRUN, '--rom', ROM, '--movie', movie] + args +
                                      ['--fast', '--frames', '27100', '--shot', '21300,23000,23700,24000,27000',
                                       '--dump-art', d, '--out', d], stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL))
    for L in SHOP_LEVELS:
        sd = os.path.join(OUT, 'shop%d' % L)
        if os.path.exists(os.path.join(sd, 'f21420_bg.png')):
            continue
        os.makedirs(sd, exist_ok=True)
        procs.append(subprocess.Popen([AKRUN, '--rom', ROM, '--movie', movie] + args +
                                      ['--poke', '21150:c023:%02x:150' % L, '--fast', '--frames', '21430',
                                       '--shot', '21300,21420', '--dump-art', sd, '--out', sd],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    for p in procs:
        p.wait()


def pause_map():
    d = os.path.join(OUT, 'pause')
    if os.path.exists(os.path.join(d, 'f00950_bg.png')):
        return
    os.makedirs(d, exist_ok=True)
    run(['--level', '6', '--invincible', '--frames', '960'] + START + ['--press', '800:P:1', '--shot', '950',
         '--dump-art', d, '--out', d], os.path.join(d, 'akrun.log'))


def sprites():
    d = os.path.join(OUT, 'sprites')
    os.makedirs(d, exist_ok=True)
    for name, (src, y, x, h, w) in SPRITES.items():
        base, rel = src.split(':')
        f = os.path.join(DUMP if base == 'pack' else OUT, rel)
        if not os.path.exists(f):
            print('extract: no %s (sh tools/pack/make16.sh build/pack makes build/pack/dump): %s skipped' % (f, name))
            continue
        a = np.array(Image.open(f).convert('RGBA'))[y:y + h, x:x + w]
        ys, xs = np.nonzero(a[..., 3])
        a = a[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
        Image.fromarray(a).save(os.path.join(d, name + '.png'))


def pack16():
    red = os.path.join(ROOT, 'build', 'pack', 'redraw')
    if not os.path.isdir(red):
        return
    votes = {}
    for sub in sorted(os.listdir(red)):
        for fn in sorted(os.listdir(os.path.join(red, sub))):
            if not fn.endswith('_bg.png'):
                continue
            o = os.path.join(DUMP, sub, fn)
            if not os.path.exists(o):
                continue
            a = np.array(Image.open(o).convert('RGB'))
            b = np.array(Image.open(os.path.join(red, sub, fn)).convert('RGB'))
            if a.shape != b.shape:
                continue
            for r in range(0, a.shape[0], 8):
                for c in range(0, a.shape[1], 8):
                    k = a[r:r + 8, c:c + 8].tobytes()
                    v = b[r:r + 8, c:c + 8].tobytes()
                    votes.setdefault(k, {}).setdefault(v, 0)
                    votes[k][v] += 1
    keys = list(votes)
    vals = [max(votes[k].items(), key=lambda kv: kv[1])[0] for k in keys]
    np.savez_compressed(os.path.join(OUT, 'pack16.npz'),
                        keys=np.frombuffer(b''.join(keys), np.uint8).reshape(-1, 8, 8, 3),
                        vals=np.frombuffer(b''.join(vals), np.uint8).reshape(-1, 8, 8, 3))
    print('extract: pack16: %d cells' % len(keys))


def main():
    if not (os.path.exists(AKRUN) and os.path.exists(ROM)):
        sys.exit('extract: build akrun first: make akrun AKRUN_EGL=1 ROM=disasm CXX=g++')
    os.makedirs(OUT, exist_ok=True)
    maps()
    movie_scenes()
    pause_map()
    sprites()
    pack16()
    print('extract: done:', OUT)


if __name__ == '__main__':
    main()
