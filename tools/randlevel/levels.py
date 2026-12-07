import os
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
MAPS = os.path.join(ROOT, 'build', 'randlevel', 'maps')

NAMES = {1: 'Mt Eternal', 2: 'Mt Eternal 2', 3: 'Lake Fathom', 4: 'Isle of St Nurari', 5: 'Lake Fathom 2',
         6: 'Village of Namui', 7: 'Mt Kave', 8: 'The Blakwoods', 9: 'The River', 10: 'Bingoo Lowland',
         11: 'Radactian Castle', 12: 'City of Radactian', 13: 'Swamp', 14: 'Nibana 1', 15: 'Nibana 2',
         16: "Janken's Castle", 17: 'Cragg Lake'}


class Level:
    def __init__(self, n):
        self.n = n
        self.name = NAMES.get(n, str(n))
        png = os.path.join(MAPS, 'l%d.png' % n)
        if not os.path.exists(png):
            raise SystemExit('no %s: run tools/randlevel/extract.py first' % png)
        pic = np.array(Image.open(png).convert('RGB'))
        words = np.array([[int(w, 16) for w in line.split()] for line in open(png + '.txt') if line.strip()],
                         dtype=np.uint32)
        R, C = words.shape[0] // 2, words.shape[1] // 2
        self.keys, self.tiles, index = [], [], {}
        self.ids = np.zeros((R, C), np.int32)
        for r in range(R):
            for c in range(C):
                k = tuple(int(x) for x in words[2 * r:2 * r + 2, 2 * c:2 * c + 2].ravel())
                if k not in index:
                    index[k] = len(self.keys)
                    self.keys.append(k)
                    self.tiles.append(pic[16 * r:16 * r + 16, 16 * c:16 * c + 16].copy())
                self.ids[r, c] = index[k]
        self.keys = np.array(self.keys, np.uint32)
        self.solid = ((self.keys >> 15) & 1).any(axis=1)
        self.special = ((self.keys >> 13) & 3).max(axis=1)
        self.empty = np.array([all(w == 0 for w in k) or all((w & 0x1ff) == 0 for w in k) for k in self.keys])
        top = pic[:16].reshape(-1, 3)
        vals, counts = np.unique(top, axis=0, return_counts=True)
        self.bg = vals[counts.argmax()]
        self.rows, self.cols = R, C

    def picture(self, ids):
        R, C = ids.shape
        out = np.zeros((R * 16, C * 16, 3), np.uint8)
        out[:] = self.bg
        for r in range(R):
            for c in range(C):
                if ids[r, c] >= 0:
                    out[16 * r:16 * r + 16, 16 * c:16 * c + 16] = self.tiles[ids[r, c]]
        return out

    def find(self, pattern):
        pass
