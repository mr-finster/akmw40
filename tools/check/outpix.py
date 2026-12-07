#!/usr/bin/env python3

import argparse, glob, re
import numpy as np
from PIL import Image

def key(f):
    m = re.search(r"gl_(\d+)_s(\d+)", f); return int(m.group(1)), int(m.group(2))

ap = argparse.ArgumentParser()
ap.add_argument("dir"); ap.add_argument("--view-w", type=float, default=0); ap.add_argument("--rows", default="")
ap.add_argument("--from-frame", type=int, default=0); ap.add_argument("--max-row", type=int, default=150)
o = ap.parse_args()
import os
seq = None
if os.path.exists(o.dir + "/seq.txt"):
    L = open(o.dir + "/seq.txt").read().split("\n")
    h = L[0].split(); g = {h[i]: i for i in range(len(h))}
    seq = dict(W=int(h[g["window"] + 1]), H=int(h[g["window"] + 2]), y0=int(h[g["rows"] + 1]), y1=int(h[g["rows"] + 2]),
               pic=[float(v) for v in h[g["picture"] + 1:g["picture"] + 5]], view_w=float(h[g["view_w"] + 1]))
    fr_of = {int(l.split()[0]): int(l.split()[1]) for l in L[1:] if l.strip()}
    fs = ["%s/seq_%05d.png" % (o.dir, i) for i in sorted(fr_of) if fr_of[i] >= o.from_frame]
    o.view_w = o.view_w or seq["view_w"]
else:
    if not o.view_w: ap.error("--view-w is needed for an akrun folder")
    fs = [f for k, f in sorted((key(f), f) for f in glob.glob(o.dir + "/gl_*_s*.png")) if k[0] >= o.from_frame]
YO = seq["y0"] if seq else 0
class Rows:
    def __init__(s, a): s.a = a
    def __getitem__(s, k):
        y, x = k
        if isinstance(y, slice): y = slice(y.start - YO, y.stop - YO)
        else: y = y - YO
        return s.a[y, x]
def load(f): return Rows(np.asarray(Image.open(f).convert("RGB")).astype(np.float32))
a0 = load(fs[0])
H, W = (seq["H"], seq["W"]) if seq else a0.a.shape[:2]
YE = YO + a0.a.shape[0]
ow, oh = W, W * 192 / o.view_w
if oh > H: oh, ow = H, H * o.view_w / 192
if W - ow <= 2: ow = W
if H - oh <= 2: oh = H
ox, oy = (W - round(ow)) // 2, (H - round(oh)) // 2
if seq and [ox, oy, round(ow), round(oh)] != [round(v) for v in seq["pic"]]:
    print("note: the picture's place as the app gave it, %s, not %s" % (seq["pic"], [ox, oy, ow, oh]))
    ox, oy, ow, oh = int(seq["pic"][0]), int(seq["pic"][1]), seq["pic"][2], seq["pic"][3]
kx, ky = ow / o.view_w, oh / 192
fr = ((o.view_w - 256) / 2) % 1.0
gx = np.floor((np.arange(int(o.view_w - fr)) + 0.5 + fr) * kx).astype(int) + ox
bands = []
only = set(int(r) for r in o.rows.split(",")) if o.rows else None
for r in range(192):
    if only is not None and r not in only: continue
    if r > o.max_row: continue
    y = int((r + 0.5) * ky) + oy
    if not (YO <= y < YE): continue
    row = a0[y, gx].astype(np.int64)
    k = row[:, 0] * 65536 + row[:, 1] * 256 + row[:, 2]
    ch = k[1:] != k[:-1]
    if ch.mean() < 0.3: continue
    a, b = np.minimum(k[1:], k[:-1])[ch], np.maximum(k[1:], k[:-1])[ch]
    u, c = np.unique(a * 2**24 + b, return_counts=True)
    if c.max() < 0.6 * ch.sum(): continue
    p = int(u[np.argmax(c)]); A, B = p >> 24, p & 0xFFFFFF
    if bands and bands[-1][1] == r - 1 and bands[-1][2] == (A, B): bands[-1][1] = r
    else: bands.append([r, r, (A, B)])
def rgb(v): return np.array([(v >> 16) & 255, (v >> 8) & 255, v & 255], float)
res = []
for r0, r1, (A, B) in bands:
    y0, y1 = max(YO, int(r0 * ky) + oy - 2), min(YE, int(np.ceil((r1 + 1) * ky)) + oy + 2)
    cA, cB = rgb(A), rgb(B); d = cB - cA; dd = (d * d).sum()
    def onLine(px, cA=cA, d=d, dd=dd):
        t = np.clip(((px - cA) * d).sum(-1) / dd, 0, 1)
        return (np.abs(px - (cA + t[..., None] * d)).max(-1) <= 2), t
    res.append(dict(r=(r0, r1), A=A, B=B, y=(y0, y1), n=0, ch=0, mx=0, edge=0.0, nE=0))
    res[-1]["onLine"] = onLine
prev = None
for f in fs:
    a = load(f)
    if prev is not None:
        for b in res:
            y0, y1 = b["y"]
            P, Q = prev[y0:y1, ox:ox + int(ow)], a[y0:y1, ox:ox + int(ow)]
            mP, tP = b["onLine"](P); mQ, tQ = b["onLine"](Q)
            m = mP & mQ
            from scipy import ndimage
            rad = int(np.ceil(kx)) + 1
            m &= ~ndimage.binary_dilation(~m, structure=np.ones((2 * rad + 1, 2 * rad + 1), bool))
            diff = np.abs(P - Q).max(-1)
            b["n"] += m.sum(); b["ch"] += (m & (diff > 0)).sum()
            if (m & (diff > 0)).any(): b["mx"] = max(b["mx"], diff[m].max())
            for yy in range(y1 - y0):
                def edges(t, mm):
                    s = t - 0.5; ok = mm[:-1] & mm[1:] & (np.sign(s[:-1]) != np.sign(s[1:])) & (s[:-1] != s[1:])
                    i = np.where(ok)[0]
                    return i + s[i] / (s[i] - s[i + 1])
                e0, e1 = edges(tP[yy], m[yy]), edges(tQ[yy], m[yy])
                if len(e0) and len(e1):
                    j = np.searchsorted(e0, e1).clip(1, len(e0) - 1)
                    near = np.minimum(np.abs(e1 - e0[j - 1]), np.abs(e1 - e0[j]))
                    near = near[near < 0.5 * kx]
                    if len(near): b["edge"] = max(b["edge"], near.max()); b["nE"] += len(near)
    prev = a
print("%s: %d refreshes%s, window %dx%d, picture %.0fx%.0f at %d,%d, %.3f output px a game px" % (o.dir.rstrip("/").split("/")[-1], len(fs), " (window rows %d-%d kept)" % (YO, YE - 1) if seq else "", W, H, ow, oh, ox, oy, kx))
for b in res:
    print("game rows %3d-%3d  %06x/%06x  output rows %4d-%4d: px compared %9d, changed %6d (largest %3d levels), edges %7d, largest edge move %.3f px" %
          (b["r"][0], b["r"][1], b["A"], b["B"], b["y"][0], b["y"][1], b["n"], b["ch"], b["mx"], b["nE"], b["edge"]))
