import argparse
import collections
import glob
import os
import random
import sys

import numpy as np
from PIL import Image

DAC = (0, 52, 87, 116, 144, 172, 206, 255)


def lv(rgb):
    return tuple(min(range(8), key=lambda k: abs(DAC[k] - v)) for v in rgb)


def rgb(md):
    return tuple(DAC[max(0, min(7, v))] for v in md)


def read_dump(d):
    pngs = sorted(glob.glob(os.path.join(d, "f*_bg.png")))
    if not pngs:
        sys.exit("tablet: no f*_bg.png in %s" % d)
    png = pngs[-1]
    cram, tiles = None, []
    with open(png[:-4] + ".txt") as f:
        for line in f:
            if line.startswith("# cram "):
                cram = bytes.fromhex(line.split()[2])
            elif line.startswith("#") or not line.strip():
                continue
            else:
                c, r, kp, ka, hf, vf, _ = line.split()
                tiles.append((int(c), int(r), kp, int(hf), int(vf)))
    img = np.array(Image.open(png).convert("RGB"))
    lvl = (0, 85, 170, 255)
    sms = [(lvl[c & 3], lvl[(c >> 2) & 3], lvl[(c >> 4) & 3]) for c in cram[:16]]
    idx = np.full(img.shape[:2], -1, int)
    for i in range(15, -1, -1):
        idx[np.all(img == sms[i], axis=2)] = i
    if (idx < 0).any():
        sys.exit("tablet: %s isn't in its palette" % png)
    return idx, cram, tiles


def components(m, eight=False):
    h, w = m.shape
    lab = np.full((h, w), -1, int)
    sizes = []
    nb = [(-1, 0), (1, 0), (0, -1), (0, 1)] + ([(-1, -1), (-1, 1), (1, -1), (1, 1)] if eight else [])
    for y in range(h):
        for x in range(w):
            if not m[y, x] or lab[y, x] >= 0:
                continue
            n = len(sizes)
            st = [(y, x)]
            lab[y, x] = n
            k = 0
            while st:
                cy, cx = st.pop()
                k += 1
                for dy, dx in nb:
                    yy, xx = cy + dy, cx + dx
                    if 0 <= yy < h and 0 <= xx < w and m[yy, xx] and lab[yy, xx] < 0:
                        lab[yy, xx] = n
                        st.append((yy, xx))
            sizes.append(k)
    return lab, sizes


def at(m, dy, dx, fill=False):
    h, w = m.shape
    out = np.full_like(m, fill)
    ys, yd = (slice(dy, h), slice(0, h - dy)) if dy >= 0 else (slice(0, h + dy), slice(-dy, h))
    xs, xd = (slice(dx, w), slice(0, w - dx)) if dx >= 0 else (slice(0, w + dx), slice(-dx, w))
    out[yd, xd] = m[ys, xs]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("colours")
    ap.add_argument("out")
    a = ap.parse_args()
    idx, cram, tiles = read_dump(a.dump)
    remap = {}
    with open(a.colours) as f:
        for line in f:
            p = line.split("#")[0].split()
            if len(p) == 2:
                remap[int(p[0], 16) & 63] = lv(((int(p[1], 16) >> 16) & 255, (int(p[1], 16) >> 8) & 255,
                                                int(p[1], 16) & 255))

    def base(i):
        c = cram[i] & 63
        if c in remap:
            return remap[c]
        return lv(((0, 85, 170, 255)[c & 3], (0, 85, 170, 255)[(c >> 2) & 3], (0, 85, 170, 255)[(c >> 4) & 3]))

    def find(c):
        for i in range(16):
            if cram[i] & 63 == c:
                return i
        return -1
    BG, BLACK, FACE, SIDE = 0, find(0x00), find(0x2A), find(0x25)
    if min(BLACK, FACE, SIDE) < 0:
        sys.exit("tablet: the dump isn't the Hirotta Stone's close-up (cram %s)" % cram.hex())
    H, W = idx.shape
    bg = idx == BG
    black = idx == BLACK
    face = idx == FACE
    side = idx == SIDE
    sign = ~(bg | black | face | side)
    glab, gsz = components(face)
    checker = np.zeros_like(face)
    for n, s in enumerate(gsz):
        if s < 16:
            checker |= glab == n
    face_open = face & ~checker
    blab, bsz = components(black, eight=True)
    outer = np.zeros(len(bsz), bool)
    near = bg | side
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            nb = at(near, dy, dx)
            for n in np.unique(blab[black & nb]):
                outer[n] = True
    sign_line = black & ~outer[np.maximum(blab, 0)] & (blab >= 0)
    stone_line = black & ~sign_line
    fill = sign | checker

    g0 = base(FACE)
    STONE = {-3: (2, 2, 3), -2: (3, 3, 4), -1: (4, 4, 4), 0: g0, 1: (6, 6, 5), 2: (7, 7, 6)}
    s0 = base(SIDE)
    SIDE_R = {1: (3, 3, 6), 0: s0, -1: (1, 1, 4), -2: (1, 1, 3)}
    WALL_DARK = (1, 1, 2)
    WALL_LIT = (6, 6, 5)

    def gold(i, t):
        r, g, b = base(i)
        if t == 0:
            return (r, g, b)
        if t > 0:
            return (min(7, r + t), min(7, g + t), min(7, b + 2 * t))
        return (max(0, r - (1 if r >= 6 else 2) * -t), max(0, g + 2 * t), max(0, b + t))

    out = np.zeros((H, W, 3), int)
    for i in range(16):
        out[idx == i] = rgb(base(i))

    solid = face | fill | sign_line
    def edge_dist(sx, sy):
        d = np.zeros((H, W), int)
        for k in range(6, 0, -1):
            hit = ~at(solid, sy * k, 0, False) | ~at(solid, 0, sx * k, False) | ~at(solid, sy * k, sx * k, False)
            d[hit] = k
        return d
    tl = edge_dist(-1, -1)
    br = edge_dist(1, 1)
    ys, xs = np.nonzero(solid)
    diag = np.add.outer(np.arange(H) - ys.min(), np.arange(W) - xs.min()).astype(float)
    span = float((ys - ys.min() + xs - xs.min()).max())
    band = np.zeros((H, W), int)
    checker2 = (np.add.outer(np.arange(H), np.arange(W)) & 1).astype(bool)
    cuts = [0.24 * span, 0.60 * span, 0.88 * span]
    band[:] = 1
    for c in cuts:
        past = (diag > c + 1) | ((np.abs(diag - c) <= 1) & checker2)
        band[past] -= 1
    bevel = np.zeros((H, W), int)
    bevel[tl == 1] += 2
    bevel[(tl == 2) | (tl == 3)] += 1
    bevel[br == 1] -= 2
    bevel[(br == 2) | (br == 3)] -= 1
    shade = np.clip(band + bevel, -3, 2)
    rng = random.Random(11)
    clear = face_open.copy()
    for dy in range(-3, 4):
        for dx in range(-3, 4):
            clear &= at(face_open, dy, dx)
    marks = np.zeros((H, W), int)
    placed = []
    cand = list(zip(*np.nonzero(clear)))
    rng.shuffle(cand)
    for y, x in cand:
        if len(placed) >= 16:
            break
        if any(abs(y - py) < 14 and abs(x - px) < 14 for py, px in placed):
            continue
        placed.append((y, x))
        kind = len(placed) % 3
        if kind == 0:
            for dy, dx, t in ((0, 0, -2), (0, 1, -2), (1, 0, -1), (1, 1, 1), (1, 2, 1), (2, 1, 1)):
                marks[y + dy, x + dx] = t
        elif kind == 1:
            for k, (dy, dx) in enumerate(((0, 0), (1, 1), (2, 1), (3, 2), (4, 3))):
                marks[y + dy, x + dx] = -1
                if not marks[y + dy, x + dx + 1]:
                    marks[y + dy, x + dx + 1] = 1
        else:
            for dy, dx, t in ((0, 0, -1), (0, 1, -1), (1, 1, 1)):
                marks[y + dy, x + dx] = t
    shade = np.where(marks != 0, np.clip(shade + marks, -3, 2), shade)
    for t, c in STONE.items():
        out[face_open & (shade == t)] = rgb(c)

    up_face = np.zeros((H, W), int)
    for k in range(1, 6):
        up_face[(up_face == 0) & at(solid | stone_line, -k, 0, False) & ~at(side, -k, 0, False)] = k
    down_out = np.zeros((H, W), int)
    for k in range(1, 6):
        down_out[(down_out == 0) & ~at(side, k, 0, True)] = k
    sd = np.zeros((H, W), int)
    sd[side & (up_face == 2)] = 1
    sd[side & (down_out == 1)] = -1
    sd[side & (down_out == 1) & ~at(side, 0, 1, True)] = -2
    for t, c in SIDE_R.items():
        out[side & (sd == t)] = rgb(c)

    above_fill = at(fill, -1, 0) | at(fill, 0, -1) | at(fill, -1, -1)
    below_fill = at(fill, 1, 0) | at(fill, 0, 1) | at(fill, 1, 1)
    thick = (at(fill, -1, 0) & at(fill, -2, 0)) | (at(fill, 0, -1) & at(fill, 0, -2)) | \
        (at(fill, -1, -1) & at(fill, -2, -2))
    by_face = np.zeros_like(face_open)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            by_face |= at(face_open, dy, dx)
    lit_wall = sign_line & above_fill & ~below_fill & thick & by_face
    dark_wall = sign_line & ~lit_wall
    out[lit_wall] = rgb(WALL_LIT)
    out[dark_wall] = rgb(WALL_DARK)
    tl_line = at(sign_line & ~lit_wall, -1, 0) | at(sign_line & ~lit_wall, 0, -1)
    br_line = at(lit_wall, 1, 0) | at(lit_wall, 0, 1)
    for i in range(16):
        m = (idx == i) & sign
        if not m.any():
            continue
        out[m] = rgb(gold(i, 0))
        out[m & tl_line] = rgb(gold(i, -1))
        out[m & br_line & ~tl_line] = rgb(gold(i, 1))
    ys, xs = np.nonzero(checker)
    for y, x in zip(ys, xs):
        cnt = collections.Counter(int(idx[y + dy, x + dx]) for dy in (-1, 0, 1) for dx in (-1, 0, 1)
                                  if 0 <= y + dy < H and 0 <= x + dx < W and sign[y + dy, x + dx])
        i = cnt.most_common(1)[0][0] if cnt else find(0x0F)
        out[y, x] = rgb(gold(i, -1))

    keys = []
    for c, r, kp, hf, vf in tiles:
        cell = idx[r * 8:r * 8 + 8, c * 8:c * 8 + 8]
        if cell.shape == (8, 8) and not (cell == BG).all() and kp not in keys:
            keys.append(kp)
    os.makedirs(a.out, exist_ok=True)
    Image.fromarray(out.astype(np.uint8), "RGB").save(os.path.join(a.out, "tablet.png"))
    with open(os.path.join(a.out, "keys.txt"), "w") as f:
        f.write(",".join(keys) + "\n")
    print("tablet: %d tiles, %d pits and cracks" % (len(keys), len(placed)), file=sys.stderr)


if __name__ == "__main__":
    main()
