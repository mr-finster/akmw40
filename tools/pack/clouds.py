"""
    python3 -I tools/pack/clouds.py DUMP_DIR OUT_TILES_DIR
"""

import glob
import os
import sys

import numpy as np
from PIL import Image

SKY, WHITE, OUTLINE = (0, 0, 255), (255, 255, 255), (0, 170, 255)
KEEP = set()


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    dump, od = sys.argv[1], sys.argv[2]
    os.makedirs(od, exist_ok=True)
    keys = set()
    for txt in glob.glob(os.path.join(dump, "l*", "f*_bg.txt")) + glob.glob(os.path.join(dump, "map*", "m*_bg.txt")):
        pic = None
        with open(txt) as fh:
            raw = fh.read().splitlines()
        if any(l.startswith("# level ") and int(l.split()[2]) in KEEP for l in raw):
            continue
        lines = [l.split() for l in raw if l and l[0] != "#"]
        for c, r, kp, ka, hf, vf, pr in lines:
            if kp in keys:
                continue
            if pic is None:
                pic = np.array(Image.open(txt[:-4] + ".png").convert("RGB"))
                v, n = np.unique(pic.reshape(-1, 3), axis=0, return_counts=True)
                if tuple(int(x) for x in v[n.argmax()]) != SKY:
                    break
            t = pic[int(r) * 8:int(r) * 8 + 8, int(c) * 8:int(c) * 8 + 8].reshape(-1, 3)
            cols = {tuple(int(x) for x in p) for p in t}
            white = int((t == WHITE).all(1).sum())
            outline = int((t == OUTLINE).all(1).sum())
            if os.path.exists(os.path.join(od, "%s.png" % kp)) or (SKY not in cols and outline > white):
                continue
            if cols <= {SKY, WHITE, OUTLINE} and cols != {SKY} and (OUTLINE in cols or cols == {WHITE}):
                keys.add(kp)
                keys.add(ka)
    img = Image.new("RGBA", (8, 8), (0, 0, 0, 1))
    for k in keys:
        img.save(os.path.join(od, "%s.png" % k))
    print("%s: %d cloud tiles" % (od, len(keys)))


main()
