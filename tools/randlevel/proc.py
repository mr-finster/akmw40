#!/usr/bin/env python3

import argparse
import os
import random
import sys
from collections import Counter, deque

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen
from gen import (Plan, Ann, banner, legend, sprite, paste, up, path_points, pack_sky, Blocks, tile_pack,
                 load_pack, save, SC, RL, GAP_MAX)
from levels import Level
from font import Font


class Kit:
    def __init__(self):
        self.tiles, self._solid, self._special, self.idx = [], [], [], {}
        self.H, self.V, self.freq = Counter(), Counter(), Counter()
        self.bg = None
        self.grids = {}

    def tid(self, img, solid, special):
        k = img.tobytes()
        if k not in self.idx:
            self.idx[k] = len(self.tiles)
            self.tiles.append(img.copy())
            self._solid.append(bool(solid))
            self._special.append(int(special))
        return self.idx[k]

    def add(self, n, rows=slice(None), cols=slice(None), pairs=True, name=None):
        L = Level(n)
        if self.bg is None:
            self.bg = L.bg
        m = np.array([self.tid(L.tiles[i], L.solid[i], L.special[i]) for i in range(len(L.tiles))])
        G = m[L.ids[rows, cols]]
        if pairs:
            for a, b in zip(G[:, :-1].ravel(), G[:, 1:].ravel()):
                self.H[(a, b)] += 1
            for a, b in zip(G[:-1].ravel(), G[1:].ravel()):
                self.V[(a, b)] += 1
            for t in G.ravel():
                self.freq[t] += 1
        self.grids[name or n] = G
        return G

    def done(self):
        self.solid = np.array(self._solid)
        self.special = np.array(self._special)
        self.empty = np.zeros(len(self.tiles), bool)
        bgimg = np.tile(np.array(self.bg, np.uint8), (16, 16, 1))
        self.bgid = self.idx.get(bgimg.tobytes(), None)
        if self.bgid is None:
            self.bgid = self.tid(bgimg, False, 0)
            self.solid = np.append(self.solid, False)
            self.special = np.append(self.special, 0)
            self.empty = np.append(self.empty, False)
        self.Hn, self.Vn = {}, {}
        for (a, b) in self.H:
            self.Hn.setdefault(a, set()).add(b)
        for (a, b) in self.V:
            self.Vn.setdefault(a, set()).add(b)
        return self

    def picture(self, ids):
        R, C = ids.shape
        out = np.zeros((R * 16, C * 16, 3), np.uint8)
        out[:] = self.bg
        for r in range(R):
            for c in range(C):
                if ids[r, c] >= 0:
                    out[16 * r:16 * r + 16, 16 * c:16 * c + 16] = self.tiles[ids[r, c]]
        return out

    def kind_of(self, blocks):
        out = {}
        for k, ref in Blocks.REF.items():
            img = blocks.src.tiles[ref].astype(int)
            for i, t in enumerate(self.tiles):
                if np.abs(t.astype(int) - img).mean() < 6:
                    out[i] = k
        return out


def grow(K, img, solid, special):
    i = K.tid(img, solid, special)
    if i >= len(K.solid):
        K.solid = np.append(K.solid, bool(solid))
        K.special = np.append(K.special, int(special))
        K.empty = np.append(K.empty, False)
    return i


def box(K, blocks, kind):
    ref = blocks.src.tiles[Blocks.REF[kind]].astype(int)
    best = min(range(len(K.tiles)), key=lambda i: np.abs(K.tiles[i].astype(int) - ref).mean())
    if np.abs(K.tiles[best].astype(int) - ref).mean() < 6:
        return best
    return grow(K, blocks.src.tiles[Blocks.REF[kind]], kind != 'bag', 1)


def flood(mask, seeds):
    R, C = mask.shape
    out = np.zeros_like(mask)
    q = deque((r, c) for r, c in seeds if mask[r, c])
    for r, c in q:
        out[r, c] = True
    while q:
        r, c = q.popleft()
        for dr, dc in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            rr, cc = r + dr, c + dc
            if 0 <= rr < R and 0 <= cc < C and mask[rr, cc] and not out[rr, cc]:
                out[rr, cc] = True
                q.append((rr, cc))
    return out


def terrain(K, G, sides=False):
    R, C = G.shape
    sol = K.solid[G]
    seeds = [(R - 1, c) for c in range(C)]
    if sides:
        seeds += [(r, 0) for r in range(R)] + [(r, C - 1) for r in range(R)]
    t = flood(sol, seeds)
    sp = (K.special[G] > 0) & ~sol
    sp[:-2] = False
    return t | sp


def stamps(K, G, terr, boxes, src='', bgs=None):
    R, C = G.shape
    other = ~np.isin(G, bgs or [K.bgid]) & ~terr
    for i in boxes:
        other &= G != i
    seen = np.zeros_like(other)
    out = []
    for r in range(R):
        for c in range(C):
            if not other[r, c] or seen[r, c]:
                continue
            cells, q = [], [(r, c)]
            seen[r, c] = True
            while q:
                y, x = q.pop()
                cells.append((y, x))
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        yy, xx = y + dy, x + dx
                        if 0 <= yy < R and 0 <= xx < C and other[yy, xx] and not seen[yy, xx]:
                            seen[yy, xx] = True
                            q.append((yy, xx))
            ys, xs = zip(*cells)
            y0, x0 = min(ys), min(xs)
            st = dict(cells={(y - y0, x - x0): int(G[y, x]) for y, x in cells}, h=max(ys) - y0 + 1,
                      w=max(xs) - x0 + 1, src=src)
            st['solid'] = any(K.solid[t] for t in st['cells'].values())
            st['special'] = any(K.special[t] for t in st['cells'].values())
            st['sits'] = any(y + 1 < R and terr[y + 1, x] for y, x in cells)
            st['hangs'] = any(y > 0 and terr[y - 1, x] for y, x in cells)
            st['side'] = any(x in (0, C - 1) for y, x in cells) or any(
                (x > 0 and terr[y, x - 1]) or (x + 1 < C and terr[y, x + 1]) for y, x in cells)
            st['n'] = len(cells)
            out.append(st)
    return out


def dedupe(sts):
    seen, out = set(), []
    for s in sts:
        k = tuple(sorted(s['cells'].items()))
        if k not in seen:
            seen.add(k)
            out.append(s)
    return out


def synth(K, M, fixed, classes, rng):
    R, C = M.shape
    out = fixed.copy()
    bad = 0

    def cands(r, c):
        return [out[r, c]] if fixed[r, c] >= 0 else classes[M[r, c]]
    for r in range(R):
        for c in range(C):
            if fixed[r, c] >= 0:
                continue
            cs = classes[M[r, c]]
            left = out[r, c - 1] if c > 0 else None
            upn = out[r - 1, c] if r > 0 else None

            def fits(t, look):
                if left is not None and (left, t) not in K.H:
                    return False
                if upn is not None and (upn, t) not in K.V:
                    return False
                if look:
                    if c + 1 < C and not (K.Hn.get(t, set()) & set(cands(r, c + 1))):
                        return False
                    if r + 1 < R and not (K.Vn.get(t, set()) & set(cands(r + 1, c))):
                        return False
                return True
            ok = [t for t in cs if fits(t, True)]
            if not ok:
                bad += 1
                ok = [t for t in cs if fits(t, False)] or [t for t in cs if left is None or (left, t) in K.H] or cs
            w = [(K.H[(left, t)] + 0.05 if left is not None else 1) * (K.V[(upn, t)] + 0.05 if upn is not None else 1)
                 * (K.freq[t] + 1) ** 0.25 for t in ok]
            out[r, c] = rng.choices(ok, w)[0]
    return out, bad


class Board:
    def __init__(self, K, R, C):
        self.K, self.R, self.C = K, R, C
        self.g = np.full((R, C), -1, int)
        self.taken = np.zeros((R, C), bool)
        self.hidden, self.notes, self.marks = [], [], []

    def free(self, r, c, h, w, margin=0):
        r0, c0, r1, c1 = r - margin, c - margin, r + h + margin, c + w + margin
        if r < 0 or c < 0 or r + h > self.R or c + w > self.C:
            return False
        r0, c0, r1, c1 = max(0, r0), max(0, c0), min(self.R, r1), min(self.C, c1)
        return not self.taken[r0:r1, c0:c1].any() and (self.g[r0:r1, c0:c1] < 0).all()

    def stamp(self, st, r, c, margin=0):
        for (dy, dx) in st['cells']:
            y, x = r + dy, c + dx
            if not (0 <= y < self.R and 0 <= x < self.C) or self.taken[y, x] or self.g[y, x] >= 0:
                return False
        if margin:
            for (dy, dx) in st['cells']:
                for a in range(-margin, margin + 1):
                    for b in range(-margin, margin + 1):
                        y, x = r + dy + a, c + dx + b
                        if 0 <= y < self.R and 0 <= x < self.C and (self.taken[y, x] or self.g[y, x] >= 0) and \
                                (dy + a, dx + b) not in st['cells']:
                            return False
        for (dy, dx), t in st['cells'].items():
            self.g[r + dy, c + dx] = t
            self.taken[r + dy, c + dx] = True
        return True

    def put(self, r, c, t):
        self.g[r, c] = t
        self.taken[r, c] = True


def sits_ok(B, st, r, c, floor):
    for dx in range(st['w']):
        ys = [dy for (dy, x) in st['cells'] if x == dx]
        if not ys:
            continue
        y = r + max(ys) + 1
        if y >= B.R or c + dx >= B.C or c + dx < 0 or not floor[y, c + dx]:
            return False
    return True


class LPlan(Plan):
    def __init__(self, K, g, ladders=(), hidden=(), **kw):
        Plan.__init__(self, K, g, **kw)
        self.lad = np.isin(g, list(ladders)) if ladders else np.zeros_like(self.solid)
        self.solid &= ~self.lad
        for (r, c) in hidden:
            self.solid[r, c] = True
            self.hazard[r, c] = False

    def stand(self, r, c):
        if 0 < r < self.R - 1 and 0 <= c < self.C and self.lad[r, c] and self.free(r - 1, c):
            return True
        return Plan.stand(self, r, c) or (0 < r < self.R - 1 and 0 <= c < self.C and self.lad[r + 1, c]
                                          and self.free(r, c) and self.free(r - 1, c))

    def moves(self, r, c):
        yield from Plan.moves(self, r, c)
        if self.lad.any():
            for d in (-1, 1):
                r2 = r + d
                if 0 < r2 < self.R - 1 and (self.lad[r2, c] or self.lad[r, c] or (d > 0 and self.lad[r2 + 1, c])) \
                        and self.stand(r2, c):
                    yield (r2, c), 1.2, ('climb', None)


def sprite_cells(spr, x, y):
    h, w = spr.shape[:2]
    ys, xs = np.nonzero(spr[..., 3])
    x0, x1, y0, y1 = x + xs.min(), x + xs.max(), y + ys.min(), y + ys.max()
    return x0, y0, x1, y1, [(r, c) for r in range(y0 // 16, y1 // 16 + 1) for c in range(x0 // 16, x1 // 16 + 1)]


class Cast:
    def __init__(self, P, B, water_rows=None):
        self.P, self.B = P, B
        self.boxes = []
        self.placed = []
        self.water_rows = water_rows

    def clear_of_others(self, x0, y0, x1, y1, pad=4):
        return all(x1 + pad < a or x0 - pad > c or y1 + pad < b or y0 - pad > d for (a, b, c, d) in self.boxes)

    def try_walk(self, name, c, r, flip=False, over_decor=False):
        spr = sprite(name)
        if flip:
            spr = spr[:, ::-1]
        h, w = spr.shape[:2]
        x, y = c * 16 + 8 - w // 2, (r + 1) * 16 - h
        x0, y0, x1, y1, cells = sprite_cells(spr, x, y)
        P = self.P
        for (rr, cc) in cells:
            if not (0 <= rr < P.R and 0 <= cc < P.C) or P.solid[rr, cc] or P.special[rr, cc] or P.hazard[rr, cc]:
                return False
            if (self.B.g[rr, cc] >= 0 and not over_decor) or (rr, cc) in self.B.hidden:
                return False
        for cc in range(x0 // 16, x1 // 16 + 1):
            if r + 1 >= P.R or not P.solid[r + 1, cc] or P.brk[r + 1, cc] and False:
                return False
        if not self.clear_of_others(x0, y0, x1, y1):
            return False
        self.boxes.append((x0, y0, x1, y1))
        self.placed.append((name, x, y, flip, 'walk', spr))
        return True

    def try_float(self, name, x, y, flip=False, margin=1, water=False):
        spr = sprite(name)
        if flip:
            spr = spr[:, ::-1]
        x0, y0, x1, y1, cells = sprite_cells(spr, x, y)
        P = self.P
        r0, r1 = y0 // 16 - margin, y1 // 16 + margin
        c0, c1 = x0 // 16 - margin, x1 // 16 + margin
        if x0 < 0 or y0 < 0 or x1 >= P.C * 16 or y1 >= P.R * 16:
            return False
        for rr in range(max(0, r0), min(P.R, r1 + 1)):
            for cc in range(max(0, c0), min(P.C, c1 + 1)):
                if P.solid[rr, cc]:
                    return False
        for (rr, cc) in cells:
            t = self.B.g[rr, cc]
            if t >= 0 and t != getattr(self.B, 'open', -2):
                return False
            if water and self.water_rows is not None and rr < self.water_rows:
                return False
        if not self.clear_of_others(x0, y0, x1, y1, 6):
            return False
        self.boxes.append((x0, y0, x1, y1))
        self.placed.append((name, x, y, flip, 'float', spr))
        return True

    def draw(self, pic):
        for (name, x, y, flip, how, spr) in self.placed:
            paste(pic, spr, x, y)


def tiers(tier, lists):
    out = []
    for t, names in lists:
        if tier >= t:
            out += names
    return out


FAMILY = {
    'walk': ([6, 15], [6, 15, 2, 4, 10, 12]),
    'bike': ([2, 10], [2, 10, 15, 6, 4]),
}
BEAST = {
    'walk': [(1, ['scorpion', 'frog', 'scorpion']), (2, ['monster_frog', 'red_bird', 'ghost']), (3, ['monkey', 'flame'])],
    'walk_air': [(1, ['pterodactyl']), (2, ['flyer', 'bat']), (3, ['owl'])],
    'bike': [(1, ['scorpion', 'scorpion']), (2, ['monkey', 'monster_frog']), (3, ['flame'])],
    'bike_air': [(1, ['pterodactyl']), (2, ['red_bird']), (3, ['bat'])],
}


def ground_kit(K, G, terr):
    R, C = G.shape
    col = np.where(terr, G, K.bgid)
    sig = [tuple(col[:, c]) for c in range(C)]
    top = R - 2
    flat = [c for c in range(C) if terr[top, c] and K.solid[G[top, c]] and not terr[:top, c].any()]
    pit = [c for c in range(C) if not (terr[top, c] and K.solid[G[top, c]]) and not terr[:top, c].any()]
    pits = []
    c = 0
    while c < C:
        if c in pit:
            e = c
            while e + 1 < C and e + 1 in pit:
                e += 1
            if c > 0 and e + 1 < C and c - 1 in flat and e + 1 in flat:
                pits.append([sig[x] for x in range(c - 1, e + 2)])
            c = e + 1
        c += 1
    nxt = {}
    for a, b in zip(range(C - 1), range(1, C)):
        if a in flat and b in flat:
            nxt.setdefault(sig[a], Counter())[sig[b]] += 1
    floors = Counter(sig[c] for c in flat)
    return dict(floors=floors, nxt=nxt, pits=pits, sig=sig)


def horizontal(kind, seed, font, pack, tier=None, length=None):
    rng = random.Random(seed * 7919 + {'walk': 1, 'bike': 2}[kind])
    grounds, fam = FAMILY[kind]
    fam = fam[:]
    main = rng.choice(grounds)
    fam.remove(main)
    fam.insert(0, main)
    K = Kit()
    Gs = {n: K.add(n) for n in fam}
    K.add(1, rows=slice(0, 107), cols=slice(0, 16), name='shaft')
    K.done()
    tile_pack(K, pack)
    blocks = Blocks(pack)
    kinds = K.kind_of(blocks)
    tier = tier or rng.randint(1, 4)
    C = length or rng.randint(72, 120)
    R = 12
    B = Board(K, R, C)
    main = fam[0]
    G0 = Gs[main]
    gk = ground_kit(K, G0, terrain(K, G0))
    cols = []
    floor_sig = gk['floors'].most_common(1)[0][0]

    def floor_col(prev):
        opts = gk['nxt'].get(prev)
        if opts:
            ks, ws = zip(*opts.items())
            return rng.choices(ks, ws)[0]
        return floor_sig
    feats = []
    x = 8
    want = {'walk': ['pit', 'pit', 'stairs', 'cavern', 'wall', 'islands', 'islands', 'boxrow', 'boxrow', 'bridge',
                     'decor', 'decor', 'decor', 'tower'],
            'bike': ['pit', 'pit', 'pit', 'rocks', 'rocks', 'pyramid', 'pyramid', 'boxrow', 'decor', 'decor',
                     'decor', 'islands', 'bridge']}[kind]
    used_tower = False
    while x < C - 14:
        f = rng.choice(want)
        if f == 'tower' and (used_tower or tier < 2):
            continue
        if f == 'bridge' and tier < 2:
            continue
        span = {'pit': rng.randint(2, min(GAP_MAX, 2 + tier)), 'bridge': rng.randint(6, 8),
                'stairs': 7, 'cavern': rng.randint(4, 6), 'wall': 1, 'islands': rng.randint(8, 13),
                'boxrow': rng.randint(3, 5), 'decor': rng.randint(3, 8), 'tower': 12, 'rocks': rng.randint(1, 2),
                'pyramid': 9}[f]
        feats.append((f, x, span))
        if f == 'tower':
            used_tower = True
        x += span + rng.randint(1, 3)
    pitspan = {}
    for f, x0, w in feats:
        if f in ('pit', 'bridge'):
            pitspan[x0] = w
    prev = floor_sig
    c = 0
    while c < C:
        if c in pitspan and gk['pits']:
            w = pitspan[c]
            piece = rng.choice(gk['pits'])
            inner = piece[1:-1]
            if len(inner) >= 3:
                mid = inner[1:-1] or [inner[1]]
                body = [inner[0]] + [mid[i % len(mid)] for i in range(max(0, w - 2))] + [inner[-1]]
            else:
                body = [inner[i % len(inner)] for i in range(w)]
            seq = [piece[0]] + body[:w] + [piece[-1]]
            if cols:
                cols[-1] = seq[0]
            cols += seq[1:]
            c = len(cols)
            prev = cols[-1]
            continue
        prev = floor_col(prev) if c else floor_sig
        cols.append(prev)
        c += 1
    cols = cols[:C]
    g = np.array(cols).T
    B.g[:] = np.where(g == K.bgid, -1, g)
    terr = B.g >= 0
    B.taken |= terr
    flr = np.zeros((R, C), bool)
    flr[:] = terr & K.solid[np.maximum(B.g, 0)]
    stand_r = R - 3
    ids = {k: box(K, blocks, k) for k in ('star', 'qbox', 'skull', 'bag', 'rock', 'stone')}
    sts = []
    for n in fam:
        G = Gs[n]
        sts += stamps(K, G, terrain(K, G), list(kinds), src=n)
    Gsh = K.grids['shaft']
    isl = [s for s in stamps(K, Gsh, terrain(K, Gsh, sides=True), list(kinds), src=1)
           if s['solid'] and not s['sits'] and not s['hangs'] and not s['side'] and s['w'] >= 3 and s['h'] <= 3]
    sts = dedupe(sts)
    decor = [s for s in sts if s['sits'] and not s['solid'] and s['h'] <= 6 and not s['side'] and s['w'] <= 8]
    houses = [s for s in decor if s['special']]
    decor = [s for s in decor if not s['special']]
    clouds = [s for s in sts if not s['solid'] and not s['sits'] and not s['hangs'] and s['h'] <= 2 and s['w'] <= 4
              and not s['special']]
    pyramids = [s for s in sts if s['solid'] and s['sits'] and s['w'] >= 3 and s['h'] <= 5]
    isl = dedupe(isl)
    items, walls = [], []

    def boxes_row(r, c, n):
        row = rng.choice([['qbox', 'star', 'qbox'], ['star', 'skull', 'star', 'qbox'], ['bag', 'star', 'bag'],
                          ['qbox', 'skull', 'qbox'], ['star', 'qbox', 'star', 'star']])[:n]
        for i, k in enumerate(row):
            if 0 <= c + i < C and B.free(r, c + i, 1, 1):
                B.put(r, c + i, ids[k])
                items.append((r, c + i, k))
    hut = None
    hs = [s for s in houses if s['w'] == 5 and s['h'] == 5]
    if hs:
        hut = hs[0]
    for f, x0, w in feats:
        r = stand_r
        if f == 'bridge':
            for cc in range(x0 + 1, x0 + w + 1):
                B.hidden.append((R - 2, cc))
            B.notes.append(('HIDDEN BRIDGE', x0 + w / 2 + 0.5, R - 4))
        elif f == 'stairs':
            mat = ids['rock'] if kind == 'bike' else rng.choice([ids['rock'], ids['star'], ids['stone']])
            hs_ = [1, 2, 3, 3, 2, 1, 0]
            for i, h in enumerate(hs_):
                for k in range(h):
                    if B.free(r - k, x0 + i, 1, 1):
                        B.put(r - k, x0 + i, mat)
            if B.free(r - 6, x0 + 2, 1, 2):
                B.put(r - 6, x0 + 2, ids['qbox'])
                items.append((r - 6, x0 + 2, 'qbox'))
            B.notes.append(('BOX STAIRS', x0 + 3, r - 4))
        elif f == 'cavern':
            if not B.free(r - 4, x0, 5, w):
                continue
            for cc in range(x0, x0 + w):
                for rr in range(r - 4, r + 1):
                    B.put(rr, cc, ids['rock'])
            B.put(r - 2, x0 + w // 2, ids['qbox'])
            items.append((r - 2, x0 + w // 2, 'qbox'))
            B.put(r - 4, x0 + 1, ids['bag'])
            items.append((r - 4, x0 + 1, 'bag'))
            B.notes.append(('PUNCH THROUGH', x0 + w / 2, r - 6))
        elif f in ('wall', 'rocks'):
            h = 3 if f == 'wall' else 2
            for cc in range(x0, x0 + w):
                for k in range(h):
                    if B.free(r - k, cc, 1, 1):
                        B.put(r - k, cc, ids['star'] if f == 'wall' else ids['rock'])
            walls.append((x0, r, h))
        elif f == 'boxrow':
            boxes_row(r - 3, x0, w)
        elif f == 'decor':
            for _ in range(6):
                pool = decor + (houses if kind == 'walk' and rng.random() < 0.2 else [])
                if not pool:
                    break
                st = rng.choice(pool)
                rr = stand_r + 1 - st['h']
                if st['w'] <= w + 3 and sits_ok(B, st, rr, x0, flr) and B.stamp(st, rr, x0):
                    break
        elif f == 'pyramid' and pyramids:
            for _ in range(6):
                st = rng.choice(pyramids)
                rr = stand_r + 1 - st['h']
                if sits_ok(B, st, rr, x0, flr) and B.stamp(st, rr, x0):
                    B.notes.append(('ROCK PILE', x0 + st['w'] / 2, rr - 1))
                    break
        elif f == 'islands' and isl:
            y = stand_r
            cx = x0
            for k in range(rng.randint(1, 3)):
                for _ in range(10):
                    st = rng.choice(isl)
                    top = y - rng.choice([2, 3]) + 1
                    cc = cx + rng.randint(1, 3)
                    if top - 1 < 2 or cc + st['w'] > C - 2:
                        continue
                    if B.stamp(st, top, cc, margin=1):
                        tw = [dx for (dy, dx) in st['cells'] if dy == 0]
                        if rng.random() < 0.6 and B.free(top - 1, cc + min(tw), 1, 1):
                            kk = rng.choice(['qbox', 'bag', 'star', 'skull'])
                            B.put(top - 1, cc + min(tw), ids[kk])
                            items.append((top - 1, cc + min(tw), kk))
                        y = top - 1
                        cx = cc + st['w'] - 1
                        break
            B.notes.append(('ISLANDS', x0 + w / 2, 1))
        elif f == 'tower' and hut is not None:
            tw, th = 5, 3
            tx = x0 + 4
            if not B.free(r - th - 5, tx, th + 5 + 1, tw) or not B.free(r - 2, x0, 3, 4):
                continue
            for cc in range(tx, tx + tw):
                for k in range(th):
                    B.put(r - k, cc, ids['stone'])
            for i, h in enumerate([1, 2]):
                for k in range(h):
                    B.put(r - k, x0 + 2 + i, ids['rock'])
            hr = r - th - hut['h'] + 1
            B.stamp(hut, hr, tx)
            B.door = (r - th, tx + 2)
            B.notes.append(('SHOP ON A TOWER', tx + 2.5, hr - 1))
    for c in range(4, C - 6):
        if rng.random() < 0.35:
            st = rng.choice(decor + houses[:1] * (kind == 'walk'))
            rr = stand_r + 1 - st['h']
            if sits_ok(B, st, rr, c, flr) and B.free(rr, c - 1, st['h'], st['w'] + 2):
                B.stamp(st, rr, c)
    for _ in range(C // 6):
        if clouds:
            st = rng.choice(clouds)
            B.stamp(st, rng.randint(0, 4), rng.randint(0, C - st['w']), margin=1)
    floorc = [c for c in range(6, C - 8) if flr[R - 2, c]]
    rng.shuffle(floorc)
    for c in floorc:
        if len([h for h in B.hidden if h[0] < R - 2]) >= 2 + tier // 2:
            break
        rr = stand_r - rng.choice([2, 3])
        if B.free(rr - 1, c - 1, 3, 3) and B.free(rr + 1, c, stand_r - rr, 1):
            B.hidden.append((rr, c))
            B.taken[rr, c] = True
    for c in floorc[:C // 10]:
        rr = stand_r - rng.choice([3, 4, 5])
        if B.free(rr - 1, c - 1, 3, 3):
            B.put(rr, c, ids['bag'])
            items.append((rr, c, 'bag'))
    grid = np.where(B.g < 0, K.bgid, B.g)
    K.pickups = [ids['bag']] + [t for st in decor + houses for t in st['cells'].values() if K.special[t]]
    K.unbreakable = [ids['stone']]
    P = LPlan(K, grid, hidden=B.hidden, ride=kind == 'bike')
    c0 = 2
    path, dist = P.route((stand_r, c0), lambda r, c: c >= C - 3)
    if path is None:
        return None
    cast = Cast(P, B)
    alex = 'alex_bike' if kind == 'bike' else 'alex_walk'
    cast.try_walk(alex, c0, stand_r, over_decor=True)
    goal = next((c for c in range(C - 3, C - 10, -1) if cast.try_walk('riceball', c, stand_r)), None)
    walkers = tiers(tier, BEAST[kind])
    fliers = tiers(tier, BEAST[kind + '_air'])
    nwalk, nfly = 3 + tier, 1 + tier
    tries = list(range(10, C - 6))
    rng.shuffle(tries)
    for c in tries:
        if nwalk <= 0:
            break
        for r in range(stand_r, 1, -1):
            if P.stand(r, c) and not P.lad[r, c]:
                if cast.try_walk(rng.choice(walkers), c, r, flip=True):
                    nwalk -= 1
                break
    for _ in range(200):
        if nfly <= 0:
            break
        if cast.try_float(rng.choice(fliers), rng.randint(12, C - 6) * 16, rng.randint(1, 7) * 16 + rng.randint(0, 8),
                          flip=True):
            nfly -= 1
    pic = K.picture(grid)
    if pack is not None:
        pic = pack_sky(pic, K.bg)
    cast.draw(pic)
    title = {'walk': 'RANDOM STAGE %d-1: ON FOOT', 'bike': 'RANDOM STAGE %d-2: BIKE ROUTE'}[kind] % tier
    names = ' + '.join(sorted({gen.Level(n).name.upper() for n in fam[:1]}))
    sub = '%s TILES  SEED %d  %d BLOCKS' % (names, seed, C)
    return finish(pic, P, path, B, items, walls, cast, title, sub, tier, font, info=dict(
        tier=tier, length=C, seams_given=0, features=[f for f, _, _ in feats], sprites=len(cast.placed)),
        goal=goal, stand_r=stand_r, extra=[('ride' if kind == 'bike' else 'punch')])


def finish(pic, P, path, B, items, walls, cast, title, sub, tier, font, info, goal=None, stand_r=None, extra=(),
           colour=(255, 230, 40, 255), flowpath=None):
    plain = up(pic)
    A = Ann(plain)
    if flowpath:
        pts = [((c * 16 + 8) * SC, (r * 16 + 8) * SC) for (r, c) in flowpath]
        sm = []
        for i in range(len(pts)):
            a = pts[max(0, i - 2):i + 3]
            sm.append((sum(p[0] for p in a) / len(a), sum(p[1] for p in a) / len(a)))
        A.path(sm, colour=colour)
        A.arrow(sm[-3], sm[-1], colour=colour)
    else:
        pts = path_points(path)
        A.path(pts, colour=colour)
        A.arrow(pts[-2], pts[-1], colour=colour)
        last = None
        for (a, b, (how, arc)) in path:
            if how == 'punch' and last == 'punch':
                continue
            last = how
            if how == 'punch':
                A.tag((b[1] * 16 + 8) * SC, (b[0] - 2) * 16 * SC, 'RIDE THROUGH' if 'ride' in extra else 'PUNCH',
                      bg=(200, 40, 40, 230))
    for (r, c) in B.hidden:
        A.dashed_box(r, c)
    for (r, c, k) in items:
        col = {'qbox': (255, 230, 40, 255), 'skull': (255, 80, 80, 255), 'bag': (120, 255, 120, 255)}.get(k)
        if col:
            A.ring((c * 16 + 8) * SC, (r * 16 + 8) * SC, 19, col)
    for (txt, x, y) in B.notes:
        A.tag(x * 16 * SC, max(14, y * 16 * SC + 8), txt, bg=(140, 60, 160, 230))
    for (x0, r, h) in walls:
        A.tag((x0 * 16 + 8) * SC, (r - h - 1) * 16 * SC + 8, 'STAR WALL' if 'punch' in extra else 'ROCKS',
              bg=(140, 60, 160, 230))
    if getattr(B, 'door', None):
        r, c = B.door
        A.ring((c * 16 + 8) * SC, ((r - 1) * 16 + 8) * SC, 22, (255, 120, 220, 255))
        A.tag((c * 16 + 8) * SC, (r - 3) * 16 * SC, 'SHOP DOOR', bg=(200, 40, 140, 230))
    for (name, x, y, flip, how, spr) in cast.placed:
        if name in ('riceball',):
            A.tag((x + 8) * SC, (y - 12) * SC, 'GOAL', bg=(30, 120, 30, 230))
    ann = A.done()
    plain = banner(plain, title, sub, font, tier)
    ann = banner(ann, title + '  (MAP NOTES)', sub, font, tier)
    ann = legend(ann, [('path', 'critical path (planner: Alex\'s measured reach)'), ('hidden', 'hidden block / ? box'),
                       ((255, 230, 40), '? box'), ((255, 80, 80), 'skull box'), ((120, 255, 120), 'money')], font)
    return plain, ann, info


def same_ground(K, ref):
    cols = {tuple(p) for p in K.tiles[ref].reshape(-1, 3)}
    return [i for i, t in enumerate(K.tiles) if not K.solid[i] and {tuple(p) for p in t.reshape(-1, 3)} <= cols]


def palette_match(K, i, under, blocks):
    t = K.tiles[i].copy()
    m = (t == np.array(blocks.src.bg, np.uint8)).all(axis=2)
    if not m.any():
        return i
    t[m] = K.tiles[under][m]
    return grow(K, t, K.solid[i], K.special[i])


def terrain_chain(K, grids, C, rng, start_sig=None, bgs=None, max_h=None):
    nxt, cnt = {}, Counter()
    for G in grids:
        t = terrain(K, G) & ~np.isin(G, bgs or [])
        t &= K.solid[G] | (np.arange(G.shape[0])[:, None] >= G.shape[0] - 1)
        col = np.where(t, G, K.bgid)
        sig = [tuple(col[:, c]) for c in range(G.shape[1])]
        for a, b in zip(sig[:-1], sig[1:]):
            nxt.setdefault(a, Counter())[b] += 1
        cnt.update(sig)

    def height(sg):
        return next((len(sg) - i for i, x in enumerate(sg) if x != K.bgid), 0)
    if max_h:
        cnt = Counter({k: v for k, v in cnt.items() if height(k) <= max_h})
        nxt = {a: Counter({b: w for b, w in v.items() if b in cnt}) for a, v in nxt.items() if a in cnt}
    sigs = list(cnt)

    def meets(a, b):
        return all(x == K.bgid and y == K.bgid or (x, y) in K.H or (x == K.bgid and (K.bgid, y) in K.H)
                   or (y == K.bgid and (x, K.bgid) in K.H) for x, y in zip(a, b))
    cur = start_sig or cnt.most_common(1)[0][0]
    out = [cur]
    while len(out) < C:
        opts = Counter(nxt.get(cur, {}))
        for s2 in rng.sample(sigs, min(len(sigs), 30)):
            if s2 not in opts and meets(cur, s2):
                opts[s2] = 0.6
        if not opts:
            cur = cnt.most_common(1)[0][0]
        else:
            ks, ws = zip(*opts.items())
            ws = [w * (0.3 if k == cur else 1) for k, w in zip(ks, ws)]
            cur = rng.choices(ks, ws)[0]
        out.append(cur)
    return np.array(out).T


def water(seed, font, pack):
    rng = random.Random(seed * 31 + 3)
    K = Kit()
    G3 = K.add(3)
    G1 = K.add(1, rows=slice(108, 120), cols=slice(1, 48), name='l1water')
    K.done()
    tile_pack(K, pack)
    blocks = Blocks(pack)
    kinds = K.kind_of(blocks)
    tier = rng.randint(2, 4)
    R, C = 12, rng.randint(64, 96)
    terr = terrain(K, G3)
    sol = K.solid[G3]
    wbg = Counter(G3[3:9][~sol[3:9] & ~np.isin(G3[3:9], list(kinds))].ravel()).most_common(1)[0][0]
    top0 = Counter(G3[0]).most_common(1)[0][0]
    bed = terrain_chain(K, [G3, G1], C, rng, bgs=[wbg, top0] + same_ground(K, wbg), max_h=6)
    g = np.where(bed == K.bgid, wbg, bed)
    g[0, :] = top0
    bad = 0
    B = Board(K, R, C)
    B.g[:] = np.where(g == wbg, -1, g)
    B.taken |= B.g >= 0
    B.open = wbg
    ids = {k: palette_match(K, box(K, blocks, k), wbg, blocks) for k in ('star', 'qbox', 'bag')}
    bgs = [K.bgid, wbg, top0] + same_ground(K, wbg)
    sts = dedupe(stamps(K, G3, terr, list(kinds), src=3, bgs=bgs) +
                 stamps(K, G1, terrain(K, G1), list(kinds), src=1, bgs=bgs))
    blobs = [s for s in sts if s['solid'] and not s['sits'] and s['h'] <= 4 and s['w'] <= 7]
    for _ in range(C // 4):
        st = rng.choice(blobs)
        B.stamp(st, rng.randint(1, 7), rng.randint(6, C - 8 - st['w']), margin=2)
    weed = [s for s in sts if s['sits'] and not s['solid'] and not s['special']]
    octo = [s for s in sts if s['sits'] and s['special'] and s['h'] >= 2]
    flr = (B.g >= 0) & K.solid[np.maximum(B.g, 0)]
    items = []
    placed_octo = 0
    for c in rng.sample(range(8, C - 8), C - 16):
        rr_top = next((r for r in range(2, R) if flr[r, c]), None)
        if rr_top is None:
            continue
        if octo and placed_octo < (1 if tier < 3 else 2) and rng.random() < 0.3:
            st = octo[0]
            r = rr_top - st['h']
            if sits_ok(B, st, r, c, flr) and B.free(r - 2, c - 1, st['h'] + 2, st['w'] + 2) and B.stamp(st, r, c):
                placed_octo += 1
                B.notes.append(('OCTOPUS: ROOM FOR ITS ARM', c + st['w'] / 2, max(1, r - 2)))
                continue
        if weed and rng.random() < 0.3:
            st = rng.choice(weed)
            r = rr_top - st['h']
            if r > 1 and sits_ok(B, st, r, c, flr):
                B.stamp(st, r, c)
    for _ in range(C // 8):
        r, c = rng.randint(2, 8), rng.randint(6, C - 6)
        if B.free(r - 1, c - 1, 3, 3):
            k = rng.choice(['star', 'qbox', 'bag', 'bag'])
            B.put(r, c, ids[k])
            items.append((r, c, k))
    grid = np.where(B.g < 0, wbg, B.g)
    K.pickups = [ids['bag']]
    P = LPlan(K, grid, swim=True)
    avoid = np.zeros_like(P.solid)
    avoid[:2] = True
    avoid |= (grid != wbg) & ~np.isin(grid, [ids['bag']])
    start = next(((r, c) for c in range(1, 8) for r in range(3, R - 1) if not avoid[r, c] and not avoid[r + 1, c]),
                 None)
    if start is None:
        return None
    path = P.flow(start, lambda r, c: c >= C - 2, avoid)
    if path is None:
        return None
    for (r, c) in path[10:-10:9]:
        rr = r + rng.choice([-1, 1])
        if 2 <= rr < R and B.free(rr - 1, c - 1, 3, 3) and len(B.hidden) < 2:
            B.hidden.append((rr, c))
    cast = Cast(P, B, water_rows=2)
    cast.try_float('alex_swim', start[1] * 16, start[0] * 16)
    pool = tiers(tier, [(1, ['fish', 'fish']), (2, ['merman', 'chain_snake']), (3, ['fish', 'merman'])])
    n = 3 + tier
    for _ in range(400):
        if n <= 0:
            break
        if cast.try_float(rng.choice(pool), rng.randint(10, C - 4) * 16 + rng.randint(0, 8),
                          rng.randint(2, 8) * 16 + rng.randint(0, 8), flip=True, water=True):
            n -= 1
    for c in range(C - 3, C - 12, -1):
        rr_top = next((r for r in range(1, R) if flr[r, c]), None)
        if rr_top and cast.try_walk('riceball', c, rr_top - 1):
            break
    pic = K.picture(grid)
    cast.draw(pic)
    sub = 'LAKE FATHOM TILES  SEED %d  %d BLOCKS  %d SEAMS GIVEN' % (seed, C, bad)
    return finish(pic, P, None, B, items, [], cast, 'RANDOM STAGE %d-2: UNDERWATER' % tier, sub, tier, font,
                  info=dict(tier=tier, length=C, seams_given=bad, sprites=len(cast.placed)), flowpath=path)


def sky(seed, font, pack):
    rng = random.Random(seed * 37 + 5)
    K = Kit()
    G5 = K.add(5)
    K.done()
    tile_pack(K, pack)
    blocks = Blocks(pack)
    kinds = K.kind_of(blocks)
    tier = rng.randint(2, 4)
    R, C = 12, rng.randint(70, 100)
    sol = K.solid[G5]
    ball = Counter(G5[sol]).most_common(1)[0][0]
    B = Board(K, R, C)
    B.g[10, :] = G5[10, 0]
    B.g[11, :] = G5[11, 0]
    B.taken[10:] = True
    ids = {k: box(K, blocks, k) for k in ('qbox', 'bag', 'star')}
    items = []
    x = 10
    while x < C - 8:
        f = rng.choice(['gate', 'gate', 'line', 'diag', 'ring', 'stack'])
        if f == 'gate':
            gap = rng.randint(3, 4)
            g0 = rng.randint(1, 9 - gap)
            for r in range(0, 10):
                if not (g0 <= r < g0 + gap) and B.free(r, x, 1, 1):
                    B.put(r, x, ball)
            w = 1
        elif f == 'line':
            w = rng.randint(3, 6)
            r = rng.randint(1, 8)
            for c in range(x, x + w):
                B.put(r, c, ball)
            if B.free(r - 1, x + w // 2, 1, 1):
                B.put(r - 1, x + w // 2, ids['bag'])
                items.append((r - 1, x + w // 2, 'bag'))
        elif f == 'diag':
            w = rng.randint(3, 5)
            r = rng.randint(1, 4)
            d = rng.choice([1, -1])
            for i in range(w):
                rr = r + i if d > 0 else r + w - i
                if 0 <= rr < 10:
                    B.put(rr, x + i, ball)
        elif f == 'ring':
            r = rng.randint(2, 6)
            for (dy, dx) in ((0, 1), (0, 2), (1, 3), (2, 0), (2, 3), (3, 1), (3, 2)):
                if r + dy < 10:
                    B.put(r + dy, x + dx, ball)
            B.put(r + 1, x + 1, ids['bag'])
            B.put(r + 2, x + 2, ids['bag'])
            items += [(r + 1, x + 1, 'bag'), (r + 2, x + 2, 'bag')]
            w = 4
        else:
            w = 2
            r = rng.randint(1, 4)
            for rr in range(r, r + rng.randint(2, 4)):
                for c in range(x, x + 2):
                    B.put(rr, c, ball)
            if B.free(r - 1, x, 1, 1):
                B.put(r - 1, x, ids['qbox'])
                items.append((r - 1, x, 'qbox'))
        x += w + rng.randint(3, 6)
    sts = dedupe(stamps(K, G5, np.zeros_like(sol), list(kinds) + [ball], src=5))
    clouds = [s for s in sts if not s['solid'] and s['h'] <= 2 and not s['special']]
    for _ in range(C // 5):
        if clouds:
            st = rng.choice(clouds)
            B.stamp(st, rng.randint(0, 8), rng.randint(0, C - st['w']), margin=1)
    grid = np.where(B.g < 0, K.bgid, B.g)
    K.pickups = [ids['bag']]
    P = LPlan(K, grid, swim=True)
    avoid = np.zeros_like(P.solid)
    avoid[9:] = True
    avoid |= np.isin(grid, [ball])
    avoid2 = avoid.copy()
    avoid2[:-1] |= avoid[1:]
    start = (4, 1)
    path = P.flow(start, lambda r, c: c >= C - 2, avoid2)
    if path is None:
        return None
    for (r, c) in path[12:-10:15]:
        if B.free(r, c, 1, 1) and len(B.hidden) < 3:
            B.hidden.append((r - 1 if r > 2 else r + 2, c))
    cast = Cast(P, B)
    cast.try_float('alex_peticopter', 8, 4 * 16 - 8, margin=0)
    pool = tiers(tier, [(1, ['flyer', 'pterodactyl']), (2, ['red_bird', 'bat']), (3, ['owl', 'flyer'])])
    n = 3 + tier
    for _ in range(400):
        if n <= 0:
            break
        if cast.try_float(rng.choice(pool), rng.randint(12, C - 4) * 16, rng.randint(0, 8) * 16 + rng.randint(0, 8),
                          flip=True):
            n -= 1
    pic = K.picture(grid)
    cast.draw(pic)
    sub = 'LAKE FATHOM 2 SKY TILES  SEED %d  %d BLOCKS' % (seed, C)
    B.notes.append(('THE SEA: DON\'T TOUCH', C / 3, 10))
    return finish(pic, P, None, B, items, [], cast, 'RANDOM STAGE %d-3: PETICOPTER ROUTE' % tier, sub, tier, font,
                  info=dict(tier=tier, length=C, sprites=len(cast.placed)), flowpath=path,
                  colour=(80, 255, 255, 255))


def climb(seed, font, pack):
    rng = random.Random(seed * 41 + 7)
    K = Kit()
    G1 = K.add(1, rows=slice(0, 107), cols=slice(0, 16), name='shaft')
    K.add(2, name=2, pairs=False)
    K.done()
    K.bgid = Counter(G1[:7].ravel()).most_common(1)[0][0]
    K.bg = K.tiles[K.bgid][0, 0].copy()
    tile_pack(K, pack)
    blocks = Blocks(pack)
    kinds = K.kind_of(blocks)
    tier = rng.randint(1, 3)
    R, Cw = rng.randint(44, 60), 16
    terr = terrain(K, G1, sides=True)
    sol = K.solid[G1]
    solid_tiles = sorted({t for t in G1[sol] if t not in kinds and not K.special[t]})
    M = np.full((R, Cw), 'bg', object)
    fixed = np.full((R, Cw), -1, int)
    fixed[:8] = G1[:8]
    fixed[R - 2:] = -1
    M[R - 2:] = 'rock'
    wl, wr = 1, 1
    for r in range(8, R - 2):
        if rng.random() < 0.25:
            wl = max(1, min(3, wl + rng.choice([-1, 1])))
        if rng.random() < 0.25:
            wr = max(1, min(3, wr + rng.choice([-1, 1])))
        M[r, :wl] = 'rock'
        M[r, Cw - wr:] = 'rock'
    y = R - 3
    x = rng.randint(3, 8)
    x_start = x
    isl = []
    while y > 10:
        done_ = False
        for k in range(40):
            w = rng.randint(3, 5)
            top = y - (rng.choice([2, 3]) if k < 30 else 1) + 1
            nx = x + rng.choice([-1, 1]) * rng.randint(2, 5)
            nx = max(wl + 1, min(Cw - 1 - wr - w, nx))
            if top < 9 or nx < 1:
                continue
            prev = isl[-1] if isl else (R - 2, -10, 0)
            apart = nx >= prev[1] + prev[2] - 1 or nx + w <= prev[1] + 1
            apart = apart and all(t2 - top > 5 or nx + w < x2 - 1 or nx > x2 + w2 for (t2, x2, w2) in isl[-3:-1])
            if apart and (M[top - 3:y + 1, max(0, nx - 1):nx + w + 1] == 'bg').all():
                M[top, nx:nx + w] = 'rock'
                isl.append((top, nx, w))
                y, x = top - 1, nx
                done_ = True
                break
        if not done_:
            break
    g, bad = synth(K, M, fixed, {'bg': [K.bgid], 'rock': solid_tiles}, rng)
    B = Board(K, R, Cw)
    B.g[:] = np.where(g == K.bgid, -1, g)
    B.taken |= B.g >= 0
    L2 = K.grids[2]
    hut = {(dy, dx): int(L2[5 + dy, 4 + dx]) for dy in range(5) for dx in range(5) if L2[5 + dy, 4 + dx] != K.bgid}
    for (dy, dx), t in hut.items():
        B.g[2 + dy, 11 + dx] = t
    B.door = (7, 13)
    ids = {k: box(K, blocks, k) for k in ('star', 'qbox', 'skull', 'bag', 'rock')}
    items = []
    for (top, nx, w) in isl:
        if rng.random() < 0.4 and B.free(top - 1, nx + w // 2, 1, 1):
            B.put(top - 1, nx + w // 2, ids['bag'])
            items.append((top - 1, nx + w // 2, 'bag'))
        elif rng.random() < 0.5 and B.free(top - 5, nx, 2, w):
            k = rng.choice(['qbox', 'star', 'skull'])
            B.put(top - 4, nx + w // 2, ids[k])
            items.append((top - 4, nx + w // 2, k))
    sts = dedupe(stamps(K, G1, terr, list(kinds), src=1))
    clouds = [s for s in sts if not s['solid'] and not s['special'] and s['h'] <= 2 and not s['sits']]
    for _ in range(R // 5):
        if clouds:
            st = rng.choice(clouds)
            B.stamp(st, rng.randint(9, R - 5), rng.randint(2, 12), margin=1)
    grid = np.where(B.g < 0, K.bgid, B.g)
    K.pickups = [ids['bag']] + list(hut.values())
    P = LPlan(K, grid)
    for (dy, dx) in hut:
        P.solid[2 + dy, 11 + dx] = False
    start = (R - 3, x_start)
    goal = (6, 13)
    path, dist = P.route(start, lambda r, c: (r, c) == goal)
    if path is None:
        return None
    cast = Cast(P, B)
    cast.try_walk('alex_stand', start[1], start[0])
    pool = tiers(tier, [(1, ['pterodactyl', 'red_bird']), (2, ['bat', 'flyer']), (3, ['owl', 'bat'])])
    n = 3 + 2 * tier
    for _ in range(400):
        if n <= 0:
            break
        if cast.try_float(rng.choice(pool), rng.randint(2, 12) * 16, rng.randint(10, R - 5) * 16, flip=rng.random() < .5):
            n -= 1
    pic = K.picture(grid)
    if pack is not None:
        pic = pack_sky(pic, K.bg, land=False)
    cast.draw(pic)
    plain0, ann0 = up(pic), None
    A = Ann(up(pic))
    pts = path_points(path)
    A.path(pts)
    A.arrow(pts[-2], pts[-1])
    for (r, c) in B.hidden:
        A.dashed_box(r, c)
    for (r, c, k) in items:
        col = {'qbox': (255, 230, 40, 255), 'skull': (255, 80, 80, 255), 'bag': (120, 255, 120, 255)}.get(k)
        if col:
            A.ring((c * 16 + 8) * SC, (r * 16 + 8) * SC, 19, col)
    A.ring((13 * 16 + 8) * SC, (6 * 16 + 8) * SC, 22, (255, 120, 220, 255))
    A.tag((13 * 16 + 8) * SC, 1 * 16 * SC, 'SHOP DOOR', bg=(200, 40, 140, 230))
    ann0 = A.done()
    from PIL import Image as I
    both = I.new('RGB', (plain0.width * 2 + 24, plain0.height), (16, 16, 24))
    both.paste(plain0, (0, 0))
    both.paste(ann0, (plain0.width + 24, 0))
    sub = 'MT ETERNAL TILES  SEED %d  %d ROWS  %d SEAMS GIVEN' % (seed, R, bad)
    out = banner(both, 'RANDOM STAGE %d-4: THE CLIMB' % tier, sub, font, tier)
    out = legend(out, [('path', 'critical path (up: 3 blocks a jump)'), ((255, 120, 220), 'shop door'),
                       ((255, 230, 40), '? box')], font)
    return out, dict(tier=tier, rows=R, islands=len(isl), seams_given=bad, sprites=len(cast.placed))


def castle(seed, font, pack):
    rng = random.Random(seed * 43 + 11)
    K = Kit()
    G = K.add(11)
    K.done()
    tile_pack(K, pack)
    blocks = Blocks(pack)
    kinds = K.kind_of(blocks)
    tier = rng.randint(3, 4)
    R, C = 13, rng.randint(64, 90)
    sol = K.solid[G]
    lad = gen.ladders(type('L', (), dict(keys=range(len(K.tiles)), solid=K.solid, special=K.special,
                                         ids=G[:, 16:]))())
    inner_bg = Counter(G[25:34, 40:60].ravel()).most_common(1)[0][0]
    inner = G[:, 16:]
    bricks = sorted({t for t in inner[K.solid[inner]] if t not in kinds and t not in lad and not K.special[t]})
    spike_up = Counter(G[r, c] for r in range(G.shape[0] - 1) for c in range(G.shape[1])
                       if K.special[G[r, c]] and not sol[r, c] and sol[r + 1, c] and G[r, c] not in lad
                       and G[r, c] not in kinds).most_common(1)
    spike = spike_up[0][0] if spike_up else None
    def openness(t):
        ys, xs = np.nonzero(G == t)
        ok = [(x > 0 and not K.solid[G[y, x - 1]]) and (x + 1 < G.shape[1] and not K.solid[G[y, x + 1]])
              for y, x in zip(ys, xs)]
        return sum(ok) / max(1, len(ok))
    lad = [t for t in lad if openness(t) > 0.5]
    lad_mid = max(lad, key=lambda t: (G == t).sum()) if lad else None
    gate_w = 16
    M = np.full((R, C), 'bg', object)
    fixed = np.full((R, C), -1, int)
    fixed[:, :gate_w] = G[23:36, :gate_w]
    M[:2, gate_w:] = 'brick'
    M[R - 1:, gate_w:] = 'brick'
    B = Board(K, R, C)
    notes = []
    x = gate_w + 2
    plats = []
    while x < C - 6:
        f = rng.choice(['pillar', 'platform', 'platform', 'spikes', 'hang'])
        if f == 'pillar':
            M[2:R - 3, x:x + 2] = 'brick'
            x += 2
        elif f == 'platform':
            w = rng.randint(4, 8)
            r = rng.choice([7, 8])
            M[r, x:x + w] = 'brick'
            plats.append((r, x, w))
            if rng.random() < 0.5 and x + w + 3 < C:
                w2 = rng.randint(3, 6)
                x2 = x + rng.randint(1, max(1, w - 2))
                M[4, x2:x2 + w2] = 'brick'
                plats.append((4, x2, w2))
            x += w
        elif f == 'hang':
            w = rng.randint(2, 4)
            M[2:2 + rng.randint(1, 3), x:x + w] = 'brick'
            x += w
        else:
            x += 1
        x += rng.randint(1, 3)
    g, bad = synth(K, M, fixed, {'bg': [inner_bg], 'brick': bricks}, rng)
    B.g[:] = np.where(g == inner_bg, -1, g)
    B.taken |= B.g >= 0
    ids = {k: palette_match(K, box(K, blocks, k), inner_bg, blocks) for k in ('star', 'qbox', 'skull', 'bag')}
    items = []
    for (r, x0, w) in plats:
        lc = x0 + (0 if rng.random() < .5 else w - 1)
        if lad_mid is not None:
            for rr in range(r, R - 1):
                if B.g[rr, lc] < 0 or rr == r:
                    B.put(rr, lc, lad_mid)
                else:
                    break
        for i in range(rng.randint(1, 3)):
            c = x0 + 1 + i
            if c != lc and B.free(r - 1, c, 1, 1) and B.free(r - 2, c, 1, 1):
                k = rng.choice(['qbox', 'bag', 'skull', 'star'])
                B.put(r - 1, c, ids[k])
                items.append((r - 1, c, k))
    if spike is not None:
        for _ in range(tier + 1):
            c = rng.randint(gate_w + 4, C - 8)
            w = rng.randint(2, 3)
            if B.free(R - 2, c - 1, 1, w + 2) and B.free(R - 5, c, 3, w):
                for cc in range(c, c + w):
                    B.put(R - 2, cc, spike)
                B.notes.append(('SPIKES', c + w / 2, R - 5))
    grid = np.where(B.g < 0, inner_bg, B.g)
    K.pickups = [ids['bag']]
    P = LPlan(K, grid, ladders=lad)
    for it in range(20):
        c0 = next(c for c in range(2, gate_w) if P.stand(R - 2, c))
        path, dist = P.route((R - 2, c0), lambda r, c: c >= C - 3)
        if path:
            break
        far = max(n[1] for n in dist)
        for c in range(max(far + 1, gate_w), min(far + 4, C)):
            if P.solid[R - 2, c] or P.solid[R - 3, c]:
                for rr in (R - 3, R - 2):
                    if P.solid[rr, c]:
                        B.g[rr, c] = -1
                        grid[rr, c] = inner_bg
                break
        P = LPlan(K, grid, ladders=lad)
    if not path:
        return None
    cast = Cast(P, B)
    cast.try_walk('alex_walk', c0, R - 2, over_decor=True)
    for c in range(C - 3, C - 12, -1):
        if cast.try_walk('stone_head', c, R - 2, flip=True):
            B.notes.append(('BOSS: JANKEN MATCH', c + 0.5, R - 5))
            break
    pool = tiers(tier, [(1, ['ghost', 'flame']), (3, ['monkey', 'ghost']), (4, ['flame'])])
    n = 2 + tier
    tries = list(range(gate_w + 2, C - 8))
    rng.shuffle(tries)
    for c in tries:
        if n <= 0:
            break
        for r in range(R - 2, 1, -1):
            if P.stand(r, c) and not P.lad[r, c] and not P.lad[r + 1, c]:
                if cast.try_walk(rng.choice(pool), c, r, flip=True):
                    n -= 1
                break
    for _ in range(100):
        if cast.try_float('bat', rng.randint(gate_w + 2, C - 4) * 16, rng.randint(3, 8) * 16, flip=True):
            break
    pic = K.picture(grid)
    cast.draw(pic)
    B.notes.append(('CASTLE GATE', 8, 3))
    sub = 'RADACTIAN CASTLE TILES  SEED %d  %d BLOCKS  %d SEAMS GIVEN' % (seed, C, bad)
    return finish(pic, P, path, B, items, [], cast, 'RANDOM STAGE %d-5: CASTLE' % tier, sub, tier, font,
                  info=dict(tier=tier, length=C, seams_given=bad, sprites=len(cast.placed)))


def overview(sfx, names):
    W = 2400
    ims = [Image.open(os.path.join(RL, n + sfx + '.png')) for n in names]
    rows = [im.resize((W, int(im.height * W / im.width)), Image.LANCZOS) for im in ims]
    climb_ = Image.open(os.path.join(RL, 'r2_climb' + sfx + '.png'))
    H = sum(r.height + 12 for r in rows)
    ch = climb_.resize((int(climb_.width * H / climb_.height), H), Image.LANCZOS)
    out = Image.new('RGB', (W + ch.width + 12, H), (16, 16, 24))
    y = 0
    for r in rows:
        out.paste(r, (0, y))
        y += r.height + 12
    out.paste(ch, (W + 12, 0))
    save(out, 'r2_overview%s.png' % sfx)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--seed', type=int, default=7)
    ap.add_argument('--pack', action='store_true')
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    font = Font()
    pack = (load_pack()[0], None) if a.pack else None
    sfx = '_16' if a.pack else ''
    only = a.only.split(',') if a.only else None
    jobs = [('walk', lambda s: horizontal('walk', s, font, pack)),
            ('walk_b', lambda s: horizontal('walk', s + 100, font, pack)),
            ('walk_c', lambda s: horizontal('walk', s + 200, font, pack)),
            ('bike', lambda s: horizontal('bike', s, font, pack)),
            ('water', lambda s: water(s, font, pack)),
            ('sky', lambda s: sky(s, font, pack)),
            ('castle', lambda s: castle(s, font, pack)),
            ('climb', lambda s: climb(s, font, pack))]
    for name, fn in jobs:
        if only and name not in only:
            continue
        if a.pack and name in ('walk_b', 'walk_c'):
            continue
        for s in range(a.seed, a.seed + 30):
            r = fn(s)
            if r:
                if name == 'climb':
                    save(r[0], 'r2_climb%s.png' % sfx)
                    print('proc: climb seed', s, r[1])
                else:
                    save(r[0], 'r2_%s%s.png' % (name, sfx))
                    save(r[1], 'r2_%s%s_ann.png' % (name, sfx))
                    print('proc:', name, 'seed', s, r[2])
                break
        else:
            print('proc:', name, 'no level in 30 seeds')
    if not only:
        overview(sfx, ['r2_walk', 'r2_bike', 'r2_water', 'r2_sky', 'r2_castle'])


if __name__ == '__main__':
    main()
