import argparse
import glob
import os
import sys

import numpy as np
from PIL import Image

DAC = (0, 52, 87, 116, 144, 172, 206, 255)
ROW0 = 18


def lv(v):
    return min(range(8), key=lambda k: abs(DAC[k] - v))


def luma(m):
    return 0.299 * DAC[m[0]] + 0.587 * DAC[m[1]] + 0.114 * DAC[m[2]]


def warm(m):
    r, g, b = m
    top = max(m)
    if top < 7:
        r2 = min(7, r + 1) if (r > 0 or (g == 0 and b == 0)) else 0
        g2 = min(7, g + 1) if (g > 0 or (r == 0 and b == 0)) else 0
        return (r2, g2, b)
    if r == 7 and g == 7:
        return (7, 7, min(7, b + 1))
    return (min(7, r + 1), min(7, g + 1), b)


def cool(m):
    r, g, b = m
    if max(m) <= 1:
        return m
    b2 = max(0, b - 1) if b > max(r, g) else b
    return (max(0, r - 1), max(0, g - 1), b2)


def read_dump(d):
    pngs = sorted(glob.glob(os.path.join(d, "f*_bg.png")))
    if not pngs:
        sys.exit("items: no f*_bg.png in %s" % d)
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
    return np.array(Image.open(png).convert("RGB")), cram, tiles


def shade(L):
    h, w, _ = L.shape
    out = L.copy()

    def at(y, x):
        if 0 <= y < h and 0 <= x < w:
            return tuple(L[y, x])
        return (0, 0, 0)

    def outl(m):
        return max(m) <= 1

    for y in range(h):
        for x in range(w):
            c = tuple(L[y, x])
            if outl(c):
                continue
            u, d, l, r = at(y - 1, x), at(y + 1, x), at(y, x - 1), at(y, x + 1)
            diag = [at(y - 1, x - 1), at(y - 1, x + 1), at(y + 1, x - 1), at(y + 1, x + 1)]
            done = False
            n4 = [u, d, l, r]
            for xx in n4:
                if outl(xx) or xx == c:
                    continue
                k = sum(1 for j in n4 if j == xx)
                ol = sum(1 for j in n4 if j != xx and outl(j))
                if k < 2 or k + ol < 3 or abs(luma(xx) - luma(c)) > 90:
                    continue
                if c in diag:
                    out[y, x] = tuple((a + b + 1) // 2 for a, b in zip(c, xx))
                    done = True
                    break
            if done:
                continue
            ul, ur, dl, dr = diag
            body = ((c == r and c == d and c == dr) or (c == l and c == d and c == dl) or
                    (c == r and c == u and c == ur) or (c == l and c == u and c == ul))
            if not body:
                continue
            if luma(c) >= 200:
                thick_v = c == u and c == at(y - 2, x)
                thick_h = c == l and c == at(y, x - 2)
                if (c != d and thick_v) or (c != r and thick_h):
                    out[y, x] = tuple(max(0, v - 1) for v in c)
                continue
            if c != u:
                rim = outl(u)
                run_l = c == l and c != ul
                run_r = c == r and c != ur
                if rim and run_l and run_r and c == d and c == at(y + 2, x):
                    out[y, x] = warm(warm(c))
                else:
                    out[y, x] = warm(c)
                continue
            deep = c == u and c == at(y - 2, x)
            if c != d:
                corner = outl(d) and (outl(l) or outl(r))
                out[y, x] = cool(cool(c)) if (deep and c == at(y - 3, x)) or corner else cool(c)
                continue
            if deep and c != at(y + 2, x) and (d == at(y + 1, x - 1) or d == at(y + 1, x + 1)):
                out[y, x] = cool(c)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("colours")
    ap.add_argument("out")
    ap.add_argument("--scale", type=int, default=1, choices=(1, 2))
    a = ap.parse_args()
    img, cram, tiles = read_dump(a.dump)
    remap = {}
    with open(a.colours) as f:
        for line in f:
            p = line.split("#")[0].split()
            if len(p) == 2:
                v = int(p[1], 16)
                remap[int(p[0], 16) & 63] = (lv((v >> 16) & 255), lv((v >> 8) & 255), lv(v & 255))
    lvl = (0, 85, 170, 255)
    sms = {}
    for c in cram[:32]:
        c &= 63
        sms[(lvl[c & 3], lvl[(c >> 2) & 3], lvl[(c >> 4) & 3])] = c
    y0 = ROW0 * 8
    pic = img[y0:, :]
    h, w, _ = pic.shape
    L = np.zeros((h, w, 3), int)
    for y in range(h):
        for x in range(w):
            c = sms.get(tuple(int(v) for v in pic[y, x]))
            if c is None:
                sys.exit("items: a colour that isn't in the map's palette at %d,%d" % (x, y0 + y))
            L[y, x] = remap.get(c, (lv(lvl[c & 3]), lv(lvl[(c >> 2) & 3]), lv(lvl[(c >> 4) & 3])))
    solid = L.max(axis=2) > 1
    lab = np.full((h, w), -1, int)
    n = 0
    keep = np.zeros((h, w), bool)
    for y in range(h):
        for x in range(w):
            if not solid[y, x] or lab[y, x] >= 0:
                continue
            st, comp = [(y, x)], []
            lab[y, x] = n
            while st:
                cy, cx = st.pop()
                comp.append((cy, cx))
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        yy, xx = cy + dy, cx + dx
                        if 0 <= yy < h and 0 <= xx < w and solid[yy, xx] and lab[yy, xx] < 0:
                            lab[yy, xx] = n
                            st.append((yy, xx))
            if len({tuple(L[p]) for p in comp}) >= 2:
                for p in comp:
                    keep[p] = True
            n += 1
    S = shade(L)
    os.makedirs(a.out, exist_ok=True)
    made = set()
    for c, r, kp, hf, vf in tiles:
        if r < ROW0 or kp in made:
            continue
        ys, xs = (r - ROW0) * 8, c * 8
        if ys + 8 > h:
            continue
        t_old, t_new, k = L[ys:ys + 8, xs:xs + 8], S[ys:ys + 8, xs:xs + 8], keep[ys:ys + 8, xs:xs + 8]
        if not k.any():
            continue
        t = np.where(k[:, :, None], t_new, t_old)
        if (t == t_old).all():
            continue
        if hf:
            t = t[:, ::-1]
        if vf:
            t = t[::-1, :]
        rgb = np.vectorize(lambda v: DAC[v])(t).astype(np.uint8)
        im = Image.fromarray(rgb, "RGB").convert("RGBA")
        if a.scale > 1:
            im = im.resize((8 * a.scale, 8 * a.scale), Image.NEAREST)
        im.save(os.path.join(a.out, "%s.png" % kp))
        made.add(kp)
    print("%s: %d inventory tiles" % (a.out, len(made)))


if __name__ == "__main__":
    main()
