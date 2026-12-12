#!/usr/bin/env python3

import os
import shutil
import subprocess

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
BITS = {'U': 1, 'D': 2, 'L': 4, 'R': 8, '1': 16, '2': 32}
BASE = {'h': 'c0b6', 'v': 'c0c4', 'x': 'c30c', 'y': 'c30e'}


class Drv:
    def __init__(self, state, work, invincible=True, peeks=None, extra=()):
        os.makedirs(os.path.dirname(os.path.abspath(work)), exist_ok=True)
        self.work = os.path.abspath(work)
        self.cur = self.work + '_cur.state'
        shutil.copy(state, self.cur)
        self.movie = bytearray()
        self.n = 0
        self.last = None
        self.peeks = dict(BASE, **(peeks or {}))
        self.extra = (['--invincible'] if invincible else []) + list(extra)

    def run(self, pad, n):
        byte = sum(BITS[c] for c in pad)
        new, tr = self.work + '_new.state', self.work + '.trace'
        cmd = [ROOT + '/build/bin/akrun', '--rom', ROOT + '/build/disasm/rev1.sms', '--state', self.cur, '--frames', str(n),
               '--fast', '--trace', tr, '--save-state', new] + self.extra
        if pad:
            cmd += ['--press', f'0:{pad}:{n}']
        for a in self.peeks.values():
            cmd += ['--peek', a]
        subprocess.run(cmd, capture_output=True, cwd=ROOT, check=True)
        os.replace(new, self.cur)
        self.movie += bytes([byte]) * n
        self.n += n
        f = open(tr).read().strip().split('\n')[-1].split()
        self.last = dict(gs=int(f[1]), ast=int(f[2]))
        for i, name in enumerate(self.peeks):
            self.last[name] = int(f[7 + i])
        return self.last

    def snap(self):
        shutil.copy(self.cur, self.cur + '.snap')
        return (len(self.movie), self.n, dict(self.last) if self.last else None)

    def back(self, k):
        shutil.copy(self.cur + '.snap', self.cur)
        del self.movie[k[0]:]
        self.n, self.last = k[1], k[2]

    def save(self, path):
        shutil.copy(self.cur, path + '.state')
        open(path + '.movie', 'wb').write(self.movie)
