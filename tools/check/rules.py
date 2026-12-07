#!/usr/bin/env python3

import glob, os, sys
from collections import Counter, defaultdict

FLY = {0x20, 0x36, 0x2d, 0x33, 0x4f, 0x23, 0x2e, 0x35, 0x30, 0x34, 0x31, 0x32, 0x3d, 0x40, 0x41, 0x42, 0x43}


def special_len(c, n):
    return 5 if c & 1 else 2 if c & 2 else 5 if c & 4 else 2 + n


def load(path):
    st = {'lists': []}
    for line in open(path):
        t = line.split()
        if t[0] == 'level':
            st.update(level=int(t[1]), kind=t[3], R=int(t[5]), C=int(t[7]))
        elif t[0] == 'words':
            st['words'] = [int(x, 16) for x in t[1:]]
        elif t[0] == 'map':
            st['b'] = [int(x) for x in t[1:]]
        elif t[0] == 'list':
            sr, sc = int(t[1]), int(t[2])
            raw = [int(x) for x in t[4:]]
            i = 0
            while i < len(raw) and raw[i] & 0x80:
                i += special_len(raw[i], raw[i + 1] if i + 1 < len(raw) else 0)
            plain = [tuple(raw[i + 1 + 4 * e:i + 5 + 4 * e]) for e in range(raw[i])] if i < len(raw) else []
            st['lists'].append((sr, sc, plain))
    return st


def in_solid(st, sr, sc, x, y):
    for ty in range((y + 1) // 8, (y + 14) // 8 + 1):
        for tx in range((x + 1) // 8, (x + 14) // 8 + 1):
            if ty < 0 or ty // 2 >= 12 or tx // 2 >= 16:
                continue
            b = st['b'][(sr * 12 + ty // 2) * st['C'] + sc * 16 + tx // 2]
            if b >= 0 and st['words'][4 * b + (ty & 1) * 2 + (tx & 1)] & 0x8000:
                return True
    return False


def rules(st):
    r = Counter()
    by = {(sr, sc): pl for sr, sc, pl in st['lists']}
    for (sr, sc), pl in by.items():
        for i in range(len(pl)):
            for j in range(i + 1, len(pl)):
                if abs(pl[i][1] - pl[j][1]) < 16 and abs(pl[i][2] - pl[j][2]) < 16:
                    r['on one another'] += 1
        for k, y, x, _ in pl:
            r['fliers in solid'] += k in FLY and in_solid(st, sr, sc, x, y)
            r['$63'] += k == 0x63
        r['most a screen'] = max(r['most a screen'], len(pl))
        if (sr, sc + 1) in by:
            r['most two screens'] = max(r['most two screens'], len(pl) + len(by[(sr, sc + 1)]))
            r['two screens past 10'] += len(pl) + len(by[(sr, sc + 1)]) > 10
        r['screens with 4 on a line'] += any(sum(1 for p in pl if p[1] <= y0 < p[1] + 16) >= 4 for y0 in range(0, 256, 4))
    return r


def main(d):
    for path in sorted(glob.glob(os.path.join(d, 'own_*.txt')), key=lambda p: int(p.split('_')[-1][:-4])):
        st = load(path)
        if st['R'] == 12:
            print('own level %d:' % st['level'], dict(rules(st)))
    agg = defaultdict(Counter)
    n = Counter()
    for path in sorted(glob.glob(os.path.join(d, 's*.txt'))):
        st = load(path)
        n[st['kind']] += 1
        for k, v in rules(st).items():
            if k.startswith('most'):
                agg[st['kind']][k] = max(agg[st['kind']][k], v)
            else:
                agg[st['kind']][k] += v
                agg[st['kind']][k + ' (stages)'] += v > 0
    for kind in sorted(n):
        print('%s (%d stages):' % (kind, n[kind]), dict(sorted(agg[kind].items())))


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else '.')
