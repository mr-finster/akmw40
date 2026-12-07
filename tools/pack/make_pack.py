"""
    python3 -I tools/pack/make_pack.py --out alexkidd16.pack [--palette colours.txt] [--any] \\
        dump/f00700_bg.png:redrawn/f00700_bg.png dump/f00700_spr.png:redrawn/f00700_spr.png ...
"""

import argparse
import collections
import os
import struct
import sys

from PIL import Image


def read_index(txt):
    out = []
    bg = txt.endswith("_bg.txt")
    with open(txt) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            p = line.split()
            if bg:
                c, r, kp, ka, hf, vf, _ = p
                out.append((int(c) * 8, int(r) * 8, int(kp, 16), int(ka, 16), int(hf), int(vf)))
            else:
                x, y, kp, ka = p
                out.append((int(x), int(y), int(kp, 16), int(ka, 16), 0, 0))
    return out, bg


DAC = (0, 52, 87, 116, 144, 172, 206, 255)


def add_variants(votes, keys, seen, tn, seed=7):
    import random
    rng = random.Random(seed)
    varied = {}
    def step(c, d):
        r, g, b = (c >> 16) & 255, (c >> 8) & 255, c & 255
        out = []
        for v in (r, g, b):
            i = min(range(8), key=lambda k: abs(DAC[k] - v))
            out.append(DAC[max(0, min(7, i + d))] if v else 0)
        return (c & 0xff000000) | (out[0] << 16) | (out[1] << 8) | out[2]
    n = 0
    for key in keys:
        v = votes.get(key)
        if not v or sum(v.values()) < seen:
            continue
        base = v.most_common(1)[0][0]
        if any((p >> 24) < 128 for p in base):
            continue
        cols = collections.Counter(p & 0xffffff for p in base)
        if len(cols) < 3:
            continue
        main = cols.most_common(1)[0][0]
        darkest = min(cols, key=lambda c: sum(((c >> sh) & 255) for sh in (16, 8, 0)))
        comps = []
        seen_px = set()
        for i0 in range(tn * tn):
            c0 = base[i0] & 0xffffff
            if i0 in seen_px or c0 == darkest:
                continue
            comp, stack = [], [i0]
            seen_px.add(i0)
            while stack:
                i = stack.pop()
                comp.append(i)
                x, y = i % tn, i // tn
                for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    j = ny * tn + nx
                    if 0 <= nx < tn and 0 <= ny < tn and j not in seen_px and (base[j] & 0xffffff) == c0:
                        seen_px.add(j)
                        stack.append(j)
            inner = [i for i in comp if i % tn not in (0, tn - 1) and i // tn not in (0, tn - 1)]
            if len(inner) >= 3:
                comps.append(inner)
        made = []
        for kind in ("dark", "light", "crack", "dark", "spot"):
            q = list(base)
            if kind in ("dark", "light") and comps:
                for comp in rng.sample(comps, min(2, len(comps))):
                    for i in comp:
                        q[i] = step(q[i], -1 if kind == "dark" else 1)
            elif kind == "crack":
                big = [c for c in comps if len(c) >= 6]
                if not big:
                    continue
                comp = set(big[rng.randrange(len(big))])
                i = sorted(comp)[len(comp) // 2]
                x, y = i % tn, i // tn
                dx = rng.choice((-1, 1))
                for k in range(3):
                    j = (y + k) * tn + x + (dx if k == 2 else 0) * 1
                    if j in comp:
                        q[j] = (q[j] & 0xff000000) | darkest
            else:
                for _ in range(20):
                    w, h = rng.randint(2, 3), rng.randint(1, 2)
                    x0, y0 = rng.randint(1, tn - 1 - w), rng.randint(1, tn - 1 - h)
                    idx = [(y0 + y) * tn + x0 + x for y in range(h) for x in range(w)]
                    if all((base[i] & 0xffffff) == main for i in idx):
                        for i in idx:
                            q[i] = step(q[i], -1)
                        break
            if tuple(q) != base:
                made.append(tuple(q))
        if not made:
            continue
        varied[key] = [base] * 3 + made
        n += 1
    print("%d wall and floor tiles varied" % n, file=sys.stderr)
    return varied


CURTAIN = {"light": 0x90CECE, "body": 0x74ACAC, "shade": 0x579090, "deep": 0x347474, "trim": 0xFFCE00}
FOLD = ("shade", "body", "body", "light", "light", "body", "body", "shade")
CURTAIN_IN = {0x00FFFF: "body", 0x00CECE: "shade", 0x00ACAC: "deep"}
CURTAIN_OUT = {0x00CEFF: "light", 0x00ACFF: "body", 0x0090CE: "shade", 0x3474CE: "deep", 0x5757AC: "deep"}
DOOR_KA = (0x8F1F34C3D3D00B9E, 0xD00403325BF70547, 0x3874475764052A39)
CYAN, WALL = (0, 255, 255), (170, 85, 0)


def curtains(votes, pairs, any_, tn):
    if os.environ.get("AK_CURTAIN_OLD"):
        return 0
    s = tn // 8
    door, place, pics = set(), collections.defaultdict(list), {}
    for pair in pairs:
        dump = pair.split(":", 1)[0]
        if not dump.endswith("_bg.png"):
            continue
        index, _ = read_index(dump[:-4] + ".txt")
        shop = os.path.basename(os.path.dirname(dump)) == "shop"
        if shop:
            pics[dump] = Image.open(dump).convert("RGB").load()
        for x0, y0, kp, ka, hf, vf in index:
            key = ka if any_ else kp
            if ka in DOOR_KA:
                door.add(key)
            if shop and any(pics[dump][x0 + i, y0 + j] == CYAN for i in range(8) for j in range(8)):
                place[key].append((dump, x0, y0, hf, vf))
    n = 0
    for key, where in place.items():
        if key not in votes or not votes[key]:
            continue
        edge, wall = [True] * 64, [False] * 64
        for dump, x0, y0, hf, vf in where:
            pic = pics[dump]
            for ty in range(8):
                for tx in range(8):
                    sx, sy = x0 + (7 - tx if hf else tx), y0 + (7 - ty if vf else ty)
                    e = w = False
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        nx, ny = sx + dx, sy + dy
                        if not (0 <= nx < 256 and 0 <= ny < 224):
                            e = True
                            continue
                        c = pic[nx, ny]
                        e |= c != CYAN
                        w |= c == WALL and dy == 0
                    edge[ty * 8 + tx] &= e
                    wall[ty * 8 + tx] |= w
        best = list(votes[key].most_common(1)[0][0])
        for i, v in enumerate(best):
            x, y = i % tn // s, i // tn // s
            part = CURTAIN_IN.get(v & 0xFFFFFF) if (v >> 24) >= 128 else None
            if part is None:
                continue
            if edge[y * 8 + x] and wall[y * 8 + x]:
                part = "trim"
            elif part == "body":
                part = FOLD[x]
            best[i] = 0xFF000000 | CURTAIN[part]
        votes[key] = collections.Counter({tuple(best): 1})
        n += 1
    for key in sorted(door):
        if key not in votes or not votes[key] or key in place:
            continue
        best = [0xFF000000 | CURTAIN[CURTAIN_OUT[v & 0xFFFFFF]] if (v >> 24) >= 128 and (v & 0xFFFFFF) in CURTAIN_OUT
                else v for v in votes[key].most_common(1)[0][0]]
        votes[key] = collections.Counter({tuple(best): 1})
        n += 1
    return n


def round_boxes(votes, keys, tn):
    def rim(p):
        if (p >> 24) < 128:
            return False
        r, g, b = (p >> 16) & 255, (p >> 8) & 255, p & 255
        return (r >= 200 and g >= 100 and b <= 120) or (r >= 200 and g >= 200 and b >= 140)
    def gold(p):
        r, g, b = (p >> 16) & 255, (p >> 8) & 255, p & 255
        return (p >> 24) >= 128 and r >= 200 and g >= 170 and b <= 60
    n = 0
    for key in keys:
        v = votes.get(key)
        if not v:
            continue
        new = collections.Counter()
        for px, cnt in v.items():
            if sum(gold(p) for p in px) < 8:
                new[px] += cnt
                continue
            q = list(px)
            for cx, cy in ((0, 0), (tn - 1, 0), (0, tn - 1), (tn - 1, tn - 1)):
                row = all(rim(px[cy * tn + x]) for x in range(tn))
                col = all(rim(px[y * tn + cx]) for y in range(tn))
                if row and col:
                    q[cy * tn + cx] = 0x01000000
                    n += 1
            new[tuple(q)] += cnt
        votes[key] = new
    print("%d box corners rounded" % n, file=sys.stderr)


def to_native(img, w, h):
    img = img.convert("RGBA")
    if img.size == (w, h):
        return img
    sx, sy = img.width / w, img.height / h
    src = img.load()
    out = Image.new("RGBA", (w, h))
    dst = out.load()
    for y in range(h):
        for x in range(w):
            x0, x1 = int(x * sx), max(int(x * sx) + 1, int((x + 1) * sx))
            y0, y1 = int(y * sy), max(int(y * sy) + 1, int((y + 1) * sy))
            count = collections.Counter()
            for yy in range(y0, y1):
                for xx in range(x0, x1):
                    r, g, b, a = src[xx, yy]
                    q = (r >> 3, g >> 3, b >> 3, 1 if a >= 128 else 0)
                    edge = xx in (x0, x1 - 1) or yy in (y0, y1 - 1)
                    count[q] += 1 if edge else 3
            r, g, b, a = count.most_common(1)[0][0]
            dst[x, y] = ((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255 if a else 0)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--palette")
    ap.add_argument("--tiles")
    ap.add_argument("--any", action="store_true")
    ap.add_argument("--vary", type=int, default=0,
                    help="background tiles seen at least this often get subtle variants (0: none)")
    ap.add_argument("--free-outline", action="store_true")
    ap.add_argument("--variants", type=int, default=1)
    ap.add_argument("--scale", type=int, default=1, choices=(1, 2))
    ap.add_argument("--material", action="append", default=[])
    ap.add_argument("--backdrops")
    ap.add_argument("--liquid", action="append", default=[])
    ap.add_argument("--edits")
    ap.add_argument("pairs", nargs="*")
    a = ap.parse_args()
    S = a.scale
    TN = 8 * S

    votes = collections.defaultdict(collections.Counter)
    for pair in a.pairs:
        dump, redraw = pair.split(":", 1)
        index, bg = read_index(dump[:-4] + ".txt")
        orig = Image.open(dump).convert("RGBA")
        new = to_native(Image.open(redraw), orig.width * S, orig.height * S)
        op, np_ = orig.load(), new.load()
        for x0, y0, kp, ka, hf, vf in index:
            if x0 < 0 or y0 < 0 or x0 + 8 > orig.width or y0 + 8 > orig.height:
                continue
            px = []
            for y in range(TN):
                for x in range(TN):
                    sx, sy = x0 * S + (TN - 1 - x if hf else x), y0 * S + (TN - 1 - y if vf else y)
                    r, g, b, al = np_[sx, sy]
                    if not bg and not a.free_outline:
                        al = op[sx // S, sy // S][3]
                    if bg:
                        al = 1 if al == 1 else 255
                    px.append((al << 24) | (r << 16) | (g << 8) | b if al >= 128 else 0x01000000 if al == 1 else 0)
            votes[ka if a.any else kp][tuple(px)] += 1

    bg_keys = set()
    for pair in a.pairs:
        if pair.split(":", 1)[0].endswith("_bg.png"):
            bg_keys.update((ka if a.any else kp) for _, _, kp, ka, _, _ in read_index(pair.split(":", 1)[0][:-4] + ".txt")[0])
    hand = set()
    if a.tiles:
        hand = {int(n[:-4], 16) for n in os.listdir(a.tiles) if n.endswith(".png")}
    varied = add_variants(votes, bg_keys - hand, a.vary, TN) if a.vary else {}
    round_boxes(votes, bg_keys - hand, TN)

    if a.tiles:
        for name in os.listdir(a.tiles):
            if not name.endswith(".png"):
                continue
            img = Image.open(os.path.join(a.tiles, name)).convert("RGBA")
            if img.size != (TN, TN):
                sys.exit("%s: not %dx%d" % (name, TN, TN))
            px = [(al << 24) | (r << 16) | (g << 8) | b if al >= 128 else 0x01000000 if al == 1 else 0
                  for r, g, b, al in img.get_flattened_data()]
            votes[int(name[:-4], 16)] = collections.Counter({tuple(px): 1})

    print("curtains: %d tiles" % curtains(votes, a.pairs, a.any, TN))

    if a.edits:
        lines = [l.split() for l in open(a.edits) if l.strip() and not l.startswith("#")]
        best = {k: list(v.most_common(1)[0][0]) for k, v in votes.items() if v}
        n = 0
        for kk, x, y, fk, fx, fy in lines:
            kk, fk = int(kk, 16), int(fk, 16)
            if kk not in best or fk not in best:
                continue
            for dy in range(S):
                for dx in range(S):
                    best[kk][(int(y) * S + dy) * TN + int(x) * S + dx] = best[fk][(int(fy) * S + dy) * TN + int(fx) * S + dx]
            n += 1
        for kk in {int(l[0], 16) for l in lines}:
            if kk in best:
                votes[kk] = collections.Counter({tuple(best[kk]): 1})
        print("edits: %d of %d pixels" % (n, len(lines)))

    remap = None
    if a.palette:
        remap = [0] * 64
        seen = set()
        with open(a.palette) as f:
            for line in f:
                p = line.split("#")[0].split()
                if len(p) == 2:
                    remap[int(p[0], 16) & 63] = int(p[1], 16) & 0xffffff
                    seen.add(int(p[0], 16) & 63)
        lv = (0, 85, 170, 255)
        for c in range(64):
            if c not in seen:
                remap[c] = (lv[c & 3] << 16) | (lv[(c >> 2) & 3] << 8) | lv[(c >> 4) & 3]

    materials, mat_keys = [], {}
    for spec in a.material:
        redraw, rest = spec.split("@", 1)
        parts = rest.rsplit(":", 2) if rest.count(":") >= 2 else rest.rsplit(":", 1)
        dump, rect = parts[0], parts[1]
        cell = int(parts[2]) if len(parts) > 2 else 32
        x0, y0, x1, y1 = (int(v) for v in rect.split(","))
        orig = Image.open(dump).convert("RGBA")
        src = Image.open(redraw)
        if src.width * orig.height == src.height * orig.width and src.width >= orig.width:
            img = to_native(src, orig.width * S, orig.height * S).crop((x0 * S, y0 * S, x1 * S, y1 * S))
        else:
            img = src.convert("RGBA")
        px = [(255 << 24) | (r << 16) | (g << 8) | b for r, g, b, _ in img.get_flattened_data()]
        index, _ = read_index(dump[:-4] + ".txt")
        n = 0
        for tx, ty, kp, ka, _, _ in index:
            if x0 <= tx and tx + 8 <= x1 and y0 <= ty and ty + 8 <= y1:
                mat_keys[ka if a.any else kp] = len(materials)
                n += 1
        materials.append((img.width, img.height, cell, px))
        print("material %d: %dx%d, cells of %d, %d tiles of %s" % (len(materials) - 1, img.width, img.height, cell, n, dump))
    for spec in a.liquid:
        parts = spec.split(":")
        img = Image.open(parts[0]).convert("RGBA")
        flow = int(parts[2]) if len(parts) > 2 else 0
        px = [(255 << 24) | (r << 16) | (g << 8) | b for r, g, b, _ in img.get_flattened_data()]
        for k in parts[1].split(","):
            mat_keys[int(k, 16)] = len(materials)
        materials.append((img.width, img.height, 32 | 0x80000000 | ((flow & 255) << 16), px))
        print("liquid %d: %dx%d, %d keys, flow %d" % (len(materials) - 1, img.width, img.height,
                                                      len(parts[1].split(",")), flow))
    for k in mat_keys:
        votes.pop(k, None)

    backdrops = []
    if a.backdrops:
        with open(os.path.join(a.backdrops, "backdrops.txt")) as f:
            for line in f:
                p = line.split("#")[0].split()
                if not p:
                    continue
                if p[0] == "backdrop":
                    fx = (int(p[8]), float(p[9]), int(p[10], 16), int(p[11], 16), int(p[12])) if len(p) > 12 else \
                        (0, 0.0, 0, 0, 0)
                    fx = fx + (float(p[13]) if len(p) > 13 else 1.0,)
                    backdrops.append((int(p[1], 16) & 63, int(p[2]), tuple(float(v) for v in p[3:7]), float(p[7]), [],
                                      fx))
                elif p[0] == "layer":
                    img = Image.open(os.path.join(a.backdrops, p[1])).convert("RGBA")
                    px = [(al << 24) | (r << 16) | (g << 8) | b if al >= 128 else 0
                          for r, g, b, al in img.get_flattened_data()]
                    backdrops[-1][4].append((img.width, img.height, int(p[2]), float(p[3]), float(p[4]), int(p[5]),
                                             float(p[6]), float(p[7]), px))

    conflicts = sum(1 for v in votes.values() if len(v) > 1)
    with open(a.out, "wb") as f:
        f.write(b"AKP3")
        f.write(struct.pack("<IIII", len(votes) + len(mat_keys), 1 if remap else 0, len(materials), S))
        if remap:
            f.write(struct.pack("<64I", *remap))
        for w, h, cell, px in materials:
            f.write(struct.pack("<III", w, h, cell))
            f.write(struct.pack("<%dI" % len(px), *px))
        for key, m in sorted(mat_keys.items()):
            f.write(struct.pack("<QII", key, 1, m))
        for key, v in sorted(votes.items()):
            vs = varied[key] if key in varied else [p for p, _ in v.most_common(max(1, a.variants))]
            f.write(struct.pack("<QII", key, 0, len(vs)))
            for p in vs:
                f.write(struct.pack("<%dI" % (TN * TN), *p))
        f.write(struct.pack("<I", len(backdrops) | 0xe0000000))
        for cram, level, tint, glow, layers, fx in backdrops:
            f.write(struct.pack("<II", cram | (level << 8) | (fx[4] << 16), len(layers)))
            f.write(struct.pack("<fffff", tint[0], tint[1], tint[2], tint[3], glow))
            f.write(struct.pack("<IfII", fx[0], fx[1], fx[2], fx[3]))
            f.write(struct.pack("<f", fx[5]))
            for w, h, top, fx, fy, flags, dx, dy, px in layers:
                f.write(struct.pack("<IIiffIff", w, h, top, fx, fy, flags, dx, dy))
                f.write(struct.pack("<%dI" % len(px), *px))
    print("%s: %d tiles, %d materials, %d backdrops%s%s" % (a.out, len(votes), len(materials), len(backdrops),
                                                         ", a palette" if remap else "",
                                             "; %d tiles redrawn differently in different places (%s)" % (
                                                 conflicts, "kept as variants" if a.variants > 1 else "the most common taken")
                                             if conflicts else ""))


main()
