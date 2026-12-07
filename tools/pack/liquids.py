"""
    python3 -I tools/pack/liquids.py ROM DUMP_DIR COLOURS OUT_DIR
    python3 -I tools/pack/make_pack.py ... --tiles OUT_DIR/tiles $(cat OUT_DIR/liquid_args)
"""

import glob
import math
import os
import sys

import numpy as np
from PIL import Image

DAC = np.array([0, 52, 87, 116, 144, 172, 206, 255])
LV = (0, 85, 170, 255)
GROUPS = [("water", 0x17853, 0x40, 4, (1, 3, 5, 9, 16, 17)), ("swamp", 0x17953, 0x40, 4, (2, 6, 10, 13, 15)),
          ("lavaA", 0x17A53, 0x60, 4, (4,)), ("boil", 0x17BD3, 0x60, 4, (16,)), ("lavaB", 0x17D53, 0x60, 4, (7,))]
SLIME = [(0, 52, 0), (0, 87, 0), (52, 144, 0), (116, 206, 0), (172, 255, 52), (230, 255, 172)]
HOT = [(116, 0, 0), (206, 0, 0), (255, 87, 0), (255, 172, 0), (255, 230, 87), (255, 255, 206)]
COLD = [(0, 0, 116), (170, 230, 255), (180, 235, 255), (0, 172, 255), (87, 230, 255), (206, 255, 255)]
COLD_RAMP = [(0, 0, 116), (0, 0, 206), (0, 87, 255), (0, 172, 255), (87, 230, 255), (206, 255, 255)]
if os.environ.get("AK_BOIL_CENTRE_OLD") is not None:
    COLD = COLD_RAMP
BOIL_OLD = os.environ.get("AK_BOIL_WATER_OLD") is not None


def md(c):
    return tuple(int(DAC[np.abs(DAC - v).argmin()]) for v in c)


def fnv(b, h):
    for x in b:
        h = ((h ^ x) * 1099511628211) & 0xffffffffffffffff
    return h


def tile_key(pat, cram16):
    used = {c for row in indices(pat) for c in row}
    return fnv(bytes((c & 63) if i in used else 0 for i, c in enumerate(cram16)), fnv(pat, 1469598103934665603))


def pattern_key(pat):
    return fnv(pat, 0x84222325cbf29ce4)


def indices(pat):
    return [[sum(((pat[y * 4 + k] >> (7 - x)) & 1) << k for k in range(4)) for x in range(8)] for y in range(8)]


def sms_rgb(c):
    return (LV[c & 3], LV[(c >> 2) & 3], LV[(c >> 4) & 3])


def stage_crams(dump, level):
    out = []
    for f in sorted(glob.glob(os.path.join(dump, "l%d" % level, "f*_bg.txt"))):
        with open(f) as fh:
            for line in fh:
                if line.startswith("# cram"):
                    s = line.split()[2]
                    c = tuple(int(s[i:i + 2], 16) for i in range(0, 64, 2))
                    if c not in out:
                        out.append(c)
                    break
    return out


def save(tdir, key, img):
    img.save(os.path.join(tdir, "%016x.png" % key))


def soften(img, wrap=False):
    a = img.astype(float)
    m = img[:, :, 3] > 0
    h, w = m.shape
    out = img.copy()
    for y in range(h):
        for x in range(w):
            if not m[y, x]:
                continue
            acc, n = np.zeros(3), 0
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    yy, xx = y + dy, x + dx
                    if wrap:
                        yy, xx = yy % h, xx % w
                    elif not (0 <= yy < h and 0 <= xx < w):
                        continue
                    if m[yy, xx]:
                        acc += a[yy, xx, :3]
                        n += 1
            out[y, x, :3] = md(a[y, x, :3] * 0.5 + acc / n * 0.5)
    return out


def slime_surface(frame, w=16):
    out = np.zeros((8, w, 4), np.uint8)
    for x in range(w):
        top = 3 + int(round(1.2 * math.sin(2 * math.pi * (x / w + frame / 4.0))))
        for y in range(top, 8):
            c = SLIME[4] if y == top else SLIME[3] if y == top + 1 else SLIME[2]
            out[y, x] = md(c) + (255,)
    bx = 10
    r = (1, 2, 2, 0)[frame]
    if r:
        for y in range(8):
            for x in range(w):
                if (x - bx) ** 2 + (y - (3 - r)) ** 2 <= r * r:
                    out[y, x] = md(SLIME[3]) + (255,)
        out[max(0, 3 - 2 * r), bx - 1] = md(SLIME[5]) + (255,)
    else:
        for dx in (-2, 2):
            out[1, bx + dx] = md(SLIME[4]) + (255,)
    return out


def slime_body(w=128, h=64, seed=13):
    rng = np.random.default_rng(seed)
    img = np.zeros((h, w, 3), np.uint8)
    img[:, :] = md(SLIME[2])

    def disc(cx, cy, r, col, lit=None, shade=None):
        for y in range(-r - 1, r + 2):
            for x in range(-r - 1, r + 2):
                d = (x * x + y * y) ** 0.5
                if d > r + 0.3:
                    continue
                c = col
                if shade and x + y > r * 0.9:
                    c = shade
                if lit and x + y < -r * 0.9:
                    c = lit
                img[(cy + y) % h, (cx + x) % w] = md(c)

    for _ in range(18):
        disc(int(rng.integers(0, w)), int(rng.integers(0, h)), int(rng.integers(4, 9)), SLIME[1], shade=SLIME[0])
    for _ in range(22):
        disc(int(rng.integers(0, w)), int(rng.integers(0, h)), int(rng.integers(2, 6)), SLIME[3], lit=SLIME[4],
             shade=SLIME[2])
    for _ in range(14):
        cx, cy, r = int(rng.integers(0, w)), int(rng.integers(0, h)), int(rng.integers(1, 3))
        disc(cx, cy, r, SLIME[4], shade=SLIME[3])
        img[(cy - r) % h, (cx - r + 1) % w] = md(SLIME[5])
    return Image.fromarray(img)


BOG_SMS = {(0, 255, 0): 1.0, (0, 170, 0): 0.7, (170, 85, 0): 0.4, (85, 0, 0): 0.1}
BOG = [(0, 52, 0), (52, 52, 0), (52, 87, 0), (87, 116, 0), (87, 144, 0), (116, 172, 0), (144, 206, 52),
       (172, 255, 87), (206, 255, 144)]


def bog(dump, tdir):
    done = set()
    n = 0
    for f in sorted(glob.glob(os.path.join(dump, "l10", "f*_bg.txt"))):
        pic = None
        with open(f) as fh:
            rows = [l.split() for l in fh if l[0] != "#"]
        for c, r, kp, ka, hf, vf, pr in rows:
            if ka in done:
                continue
            if pic is None:
                pic = np.array(Image.open(f[:-4] + ".png").convert("RGB"))
            t = pic[int(r) * 8:int(r) * 8 + 8, int(c) * 8:int(c) * 8 + 8].copy()
            if t.shape[:2] != (8, 8):
                continue
            if int(hf):
                t = t[:, ::-1]
            if int(vf):
                t = t[::-1]
            cols = {tuple(int(v) for v in px) for px in t.reshape(-1, 3)}
            if not (cols <= set(BOG_SMS) | {(0, 0, 255)} and (0, 255, 0) in cols and (85, 0, 0) in cols):
                continue
            done.add(ka)
            sky = (t == (0, 0, 255)).all(2)
            val = np.zeros((8, 8))
            for y in range(8):
                for x in range(8):
                    if not sky[y, x]:
                        val[y, x] = BOG_SMS[tuple(int(v) for v in t[y, x])]
            body = not sky.any()
            out = np.zeros((8, 8, 4), np.uint8)
            for y in range(8):
                for x in range(8):
                    if sky[y, x]:
                        continue
                    acc, k = 0.0, 0
                    for dy in (-1, 0, 1):
                        for dx in (-1, 0, 1):
                            yy, xx = y + dy, (x + dx) % 8
                            if body:
                                yy %= 8
                            elif not 0 <= yy < 8 or sky[yy, xx]:
                                continue
                            acc += val[yy, xx]
                            k += 1
                    v = 0.5 * val[y, x] + 0.5 * acc / k
                    i = 1 + int(round(v * 5))
                    if not body:
                        depth = sum(1 for yy in range(y) if not sky[yy, x])
                        i += 2 if depth == 0 else 1 if depth < 3 else 0
                    out[y, x] = md(BOG[min(len(BOG) - 1, i)]) + (255,)
            im = Image.fromarray(out)
            save(tdir, int(ka, 16), im)
            save(tdir, int(kp, 16), im)
            n += 1
    return n


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    rom = open(sys.argv[1], "rb").read()
    dump, colours, od = sys.argv[2], sys.argv[3], sys.argv[4]
    tdir = os.path.join(od, "tiles")
    os.makedirs(tdir, exist_ok=True)
    for f in os.listdir(tdir):
        os.remove(os.path.join(tdir, f))
    remap = {}
    with open(colours) as fh:
        for line in fh:
            p = line.split("#")[0].split()
            if len(p) == 2:
                v = int(p[1], 16)
                remap[int(p[0], 16)] = ((v >> 16) & 255, (v >> 8) & 255, v & 255)
    n = 0
    surface = {}
    lava_ranks = {}
    boil_lava = os.environ.get("AK_BOIL_LAVA_OLD") is None
    for cram in stage_crams(dump, 4)[:1]:
        all_used = set()
        for f in range(4):
            for t in range(3):
                all_used |= {c for row in indices(rom[0x17A53 + f * 0x60 + t * 32:][:32]) for c in row}
        all_used.add(0)
        all_used = sorted(all_used, key=lambda c: sum(sms_rgb(cram[c])))
        rank_old = os.environ.get("AK_BOIL_RANK_OLD") is not None
        for f in range(4):
            for t in range(3):
                pat = rom[0x17A53 + f * 0x60 + t * 32:0x17A53 + f * 0x60 + t * 32 + 32]
                idx = indices(pat)
                used = sorted({c for row in idx for c in row}, key=lambda c: sum(sms_rgb(cram[c]))) if rank_old else all_used
                lava_ranks[(f, t)] = [[-1 if idx[y][x] == 0 else
                                       min(len(HOT) - 1, 1 + used.index(idx[y][x]) * (len(HOT) - 2) // max(1, len(used) - 1))
                                       for x in range(8)] for y in range(8)]
    for name, addr, size, frames, levels in GROUPS:
        for level in levels:
            for cram in stage_crams(dump, level):
                for f in range(frames):
                    strip = []
                    for t in range(size // 32):
                        pat = rom[addr + f * size + t * 32:addr + f * size + t * 32 + 32]
                        strip.append((pat, indices(pat)))
                    for t, (pat, idx) in enumerate(strip):
                        img = np.zeros((8, 8, 4), np.uint8)
                        used = sorted({c for row in idx for c in row}, key=lambda c: sum(sms_rgb(cram[c])))
                        for y in range(8):
                            for x in range(8):
                                ci = idx[y][x]
                                c = remap.get(cram[ci] & 63, sms_rgb(cram[ci]))
                                if name.startswith("lava") or (name == "boil" and not BOIL_OLD):
                                    if ci != 0:
                                        rank = used.index(ci)
                                        c = (HOT if name != "boil" else COLD_RAMP)[min(len(HOT) - 1, 1 + rank * (len(HOT) - 2) // max(1, len(used) - 1))]
                                elif name == "swamp" and cram[ci] == cram[0]:
                                    img[y, x] = 0
                                    continue
                                elif name == "swamp" and c[0] > c[1]:
                                    c = SLIME[1] if sum(c) < 200 else SLIME[2]
                                img[y, x] = md(c) + (255,)
                        if name == "boil" and not BOIL_OLD and boil_lava and (f, t) in lava_ranks:
                            sky = md(remap.get(cram[0] & 63, sms_rgb(cram[0])))
                            for y in range(8):
                                for x in range(8):
                                    r = lava_ranks[(f, t)][y][x]
                                    img[y, x] = (sky if r < 0 else md(COLD[r])) + (255,)
                        if name in ("swamp", "water") or (name == "boil" and BOIL_OLD):
                            img = soften(img)
                        im = Image.fromarray(img.astype(np.uint8))
                        for half in (0, 16):
                            save(tdir, tile_key(pat, cram[half:half + 16]), im)
                        save(tdir, pattern_key(pat), im)
                        if name in ("swamp", "water"):
                            surface[pattern_key(pat)] = (f, t)
                        n += 1
    bodies = {}
    for f in sorted(glob.glob(os.path.join(dump, "l*", "f*_bg.txt"))):
        grid = {}
        with open(f) as fh:
            for line in fh:
                if line[0] == "#":
                    continue
                c, r, kp, ka, hf, vf = line.split()[:6]
                grid[(int(c), int(r))] = (kp, ka, int(hf), int(vf))
        pic = None
        for (c, r), (kp, ka, _, _) in grid.items():
            if int(ka, 16) not in surface:
                continue
            under = grid.get((c, r + 1))
            if not under or int(under[1], 16) in surface or under[1] in bodies:
                continue
            if pic is None:
                pic = np.array(Image.open(f[:-4] + ".png").convert("RGBA"))
            tile = pic[(r + 1) * 8:(r + 2) * 8, c * 8:(c + 1) * 8].copy()
            if under[2]:
                tile = tile[:, ::-1]
            if under[3]:
                tile = tile[::-1]
            for y in range(8):
                for x in range(8):
                    rgb = tuple(int(v) for v in tile[y, x, :3])
                    cv = [k for k in range(64) if sms_rgb(k) == rgb]
                    tile[y, x, :3] = md(remap.get(cv[0], rgb) if cv else rgb)
                    tile[y, x, 3] = 255
            bodies[under[1]] = (under[0], soften(tile, wrap=True))
    for ka, (kp, tile) in bodies.items():
        im = Image.fromarray(tile.astype(np.uint8))
        save(tdir, int(ka, 16), im)
        save(tdir, int(kp, 16), im)
        n += 1
    n += bog(dump, tdir)
    with open(os.path.join(od, "liquid_args"), "w") as fh:
        fh.write("\n")
    print("%s: %d liquid tiles (%d bodies)" % (od, n, len(bodies)))


main()
