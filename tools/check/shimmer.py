import argparse
import glob
import json
import os
import re
import sys

import numpy as np
from PIL import Image


def load(path):
    a = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
    return a[..., 0] * 0.299 + a[..., 1] * 0.587 + a[..., 2] * 0.114


def picture_box(img):
    rows = np.where(img.max(axis=1) > 8)[0]
    cols = np.where(img.max(axis=0) > 8)[0]
    if len(rows) == 0 or len(cols) == 0:
        return 0, img.shape[0], 0, img.shape[1]
    return rows[0], rows[-1] + 1, cols[0], cols[-1] + 1


def soften(a):
    k = np.array([1, 4, 6, 4, 1], dtype=np.float32) / 16
    out = np.zeros_like(a)
    for i, w in enumerate(k):
        out += w * np.roll(a, i - 2, axis=1)
    return out


def refine(errs, i, maxs):
    d = float(i - maxs)
    if 0 < i < len(errs) - 1:
        e0, e1, e2 = errs[i - 1], errs[i], errs[i + 1]
        den = e0 - 2 * e1 + e2
        if den > 1e-9:
            d += max(-0.5, min(0.5, 0.5 * (e0 - e2) / den))
    return d


def shift_of(a, b, maxs):
    w = a.shape[1]
    lo, hi = maxs, w - maxs
    ref = b[:, lo:hi]
    errs = np.empty(2 * maxs + 1)
    for i, d in enumerate(range(-maxs, maxs + 1)):
        errs[i] = np.abs(ref - a[:, lo - d:hi - d]).mean()
    i = int(np.argmin(errs))
    others = [errs[j] for j in range(1, len(errs) - 1) if abs(j - i) >= 2 and errs[j] <= errs[j - 1] and errs[j] <= errs[j + 1]]
    mixed = bool(others) and min(others) <= errs[i] * 1.15 + 1e-6
    d = refine(errs, i, maxs)
    f = int(np.floor(d))
    k = d - f
    a, b = soften(a), soften(b)
    ref = b[:, lo:hi]
    m = (1 - k) * a[:, lo - f:hi - f] + k * a[:, lo - f - 1:hi - f - 1]
    contrast = max(1.0, float(np.abs(ref - ref.mean()).mean()))
    return d, float(np.abs(ref - m).mean()) / contrast, mixed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--bands", type=int, default=16)
    ap.add_argument("--from", dest="f0", type=int, default=0)
    ap.add_argument("--to", dest="f1", type=int, default=1 << 30)
    ap.add_argument("--tol", type=float, default=0)
    ap.add_argument("--maxshift", type=float, default=6, help="game pixels a refresh")
    ap.add_argument("--axis", default="x", help="x: bands across, their moves across; y: bands down (a shaft)")
    ap.add_argument("--json")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()
    seq = []
    for p in glob.glob(os.path.join(a.dir, "gl_*_s*.png")):
        m = re.search(r"gl_(\d+)_s(\d+)\.png$", p)
        if m and a.f0 <= int(m.group(1)) <= a.f1:
            seq.append((int(m.group(1)), int(m.group(2)), p))
    seq.sort()
    if len(seq) < 3:
        sys.exit("shimmer.py: fewer than 3 pictures in %s" % a.dir)
    imgs = [load(p) for _, _, p in seq]
    if a.axis == "y":
        imgs = [np.ascontiguousarray(im.T) for im in imgs]
    y0, y1, x0, x1 = picture_box(imgs[len(imgs) // 2])
    gp = ((y1 - y0) if a.axis == "x" else (x1 - x0)) / 192.0
    tol = a.tol or max(1.0, gp / 3)
    maxs = max(4, int(a.maxshift * gp + 2))
    bh = (y1 - y0) / a.bands
    out = {"pictures": len(seq), "game_px": gp, "tol": tol, "bands": []}
    for bi in range(a.bands):
        r0, r1 = int(y0 + bi * bh), int(y0 + (bi + 1) * bh)
        step = max(1, (r1 - r0) // 24)
        strips = [im[r0:r1:step, x0:x1] for im in imgs]
        if max(float(s.std()) for s in strips) < 2:
            out["bands"].append({"rows": [r0, r1], "plain": True})
            continue
        steps, mis, mix = [], [], []
        for i in range(1, len(strips)):
            d, e, m = shift_of(strips[i - 1], strips[i], maxs)
            steps.append(d)
            mis.append(e)
            mix.append(m)
        st = np.array(steps)
        mixed = np.array(mix)
        nb = np.array([(st[max(0, i - 1)] + st[min(len(st) - 1, i + 1)]) / 2 if 0 < i < len(st) - 1
                       else st[1 if i == 0 else i - 1] for i in range(len(st))])
        off = np.abs(st - nb)
        moving = (np.abs(nb) > 0.25) & ~mixed
        out["bands"].append({
            "rows": [r0, r1],
            "mean_step": float(st.mean()),
            "max_off": float(off[moving].max()) if moving.any() else 0.0,
            "uneven": int((off[moving] > tol).sum()),
            "refreshes": int(moving.sum()),
            "mixed": int(mixed.sum()),
            "mismatch": float(np.mean(np.array(mis)[moving])) if moving.any() else float(np.mean(mis)),
            "steps": [round(float(s), 2) for s in st],
        })
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    if not a.quiet:
        print("%d pictures, %.2f screen px a game px, tolerance %.2f px" % (len(seq), gp, tol))
        print("band rows        step   max_off uneven/moving mismatch  steps")
        for b in out["bands"]:
            if b.get("plain"):
                print("%4d-%-4d   (plain)" % tuple(b["rows"]))
                continue
            print("%4d-%-4d %7.2f %8.2f %6d/%-6d %7.3f   %s" % (b["rows"][0], b["rows"][1], b["mean_step"], b["max_off"],
                  b["uneven"], b["refreshes"], b["mismatch"], " ".join("%.1f" % s for s in b["steps"][:24])))


main()
