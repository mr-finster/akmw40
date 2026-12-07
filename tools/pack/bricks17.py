"""
    python3 -I tools/pack/bricks17.py TILES_DIR
"""

import os
import sys

from PIL import Image

DAC = (0, 52, 87, 116, 144, 172, 206, 255)

BRICK = (
    "SHHHHHHHHhHHHhDm",
    "HLLLLLLLLFLLLFsm",
    "HLFFFDDFFFFLFDsm",
    "hLFFFFFFFFFFFDsm",
    "hFFLFFFFFDDFFDsm",
    "hFDDDDDDDDDDDDdm",
    "Dsssssssssssssdm",
    "mmmmmmmmmmmmmmmm",
)
RAMPS = {
    "gold": {"S": (7, 7, 5), "H": (7, 7, 2), "h": (7, 6, 1), "L": (7, 6, 0), "F": (7, 5, 0), "D": (6, 4, 0),
             "s": (5, 3, 0), "d": (4, 2, 0), "m": (1, 0, 0)},
    "blue": {"S": (7, 7, 7), "H": (5, 7, 7), "h": (3, 6, 7), "L": (2, 6, 7), "F": (0, 5, 7), "D": (0, 4, 6),
             "s": (0, 3, 6), "d": (0, 2, 5), "m": (0, 0, 1)},
}
KEYS = {
    "blue": (0x5b17be4863edc551, 0xeb7b3f6d2c295bc2),
    "gold": (0x49268b9da6f3f863, 0x6e7a2aff2467e041),
}


def tiles():
    out = {}
    for room, (left, right) in KEYS.items():
        ramp = RAMPS[room]
        for key, x0 in ((left, 0), (right, 8)):
            out[key] = [[tuple(DAC[v] for v in ramp[BRICK[y][x0 + x]]) for x in range(8)] for y in range(8)]
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    for key, px in tiles().items():
        im = Image.new("RGBA", (8, 8))
        for y in range(8):
            for x in range(8):
                im.putpixel((x, y), px[y][x] + (255,))
        im.save(os.path.join(d, "%016x.png" % key))
    print("bricks17: %d tiles" % (2 * len(KEYS)))


if __name__ == "__main__":
    main()
