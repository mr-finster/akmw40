#!/usr/bin/env python3

import argparse, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
P = ['C30C', 'C30E', 'C31A', 'C301', 'C0C9', 'C0B6', 'C0C4', 'C08D', 'C01F']
X, Y, ST, FL, SCR, HS, VS, CUR, GS = range(7, 16)

def run(a, args, n, out, peeks=()):
    c = [a.akrun, '--rom', a.rom, '--frames', str(n), '--trace', out]
    for p in P + list(peeks): c += ['--peek', p]
    r = subprocess.run(c + args, capture_output=True, text=True, timeout=110)
    return [l.split() for l in open(out)], r.stderr

def tiles(a, st, tag):
    pk = [f'{0xc800 + i * 2 + 1:x}' for i in range(32 * 28)]
    t, _ = run(a, ['--state', st], 2, tag + '.map', pk)
    v = [int(x) for x in t[-1][7 + len(P):7 + len(P) + 896]]
    up = int(t[-1][-1][1:]) // 8
    at = lambda r, c: v[(r + up) % 28 * 32 + c]
    return [[at(r, c) >> 5 in (4, 5) for c in range(32)] for r in range(24)], [(r + up) % 28 * 32 + c for r in range(24) for c in range(32) if at(r, c) >> 5 > 5]

def ways(s):
    w = []
    free = lambda x, y: all(not s[r][c] for r in range(max(0, y // 8), min(24, (y + 23) // 8 + 1)) for c in range(x // 8, min(32, (x + 15) // 8 + 1)))
    for side, x in (('L', 16), ('R', 224)):
        edge = 0 if side == 'L' else 31
        for f in range(3, 24):
            if s[f][edge] and not any(s[r][edge] for r in range(f - 3, f)) and free(x, f * 8 - 24): w.append((side, x, f * 8 - 24))
    for side, y, ok in (('U', 8, lambda x: free(x, 0)), ('D', 128, lambda x: free(x, 168) and free(x, 148) and free(x, 128))):
        xs = [x for x in range(16, 232, 8) if ok(x)]
        w += [(side, x, y) for x in xs if x - 8 not in xs or x + 8 not in xs or x % 32 == 0]
    return w

FLAMES = [f'{0xc300 + 32 * e + o:x}' for e in range(6, 30) for o in (0, 9, 0xa, 0x19, 0x1a)]

def flames(row):
    v = [int(x) for x in row[7 + len(P):7 + len(P) + len(FLAMES)]]
    f = [v[i:i + 5] for i in range(0, len(v), 5) if v[i] == 0x3d]
    return sum(not (q[1] | q[2]) for q in f), sum(bool(q[3] | q[4]) for q in f)

def flame_check(a, sg, D, rooms):
    lost = came = ways_out = 0
    for r, st in sorted(rooms.items()):
        t, _ = run(a, ['--state', st, '--invincible'], 12, f'{D}/fl.tr', FLAMES)
        on, off = flames(t[-1])
        if off:
            lost += off
            print(f'{sg}: room {r[0]},{r[1]}: {off} circling flames a screen off')
        if not on: continue
        s, br = tiles(a, st, f'{D}/fl')
        for side in 'LRUD':
            w = next((q for q in ways(s) if q[0] == side and not (r[1] == 0 and side == 'U')), None)
            if w is None: continue
            left = []
            for clear in (False, True):
                go = ['--state', st, '--invincible', '--poke', f'1:C30C:{w[1]:02x}:2', '--poke', f'1:C30E:{w[2]:02x}:2']
                for c in br: go += ['--poke', f'1:{0xc801 + 2 * c:x}:00:1']
                if clear: go += sum([['--poke', f'1:{0xc300 + 32 * e + b:x}:00:1'] for e in range(6, 16) for b in range(32)], [])
                if side in 'LR': go += ['--poke', '1:C31A:01:1', '--press', f'1:{side}:14']
                elif side == 'U': go += ['--poke', '1:C31A:03:2', '--poke', '1:C30F:00:1', '--poke', '2:C312:fc:3', '--poke', '2:C311:00:3', '--poke', '1:C314:00:8']
                else: go += ['--poke', '1:C31A:01:1', '--poke', '1:C30F:00:1']
                t, _ = run(a, go + ['--fast'], 130, f'{D}/fl.tr', FLAMES)
                b = next((k for k in range(1, len(t)) if int(t[k][SCR]) & 15), None)
                e = None if b is None else next((k for k in range(b, len(t)) if not int(t[k][SCR]) & 15), None)
                left.append(None if e is None else flames(t[min(e + 5, len(t) - 1)])[0])
            if None in left: continue
            ways_out += 1
            if left[0] > left[1]:
                came += 1
                print(f'{sg}: out of room {r[0]},{r[1]} by {side}: {left[0] - left[1]} circling flames come along')
    print(f'{sg}: {ways_out} ways out of rooms with flames, {came} with one coming along; {lost} flames never seen', flush=True)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('stages', nargs='+')
    ap.add_argument('--out', required=True)
    ap.add_argument('--akrun', default=ROOT + '/build/bin/akrun')
    ap.add_argument('--rom', default=ROOT + '/build/disasm/rev1.sms')
    ap.add_argument('--after', type=int, default=40)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    total = 0
    for sg in a.stages:
        seed, length, stage = sg.split(':')
        D = f'{a.out}/{seed}_{length}_{stage}'
        os.makedirs(D, exist_ok=True)
        pre = ['--miracle', seed, '--run-length', length, '--miracle-from', str(int(stage) - 1)]
        for k in range(300, 700, 46): pre += ['--press', f'{k}:1:6']
        t, _ = run(a, pre + ['--save-at', f'830:{D}/start.state'], 840, D + '/start.tr')
        r0 = tuple(int(t[829][i]) for i in (VS, HS))
        rooms, todo, n, bad = {r0: D + '/start.state'}, [r0], 0, []
        def one(j, keep=None, dodge=None):
            room, st, (side, x, y), br = j
            tag = f'{D}/{room[0]}_{room[1]}_{side}{x}_{y}' + ('_keep' if keep else '') + ('_' + dodge[0] if dodge else '')
            go = ['--state', st, '--poke', f'1:C30C:{x:02x}:2', '--poke', f'1:C30E:{y:02x}:2', '--poke', '1:C301:00:2']
            if keep: go += ['--save-at', f'{keep[1]}:{keep[0]}']
            for c in br: go += ['--poke', f'1:{0xc801 + 2 * c:x}:00:1']
            for e in range(6, 16):
                for b in range(32): go += ['--poke', f'1:{0xc300 + 32 * e + b:x}:00:{2 if b == 0 else 1}']
            go += ['--invincible'] if keep and keep[2] else ['--poke', '1:C054:00:2']
            if side in 'LR': go += ['--poke', '1:C31A:01:1', '--press', f'1:{side}:14']
            elif side == 'U': go += ['--poke', '1:C31A:03:2', '--poke', '1:C30F:00:1', '--poke', '2:C312:fc:3', '--poke', '2:C311:00:3', '--poke', '1:C314:00:8']
            else: go += ['--poke', '1:C31A:01:1', '--poke', '1:C30F:00:1']
            if dodge: go += ['--press', f'{dodge[1]}:{dodge[0]}:{a.after + 5}']
            t, _ = run(a, go + ['--fast'], keep[1] + 3 if keep else a.after + 115, tag + '.tr')
            t = t[1:]
            s = next((k for k, r in enumerate(t) if int(r[SCR]) & 15), None)
            if s is None: return j, None, None, None, None
            e = next((k for k in range(s, len(t) - 1) if not int(t[k][SCR]) & 15), len(t) - 2)
            d = next((k for k in range(e, len(t)) if int(t[k][FL]) & 0x80 or int(t[k][ST]) == 15), None)
            return j, tuple(int(t[e + 1][i]) for i in (VS, HS)), None if d is None else d - e, (int(t[e][X]), int(t[e][Y])), e + 1
        with ThreadPoolExecutor(a.jobs) as ex:
            while todo:
                jobs = []
                for r in todo:
                    s, br = tiles(a, rooms[r], f'{D}/{r[0]}_{r[1]}')
                    jobs += [(r, rooms[r], w, br) for w in ways(s) if not (r[1] == 0 and w[0] == 'U')]
                todo, new, hit = [], {}, []
                for j, to, d, at, st in ex.map(one, jobs):
                    if to is None:
                        if a.v: print('   no change of room', j[0], j[2])
                        continue
                    n += 1
                    if to not in rooms and (to not in new or (new[to][2] is not None and d is None)): new[to] = (j, st, d)
                    if d is not None and d <= a.after: hit.append((to, j, at, d, st))
                    if a.v: print('  ', j[0], j[2], '->', to, 'at', at, 'dies after', d)
                for (to, j, at, d, st), dl, dr in zip(hit, ex.map(lambda h: one(h[1], None, ('L', h[4] + 1))[2], hit), ex.map(lambda h: one(h[1], None, ('R', h[4] + 1))[2], hit)):
                    bad.append((to, j[0], j[2], at, d, any(q is None or q > a.after for q in (dl, dr))))
                for to, (j, st, d) in new.items():
                    rooms[to] = f'{D}/room_{to[0]}_{to[1]}.state'
                    todo.append(to)
                list(ex.map(lambda q: one(q[1][0], (rooms[q[0]], q[1][1] + 2, q[1][2] is not None and q[1][2] < 5)), new.items()))
        groups = {}
        for to, fr, w, at, d, ok in bad: groups.setdefault((to, fr, w[0], w[2] if w[0] in 'LR' else 0), []).append((w[1], at, d, ok))
        for (to, fr, side, y), g in sorted(groups.items()):
            print(f'{sg}: into room {to[0]},{to[1]} from {fr[0]},{fr[1]} by {side}' + (f' at y {y}' if side in 'LR' else f' at x {" ".join(str(q[0]) for q in g)}') +
                  f': {min(q[2] for q in g)}-{max(q[2] for q in g)} frames after the screen stops' + (', lives if he moves' if all(q[3] for q in g) else ', NO WAY OUT'))
        print(f'{sg}: rooms', ' '.join(f'{r[0]},{r[1]}' for r in sorted(rooms)))
        print(f'{sg}: {len(rooms)} rooms, {n} ways in, {len(bad)} deadly ({len(groups)} openings), {sum(not q[5] for q in bad)} with no way out', flush=True)
        flame_check(a, sg, D, rooms)
        total += len(bad)
    print(f'{total} deadly in all')

main()
