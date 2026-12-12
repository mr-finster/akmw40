#!/usr/bin/env python3

import argparse, sys
import numpy as np

GW, GH, HEAD = (256 + 2 * 216) // 8, (192 + 2 * 16) // 8, 32
REC = HEAD + GW * GH
LEFT, RIGHT = 216 // 8, (216 + 256) // 8

def load(path):
    a = np.memmap(path, dtype=np.uint8, mode="r")
    n = len(a) // REC
    a = a[: n * REC].reshape(n, REC)
    head = a[:, :HEAD].copy().view("<i4").reshape(n, 8)
    return head, a[:, HEAD:].reshape(n, GH, GW)

def runs(frames, key):
    out = []
    for f, k, v in frames:
        if out and out[-1]["kind"] == k and f - out[-1]["last"] <= 2:
            o = out[-1]; o["last"] = f
            if v > o["worst_v"]: o["worst_v"], o["worst"] = v, f
        else:
            out.append({"kind": k, "first": f, "last": f, "worst": f, "worst_v": v})
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("orig"); ap.add_argument("art")
    ap.add_argument("--min", type=int, default=6)
    ap.add_argument("--list", type=int, default=60)
    o = ap.parse_args()
    h8, g8 = load(o.orig)
    h16, g16 = load(o.art)
    at16 = {int(f): i for i, f in enumerate(h16[:, 0])}
    n = len(h8)
    wing = np.ones(GW, bool); wing[LEFT:RIGHT] = False
    rows = slice(2, GH - 2)
    found, info = [], {}
    for i in range(n):
        f, st, lv, cx, cy, bd, fl, side = h8[i]
        j = at16.get(int(f), -1)
        if j < 0: continue
        play = (st & 15) == 10 and (fl & 3) == 3 and (h16[j][6] & 3) == 3
        if not play: continue
        a, b = g8[i][rows][:, wing], g16[j][rows][:, wing]
        s8, s16 = (a & 4) != 0, (b & 4) != 0
        e8, e16 = (a & 7) == 1, (b & 7) == 1
        only16 = (b & 7) == 4
        only8 = (a & 7) == 4
        h_8 = int((e8 & only16).sum()); h_16 = int((e16 & only8).sum())
        if h_8 >= o.min: found.append((int(f), "hole8", h_8))
        if h_16 >= o.min: found.append((int(f), "hole16", h_16))
        info[int(f)] = (int(lv), int(cx), int(cy))
        for h, k, name in ((h8, i, "flip8"), (h16, j, "flip16")):
            if not k: continue
            p = h[k - 1]
            if (p[1] & 15) == 10 and (p[6] & 3) == 3 and p[2] == h[k][2] and p[5] != h[k][5]:
                found.append((int(f), name, 1))
    by = {}
    for f, k, v in found: by.setdefault(k, []).append((f, k, v))
    total = 0
    for k in sorted(by):
        rs = runs(sorted(by[k]), k)
        total += len(rs)
        print(f"{k}: {len(rs)} findings ({len(by[k])} frames)")
        for r in sorted(rs, key=lambda r: -r["worst_v"] * (r["last"] - r["first"] + 1))[: o.list]:
            lv, cx, cy = info.get(r["worst"], (0, 0, 0))
            print(f"   frames {r['first']}-{r['last']} ({r['last'] - r['first'] + 1}), worst {r['worst']}: {r['worst_v']} squares; level {lv}, camera {cx},{cy}")
    print(f"{n} frames, {total} findings")
    return 1 if total else 0

if __name__ == "__main__":
    sys.exit(main())
