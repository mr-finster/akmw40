#!/usr/bin/env python3

import argparse
import hashlib
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKRUN = os.path.join(ROOT, "build", "bin", "akrun")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")


def press_script():
    p = ["--press", "200:1:5", "--press", "400:1:5", "--press", "600:2:5", "--press", "640:R:1400"]
    for f in range(660, 2001, 12):
        p += ["--press", "%d:1:3" % f]
    for f in range(680, 2001, 45):
        p += ["--press", "%d:2:14" % f]
    return p


def render(job):
    out, args, shots = job
    os.makedirs(out, exist_ok=True)
    cmd = [AKRUN, "--rom", ROM] + args + ["--gl", "--aspect", "1.3333", "--size", "256x192", "--fx", "off",
                                         "--shot", shots, "--dump-art", out, "--out", out]
    subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return out


def groups(mask):
    h, w = mask.shape
    grown = mask.copy()
    for dy in (-2, -1, 1, 2):
        grown |= np.roll(mask, dy, 0)
    g2 = grown.copy()
    for dx in (-2, -1, 1, 2):
        g2 |= np.roll(grown, dx, 1)
    seen = np.zeros_like(g2)
    boxes = []
    for y0, x0 in zip(*np.nonzero(g2)):
        if seen[y0, x0]:
            continue
        stack = [(y0, x0)]
        seen[y0, x0] = True
        ys, xs = [], []
        while stack:
            y, x = stack.pop()
            ys.append(y)
            xs.append(x)
            for q in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if 0 <= q[0] < h and 0 <= q[1] < w and g2[q] and not seen[q]:
                    seen[q] = True
                    stack.append(q)
        y1, y2, x1, x2 = min(ys), max(ys) + 1, min(xs), max(xs) + 1
        if mask[y1:y2, x1:x2].sum() >= 12 and y2 - y1 <= 48 and x2 - x1 <= 48:
            boxes.append((y1, y2, x1, x2))
    return boxes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--pack", default=os.path.join(ROOT, "build", "pack", "alexkidd16.pack"))
    ap.add_argument("--movie")
    ap.add_argument("--frames", type=int, default=0)
    ap.add_argument("--step", type=int, default=20)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    jobs = []
    if a.movie:
        n = a.frames or os.path.getsize(a.movie)
        jobs.append((os.path.join(a.out, "movie"), ["--movie", a.movie, "--frames", str(n), "--art", a.pack],
                     "%d" % 700 + "".join(",%d" % f for f in range(700 + a.step, n, a.step))))
    else:
        for lv in range(1, 18):
            jobs.append((os.path.join(a.out, "l%d" % lv), ["--level", str(lv), "--frames", "2001", "--art", a.pack] +
                         press_script(), ",".join(str(f) for f in range(240, 2001, a.step))))
    with ThreadPoolExecutor(8) as ex:
        dirs = list(ex.map(render, jobs))
    kept, seen = [], set()
    for d in dirs:
        for name in sorted(os.listdir(d)):
            if not name.endswith("_spr.png"):
                continue
            f = name[1:6]
            shot, gl = os.path.join(d, "shot_%s.png" % f), os.path.join(d, "gl_%s.png" % f)
            if not (os.path.exists(shot) and os.path.exists(gl)):
                continue
            spr = np.asarray(Image.open(os.path.join(d, name)).convert("RGBA"))
            orig = np.asarray(Image.open(shot).convert("RGB"))
            new = np.asarray(Image.open(gl).convert("RGB"))
            for y1, y2, x1, x2 in groups(spr[:, :, 3] > 0):
                key = hashlib.sha1(spr[y1:y2, x1:x2].tobytes()).hexdigest()
                if key in seen:
                    continue
                seen.add(key)
                m = spr[y1:y2, x1:x2, 3] > 0
                bgc = np.array([40, 40, 48], np.uint8)
                o = np.where(m[:, :, None], orig[y1:y2, x1:x2], bgc)
                n = np.where(m[:, :, None], new[y1:y2, x1:x2], bgc)
                kept.append((o.astype(np.uint8), n.astype(np.uint8)))
    S, pad, width = 3, 6, 1500
    rows, row, x, rh = [], [], 0, 0
    for o, n in kept:
        w = (o.shape[1] * 2 + 2) * S + pad
        if x + w > width and row:
            rows.append((row, rh))
            row, x, rh = [], 0, 0
        row.append((o, n))
        x += w
        rh = max(rh, o.shape[0] * S + pad)
    if row:
        rows.append((row, rh))
    sheet = Image.new("RGB", (width, sum(r[1] for r in rows) + pad), (40, 40, 48))
    y = pad
    for row, rh in rows:
        x = pad
        for o, n in row:
            io = Image.fromarray(o).resize((o.shape[1] * S, o.shape[0] * S), Image.NEAREST)
            inn = Image.fromarray(n).resize((n.shape[1] * S, n.shape[0] * S), Image.NEAREST)
            sheet.paste(io, (x, y))
            sheet.paste(inn, (x + io.width + 2 * S, y))
            x += io.width * 2 + 2 * S + pad
        y += rh
    sheet.save(os.path.join(a.out, "sprites.png"))
    print("%d sprites; %s" % (len(kept), os.path.join(a.out, "sprites.png")), file=sys.stderr)


if __name__ == "__main__":
    main()
