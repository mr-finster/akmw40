#!/usr/bin/env python3

import argparse
import heapq
import os
import random
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from levels import Level, ROOT
from font import Font

RL = os.path.join(ROOT, 'build', 'randlevel')
SC = 2

BLOCK = 16
JUMP_UP = 3
JUMP_ACROSS = 5
GAP_MAX = 5

try:
    UI = ImageFont.truetype('/usr/share/fonts/opentype/inter/Inter-Bold.otf', 22)
    UI_S = ImageFont.truetype('/usr/share/fonts/opentype/inter/Inter-Bold.otf', 16)
    UI_L = ImageFont.truetype('/usr/share/fonts/opentype/inter/Inter-Bold.otf', 30)
except OSError:
    UI = UI_S = UI_L = ImageFont.load_default()


def sprite(name):
    p = os.path.join(RL, 'sprites', name + '.png')
    return np.array(Image.open(p).convert('RGBA'))


class Blocks:
    REF = {'star': 6, 'qbox': 26, 'skull': 7, 'bag': 4, 'rock': 5, 'stone': 3}

    def __init__(self, pack=None):
        self.src = Level(6)
        tile_pack(self.src, pack)

    def id(self, L, kind):
        ref = self.src.tiles[self.REF[kind]].astype(int)
        best, bi = 1e9, None
        for i, t in enumerate(L.tiles):
            d = np.abs(t.astype(int) - ref).mean()
            if d < best:
                best, bi = d, i
        if best < 6:
            return bi
        return add_tile(L, self.src.tiles[self.REF[kind]], solid=kind not in ('bag',), special=1)


def add_tile(L, img, solid, special):
    L.tiles.append(img.copy())
    L.solid = np.append(L.solid, solid)
    L.special = np.append(L.special, special)
    L.empty = np.append(L.empty, False)
    return len(L.tiles) - 1


def tile_pack(L, pack):
    if pack is None:
        return
    keys, vals = pack
    out = []
    for t in L.tiles:
        t = t.copy()
        for r in (0, 8):
            for c in (0, 8):
                v = keys.get(t[r:r + 8, c:c + 8].tobytes())
                if v is not None:
                    t[r:r + 8, c:c + 8] = v
        out.append(t)
    L.tiles = out
    bgcell = np.tile(L.bg, (8, 8, 1)).astype(np.uint8).tobytes()
    if bgcell in keys:
        L.bg = keys[bgcell][0, 0]


def pack_sky(pic, bg, land=True):
    d = os.path.join(ROOT, 'build', 'pack', 'backdrops')
    if not os.path.exists(os.path.join(d, 'b30_l0_0.png')):
        return pic
    H, W = pic.shape[:2]
    back = np.zeros((H, W, 3), np.uint8)
    grad = np.array(Image.open(os.path.join(d, 'b30_l0_0.png')).convert('RGB'))[:, 0]
    sh = 224 - 192
    for y in range(H):
        back[y] = grad[min(223, max(0, y % 192 + sh - 8))] if H <= 200 else grad[min(223, 24 + y * 160 // H)]
    if land and H <= 200:
        for k, bottom in ((1, 92), (2, 104), (3, 118), (4, 136), (5, 160), (6, 192)):
            lay = np.array(Image.open(os.path.join(d, 'b30_l0_%d.png' % k)).convert('RGBA'))
            h, w = lay.shape[:2]
            for x0 in range(0, W, w):
                y0 = bottom - h
                sub = lay[:, :min(w, W - x0)]
                m = sub[..., 3] > 0
                reg = back[y0:bottom, x0:x0 + sub.shape[1]]
                reg[m] = sub[m][:, :3]
    m = (pic == bg).all(axis=2)
    out = pic.copy()
    out[m] = back[m]
    return out


def load_pack():
    p = os.path.join(RL, 'pack16.npz')
    if not os.path.exists(p):
        sys.exit('gen: no %s: run extract.py after tools/pack/make16.sh' % p)
    z = np.load(p)
    return {k.tobytes(): v for k, v in zip(z['keys'], z['vals'])}, None


def stitch(L, rows, n, rng, start=0, end=True, seg=(6, 16), cols=None, k=2, breaks=()):
    g = L.ids[rows][:, cols[0]:cols[1]] if cols else L.ids[rows]
    C = g.shape[1]
    sig = [g[:, c].tobytes() for c in range(C)]
    ctx = {}
    key = (lambda c: sig[c - 1] + sig[c]) if k == 2 else (lambda c: sig[c])
    for c in range(1, C - 1):
        ctx.setdefault(key(c), []).append(c)
    out = [start, start + 1]
    seams, used = [], {start // 8}
    p, run = start + 1, 2
    want = rng.randint(*seg)
    finishing = False
    while True:
        left = n - len(out)
        if not end and left <= 0:
            break
        if end and p == C - 1:
            break
        cand = [q for q in ctx.get(key(p), []) if abs(q - p) > 6]
        if end and not finishing and left < 40:
            fin = [q for q in cand if abs((C - 1 - q) - left) <= 10 and q > C - 60]
            if fin and run >= 3:
                p = rng.choice(fin)
                seams.append(len(out))
                finishing = True
            elif left < -12:
                return None
        elif not finishing and [q for q in cand if 24 < q < C - 40] and (run >= want or p >= C - 2):
            ok = [q for q in cand if q < C - 40]
            fresh = [q for q in ok if q // 8 not in used and q > 24] or [q for q in ok if q > 24]
            p = rng.choice(fresh)
            seams.append(len(out))
            used.add(p // 8)
            run, want = 0, rng.randint(*seg)
        if p + 1 in breaks:
            ok = [q for q in cand if q + 1 not in breaks]
            if not ok:
                return None
            p = rng.choice(ok)
            seams.append(len(out))
            run, want = 0, rng.randint(*seg)
        p += 1
        run += 1
        if p >= C:
            return None
        out.append(p)
    if end and abs(len(out) - n) > 12:
        return None
    return [c + (cols[0] if cols else 0) for c in out], seams


def build_grid(L, rows, colseq):
    return L.ids[rows][:, colseq].copy()


class Plan:
    def __init__(self, L, g, swim=False, ride=False):
        self.g = g
        self.R, self.C = g.shape
        self.ride = ride
        self.solid = L.solid[g].copy()
        for i in getattr(L, 'passable', ()):
            self.solid &= g != i
        self.special = L.special[g] > 0
        self.brk = self.solid & self.special
        for i in getattr(L, 'unbreakable', ()):
            self.brk &= g != i
        self.hazard = self.special & ~self.solid
        for i in getattr(L, 'pickups', ()):
            self.hazard &= g != i
        self.swim = swim

    def free(self, r, c):
        return 0 <= c < self.C and (r < 0 or (r < self.R and not self.solid[r, c]))

    def stand(self, r, c):
        return (0 < r < self.R - 1 and 0 <= c < self.C and self.free(r, c) and self.free(r - 1, c) and
                self.solid[r + 1, c] and not self.hazard[r, c])

    def arc(self, r, c, r2, c2):
        p = self._arc(r, c, r2, c2)
        if p is None and r2 < r:
            ok = all(self.free(y, c) and self.free(y - 1, c) for y in range(r - 1, r2 - 1, -1))
            step = 1 if c2 > c else -1
            ok = ok and all(self.free(r2 - 1, x) and self.free(r2 - 2, x) for x in range(c, c2 + step, step))
            if ok:
                n = 8
                p = [(r - (r - r2 + 1) * (1 - (1 - i / n) ** 2), c) for i in range(1, n + 1)]
                p += [(r2 - 1 + (i / 4) ** 2, c + (c2 - c) * i / 4) for i in range(1, 5)]
        return p

    def _arc(self, r, c, r2, c2):
        top = min(r, r2) - 1 if r - r2 < JUMP_UP else r2
        top = max(top, r - JUMP_UP)
        pts = []
        for i in range(1, 15):
            t = i / 15
            y = (1 - t) ** 2 * r + 2 * (1 - t) * t * (2 * top - (r + r2) / 2) + t ** 2 * r2
            x = c + (c2 - c) * t
            pts.append((y, x))
            yi, xi = int(round(y)), int(round(x))
            if not (self.free(yi, xi) and self.free(yi - 1, xi)):
                return None
        return pts

    def moves(self, r, c):
        for d in (-1, 1):
            c2 = c + d
            if self.stand(r, c2):
                yield (r, c2), 1, ('walk', None)
            elif 0 <= c2 < self.C and 0 < r < self.R - 1 and self.solid[r + 1, c2] and \
                    (self.brk[r, c2] or self.free(r, c2)) and (self.brk[r - 1, c2] or self.free(r - 1, c2)) and \
                    (self.brk[r, c2] or self.brk[r - 1, c2]):
                yield (r, c2), 1.3 if self.ride else 4, ('punch', None)
            elif self.free(r, c2) and self.free(r - 1, c2):
                y = r
                while y + 1 < self.R and self.free(y + 1, c2):
                    y += 1
                if self.stand(y, c2):
                    yield (y, c2), 3 + 0.8 * (y - r), ('fall', None)
        for dc in range(-JUMP_ACROSS - 1, JUMP_ACROSS + 2):
            for dr in range(-JUMP_UP, 9):
                if dc == 0 or (abs(dc) == 1 and dr == 0):
                    continue
                lim = JUMP_ACROSS + 1 + (max(dr, 0) // 2) if dr >= 0 else (JUMP_ACROSS if dr > -JUMP_UP else 3)
                if abs(dc) > lim:
                    continue
                r2, c2 = r + dr, c + dc
                if not self.stand(r2, c2):
                    continue
                pts = self.arc(r, c, r2, c2)
                if pts:
                    yield (r2, c2), 2 + abs(dc) * 0.9 + max(-dr, 0) * 0.5, ('jump', pts)

    def route(self, start, goal):
        dist, prev = {start: 0}, {}
        q = [(0, start)]
        best = None
        while q:
            d, n = heapq.heappop(q)
            if d > dist.get(n, 1e9):
                continue
            if goal(*n):
                best = n
                break
            for m, cost, how in self.moves(*n):
                nd = d + cost
                if nd < dist.get(m, 1e9):
                    dist[m] = nd
                    prev[m] = (n, how)
                    heapq.heappush(q, (nd, m))
        if best is None:
            return None, dist
        path = []
        n = best
        while n in prev:
            p, how = prev[n]
            path.append((p, n, how))
            n = p
        return path[::-1], dist

    def flow(self, start, goal, avoid=None):
        R, C = self.R, self.C
        ok = ~self.solid
        if avoid is not None:
            ok &= ~avoid
        dist, prev = {start: 0}, {}
        q = [(0, start)]
        while q:
            d, n = heapq.heappop(q)
            if goal(*n):
                path = [n]
                while n in prev:
                    n = prev[n]
                    path.append(n)
                return path[::-1]
            r, c = n
            for dr, dc in ((0, 1), (1, 0), (-1, 0), (0, -1), (1, 1), (-1, 1), (1, -1), (-1, -1)):
                r2, c2 = r + dr, c + dc
                if 0 <= r2 < R and 0 <= c2 < C and ok[r2, c2]:
                    near = sum(1 for a in (-1, 0, 1) for b in (-1, 0, 1)
                               if 0 <= r2 + a < R and 0 <= c2 + b < C and not ok[r2 + a, c2 + b])
                    nd = d + (1.4 if dr and dc else 1) + 0.6 * near + (0.15 if dc < 0 else 0)
                    if nd < dist.get((r2, c2), 1e9):
                        dist[(r2, c2)] = nd
                        prev[(r2, c2)] = n
                        heapq.heappush(q, (nd, (r2, c2)))
        return None


def paste(img, spr, x, y, flip=False, alpha=1.0):
    if flip:
        spr = spr[:, ::-1]
    h, w = spr.shape[:2]
    x, y = int(x), int(y)
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(img.shape[1], x + w), min(img.shape[0], y + h)
    if x1 <= x0 or y1 <= y0:
        return
    s = spr[y0 - y:y1 - y, x0 - x:x1 - x]
    m = s[..., 3] > 0
    if alpha >= 1:
        img[y0:y1, x0:x1][m] = s[m][:, :3]
    else:
        reg = img[y0:y1, x0:x1]
        reg[m] = (reg[m] * (1 - alpha) + s[m][:, :3] * alpha).astype(np.uint8)


def stand_sprite(img, spr, c, r, dx=0, flip=False):
    h, w = spr.shape[:2]
    paste(img, spr, c * 16 + 8 - w // 2 + dx, (r + 1) * 16 - h, flip)


def up(img):
    return Image.fromarray(img).resize((img.shape[1] * SC, img.shape[0] * SC), Image.NEAREST)


class Ann:
    def __init__(self, pic):
        self.im = pic.convert('RGBA')
        self.ov = Image.new('RGBA', self.im.size, (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.ov)

    def dashed_box(self, r, c, colour=(255, 255, 255, 255), w=3, label=None):
        x0, y0 = c * 16 * SC, r * 16 * SC
        x1, y1 = x0 + 16 * SC - 1, y0 + 16 * SC - 1
        self.d.rectangle([x0, y0, x1, y1], fill=(255, 255, 255, 50))
        for a in range(0, 32, 8):
            for (p, q) in (((x0 + a, y0), (x0 + a + 4, y0)), ((x0 + a, y1), (x0 + a + 4, y1)),
                           ((x0, y0 + a), (x0, y0 + a + 4)), ((x1, y0 + a), (x1, y0 + a + 4))):
                self.d.line([p, q], fill=colour, width=w)
        if label:
            self.tag(x0 + 16 * SC // 2, y0 - 4, label, anchor='md')

    def ring(self, x, y, rad, colour, w=3):
        self.d.ellipse([x - rad, y - rad, x + rad, y + rad], outline=colour, width=w)

    def tag(self, x, y, text, colour=(255, 255, 255, 255), bg=(0, 0, 0, 200), anchor='mm', font=None):
        font = font or UI_S
        bb = self.d.textbbox((x, y), text, font=font, anchor=anchor)
        self.d.rounded_rectangle([bb[0] - 5, bb[1] - 3, bb[2] + 5, bb[3] + 3], radius=5, fill=bg)
        self.d.text((x, y), text, font=font, fill=colour, anchor=anchor)

    def path(self, pts, colour=(255, 230, 40, 255), w=5):
        if len(pts) < 2:
            return
        self.d.line(pts, fill=(0, 0, 0, 200), width=w + 4, joint='curve')
        self.d.line(pts, fill=colour, width=w, joint='curve')

    def arrow(self, a, b, colour=(255, 230, 40, 255)):
        import math
        ang = math.atan2(b[1] - a[1], b[0] - a[0])
        L = 16
        p1 = (b[0] - L * math.cos(ang - 0.45), b[1] - L * math.sin(ang - 0.45))
        p2 = (b[0] - L * math.cos(ang + 0.45), b[1] - L * math.sin(ang + 0.45))
        self.d.polygon([b, p1, p2], fill=colour, outline=(0, 0, 0, 255))

    def done(self):
        return Image.alpha_composite(self.im, self.ov).convert('RGB')


def path_points(path):
    pts = []

    def px(r, c):
        return (c * 16 + 8) * SC, ((r + 1) * 16 - 12) * SC
    for (a, b, (how, arc)) in path:
        if not pts:
            pts.append(px(*a))
        if how == 'jump':
            for (y, x) in arc:
                pts.append(((x * 16 + 8) * SC, ((y + 1) * 16 - 12) * SC))
        elif how == 'fall':
            pts.append(((b[1] * 16 + 8) * SC, ((a[0] + 1) * 16 - 12) * SC))
            pts.append(px(*b))
        else:
            pts.append(px(*b))
    return pts


def banner(img, title, sub, font, tier=None):
    W = img.width
    head = np.zeros((40, W // SC, 3), np.uint8)
    font.draw(head, 8, 6, title, (255, 255, 255))
    font.draw(head, 8, 22, sub, (255, 214, 85))
    if tier is not None:
        t = 'TIER %d' % tier
        x = W // SC - 8 - 8 * len(t) - 8 * 6
        font.draw(head, x, 6, t, (255, 255, 255))
        cols = [(85, 255, 85), (255, 255, 85), (255, 170, 0), (255, 85, 85)]
        for i in range(4):
            col = cols[i] if i < tier else (60, 60, 60)
            head[8:14, x + 8 * len(t) + 8 + i * 12: x + 8 * len(t) + 8 + i * 12 + 9] = col
    out = Image.new('RGB', (W, img.height + 40 * SC))
    out.paste(up(head), (0, 0))
    out.paste(img, (0, 40 * SC))
    return out


def legend(img, items, font):
    out = Image.new('RGB', (img.width, img.height + 44), (16, 16, 24))
    out.paste(img, (0, 0))
    d = ImageDraw.Draw(out)
    x = 14
    y = img.height + 22
    for sw, text in items:
        if sw == 'path':
            d.line([(x, y), (x + 34, y)], fill=(0, 0, 0), width=9)
            d.line([(x, y), (x + 34, y)], fill=(255, 230, 40), width=5)
        elif sw == 'hidden':
            d.rectangle([x + 6, y - 12, x + 30, y + 12], outline=(255, 255, 255), width=2)
        elif isinstance(sw, tuple):
            d.ellipse([x + 6, y - 12, x + 30, y + 12], outline=sw, width=4)
        x += 42
        d.text((x, y), text, font=UI_S, fill=(235, 235, 235), anchor='lm')
        x += d.textlength(text, font=UI_S) + 28
    return out


def floor_rows(P):
    out = []
    for c in range(P.C):
        rr = [r for r in range(P.R - 2, 0, -1) if P.stand(r, c)]
        out.append(rr[0] if rr else -1)
    return out


HCFG = {
    'walk': dict(n=6, rows=(0, 12), end=True, length=96, k=1, alex='alex_walk', walls=2, wall='star', tier=2,
                 floor=['scorpion', 'frog', 'scorpion', 'red_bird'], air=['pterodactyl', 'flyer'], nfloor=5,
                 name='VILLAGE OF NAMUI', title='RANDOM STAGE 2-1: ON FOOT'),
    'bike': dict(n=2, rows=(0, 12), end=True, length=96, alex='alex_bike', walls=1, wall='rock', tier=1, ride=True,
                 floor=['scorpion', 'scorpion', 'monkey'], air=['pterodactyl'], nfloor=4,
                 name='MT ETERNAL 2', title='RANDOM STAGE 1-2: BIKE ROUTE'),
    'castle': dict(n=11, rows=(23, 36), bands=[(11, 24), (35, 48)], end=False, length=80, alex='alex_walk', walls=1, wall='star', tier=4,
                   floor=['ghost', 'monkey', 'flame', 'ghost'], air=[], nfloor=5, castle=True,
                   name='RADACTIAN CASTLE', title='RANDOM STAGE 4-3: CASTLE'),
}


def ladders(L):
    out = []
    for i in range(len(L.keys)):
        if L.solid[i] and L.special[i]:
            m = L.ids == i
            if (m[1:] & m[:-1]).sum() >= 4:
                out.append(i)
    return out


def horizontal(kind, seed, font, pack, blocks):
    cfg = HCFG[kind]
    rng = random.Random(seed)
    L = Level(cfg['n'])
    tile_pack(L, pack)
    rows = slice(*cfg['rows'])
    length = cfg['length']
    src = L.ids[rows]
    breaks = ()
    if cfg.get('bands'):
        parts = [L.ids[a:b] for a, b in [cfg['rows']] + cfg['bands']]
        breaks = set(np.cumsum([p.shape[1] for p in parts])[:-1])
        src = np.hstack(parts)

    class S:
        ids = src
    for attempt in range(200):
        s = stitch(S, slice(None), length, rng, start=0, seg=(8, 20) if not cfg.get('castle') else (6, 14),
                   end=cfg['end'], k=cfg.get('k', 2), breaks=breaks)
        if s:
            break
    else:
        return None
    colseq, seams = s
    g = src[:, colseq].copy()
    ids = {k: blocks.id(L, k) for k in ('star', 'qbox', 'skull', 'bag')}
    L.unbreakable = [blocks.id(L, 'stone')]
    L.passable = ladders(L) if cfg.get('castle') else []
    L.pickups = [ids['bag']]
    vals, cnt = np.unique(g[~L.solid[g]], return_counts=True)
    bgid = vals[cnt.argmax()]
    opened = []
    if cfg.get('castle'):
        for it in range(25):
            P = Plan(L, g)
            path, dist = P.route((g.shape[0] - 2, 2), lambda r, c: c >= P.C - 2)
            if path:
                break
            far = max(n[1] for n in dist)
            frow = max(n[0] for n in dist if n[1] == far)
            for c in range(far + 1, min(far + 4, P.C)):
                if P.solid[frow, c] or P.solid[frow - 1, c]:
                    for r in (frow - 1, frow):
                        if P.solid[r, c]:
                            g[r, c] = bgid
                    opened.append((frow, c))
                    break
            else:
                break
    P = Plan(L, g)
    fl = floor_rows(P)
    hidden, walls, items, bags = [], [], [], []
    pits = []
    c = 0
    while c < len(fl):
        if fl[c] < 0:
            e = c
            while e < len(fl) and fl[e] < 0:
                e += 1
            pits.append((c, e))
            c = e
        c += 1
    grow = []
    for (a, e) in pits:
        w = e - a
        if 2 <= w < GAP_MAX and rng.random() < 0.7:
            grow.append((a + w // 2, min(GAP_MAX - w, rng.randint(1, 2))))
    for (c, k) in sorted(grow, reverse=True):
        g = np.concatenate([g[:, :c + 1]] + [g[:, c:c + 1]] * k + [g[:, c + 1:]], axis=1)
    g = g[:, :length]
    P = Plan(L, g)
    fl = floor_rows(P)
    flat = [c for c in range(20 if cfg.get('castle') else 6, len(fl) - 8)
            if fl[c] > 0 and all(fl[c + d] == fl[c] for d in range(-2, 3))]
    rng.shuffle(flat)
    taken = set()

    def clear(c, r0, r1, w=1):
        return all(0 <= cc < P.C and 0 <= r and g[r, cc] == bgid for r in range(r0, r1 + 1) for cc in range(c, c + w))

    for c in flat:
        if len(walls) >= cfg['walls']:
            break
        r = fl[c]
        if any(abs(c - t) < 10 for t in taken) or not clear(c, r - 3, r):
            continue
        h = 3 if cfg['wall'] == 'star' else 2
        for i in range(h):
            g[r - i, c] = ids['star'] if cfg['wall'] == 'star' else blocks.id(L, 'rock')
        walls.append((c, r, h))
        taken.add(c)
    for c in flat:
        if len(items) >= 4:
            break
        r = fl[c] - 3
        if any(abs(c - t) < 7 for t in taken) or not clear(c - 1, r - 1, r, 4):
            continue
        row = rng.choice([['star', 'qbox', 'star'], ['qbox', 'skull', 'qbox'], ['star', 'skull', 'star', 'qbox'],
                          ['bag', 'star', 'bag']])
        for i, k in enumerate(row):
            if 0 <= c + i < P.C:
                g[r, c + i] = ids[k]
                items.append((r, c + i, k))
        taken.add(c)
    for c in flat:
        if len(hidden) >= 3:
            break
        r = fl[c] - rng.choice([2, 3])
        if any(abs(c - t) < 5 for t in taken) or not clear(c, r - 1, r + 1):
            continue
        hidden.append((r, c, rng.choice(['1UP', 'RING', '$100', 'CAPSULE', 'GHOST'])))
        taken.add(c)
    P = Plan(L, g, ride=cfg.get('ride', False))
    fl = floor_rows(P)
    c0 = next(c for c in range(len(fl)) if fl[c] > 0)
    path, dist = P.route((fl[c0], c0), lambda r, c: c >= P.C - 3)
    if path is None:
        return None
    pic = L.picture(g)
    if pack is not None and not cfg.get('castle'):
        pic = pack_sky(pic, L.bg)
    enemies = []
    floorc = [c for c in range(12, P.C - 10) if fl[c] > 0 and fl[c - 1] == fl[c] == fl[c + 1] and c not in taken
              and all(abs(c - w[0]) > 2 for w in walls)]
    rng.shuffle(floorc)
    for c in floorc[:cfg['nfloor']]:
        enemies.append((rng.choice(cfg['floor']), c, fl[c]))
    air = cfg['air']
    for c in (sorted(rng.sample(range(20, P.C - 12), 3)) if air else []):
        r = max(1, (fl[c] if fl[c] > 0 else 9) - rng.randint(4, 6))
        enemies.append((rng.choice(air), c, r))
    for (e, c, r) in enemies:
        s = sprite(e)
        if e in ('pterodactyl', 'flyer'):
            paste(pic, s, c * 16, r * 16, flip=True)
        else:
            stand_sprite(pic, s, c, r, flip=True)
    alex = sprite(cfg['alex'])
    stand_sprite(pic, alex, c0 + 1, fl[c0 + 1])
    ce = next(c for c in range(P.C - 4, 0, -1) if fl[c] > 0)
    stand_sprite(pic, sprite('stone_head' if cfg.get('castle') else 'riceball'), ce, fl[ce], flip=bool(cfg.get('castle')))
    plain = up(pic)
    A = Ann(plain)
    pts = path_points(path)
    A.path(pts)
    A.arrow(pts[-2], pts[-1])
    for (a, b, (how, arc)) in path:
        if how == 'punch':
            A.tag((b[1] * 16 + 8) * SC, (b[0] - 2) * 16 * SC, 'RIDE THROUGH' if cfg.get('ride') else 'PUNCH',
                  colour=(255, 255, 255, 255), bg=(200, 40, 40, 230))
    for (r, c, what) in hidden:
        A.dashed_box(r, c, label='hidden ?: ' + what)
    for (r, c, k) in items:
        if k in ('qbox', 'skull', 'bag'):
            col = {'qbox': (255, 230, 40, 255), 'skull': (255, 80, 80, 255), 'bag': (120, 255, 120, 255)}[k]
            A.ring((c * 16 + 8) * SC, (r * 16 + 8) * SC, 20, col)
    for (c, r, h) in walls:
        A.tag((c * 16 + 8) * SC, (r - h - 1) * 16 * SC + 8, 'STAR WALL' if cfg['wall'] == 'star' else 'ROCK WALL',
              bg=(140, 60, 160, 230))
    for (r, c) in opened:
        A.d.rectangle([c * 16 * SC, (r - 1) * 16 * SC, (c + 1) * 16 * SC - 1, (r + 1) * 16 * SC - 1],
                      outline=(80, 255, 255, 255), width=3)
    for s_ in seams:
        x = s_ * 16 * SC
        for y in range(0, plain.height, 14):
            A.d.line([(x, y), (x, y + 6)], fill=(255, 255, 255, 110), width=2)
    A.tag((ce * 16 + 8) * SC, (fl[ce] - 2) * 16 * SC - 10, 'BOSS: JANKEN MATCH' if cfg.get('castle') else
          'GOAL: RICE BALL', bg=(30, 120, 30, 230) if not cfg.get('castle') else (160, 30, 30, 230))
    A.tag((c0 * 16 + 30) * SC, (fl[c0] - 2) * 16 * SC - 6, 'START', bg=(30, 30, 160, 230))
    for (a, e) in pits:
        if e - a >= 2:
            A.tag(((a + e) / 2 * 16) * SC, (P.R - 1) * 16 * SC + 8, 'PIT %d' % (e - a), bg=(160, 30, 30, 230))
    ann = A.done()
    tier = cfg['tier']
    name = cfg['name']
    info = dict(seams=len(seams), hidden=len(hidden), walls=len(walls), items=len(items),
                pits=[(e - a) for a, e in pits], route=len(path), enemies=len(enemies), opened=len(opened))
    sub = '%s TILES  SEED %d  %d CHUNKS' % (name, seed, len(seams) + 1)
    title = cfg['title']
    plain = banner(plain, title, sub, font, tier)
    ann = banner(ann, title + '  (MAP NOTES)', sub, font, tier)
    ann = legend(ann, [('path', 'critical path (planner, Alex\'s measured jump)'), ('hidden', 'hidden ? box'),
                       ((255, 230, 40), '? box'), ((255, 80, 80), 'skull box (ghost!)'), ((120, 255, 120), 'money'),
                       (None, 'dashes: chunk seams')] +
                 ([((80, 255, 255), 'doorway opened')] if opened else []), font)
    return plain, ann, info


def climb(seed, font, pack, blocks):
    rng = random.Random(seed)
    L = Level(1)
    tile_pack(L, pack)
    src = L.ids[:107, :16]
    top = src[:8]
    shaft = src[48:]

    class T:
        ids = shaft.T
    want_rows = 46
    for attempt in range(200):
        s = stitch(T, slice(None), want_rows, rng, start=1, seg=(5, 12))
        if s:
            break
    else:
        return None
    out, seams = s
    seams = [x + 8 for x in seams] + [8]
    g = np.vstack([top, shaft[out]])
    rock = L.ids[119, 0]
    g = np.vstack([g, np.full((2, 16), rock)])
    g[-2, 1:15] = L.ids[118, 1]
    g[-2, 0] = g[-1, 0] = rock
    L2 = Level(2)
    tile_pack(L2, pack)
    hut = L2.ids[5:10, 4:9]
    hut_ids = np.vectorize(lambda i: add_tile(L, L2.tiles[i], bool(L2.solid[i]), int(L2.special[i])))(hut)
    g[2:7, 11:16] = np.where(L2.ids[5:10, 4:9] == L2.ids[0, 0], g[2:7, 11:16], hut_ids)
    door = (6, 13)
    L.pickups = [blocks.id(L, 'bag')] + list(np.unique(hut_ids))
    left, mid, right = L.ids[10, 6], L.ids[10, 7], L.ids[10, 10]
    P = Plan(L, g)
    goal = lambda r, c: (r, c) == door
    start = (g.shape[0] - 3, 3)
    added = []
    path = None
    for it in range(40):
        P = Plan(L, g)
        path, dist = P.route(start, goal)
        if path:
            break
        best = min(n[0] for n in dist)
        placed = False
        for (tr, tc) in sorted(dist, key=lambda n: (n[0], rng.random()))[:12]:
            for dr in (3, 2):
                r = tr - dr + 1
                if r < 3:
                    continue
                for cc, w in sorted(((x, w) for x in range(1, 14) for w in (4, 3, 2)),
                                    key=lambda xw: abs(xw[0] - tc) + rng.random()):
                    if cc + w > 15 or not (cc - 3 <= tc <= cc + w + 2):
                        continue
                    if all(not P.solid[rr, x] for rr in range(r - 2, r + 1) for x in range(cc, cc + w)):
                        old = g[r, cc:cc + w].copy()
                        g[r, cc] = left
                        g[r, cc + 1:cc + w - 1] = mid
                        g[r, cc + w - 1] = right
                        P2 = Plan(L, g)
                        _, d2 = P2.route(start, goal)
                        if d2 and min(n[0] for n in d2) < best:
                            added.append((r, cc, w))
                            placed = True
                            break
                        g[r, cc:cc + w] = old
                if placed:
                    break
            if placed:
                break
        if not placed:
            return None
    if not path:
        return None
    pic = L.picture(g)
    if pack is not None:
        pic = pack_sky(pic, L.bg, land=False)
    stand_sprite(pic, sprite('alex_stand'), start[1], start[0])
    ys = sorted(rng.sample(range(10, g.shape[0] - 8), 4))
    for y in ys:
        x = rng.randint(1, 13)
        if not P.solid[y, x] and not P.solid[y, x + 1]:
            paste(pic, sprite('pterodactyl' if y % 2 else 'red_bird'), x * 16, y * 16, flip=bool(x > 7))
    plain = up(pic)
    A = Ann(plain)
    pts = path_points(path)
    A.path(pts)
    A.arrow(pts[-2], pts[-1])
    for (r, c, w) in added:
        A.d.rectangle([c * 16 * SC, r * 16 * SC, (c + w) * 16 * SC - 1, (r + 1) * 16 * SC - 1],
                      outline=(80, 255, 255, 255), width=3)
    A.tag((door[1] * 16 + 8) * SC, (door[0] - 5) * 16 * SC + 8, 'SHOP DOOR', bg=(200, 40, 140, 230))
    A.ring((door[1] * 16 + 8) * SC, (door[0] * 16 + 8) * SC, 22, (255, 120, 220, 255))
    for s_ in seams:
        y = (g.shape[0] - 2 - (want_rows - s_)) * 0 + s_ * 16 * SC
        for x in range(0, plain.width, 14):
            A.d.line([(x, y), (x + 6, y)], fill=(255, 255, 255, 110), width=2)
    A.tag(plain.width // 2, (g.shape[0] - 4) * 16 * SC, 'START: CLIMB UP', bg=(30, 30, 160, 230))
    ann = A.done()
    both = Image.new('RGB', (plain.width * 2 + 24, plain.height), (16, 16, 24))
    both.paste(plain, (0, 0))
    both.paste(ann, (plain.width + 24, 0))
    d = ImageDraw.Draw(both)
    sub = 'MT ETERNAL SHAFT  SEED %d  %d CHUNKS' % (seed, len(seams) + 1)
    out = banner(both, 'RANDOM STAGE 1-1: THE CLIMB', sub, font, 2)
    out = legend(out, [('path', 'critical path (up: jumps of 3 blocks max)'),
                       ((80, 255, 255), 'ledge the generator added'), ((255, 120, 220), 'shop door')], font)
    info = dict(rows=g.shape[0], seams=len(seams), ledges=len(added), route=len(path))
    return out, info


def flowlevel(kind, seed, font, pack, blocks):
    rng = random.Random(seed)
    n = {'water': 3, 'sky': 5}[kind]
    L = Level(n)
    tile_pack(L, pack)
    length = 80
    for attempt in range(200):
        s = stitch(L, slice(0, 12), length, rng, start=0, seg=(6, 16), k=1 if kind == 'water' else 2)
        if s:
            break
    else:
        return None
    colseq, seams = s
    g = build_grid(L, slice(0, 12), colseq)
    P = Plan(L, g, swim=True)
    hidden = []
    avoid = np.zeros_like(P.solid)
    avoid[:1, :] = kind == 'water'
    if kind == 'sky':
        avoid = np.zeros_like(P.solid)
        avoid[9:, :] = True
    sr = 4 if kind == 'sky' else 3
    start = next((sr + d, 1) for d in range(8) if not P.solid[sr + d, 1])
    path = P.flow(start, lambda r, c: c >= P.C - 2, avoid)
    if path is None:
        return None
    pic = L.picture(g)
    on = set(path)
    cand = [(r, c) for (r, c) in path[8:-8] if r > 1]
    rng.shuffle(cand)
    for (r, c) in cand:
        rr = r - 1 if kind == 'water' else r + 1
        if len(hidden) >= 2:
            break
        if 0 < rr < 11 and not P.solid[rr, c] and all(abs(c - h[1]) > 12 for h in hidden) and (rr, c) not in on:
            hidden.append((rr, c, rng.choice(['1UP', 'RING', '$100'])))
    enemies = []
    if kind == 'water':
        pool = ['fish', 'fish', 'merman', 'chain_snake']
    else:
        pool = ['flyer', 'pterodactyl', 'red_bird']
    spots = [(r, c) for (r, c) in path[10:-6]]
    for i in range(40):
        if len(enemies) >= 5:
            break
        r, c = spots[rng.randrange(len(spots))]
        r2 = r + rng.choice([-2, 2, -3, 3])
        if (0 if kind == 'sky' else 2) <= r2 < (9 if kind == 'sky' else 11) and not P.solid[r2, c]:
            enemies.append((rng.choice(pool), r2, c))
    for (e, r, c) in enemies:
        s = sprite(e)
        paste(pic, s, c * 16 + 8 - s.shape[1] // 2, r * 16 + 8 - s.shape[0] // 2, flip=True)
    alex = sprite('alex_swim' if kind == 'water' else 'alex_peticopter')
    paste(pic, alex, start[1] * 16, start[0] * 16 + 8 - alex.shape[0] // 2)
    if kind == 'water':
        P2 = Plan(L, g)
        P2.hazard[:] = False
        fl = floor_rows(P2)
        ce = next(c for c in range(P2.C - 3, 0, -1) if fl[c] > 0)
        stand_sprite(pic, sprite('riceball'), ce, fl[ce])
    plain = up(pic)
    A = Ann(plain)
    pts = [((c * 16 + 8) * SC, (r * 16 + 8) * SC) for (r, c) in path]
    sm = []
    for i in range(len(pts)):
        a = pts[max(0, i - 2):i + 3]
        sm.append((sum(p[0] for p in a) / len(a), sum(p[1] for p in a) / len(a)))
    A.path(sm, colour=(80, 255, 255, 255) if kind == 'sky' else (255, 230, 40, 255))
    A.arrow(sm[-3], sm[-1], colour=(80, 255, 255, 255) if kind == 'sky' else (255, 230, 40, 255))
    for (r, c, what) in hidden:
        A.dashed_box(r, c, label='hidden ?: ' + what)
    bag = blocks.id(L, 'bag')
    for (r, c) in zip(*np.nonzero(g == bag)):
        A.ring((c * 16 + 8) * SC, (r * 16 + 8) * SC, 18, (120, 255, 120, 255))
    q = blocks.id(L, 'qbox')
    for (r, c) in zip(*np.nonzero(g == q)):
        A.ring((c * 16 + 8) * SC, (r * 16 + 8) * SC, 20, (255, 230, 40, 255))
    for s_ in seams:
        x = s_ * 16 * SC
        for y in range(0, plain.height, 14):
            A.d.line([(x, y), (x, y + 6)], fill=(255, 255, 255, 110), width=2)
    if kind == 'sky':
        A.tag(plain.width // 3, 10 * 16 * SC + 14, 'THE SEA: DON\'T TOUCH', bg=(160, 30, 30, 230))
        A.tag(64 * SC, 2 * 16 * SC, 'PETICOPTER: SHOOT, FLY', bg=(30, 30, 160, 230))
    else:
        A.tag(120 * SC, 1 * 16 * SC + 10, 'SWIM: PUNCH FISH, AVOID OCTOPUS', bg=(30, 30, 160, 230))
        A.tag((ce * 16 + 8) * SC, (fl[ce] - 1) * 16 * SC - 10, 'GOAL', bg=(30, 120, 30, 230))
    ann = A.done()
    name = {'water': 'LAKE FATHOM', 'sky': 'LAKE FATHOM 2 SKY'}[kind]
    title = {'water': 'RANDOM STAGE 2-2: UNDERWATER', 'sky': 'RANDOM STAGE 3-1: PETICOPTER ROUTE'}[kind]
    sub = '%s TILES  SEED %d  %d CHUNKS' % (name, seed, len(seams) + 1)
    tier = 2 if kind == 'water' else 3
    plain = banner(plain, title, sub, font, tier)
    ann = banner(ann, title + '  (MAP NOTES)', sub, font, tier)
    leg = [('path', 'route (swim/fly, keeps a block from walls)' if kind == 'water' else 'flight route'),
           ('hidden', 'hidden ? box'), ((120, 255, 120), 'money bag'), ((255, 230, 40), '? box'),
           (None, 'dashes: chunk seams')]
    ann = legend(ann, leg, font)
    return plain, ann, dict(seams=len(seams), hidden=len(hidden), enemies=len(enemies), route=len(path))


def save(img, name):
    p = os.path.join(RL, name)
    img.save(p)
    print('gen:', p, '%dx%d' % img.size)
    return p


def overview(sfx):
    names = ['level_walk', 'level_bike', 'level_water', 'level_sky', 'level_castle']
    ims = [Image.open(os.path.join(RL, n + sfx + '.png')) for n in names]
    W = 2400
    rows = [im.resize((W, int(im.height * W / im.width)), Image.LANCZOS) for im in ims]
    climb = Image.open(os.path.join(RL, 'level_climb' + sfx + '.png'))
    side = [os.path.join(RL, 'runmap.png'), os.path.join(RL, 'shop.png')]
    H = sum(r.height + 12 for r in rows)
    ch = climb.resize((int(climb.width * H / climb.height), H), Image.LANCZOS)
    out = Image.new('RGB', (W + ch.width + 12, H), (16, 16, 24))
    y = 0
    for r in rows:
        out.paste(r, (0, y))
        y += r.height + 12
    out.paste(ch, (W + 12, 0))
    save(out, 'overview%s.png' % sfx)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--seed', type=int, default=7)
    ap.add_argument('--pack', action='store_true', help='draw the tiles with the 16-bit art pack')
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    font = Font()
    pack = load_pack()[0] if a.pack else None
    pk = (pack, None) if pack else None
    blocks = Blocks(pk)
    sfx = '_16' if a.pack else ''
    only = a.only.split(',') if a.only else None
    import runmap
    if not only or 'walk' in only or 'bike' in only or 'castle' in only:
        for kind in ('walk', 'bike', 'castle'):
            if only and kind not in only:
                continue
            for s in range(a.seed, a.seed + 40):
                r = horizontal(kind, s, font, pk, blocks)
                if r:
                    save(r[0], 'level_%s%s.png' % (kind, sfx))
                    save(r[1], 'level_%s%s_ann.png' % (kind, sfx))
                    print('gen:', kind, 'seed', s, r[2])
                    break
    for kind, fn in (('climb', climb), ('water', None), ('sky', None)):
        if only and kind not in only:
            continue
        for s in range(a.seed, a.seed + 40):
            if kind in ('water', 'sky'):
                r = flowlevel(kind, s, font, pk, blocks)
            else:
                r = fn(s, font, pk, blocks)
            if r:
                if kind == 'climb':
                    save(r[0], 'level_climb%s.png' % sfx)
                    print('gen: climb seed', s, r[1])
                else:
                    save(r[0], 'level_%s%s.png' % (kind, sfx))
                    save(r[1], 'level_%s%s_ann.png' % (kind, sfx))
                    print('gen:', kind, 'seed', s, r[2])
                break
    if not only:
        overview(sfx)
    if not only or 'map' in only:
        save(runmap.runmap(a.seed, font), 'runmap.png')
    if not only or 'shop' in only:
        save(runmap.shop(font), 'shop.png')


if __name__ == '__main__':
    main()
