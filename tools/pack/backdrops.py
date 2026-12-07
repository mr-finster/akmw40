"""
    python3 -I tools/pack/backdrops.py DUMP_DIR OUT_DIR
    python3 -I tools/pack/make_pack.py ... --backdrops OUT_DIR
"""

import os
import sys

import numpy as np
from PIL import Image, ImageFilter

DAC = np.array([0, 52, 87, 116, 144, 172, 206, 255])
LAND, HEAT, SHADE = 8, 16, 32
WAVE = 128
SCREEN = 256
NOTINT = 64
FARWATER = 512
SKY, LAKE, CAVE, FOREST, HALL, NIGHT = 0x30, 0x38, 0x01, 0x04, 0x25, 0x20
HALLS17 = 33
TABLET = 32
BLUE = (0, 0, 255)
B2 = np.array([[0.125, 0.625], [0.875, 0.375]])


def snap(a):
    idx = np.abs(np.asarray(a)[..., None].astype(float) - DAC).argmin(-1)
    return DAC[idx]


def md(r, g, b):
    return tuple(int(v) for v in snap(np.array([r, g, b], float)))


def lum(c):
    return 0.299 * float(c[0]) + 0.587 * float(c[1]) + 0.114 * float(c[2])


def mixc(a, b, t):
    return tuple(float(x) + (float(y) - float(x)) * t for x, y in zip(a, b))


def dump_path(dump, level, frame, kind):
    path = os.path.join(dump, "l%d" % level, "f%05d_%s.png" % (frame, kind))
    if os.path.exists(path):
        return path
    folder = os.path.join(dump, "l%d" % level)
    have = sorted(int(n[1:6]) for n in (os.listdir(folder) if os.path.isdir(folder) else [])
                  if n.startswith("f") and n.endswith("_%s.png" % kind))
    if not have:
        sys.exit("backdrops.py: no dumps of level %d in %s (did akrun's --dump-art run? see %s/akrun_l%d.log)"
                 % (level, folder, dump, level))
    near = min(have, key=lambda f: abs(f - frame))
    print("backdrops.py: level %d frame %d not dumped, using %d" % (level, frame, near), file=sys.stderr)
    return os.path.join(folder, "f%05d_%s.png" % (near, kind))


def cut(dump, level, frame, box, far=None):
    im = np.array(Image.open(dump_path(dump, level, frame, "bg")).convert("RGBA"))
    if far is None:
        v, n = np.unique(im[:, :, :3].reshape(-1, 3), axis=0, return_counts=True)
        far = v[n.argmax()]
    x0, y0, x1, y1 = box
    a = im[y0:y1, x0:x1].copy()
    a[(a[:, :, :3] == np.array(far)).all(-1)] = 0
    return a


def cut_sprite(dump, level, frame, box):
    if not os.path.isdir(os.path.join(dump, "l%d" % level)):
        return None
    path = dump_path(dump, level, frame, "spr")
    im = np.array(Image.open(path).convert("RGBA"))
    x0, y0, x1, y1 = box
    a = im[y0:y1, x0:x1].copy()
    a[a[:, :, 3] < 128] = 0
    return trim(a) if (a[:, :, 3] > 0).any() else None


def tint(a, toward, t):
    out = a.copy()
    m = out[:, :, 3] > 0
    out[:, :, :3][m] = snap(out[:, :, :3][m].astype(float) * (1 - t) + np.array(toward, float) * t)
    return out


def trim(a):
    m = a[:, :, 3] > 0
    if not m.any():
        return a
    ys, xs = np.where(m)
    return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def half_mask(a):
    h, w = a.shape[0] // 2, a.shape[1] // 2
    m = np.zeros((h, w), bool)
    dark = np.zeros((h, w))
    for y in range(h):
        for x in range(w):
            q = a[2 * y:2 * y + 2, 2 * x:2 * x + 2].reshape(4, 4)
            solid = [p for p in q if p[3] > 0]
            if len(solid) >= 2:
                m[y, x] = True
                dark[y, x] = np.mean([lum(p) for p in solid])
    return m, dark


def despeckle(m, smallest=4):
    m = m.copy()
    h, w = m.shape
    seen = np.zeros_like(m)
    for y0 in range(h):
        for x0 in range(w):
            if not m[y0, x0] or seen[y0, x0]:
                continue
            part, stack = [], [(y0, x0)]
            seen[y0, x0] = True
            while stack:
                y, x = stack.pop()
                part.append((y, x))
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        ny, nx = y + dy, x + dx
                        if 0 <= ny < h and 0 <= nx < w and m[ny, nx] and not seen[ny, nx]:
                            seen[ny, nx] = True
                            stack.append((ny, nx))
            if len(part) < smallest:
                for y, x in part:
                    m[y, x] = False
    return m


def silhouette(piece, colour, halve=True, light=None, shade=None, t=0.62):
    piece = trim(piece)
    if halve:
        h, w = piece.shape[0] // 2, piece.shape[1] // 2
        src = np.zeros((h, w, 4), np.uint8)
        for y in range(h):
            for x in range(w):
                q = piece[2 * y:2 * y + 2, 2 * x:2 * x + 2].reshape(4, 4)
                solid = [tuple(int(v) for v in p) for p in q if p[3] > 0]
                if len(solid) >= 2:
                    src[y, x] = max(set(solid), key=lambda c: (solid.count(c), -(c[0] * 3 + c[1] * 6 + c[2])))
    else:
        src = piece.copy()
    m = despeckle(src[:, :, 3] > 0)
    h, w = m.shape
    for x in range(w):
        ys = np.where(m[:, x])[0]
        for a, b in zip(ys, ys[1:]):
            if 1 < b - a <= 4:
                for y in range(a + 1, b):
                    m[y, x] = True
                    src[y, x] = src[a, x]
    lab = np.full(m.shape, -1, int)
    sizes = []
    for y0, x0 in zip(*np.where(m)):
        if lab[y0, x0] >= 0:
            continue
        k = len(sizes)
        stack = [(y0, x0)]
        lab[y0, x0] = k
        n = 0
        while stack:
            y, x = stack.pop()
            n += 1
            for yy, xx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                if 0 <= yy < m.shape[0] and 0 <= xx < m.shape[1] and m[yy, xx] and lab[yy, xx] < 0:
                    lab[yy, xx] = k
                    stack.append((yy, xx))
        sizes.append(n)
    if sizes:
        m = lab == int(np.argmax(sizes))
    lum_px = src[:, :, :3].astype(int) @ np.array([3, 6, 1])
    if m.any():
        body = src[m & (lum_px >= 400)]
        if len(body):
            vals, cnt = np.unique(body[:, :3], axis=0, return_counts=True)
            common = vals[cnt.argmax()]
            src[m & (lum_px < 400), :3] = common
    out = tint(src, colour, t)
    out[~m] = 0
    w = m.shape[1]
    for y, x in zip(*np.where(m)):
        if not m[y, (x - 1) % w] and not m[y, (x + 1) % w] and x + 1 < w:
            out[y, x + 1] = out[y, x]
    return out


def levels_of(c):
    return tuple(int(np.abs(DAC - v).argmin()) for v in c)


def staircase(a, b):
    a, b = list(a), list(b)
    d = [b[i] - a[i] for i in range(3)]
    n = sum(abs(x) for x in d)
    out = [tuple(a)]
    done = [0, 0, 0]
    for _ in range(n):
        best, lag = 0, None
        for i in range(3):
            if done[i] == abs(d[i]):
                continue
            behind = (done[i] + 0.5) / abs(d[i])
            if lag is None or behind < lag:
                best, lag = i, behind
        done[best] += 1
        a[best] += 1 if d[best] > 0 else -1
        out.append(tuple(a))
    return out


def bands(points, height, width=8, colours=None):
    rows = [p[0] for p in points]
    keys = []
    for i in range(len(points) - 1):
        y0, y1 = max(0, rows[i]), min(height, rows[i + 1])
        steps = staircase(levels_of(points[i][1]), levels_of(points[i + 1][1]))
        if keys and steps[0] == keys[-1][0]:
            steps = steps[1:]
        if not steps:
            continue
        span = max(1, y1 - y0)
        for k, c in enumerate(steps):
            keys.append((c, y0 + span * k / len(steps)))
    if not keys:
        keys = [(levels_of(points[0][1]), 0)]
    out = np.zeros((height, width, 4), np.uint8)
    out[:, :, 3] = 255
    for y in range(height):
        i = max(j for j in range(len(keys)) if keys[j][1] <= y or j == 0)
        rgb_a = tuple(int(DAC[v]) for v in keys[i][0])
        for x in range(width):
            out[y, x, :3] = rgb_a
        for j in range(1, len(keys)):
            e = keys[j][1]
            if e - 1 <= y < e + 1 and e > keys[j - 1][1] + 2:
                ca = tuple(int(DAC[v]) for v in keys[j - 1][0])
                cb = tuple(int(DAC[v]) for v in keys[j][0])
                for x in range(width):
                    out[y, x, :3] = cb if 0.5 > B2[y % 2, x % 2] else ca
    return out


def sky_bands(points, height=224, width=8, h0=4.0, r=1.25, hidden=0):
    cols = []
    for i in range(len(points) - 1):
        st = staircase(levels_of(points[i][1]), levels_of(points[i + 1][1]))
        if cols and st and st[0] == cols[-1]:
            st = st[1:]
        cols += st
    if not cols:
        cols = [levels_of(points[0][1])]
    horizon = max(p[0] for p in points if levels_of(p[1]) == cols[-1]) if len(points) > 1 else height
    horizon = min(height, min(p[0] for p in points if levels_of(p[1]) == cols[-1]))
    rows = [None] * height
    y = horizon
    for y2 in range(horizon, height):
        rows[y2] = (cols[-1], None)
    hb = h0
    edges = []
    for i in range(len(cols) - 1, 0, -1):
        n = max(2, int(round(hb)))
        for _ in range(n):
            y -= 1
            if y >= 0:
                rows[y] = (cols[i], None)
        edges.append((y, cols[i - 1], cols[i], n))
        hb *= r
    for y2 in range(0, max(0, y)):
        rows[y2] = (cols[0], None)
    if hidden > 0 and not os.environ.get("AK_SKY_TOP_OLD"):
        top = [k for k, e in enumerate(edges) if 0 < e[0] < height]
        if top and edges[top[-1]][0] - hidden <= 20:
            k = top[-1]
            for y2 in range(0, edges[k][0]):
                rows[y2] = rows[edges[k][0]]
            edges.pop(k)
    out = np.zeros((height, width, 4), np.uint8)
    out[:, :, 3] = 255
    for y2 in range(height):
        c = rows[y2][0] if rows[y2] else cols[0]
        out[y2, :, :3] = tuple(int(DAC[v]) for v in c)
    for e, above, below, n in edges:
        if n < 5 or e <= 0:
            continue
        ca, cb = tuple(int(DAC[v]) for v in above), tuple(int(DAC[v]) for v in below)
        for yy in (e - 1, e):
            if 0 <= yy < height:
                for x in range(width):
                    out[yy, x, :3] = cb if 0.5 > B2[yy % 2, x % 2] else ca
    return out


def glow(height, width, colour, rising=True, peak=0.75):
    out = np.zeros((height, width, 4), np.uint8)
    for y in range(height):
        t = (y + 0.5) / height if rising else 1 - (y + 0.5) / height
        f = np.floor(t * 4) / 4 * peak / 0.75
        for x in range(width):
            if f > B2[y % 2, x % 2]:
                out[y, x, :3] = colour
                out[y, x, 3] = 255
    return out


def tall(piece, height):
    piece = trim(piece)
    h = piece.shape[0]
    if h >= height:
        return piece
    mid = h // 2
    return np.concatenate([piece[:mid], np.repeat(piece[mid:mid + 1], height - h, axis=0), piece[mid:]], axis=0)


def strip(pieces, width, height, seed, gap=(0, 24), sink=0.0):
    seam_old = bool(os.environ.get("AK_STRIP_SEAM_OLD"))
    rng = np.random.default_rng(seed)
    out = np.zeros((height, width, 4), np.uint8)
    x = end = 0
    while x < width:
        p = pieces[int(rng.integers(0, len(pieces)))]
        h, w = p.shape[:2]
        d = int(rng.integers(0, int(h * sink) + 1)) if sink else 0
        if not seam_old and gap[0] > 0 and x > 0 and x + w + gap[0] > width:
            if width - end - w < 2 * gap[0]:
                break
            x = width - gap[0] - w
        end = x + w
        q = p[:h - d] if d else p
        for dx in range(w):
            col = q[:, dx]
            m = col[:, 3] > 0
            out[height - (h - d):height, (x + dx) % width][m] = col[m]
        x += w + int(rng.integers(gap[0], gap[1] + 1))
    return out


def ground(width, k, colour, depth=56):
    top = levels_of(colour)
    bottom = levels_of(mixc(colour, (0, 0, 0), 0.18))
    cols = staircase(top, bottom)
    depth = max(k, depth)
    g = np.zeros((depth, width, 4), np.uint8)
    g[:, :, 3] = 255
    y, h = 0, 1.0
    for i, c in enumerate(cols):
        n = max(1, int(round(h))) if i < len(cols) - 1 else depth
        g[y:y + n, :, :3] = tuple(int(DAC[v]) for v in c)
        y += n
        h *= 1.45
        if y >= depth:
            break
    g[y:, :, :3] = tuple(int(DAC[v]) for v in cols[-1])
    return g


def water(height, width, top, deep, lit):
    return bands([(0, top), (height, deep)], height, width, 3)


def specks(width, height, seed, n, colours):
    rng = np.random.default_rng(seed)
    out = np.zeros((height, width, 4), np.uint8)
    for _ in range(n):
        x, y = int(rng.integers(0, width)), int(rng.integers(0, height))
        out[y, x, :3] = md(*colours[int(rng.integers(0, len(colours)))])
        out[y, x, 3] = 255
    return out


def clean(px):
    m = px[:, :, 3] > 0
    if m.all() or not m.any():
        return px
    p = np.pad(m, 1)
    n = sum(p[1 + dy:1 + dy + m.shape[0], 1 + dx:1 + dx + m.shape[1]] for dy in (-1, 0, 1) for dx in (-1, 0, 1)
            if (dy, dx) != (0, 0))
    lone = m & (n == 0)
    if lone.sum() > 0.5 * m.sum():
        return px
    out = px.copy()
    out[lone] = 0
    m = out[:, :, 3] > 0
    w = m.shape[1]
    for y, x in zip(*np.where(m)):
        if not m[y, (x - 1) % w] and not m[y, (x + 1) % w]:
            out[y, (x + 1) % w] = out[y, x]
    return out


PARALLAX = 2.5


def crescent(width=320, height=64, cx=150, cy=30, r=11):
    out = np.zeros((height, width, 4), np.uint8)
    body, edge, rim = md(255, 255, 172), md(206, 206, 116), md(255, 255, 230)
    ox, oy, ro = cx + 5, cy - 3, r - 1
    for y in range(height):
        for x in range(width):
            d = ((x - cx) ** 2 + (y - cy) ** 2) ** 0.5
            do = ((x - ox) ** 2 + (y - oy) ** 2) ** 0.5
            if d > r + 0.3 or do < ro:
                continue
            c = body
            if do < ro + 1.5:
                c = edge
            elif d > r - 1.2 and x < cx:
                c = rim
            out[y, x] = c + (255,)
    if 0 <= cx - 3 < width and 0 <= cy - 11 < height:
        out[cy - 11, cx - 3] = edge + (255,)
    return out


def layer(px, top, fx, fy, flags=0, dx=0.0, dy=0.0):
    if flags & 1:
        fy = 0.0
    return (px, top, min(0.9, fx * PARALLAX), min(0.9, fy * PARALLAX), flags, dx, dy)


def spire(a, seed):
    out = a.copy()
    h, w = out.shape[:2]
    rng = np.random.default_rng(seed)
    lean = rng.uniform(-0.2, 0.2)
    for y in range(h):
        k = min(1.0, y / (h * 0.45))
        half_w = max(1.0, k * w / 2 + rng.uniform(-1.2, 1.2))
        c = w / 2 + lean * (h - y) * 0.12
        for x in range(w):
            if abs(x + 0.5 - c) > half_w:
                out[y, x] = 0
    return out


def bake(lay, tint, amount):
    px, top, fx, fy, flags, dx, dy = lay
    if not amount:
        return lay
    t = np.array(tint, float) * 255
    if flags & (1 | NOTINT):
        return lay
    out = px.copy()
    m = out[:, :, 3] > 0
    out[:, :, :3][m] = snap(out[:, :, :3][m].astype(float) * (1 - amount) + t * amount)
    return (out, top, fx, fy, flags, dx, dy)


class Scenes:
    def __init__(self, dump):
        self.dump = dump
        d = dump
        self.clouds = [cut(d, 2, 960, (30, 14, 66, 34)), cut(d, 2, 960, (108, 44, 152, 66))]
        self.hills = [cut(d, 2, 960, (32, 108, 98, 160)), cut(d, 2, 960, (112, 108, 178, 160)),
                      cut(d, 2, 960, (176, 108, 242, 160))]
        for hl in self.hills:
            brown = (hl[:, :, 3] > 0) & (hl[:, :, 0].astype(int) > hl[:, :, 1])
            if brown.any():
                v, n = np.unique(hl[brown], axis=0, return_counts=True)
                hl[brown] = v[n.argmax()]
        self.pines = [cut(d, 4, 1200, (144, 86, 162, 160)), cut(d, 4, 1200, (222, 102, 242, 160))]
        self.cypress = [self.pines[1]]
        self.huts = [cut(d, 6, 1200, (0, 126, 32, 160)), cut(d, 6, 1200, (184, 126, 226, 160))]
        self.house = [cut(d, 12, 1200, (140, 46, 202, 92))]
        self.castle = [cut(d, 14, 780, (152, 36, 224, 176), far=BLUE)]
        self.tower = [cut(d, 14, 780, (224, 8, 256, 176), far=BLUE)]
        self.crag = [spire(cut(d, 17, 1200, (0, 0, 32, 160)), 0), spire(cut(d, 17, 1200, (224, 0, 256, 160)), 1)]
        self.tree = cut(d, 8, 1200, (33, 0, 140, 160))
        th, tw = self.tree.shape[:2]
        for y in range(th):
            if y >= 48:
                break
            half = tw / 2 * (0.55 + 0.45 * min(1.0, (y + 4) / 30.0) ** 0.5)
            for x in range(tw):
                if abs(x + 0.5 - tw / 2) > half:
                    self.tree[y, x] = 0
        self.forest_tree = self.tree.copy()
        for (ya, yb), (xa, xb) in (((32, 48), (80, 96)), ((144, 160), (64, 112))):
            band = self.forest_tree[ya:yb]
            band[:, :xa - 33] = 0
            band[:, xb - 33:] = 0
        self.forest_tree[112:128, 63:] = 0
        arm = self.forest_tree[48:64, 63:107][:, ::-1]
        dst = self.forest_tree[80:96, 3:47]
        dst[arm[:, :, 3] > 0] = arm[arm[:, :, 3] > 0]
        kelp = cut(d, 3, 1200, (174, 126, 200, 175))
        kelp[~((kelp[:, :, 0] == 0) & (kelp[:, :, 2] == 0) & (kelp[:, :, 1] >= 170))] = 0
        self.weed = [trim(kelp)]
        fish = cut_sprite(d, 9, 840, (94, 156, 118, 178))
        self.fish = [fish] if fish is not None else []
        self.roof = cut(d, 7, 1200, (0, 0, 128, 64))
        self.bricks = cut(d, 11, 1200, (0, 176, 128, 192))
        self.pillar = [cut(d, 14, 1200, (70, 0, 98, 150))]

    def cave_roof(self, w=256):
        sil = silhouette(self.roof, (90, 20, 0), halve=False)
        m = np.tile(sil[:, :, 3] > 0, (1, (w + sil.shape[1] - 1) // sil.shape[1]))[:, :w]
        solid = 64
        h = solid + m.shape[0]
        out = np.zeros((h, w, 4), np.uint8)
        ramp = [(70, 8, 0), (87, 15, 0), (100, 20, 0), (116, 30, 0), (144, 40, 0)]
        for y in range(h):
            if y >= solid:
                row = m[y - solid]
            else:
                row = np.ones(w, bool)
            t = y / float(h - 1)
            c = md(*ramp[min(len(ramp) - 1, int(t * len(ramp)))])
            out[y, row, :3] = c
            out[y, row, 3] = 255
        return out

    def cloud_layer(self, level):
        rng = np.random.default_rng(100 + level)
        climb = level == 1
        w, h = 640, 192 if climb else 120
        out = np.zeros((h, w, 4), np.uint8)
        for _ in range(6 if not climb else 5):
            p = trim(self.clouds[int(rng.integers(0, len(self.clouds)))])
            x, y = int(rng.integers(0, w - p.shape[1])), int(rng.integers(4, h - p.shape[0] - 4))
            m = p[:, :, 3] > 0
            out[y:y + p.shape[0], x:x + p.shape[1]][m] = p[m]
        return layer(out, 0, 0.2, 0.2 if climb else 0.04, 2 if climb else 0, 0.06, 0)

    def cloud_ceiling(self, level, pal, haze, n=4, horizon=150, sky=None, overcast=False):
        rng = np.random.default_rng(500 + level)
        shapes = [trim(c) for c in self.clouds]
        out = []
        y_top = 4.0
        for i in range(n):
            scale = 1.5 * 0.7 ** i
            t = 0.35 + 0.6 * i / max(1, n - 1)
            if overcast:
                t = 0.1 + 0.35 * i / max(1, n - 1)
            into = haze
            if sky is not None:
                sy = int(min(sky.shape[0] - 1, max(0, y_top + 16 + 10 * scale)))
                into = tuple(int(v) for v in sky[sy, 0, :3])
            light, body, shade = (md(*mixc(c, into, t)) for c in pal)
            pieces = []
            ch = max(p.shape[0] for p in shapes)
            variants = []
            for k in range(10):
                H = ch * scale * float(rng.uniform(0.85, 1.2))
                npf = int(rng.integers(2, 6))
                puffs, x = [], 0.0
                for j in range(npf):
                    mid = 1.0 - abs((j - (npf - 1) / 2) / max(1.0, npf / 2))
                    r = H * float(rng.uniform(0.28, 0.38) + 0.18 * mid)
                    x += r * (0.9 if j else 1.0)
                    puffs.append((x, r))
                    x += r * float(rng.uniform(0.55, 0.85))
                W = int(np.ceil(max(cx + r for cx, r in puffs) + 2))
                bottom = max(H * 0.95, max(r * 1.95 for _, r in puffs) + 1)
                ss = 4
                yy, xx = np.mgrid[0:int(np.ceil(bottom + 2)) * ss, 0:W * ss] / ss + 0.5 / ss
                m = np.zeros(yy.shape, bool)
                for cx, r in puffs:
                    m |= (xx - cx) ** 2 + (yy - (bottom - r * 0.95)) ** 2 <= r * r
                x0, x1 = puffs[0][0], puffs[-1][0]
                m |= (xx >= x0) & (xx <= x1) & (yy >= bottom - H * 0.45) & (yy <= bottom - H * 0.08)
                bx = x0
                while bx < x1:
                    br = H * float(rng.uniform(0.12, 0.2))
                    m |= (xx - bx) ** 2 + (yy - (bottom - H * 0.08 - br * 0.3)) ** 2 <= br * br
                    bx += br * float(rng.uniform(1.4, 2.2))
                on = m.reshape(m.shape[0] // ss, ss, m.shape[1] // ss, ss).mean((1, 3)) >= 0.5
                rows, cols = np.nonzero(on.any(1))[0], np.nonzero(on.any(0))[0]
                variants.append(on[rows.min():rows.max() + 1, cols.min():cols.max() + 1])
            for on in variants:
                src = np.zeros(on.shape + (4,), np.uint8)
                for _ in range(2):
                    pd = np.pad(on, 1)
                    nb = sum(np.roll(np.roll(pd, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1))[1:-1, 1:-1] - on
                    on = (on & (nb >= 3)) | (~on & (nb >= 6))
                pad = np.pad(on, 1)
                inner = pad[1:-1, 1:-1] & pad[:-2, 1:-1] & pad[2:, 1:-1] & pad[1:-1, :-2] & pad[1:-1, 2:]
                white = on & inner
                q = np.zeros_like(src)
                q[on, :3] = md(*mixc(body, shade, 0.5))
                q[white, :3] = body
                up = np.zeros_like(white)
                up[1:] = white[:-1]
                q[white & ~up, :3] = light
                q[on, 3] = 255
                pieces.append(q)
            h = max(p.shape[0] for p in pieces)
            gap = (1, int(10 * scale) + 2) if overcast else (int(24 * scale) + 4, int(110 * scale) + 8)
            row = strip(pieces, 512, h, 600 + level * 7 + i, gap=gap)
            fx = 0.55 * 0.6 ** i
            out.append(layer(row, int(round(y_top)), fx, fx * 0.25, 0, 0.05 * 0.6 ** i, 0))
            hn = max(2, int(round(ch * scale * 1.15)))
            y_top = y_top + ((hn * 0.55) if overcast else ((horizon - 24 - y_top) * 0.36 + hn * 0.2))
        return out

    def far_clouds(self, level, haze, t=0.5):
        rng = np.random.default_rng(300 + level)
        ps = [silhouette(c, mixc((255, 255, 255), haze, t), light=md(*mixc((255, 255, 255), haze, t * 0.5)),
                         shade=md(*mixc((255, 255, 255), haze, min(1.0, t * 1.5)))) for c in self.clouds]
        w, h = 512, 100
        out = np.zeros((h, w, 4), np.uint8)
        for _ in range(9):
            q = ps[int(rng.integers(0, len(ps)))]
            x, y = int(rng.integers(0, w)), int(rng.integers(0, h - q.shape[0]))
            for dx in range(q.shape[1]):
                col = q[:, dx]
                m = col[:, 3] > 0
                out[y:y + q.shape[0], (x + dx) % w][m] = col[m]
        return layer(out, 20, 0.08, 0.02, 0, 0.025, 0)

    def far_fish(self, colour, seed, halve, n, fx, dx, top, height):
        if not self.fish:
            return None
        rng = np.random.default_rng(seed)
        ps = []
        for f in self.fish:
            q = silhouette(f, colour, halve)
            ps.append(q if dx > 0 else q[:, ::-1])
        w = 512
        out = np.zeros((height, w, 4), np.uint8)
        for _ in range(n):
            q = ps[int(rng.integers(0, len(ps)))]
            x, y = int(rng.integers(0, w)), int(rng.integers(0, height - q.shape[0]))
            for dxx in range(q.shape[1]):
                col = q[:, dxx]
                m = col[:, 3] > 0
                out[y:y + q.shape[0], (x + dxx) % w][m] = col[m]
        return layer(out, top, fx, fx / 2, 0, dx, 0)

    def far_kelp(self, colour, horizon, seed, fx, floor=None):
        k = [tint(w, colour, 0.6) for w in self.weed]
        h = max(p.shape[0] for p in k)
        row = strip(k, 512, h, seed, gap=(24, 80))
        return layer(np.concatenate([row, ground(512, 4, floor or mixc(colour, (0, 0, 0), 0.15))]), horizon - h, fx, 0.0,
                     LAND | 4 | HEAT | SCREEN)

    def far_volcanoes(self, colour, horizon, seed):
        rng = np.random.default_rng(seed)
        im = np.array(Image.open(dump_path(self.dump, 7, 280, "bg")).convert("RGBA"))[40:64, 99:125].copy()
        r, g, b = (im[:, :, k].astype(int) for k in range(3))
        green = (g > r) & (g >= 85)
        im[green] = 0
        m = im[:, :, 3] > 0
        lab = np.full(m.shape, -1, int)
        sizes = []
        for y0, x0 in zip(*np.where(m)):
            if lab[y0, x0] >= 0:
                continue
            k, stack, n = len(sizes), [(y0, x0)], 0
            lab[y0, x0] = k
            while stack:
                yy, xx = stack.pop()
                n += 1
                for y2, x2 in ((yy + 1, xx), (yy - 1, xx), (yy, xx + 1), (yy, xx - 1)):
                    if 0 <= y2 < m.shape[0] and 0 <= x2 < m.shape[1] and m[y2, x2] and lab[y2, x2] < 0:
                        lab[y2, x2] = k
                        stack.append((y2, x2))
            sizes.append(n)
        im[lab != int(np.argmax(sizes))] = 0
        for y in range(im.shape[0]):
            on = im[y, :, 3] > 0
            col = on & (im[y, :, :3].astype(int).sum(1) > 120)
            if col.any():
                xs = np.where(col)[0]
                keep = np.zeros_like(on)
                keep[max(0, xs.min() - 1):xs.max() + 2] = True
                im[y, on & ~keep] = 0
        im = trim(im)
        w, h = 512, 72
        out = np.zeros((h, w, 4), np.uint8)
        x = int(rng.integers(10, 60))
        while x < w:
            sc = float(rng.uniform(1.6, 2.4))
            vh, vw = int(round(im.shape[0] * sc)), int(round(im.shape[1] * sc))
            m0 = im[:, :, 3] > 0
            lefts = np.array([np.where(r)[0].min() if r.any() else np.nan for r in m0], float)
            rights = np.array([np.where(r)[0].max() + 1 if r.any() else np.nan for r in m0], float)
            ok = ~np.isnan(lefts)
            peak = (lefts[ok][0] + rights[ok][0]) / 2
            lefts = 2 * peak - rights
            shift = -np.nanmin(lefts)
            lefts, rights = lefts + shift, rights + shift
            vw = int(round(np.nanmax(rights) * sc)) + 1
            rows = np.arange(m0.shape[0])[ok]
            al = np.zeros((vh, vw), bool)
            for yy in range(vh):
                r = (yy + 0.5) / sc - 0.5
                if r < rows.min():
                    continue
                lf = np.interp(r, rows, lefts[ok]) * sc
                rt = np.interp(r, rows, rights[ok]) * sc
                al[yy, max(0, int(round(lf))):min(vw, int(round(rt)))] = True
            v = np.zeros((vh, vw, 4), np.uint8)
            base, lit, dark = md(*colour), md(*mixc(colour, (255, 255, 255), 0.12)), md(*mixc(colour, (0, 0, 0), 0.15))
            for yy in range(vh):
                xs = np.where(al[yy])[0]
                if not len(xs):
                    continue
                mid = (xs.min() + xs.max()) / 2
                for xx in xs:
                    v[yy, xx, :3] = lit if xx < mid - (xs.max() - xs.min()) * 0.15 else dark if xx > mid + 1 else base
                    v[yy, xx, 3] = 255
            sink = int(rng.integers(0, vh * 2 // 5 + 1))
            v = v[:vh - sink]
            m = v[:, :, 3] > 0
            for dx in range(vw):
                col = v[:, dx]
                mm = m[:, dx]
                out[h - (vh - sink):h, (x + dx) % w][mm] = col[mm]
            x += vw + int(rng.integers(10, 90))
        return layer(out, horizon - h, 0.05, 0.025, LAND | 4)

    def far_ridge(self, colour, horizon, seed):
        ps = [silhouette(p, colour) for p in self.hills]
        ps = [trim(p[::2, ::2]) for p in ps]
        h = max(p.shape[0] for p in ps)
        row = strip(ps, 512, h, seed, gap=(-8, 4))
        return layer(np.concatenate([row, ground(512, 4, colour)]), horizon - h, 0.07, 0.035, LAND | 4)

    def storm_clouds(self, cl, haze=None, t=0.0):
        a = cl[0].copy()
        rgb, on = a[:, :, :3].astype(int), a[:, :, 3] > 0
        body = on & (rgb.sum(2) > 600)
        edge = on & ~body
        h = a.shape[0]
        up = np.zeros_like(body)
        up[1:] = body[:-1]
        down1, down2 = np.zeros_like(body), np.zeros_like(body)
        down1[:-1] = body[1:]
        down2[:-2] = body[2:]
        lit = body & ~up
        shade = body & ~(down1 & down2) & ~lit
        def c(*v):
            return md(*mixc(v, haze, t)) if haze else md(*v)
        a[body, :3] = c(172, 87, 255)
        a[lit, :3] = c(206, 144, 255)
        a[shade, :3] = c(116, 52, 206)
        a[edge, :3] = c(52, 0, 87)
        return (a,) + tuple(cl[1:])

    def sky(self, top=(0, 52, 206), mid=(0, 104, 255), low=(87, 164, 255), horizon=(180, 220, 255)):
        return layer(sky_bands([(0, top), (70, mid), (120, low), (166, horizon), (224, horizon)], hidden=16), -16, 0.0, 0.03,
                     1)

    def cloud_bank(self, horizon, haze, seed=1, flags=LAND):
        c = [silhouette(x, mixc((255, 255, 255), haze, 0.3), light=md(255, 255, 255),
                        shade=md(*mixc((255, 255, 255), haze, 0.6))) for x in self.clouds]
        row = strip(c, 512, max(p.shape[0] for p in c), seed, gap=(6, 40))
        return layer(row, horizon - row.shape[0] + 3, 0.03, 0.03, flags, 0.02, 0)

    def far_row(self, pieces, colour, horizon, seed, fx, gap=(0, 24), k=6, ground_colour=None, halve=True, extra=0,
                t=0.62):
        ps = [silhouette(p, colour, halve, t=t) for p in pieces]
        h = max(p.shape[0] for p in ps)
        row = strip(ps, 512, h, seed, gap=gap, sink=0.45)
        g = ground(512, k, ground_colour or colour)
        return layer(np.concatenate([row, g]), horizon - h, fx, fx / 2, LAND | 4 | extra)

    def in_water(self, pieces, colour, horizon, seed, fx, gap=(0, 24), halve=True):
        ps = [silhouette(p, colour, halve) for p in pieces]
        h = max(p.shape[0] for p in ps)
        return layer(strip(ps, 512, h, seed, gap=gap, sink=0.5), horizon - h + 1, fx, fx / 2, LAND)

    def tablet_signs(self):
        folder = os.path.join(self.dump, "tablet")
        pics = sorted(f for f in os.listdir(folder) if f.endswith("_bg.png")) if os.path.isdir(folder) else []
        if not pics:
            return None
        im = np.array(Image.open(os.path.join(folder, pics[0])).convert("RGBA"))
        boxes = [(86, 48, 106, 64), (86, 72, 104, 88), (110, 53, 131, 74), (112, 80, 127, 97), (111, 104, 129, 120),
                 (86, 118, 106, 138)]
        pieces = []
        for x0, y0, x1, y1 in boxes:
            a = im[y0:y1, x0:x1].copy()
            r, g, b = (a[:, :, k].astype(int) for k in range(3))
            grey = (abs(r - g) < 24) & (abs(g - b) < 24) & (r > 60)
            blue = (b > 150) & (r < 90) & (g < 90)
            keep = ~grey & ~blue
            a[~keep] = 0
            a[keep, 3] = 255
            if keep.any():
                pieces.append(carve(trim(a)))
        if not pieces:
            return None
        W, H = 256, 224
        out = np.zeros((H, W, 4), np.uint8)
        k = 0
        for row, y in enumerate(range(8, H, 44)):
            for x in range(8 + (row % 2) * 32, W, 64):
                p = pieces[k % len(pieces)]
                k += 1
                ph, pw = p.shape[:2]
                if y + ph > H or x + pw > W:
                    continue
                m = p[:, :, 3] > 0
                out[y:y + ph, x:x + pw][m] = p[m]
        return out

    def scenes(self):
        out = []
        haze = (150, 205, 255)

        def add(cram, level, layers, tint=(0, 0, 0), amount=0.0, glow_=0.0, fx=(0, 0.0, (0, 0, 0), (0, 0, 0)),
                fill=0, field=1.0):
            layers = [l for l in layers if l is not None]
            if cram == SKY and not fill and level < TABLET:
                cl = self.cloud_layer(level)
                img, top = cl[0].copy(), cl[1]
                sky = layers[0][0]
                sy = int(min(sky.shape[0] - 1, max(0, img.shape[0] // 2 + top + 16)))
                into = np.array(sky[sy, 0, :3], float)
                on = img[:, :, 3] > 0
                img[on, :3] = snap(img[on, :3].astype(float) * 0.75 + into * 0.25)
                cl = (img,) + tuple(cl[1:])
                ceiling = self.cloud_ceiling(level, ceiling_pal.get(level, ceiling_pal[0]),
                                             cloud_haze.get(level, haze), sky=layers[0][0],
                                             n=6 if level == 10 else 4, overcast=level == 10)[::-1]
                if level == 10:
                    layers = layers[:1] + ceiling + layers[1:]
                elif level == 1:
                    layers = layers[:1] + [cl] + layers[1:]
                else:
                    layers = layers[:1] + ceiling + layers[1:]
            out.append((cram, level, tint, amount, glow_, [bake(l, tint, amount) for l in layers], fx, fill, field))

        H = 150
        far_green = mixc((40, 150, 70), haze, 0.5)
        storm = (144, 116, 172)
        cloud_haze = {5: (230, 140, 130), 6: (206, 150, 120), 10: (144, 116, 172), 13: (140, 170, 130), 14: (230, 170, 150), 15: (230, 170, 150)}
        ceiling_pal = {0: ((255, 255, 255), (220, 235, 255), (150, 190, 240)),
                       5: ((255, 220, 172), (255, 172, 144), (206, 116, 130)),
                       6: ((206, 190, 190), (172, 150, 160), (130, 110, 130)),
                       10: ((176, 150, 206), (136, 112, 176), (100, 80, 146)),
                       13: ((200, 220, 190), (160, 190, 150), (116, 150, 116)),
                       14: ((255, 220, 200), (240, 180, 170), (190, 120, 150)),
                       15: ((255, 220, 200), (240, 180, 170), (190, 120, 150))}
        ridge = mixc(far_green, haze, 0.55)
        add(SKY, 0, [self.sky(), self.far_ridge(ridge, H - 4, 20),
                     self.far_row(self.hills, far_green, H, 2, 0.12, gap=(-6, 30))])
        title_sky = self.sky()
        add(0x2F, 0, [title_sky] + self.cloud_ceiling(0, ceiling_pal[0], haze, sky=title_sky[0])[::-1] +
            [self.far_ridge(ridge, H + 20, 20), self.far_row(self.hills, far_green, H + 26, 2, 0.12, gap=(-6, 30))])
        add(SKY, 1, [self.sky()])
        sea_h = 140
        add(SKY, 4, [self.sky(),
                     layer(water(64, 64, (40, 130, 230), (0, 60, 170), (170, 215, 255)), sea_h, 0.18, 0.08, 4),
                     self.in_water(self.hills[:1] + self.pines, mixc((40, 140, 80), haze, 0.5), sea_h, 3, 0.16,
                                   gap=(40, 160))],
            tint=(1.0, 0.9, 0.6), amount=0.1)
        sunset = (255, 172, 87)
        sunset_sky = layer(sky_bands([(0, (52, 52, 144)), (50, (144, 87, 172)), (100, (230, 116, 116)),
                                      (140, sunset), (166, (255, 206, 116)), (224, (255, 206, 116))]), -16, 0.0, 0.03, 1)
        add(SKY, 5, [sunset_sky,
                     self.far_row(self.hills, mixc((70, 50, 90), sunset, 0.3), 140, 5, 0.1, gap=(-10, 6), k=2),
                     layer(water(64, 64, (150, 185, 230), (130, 170, 220), (255, 206, 160)), 141, 0.14, 0.07,
                           4 | FARWATER)],
            tint=(1.0, 0.6, 0.45), amount=0.14)
        ash = (206, 150, 120)
        namui_sky = layer(sky_bands([(0, (52, 52, 116)), (60, (116, 87, 144)), (110, (172, 116, 130)),
                                     (150, ash), (166, (230, 172, 130)), (224, (230, 172, 130))]), -16, 0.0, 0.03, 1)
        add(SKY, 6, [namui_sky, self.far_volcanoes(mixc((120, 80, 90), ash, 0.45), H - 2, 61),
                     self.far_row(self.huts, mixc((230, 190, 110), ash, 0.35), H, 7, 0.14, gap=(16, 60),
                                  ground_colour=mixc((80, 120, 60), ash, 0.4))],
            tint=(1.0, 0.75, 0.6), amount=0.08)
        add(SKY, 9, [self.sky(), self.far_ridge(mixc(ridge, haze, 0.3), H - 4, 29),
                     self.far_row(self.cypress, far_green, H, 10, 0.14, gap=(-3, 4), k=3,
                                  ground_colour=(0, 87, 172)),
                     layer(water(64, 64, (0, 116, 206), (0, 87, 172), (170, 215, 255)), H + 1, 0.14, 0.07,
                           LAND | 4 | FARWATER)],
            tint=(0.45, 0.75, 1.0), amount=0.1)
        add(SKY, 10, [layer(sky_bands([(0, (52, 0, 87)), (60, (87, 52, 144)), (120, (116, 87, 172)), (166, storm),
                                       (224, storm)]), -16, 0.0, 0.03, 1),
                      self.storm_clouds(self.cloud_bank(H - 6, storm, seed=10, flags=LAND), storm, 0.5),
                      self.far_row(self.pines + self.cypress, mixc((60, 50, 90), storm, 0.4), H, 11, 0.14,
                                   gap=(30, 140), ground_colour=mixc((70, 80, 70), storm, 0.45), t=0.85)],
            tint=(0.45, 0.5, 0.65), amount=0.12)
        add(SKY, 12, [self.sky(), self.far_ridge(ridge, H - 2, 32),
                      self.far_row(self.house + self.huts, mixc((220, 160, 100), haze, 0.35), H, 12, 0.14,
                                   gap=(2, 20), ground_colour=far_green)],
            tint=(1.0, 0.8, 0.55), amount=0.1)
        mist = (140, 170, 130)
        add(SKY, 13, [layer(sky_bands([(0, (52, 87, 70)), (90, (100, 135, 110)), (166, mist), (224, mist)]), -16,
                            0.0, 0.03, 1),
                      self.far_row([self.tree], mixc((60, 90, 60), mist, 0.45), H, 13, 0.12, gap=(10, 40),
                                   ground_colour=(70, 100, 70), extra=HEAT),
],
            tint=(0.35, 0.8, 0.25), amount=0.2, fx=(4, 1.0, (116, 144, 116), (144, 172, 144)))
        dusk = (230, 170, 150)
        evening = [layer(sky_bands([(0, (52, 52, 172)), (60, (120, 90, 190)), (110, (206, 130, 150)),
                                    (145, (255, 190, 120)), (166, (255, 205, 150)), (224, (255, 205, 150))]), -16, 0.0,
                         0.03, 1),
                   ]
        castle = self.far_row(self.castle + self.tower, mixc((150, 90, 120), dusk, 0.4), H, 14, 0.1, gap=(40, 140),
                              ground_colour=mixc((110, 120, 60), dusk, 0.4))
        add(SKY, 14, evening + [castle], tint=(1.0, 0.55, 0.4), amount=0.16)
        add(SKY, 15, evening + [castle], tint=(1.0, 0.55, 0.4), amount=0.16)
        add(SKY, 17, [self.sky(),
                      layer(water(64, 64, (60, 150, 240), (0, 90, 200), (170, 215, 255)), 146, 0.14, 0.07,
                            4 | FARWATER),
                      self.in_water(self.crag, mixc((150, 120, 100), haze, 0.5), 146, 17, 0.12, gap=(-4, 50))],
            tint=(0.45, 0.75, 1.0), amount=0.1)

        sun = (255, 128, 140)
        add(LAKE, 5, [layer(bands([(0, (172, 200, 240)), (80, (144, 180, 230)), (160, (116, 160, 220)),
                                   (224, (100, 150, 210))], 224), -16, 0.0, 0.05, 1),
                      self.far_kelp(mixc((30, 120, 180), sun, 0.3), 150, 5, 0.3, floor=(100, 150, 210))],
            tint=(0.6, 0.6, 0.9), amount=0.08, fx=(2, 0.7, (230, 200, 230), (255, 255, 255)))
        add(LAKE, 0, [layer(bands([(0, (116, 220, 255)), (30, (40, 190, 255)), (70, (0, 172, 255)),
                                   (140, (0, 140, 230)), (224, (0, 100, 180))], 224), -16, 0.0, 0.05, 1),
                      self.far_kelp((30, 120, 180), 150, 5, 0.3)],
            tint=(0.25, 0.65, 1.0), amount=0.14, fx=(2, 0.7, (172, 230, 255), (255, 255, 255)))

        add(CAVE, 0, [layer(bands([(0, (87, 0, 0)), (100, (87, 5, 0)), (170, (100, 10, 0)),
                                   (224, (100, 15, 0))], 224), -16, 0.0, 0.04, 1),
                      layer(self.cave_roof(), -16, 0.35, 0.12, HEAT | SHADE),
                      ],
            field=0.8,
            tint=(1.0, 0.4, 0.0), amount=0.16, glow_=0.22, fx=(1, 0.8, (255, 206, 52), (255, 116, 0)))
        add(SKY, 7, [layer(sky_bands([(0, (87, 20, 0)), (60, (116, 30, 0)), (120, (140, 40, 0)), (170, (206, 87, 0)),
                                  (224, (230, 120, 20))], 224), -16, 0.0, 0.0, 1)], fill=1)

        add(FOREST, 0, [layer(bands([(0, (0, 40, 0)), (90, (0, 87, 20)), (170, (40, 116, 40)), (224, (60, 130, 50))],
                                    224), -16, 0.0, 0.0, 1),
                        layer(strip([silhouette(self.forest_tree, (14, 55, 16), halve=False, t=0.7, light=md(40, 100, 30),
                                                shade=md(0, 52, 0))], 320, 160, 6, gap=(0, 30)), 0, 0.3, 0.0)],
            tint=(0.2, 0.6, 0.15), amount=0.14, fx=(3, 0.6, (52, 144, 0), (116, 206, 52)))

        wall = layer(bands([(0, (30, 30, 87)), (120, (60, 60, 140)), (224, (80, 76, 150))], 224), -16, 0.0, 0.0, 1)
        bricks = layer(tint(self.bricks, (60, 60, 140), 0.8), 0, 0.5, 0.5, 2)
        add(HALL, 0, [wall, bricks], tint=(0.4, 0.4, 0.9), amount=0.12)
        add(SKY, 11, [self.sky()], tint=(0.4, 0.4, 0.9), amount=0.06)
        add(HALL, 11, [wall, bricks], tint=(0.4, 0.4, 0.9), amount=0.12)
        add(HALL, 14, [wall, bricks,
                       layer(strip([silhouette(tall(p, 204), (110, 100, 170), halve=False) for p in self.pillar],
                                   3 * (self.pillar[0].shape[1] + 90), 204, 16, gap=(90, 90)), 20, 0.3, 0.0)],
            tint=(1.0, 0.7, 0.45), amount=0.12)

        add(CAVE, HALLS17, [layer(bands([(0, (52, 0, 0)), (100, (87, 0, 0)), (180, (116, 20, 0)), (224, (130, 30, 0))],
                                   224), -16, 0.0, 0.0, 1),
                       layer(tint(self.bricks, (87, 10, 0), 0.9), 0, 0.5, 0.5, 2)],
            tint=(1.0, 0.55, 0.3), amount=0.1)

        add(CAVE, 34, [layer(castle_wall([(1, 1, 1), (1, 1, 1), (1, 2, 2)]), -16, 0.0, 0.0, 1)])
        add(CAVE, 35, [layer(castle_wall([(1, 1, 0), (1, 1, 0), (2, 2, 0)]), -16, 0.0, 0.0, 1)])

        signs = self.tablet_signs()
        add(SKY, TABLET, [layer(bands([(0, (0, 0, 52)), (40, (0, 0, 87)), (80, (0, 0, 116)), (112, (0, 0, 144)),
                                      (144, (0, 0, 116)), (184, (0, 0, 87)), (224, (0, 0, 52))], 224), -16, 0.0, 0.0, 1),
                          layer(signs, 0, 0.0, 0.0, 2, 0.02, 0.01) if signs is not None else None])

        add(NIGHT, 0, [layer(bands([(0, (0, 0, 70)), (80, (0, 0, 130)), (150, (30, 30, 180)), (224, (70, 60, 200))],
                                   224), -16, 0.0, 0.02, 1),
                       layer(specks(256, 160, 61, 60, [(255, 255, 206), (144, 144, 206)]), -16, 0.02, 0.02),
                       layer(crescent(), 22, 0.03, 0.02, NOTINT)],
            tint=(0.2, 0.25, 0.75), amount=0.2)
        return out


def castle_wall(faces):
    W = 1024
    out = np.zeros((224, W, 4), np.uint8)
    n = len(faces)
    for y in range(224):
        course = y // 8
        band = min(n - 1, max(0, (course * 8 - 16 + 4) * n // 192))
        face = faces[band]
        hi = tuple(min(7, v + 1) if v else 0 for v in face)
        dark = tuple(max(0, v - 1) for v in face)
        worn = tuple(max(1, v - 1) if v else 0 for v in face)
        k = y % 8
        start = 8 if y % 16 < 8 else 0
        for x in range(W):
            j = (x - start) % 16
            bx = (x - start) // 16
            h = (bx * 374761393 + course * 668265263) & 0xffffffff
            h = ((h ^ (h >> 13)) * 1274126177) & 0xffffffff
            weathered = band > 0 and (h ^ (h >> 16)) % 9 == 0
            if k == 7 or j == 15:
                c = (0, 0, 0)
            elif k == 6 or j == 14:
                c = dark
            elif k == 0:
                c = face if weathered else hi
            else:
                c = worn if weathered else face
            out[y, x, :3] = tuple(int(DAC[v]) for v in c)
            out[y, x, 3] = 255
    return out


def carve(piece):
    m = piece[:, :, 3] > 0
    h, w = m.shape
    out = np.zeros((h + 2, w + 2, 4), np.uint8)
    mm = np.zeros((h + 2, w + 2), bool)
    mm[1:-1, 1:-1] = m
    body, lit, shade = md(0, 0, 70), md(52, 87, 172), md(0, 0, 30)
    out[mm] = body + (255,)
    up = np.zeros_like(mm); up[1:] = mm[:-1]
    lf = np.zeros_like(mm); lf[:, 1:] = mm[:, :-1]
    dn = np.zeros_like(mm); dn[:-1] = mm[1:]
    rt = np.zeros_like(mm); rt[:, :-1] = mm[:, 1:]
    out[mm & (~up | ~lf)] = shade + (255,)
    edge = ~mm & (up | lf)
    out[edge & ~(dn | rt)] = lit + (255,)
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    dump, od = sys.argv[1], sys.argv[2]
    os.makedirs(od, exist_ok=True)
    for f in os.listdir(od):
        if f.endswith(".png"):
            os.remove(os.path.join(od, f))
    lines = ["# backdrop cram level tint-r g b (0-1) tint-amount glow; then its layers: layer file top fx fy flags dx dy"]
    n = 0
    scenes = Scenes(dump).scenes()
    for cram, level, tint, amount, glow_, layers, fx, fill, field in scenes:
        hexc = lambda c: "%02x%02x%02x" % md(*c)
        lines.append("backdrop %02x %d %g %g %g %g %g %d %g %s %s %d %g" % (
            cram, level, tint[0], tint[1], tint[2], amount, glow_, fx[0], fx[1], hexc(fx[2]), hexc(fx[3]), fill, field))
        for i, (px, top, fx, fy, flags, dx, dy) in enumerate(layers):
            name = "b%02x_l%d_%d.png" % (cram, level, i)
            px = clean(px)
            Image.fromarray(px).save(os.path.join(od, name))
            lines.append("layer %s %d %g %g %d %g %g" % (name, top, fx, fy, flags, dx, dy))
            n += 1
    with open(os.path.join(od, "backdrops.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("%s: %d backdrops, %d layers" % (od, len(scenes), n))


main()
