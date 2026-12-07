#!/usr/bin/env python3

import argparse
import glob
import re
import sys

import numpy as np
from PIL import Image


def key(f):
    m = re.search(r"gl_(\d+)(?:_s(\d))?", f)
    return int(m.group(1)), int(m.group(2) or 0), f


def colours(f):
    a = np.asarray(Image.open(f).convert("RGB")).astype(np.int64)
    return a[..., 0] * 65536 + a[..., 1] * 256 + a[..., 2]


def checker_pair(r):
    ch = r[1:] != r[:-1]
    if ch.mean() < 0.05:
        return None
    a, b = np.minimum(r[1:], r[:-1])[ch], np.maximum(r[1:], r[:-1])[ch]
    u, c = np.unique(a * (1 << 24) + b, return_counts=True)
    if c.max() < 0.6 * ch.sum():
        return None
    best = u[np.argmax(c)]
    return np.array([best >> 24, best & 0xFFFFFF])


def screen(o):
    fs = [f for _, _, f in sorted(key(f) for f in glob.glob(o.dir + "/gl_*.png"))]
    gy = None

    def grid(f):
        nonlocal gy
        k = colours(f)
        if not o.view_w:
            gy = np.arange(k.shape[0])
            return k
        kx, ky = k.shape[1] / o.view_w, o.win_h / 192.0
        g = np.arange(192)
        yy = np.floor((g + 0.5) * ky - o.crop_y0).astype(int)
        ok = (yy >= 0) & (yy < k.shape[0])
        fr = ((o.view_w - 256) / 2) % 1.0
        xx = np.floor((np.arange(int(o.view_w) - 1) + 0.5 + fr) * kx).astype(int)
        gy = g[ok]
        return k[yy[ok]][:, xx]

    only = set(int(r) for r in o.rows.split(",")) if o.rows else set()
    ref = grid(fs[0])
    rows = []
    for y in range(ref.shape[0]):
        t = checker_pair(ref[y])
        if t is not None and (not only or gy[y] in only):
            rows.append((y, t))
    n_row, m_row, per = np.zeros(len(rows)), np.zeros(len(rows)), []
    for f in fs[1:]:
        k = grid(f)
        n = m = 0
        for i, (y, t) in enumerate(rows):
            both = np.isin(ref[y], t) & np.isin(k[y], t)
            d = (both & (ref[y] != k[y])).sum()
            n_row[i] += both.sum()
            m_row[i] += d
            n += both.sum()
            m += d
        per.append((f.split("/")[-1], m / max(n, 1)))
    for i, (y, t) in enumerate(rows):
        print("row %4d  %06x %06x  swapped %.4f" % (gy[y], t[0], t[1], m_row[i] / max(n_row[i], 1)))
    if o.csv:
        with open(o.csv, "w") as f:
            f.write("".join("%s,%.6f\n" % p for p in per))
    v = np.array([p[1] for p in per])
    print("%s: checker rows %d, pictures %d, swapped mean %.4f max %.4f, pictures over 1%% %d" %
          (o.dir.rstrip("/").split("/")[-1], len(rows), len(per), v.mean(), v.max(), (v > 0.01).sum()))


def eye(o):
    pos = {}
    for line in open(o.motion):
        w = line.split()
        if not w or w[0] != "motion":
            continue
        pos[(int(w[1][1:]), float(w[3]))] = float(w[5]) if o.layer < 0 else float(w[7 + o.layer].split(":")[1])
    fs = sorted((n, s, f) for n, s, f in (key(f) for f in glob.glob(o.dir + "/gl_*_s[12].png")))
    rows = [int(r) for r in o.rows.split(",")]
    prev = None
    out = []
    print("picture      move  screen   eye")
    for n, s, f in fs:
        k, p = colours(f), pos[(n + o.offset, 0.5 if s == 1 else 1.0)]
        if prev is not None:
            pk, pp = prev
            shift = int(round((p - pp) * o.scale))
            res = []
            for sh in (0, shift):
                num = den = 0
                for y in rows:
                    t = checker_pair(pk[y])
                    if t is None:
                        continue
                    a, b = pk[y], np.roll(k[y], -sh)
                    lo, hi = abs(sh) + 8, len(a) - abs(sh) - 8
                    both = np.isin(a[lo:hi], t) & np.isin(b[lo:hi], t)
                    den += both.sum()
                    num += (both & (a[lo:hi] != b[lo:hi])).sum()
                res.append(num / max(den, 1))
            out.append((p - pp, res[0], res[1]))
            print("%5d s%d  %+6.2f  %.3f  %.3f" % (n, s, p - pp, res[0], res[1]))
        prev = (k, p)
    v = np.array(out)
    print("mean: move %.2f game px a refresh, swapped on the screen %.3f, to the eye %.3f" % tuple(v.mean(0)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["screen", "eye"])
    ap.add_argument("dir")
    ap.add_argument("--view-w", type=float, default=0)
    ap.add_argument("--win-h", type=float, default=0)
    ap.add_argument("--crop-y0", type=float, default=0)
    ap.add_argument("--rows", default="")
    ap.add_argument("--csv", default="")
    ap.add_argument("--motion", default="")
    ap.add_argument("--offset", type=int, default=0)
    ap.add_argument("--layer", type=int, default=-1)
    ap.add_argument("--scale", type=float, default=6)
    o = ap.parse_args()
    if o.mode == "eye" and (not o.motion or not o.rows):
        sys.exit("eye: --motion and --rows")
    (screen if o.mode == "screen" else eye)(o)


if __name__ == "__main__":
    main()
