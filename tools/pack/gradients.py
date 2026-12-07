import os
import sys

import numpy as np
from PIL import Image

DAC = [0, 52, 87, 116, 144, 172, 206, 255]


def lv(c):
    return tuple(DAC.index(int(v)) if int(v) in DAC else -1 for v in c)


def main():
    d = sys.argv[1]
    bad = 0
    for line in open(os.path.join(d, "backdrops.txt")):
        p = line.split()
        if not p or p[0] != "layer" or not int(p[5]) & 1:
            continue
        a = np.array(Image.open(os.path.join(d, p[1])).convert("RGB")).astype(int)
        bands, mixed, faults = [], 0, []
        for y in range(a.shape[0]):
            row = a[y]
            if (row == row[0]).all():
                if mixed > 2:
                    faults.append("%d rows of checker at %d" % (mixed, y))
                mixed = 0
                c = lv(row[0])
                if -1 in c:
                    faults.append("not a Mega Drive colour at %d" % y)
                if not bands or bands[-1] != c:
                    bands.append(c)
            else:
                mixed += 1
        for x, y in zip(bands, bands[1:]):
            step = sum(abs(i - j) for i, j in zip(x, y))
            if step != 1:
                faults.append("a step of %d (%s -> %s)" % (step, x, y))
        print("%-18s %2d colours  %s" % (p[1], len(bands), "; ".join(faults[:3]) or "ok"))
        bad += bool(faults)
    print("%d with faults" % bad)
    sys.exit(1 if bad else 0)


main()
