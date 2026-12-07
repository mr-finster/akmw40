"""
    python3 -I tools/pack/hall14.py DUMP_DIR TILES_DIR
"""

import glob
import os
import sys

from PIL import Image

DAC = (0, 52, 87, 116, 144, 172, 206, 255)

PILLAR = {0x28ed5bb6e917eddb: 0, 0xc76f106ebf3cda98: 8, 0x50b7f25830a95613: 0, 0xb09e5054ecbffa90: 8,
          0xa0dbdc75939c1da8: 0, 0x5f1b6c13e79db4da: 8}
STAIRS = (0xc39a717a4a71bdda, 0x4402e65ae302b7b7, 0x2b9e47e65a1577f2)

LIGHT = (0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 5)
GOLD = {
    (255, 255, 170): ((7, 6, 2), (7, 7, 3), (7, 7, 4), (7, 7, 5), (7, 7, 6), (7, 7, 6)),
    (255, 255, 0): ((7, 5, 0), (7, 6, 0), (7, 7, 1), (7, 7, 2), (7, 7, 3), (7, 7, 4)),
    (255, 170, 0): ((6, 4, 0), (7, 5, 0), (7, 5, 0), (7, 6, 1), (7, 6, 1), (7, 6, 2)),
    (170, 85, 0): ((4, 2, 0), (5, 2, 0), (5, 3, 0), (5, 3, 0), (6, 3, 0), (6, 4, 0)),
}
STEP = {
    (255, 85, 0): ((7, 4, 1), (7, 3, 0), (7, 2, 0), (7, 2, 0), (7, 2, 0), (7, 2, 0), (6, 1, 0), (5, 1, 0)),
    (170, 0, 0): ((4, 0, 0),) * 8,
    (85, 0, 0): ((2, 0, 0), (2, 0, 0), (2, 0, 0), (2, 0, 0), (2, 0, 0), (2, 0, 0), (3, 0, 0), (4, 1, 0)),
}


def redraw(key, px):
    out = []
    for y in range(8):
        row = []
        for x in range(8):
            c = px[y][x]
            if key in PILLAR:
                p = PILLAR[key] + x
                lv = GOLD.get(c, (None,) * 6)[LIGHT[min(p, 23 - p)]]
            else:
                lv = STEP.get(c, (None,) * 8)[y]
            row.append(tuple(DAC[v] for v in lv) if lv else tuple(DAC[min(range(8), key=lambda k: abs(DAC[k] - v))]
                                                                   for v in c))
        out.append(row)
    return out


def tiles(dump):
    want = set(PILLAR) | set(STAIRS)
    out = {}
    for txt in sorted(glob.glob(os.path.join(dump, "map14", "*_bg.txt"))):
        im = Image.open(txt[:-4] + ".png").convert("RGB")
        with open(txt) as f:
            for line in f:
                if line.startswith("#") or not line.strip():
                    continue
                c, r, kp, _, hf, vf, _ = line.split()
                k = int(kp, 16)
                if k not in want or k in out:
                    continue
                c, r, hf, vf = int(c), int(r), int(hf), int(vf)
                px = [[im.getpixel((c * 8 + (7 - x if hf else x), r * 8 + (7 - y if vf else y))) for x in range(8)]
                      for y in range(8)]
                out[k] = redraw(k, px)
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    if os.environ.get("AK_HALL14_OLD"):
        print("hall14: none (AK_HALL14_OLD)")
        return
    found = tiles(sys.argv[1])
    os.makedirs(sys.argv[2], exist_ok=True)
    for key, px in found.items():
        im = Image.new("RGBA", (8, 8))
        for y in range(8):
            for x in range(8):
                im.putpixel((x, y), px[y][x] + (255,))
        im.save(os.path.join(sys.argv[2], "%016x.png" % key))
    print("hall14: %d tiles" % len(found))


if __name__ == "__main__":
    main()
