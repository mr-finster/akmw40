import os
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
RL = os.path.join(ROOT, 'build', 'randlevel')

LINES = [
    ('shop3/f21420_bg.png', 3, 3, 'WELCOME! PLEASE BUY'),
    ('shop3/f21420_bg.png', 5, 3, 'THE THINGS THAT YOU LIKE.'),
    ('shots14/f23700_bg.png', 3, 2, 'I\'M "STONE HEAD,"'),
    ('shots14/f23700_bg.png', 5, 2, 'THE THIRD HENCHMAN OF THE'),
    ('shots14/f24000_bg.png', 3, 2, 'YOU MUST CHOOSE EITHER'),
    ('shots14/f24000_bg.png', 5, 2, 'THE "PAPER," "SCISSORS,"'),
]
DIGITS = [
    ('shop2/f21300_bg.png', 10, 10, '200'), ('shop2/f21300_bg.png', 10, 14, '100'),
    ('shop3/f21300_bg.png', 10, 18, '500'), ('shop7/f21300_bg.png', 10, 18, '120'),
]

HAND = {
    'J': ['....##.', '....##.', '....##.', '....##.', '##..##.', '##..##.', '.####..'],
    'Q': ['.#####.', '##...##', '##...##', '##...##', '##.#.##', '##..##.', '.###.##'],
    'V': ['##...##', '##...##', '##...##', '###.###', '.#####.', '..###..', '...#...'],
    'X': ['##...##', '###.###', '.#####.', '..###..', '.#####.', '###.###', '##...##'],
    'Z': ['#######', '....###', '...###.', '..###..', '.###...', '###....', '#######'],
    '?': ['.#####.', '##...##', '....##.', '...##..', '...##..', '.......', '...##..'],
    ':': ['.......', '..##...', '..##...', '.......', '..##...', '..##...', '.......'],
    '-': ['.......', '.......', '.......', '.#####.', '.......', '.......', '.......'],
    '/': ['.....##', '....##.', '...##..', '..##...', '.##....', '##.....', '.......'],
    '+': ['.......', '..##...', '..##...', '######.', '..##...', '..##...', '.......'],
    '(': ['...##..', '..##...', '.##....', '.##....', '.##....', '..##...', '...##..'],
    ')': ['.##....', '..##...', '...##..', '...##..', '...##..', '..##...', '.##....'],
    '>': ['.##....', '..##...', '...##..', '....##.', '...##..', '..##...', '.##....'],
    '%': ['##...##', '##..##.', '...##..', '..##...', '.##....', '##..##.', '#...##.'],
    '&': ['.###...', '##.##..', '.###...', '.###.##', '##.###.', '##..##.', '.###.##'],
    '$': ['..##...', '.#####.', '##.#...', '.####..', '...#.##', '.#####.', '..##...'],
    'K': ['##..##.', '##.##..', '####...', '###....', '####...', '##.##..', '##..##.'],
}
HAND_DIGITS = {
    '3': ['.#####.', '......#', '......#', '..####.', '.....##', '.....##', '.#####.'],
    '4': ['.#...#.', '.#...#.', '.#...#.', '.######', '.....##', '.....##', '.....##'],
    '6': ['..####.', '.#.....', '.#.....', '.#####.', '##...#.', '##...#.', '.####..'],
    '7': ['.######', '......#', '.....#.', '....##.', '...##..', '...##..', '...##..'],
    '8': ['..####.', '.#....#', '.#....#', '..####.', '.##...#', '.##...#', '..####.'],
    '9': ['..####.', '.#....#', '.#....#', '..#####', '......#', '.....##', '.####..'],
}


def _mask(rows):
    m = np.zeros((8, 8), bool)
    for y, row in enumerate(rows):
        for x, ch in enumerate(row):
            m[y, x] = ch == '#'
    return m


class Font:
    def __init__(self):
        self.g, self.d = {}, {}
        for f, r, c, text in LINES:
            p = os.path.join(RL, f)
            if not os.path.exists(p):
                continue
            a = np.array(Image.open(p).convert('L'))
            for i, ch in enumerate(text):
                if ch != ' ' and ch not in self.g:
                    self.g[ch] = a[r * 8:r * 8 + 8, (c + i) * 8:(c + i) * 8 + 8] > 128
        for f, r, c, text in DIGITS:
            p = os.path.join(RL, f)
            if not os.path.exists(p):
                continue
            a = np.array(Image.open(p).convert('L'))
            for i, ch in enumerate(text):
                if ch not in self.d:
                    self.d[ch] = a[r * 8:r * 8 + 8, (c + i) * 8:(c + i) * 8 + 8] > 200
        for ch, rows in HAND.items():
            self.g.setdefault(ch, _mask(rows))
        for ch, rows in HAND_DIGITS.items():
            self.d.setdefault(ch, _mask(rows))
        for ch in '0123456789':
            self.g.setdefault(ch, self.d.get(ch, np.zeros((8, 8), bool)))
        self.g[' '] = np.zeros((8, 8), bool)

    def mask(self, text, digits=False):
        text = text.upper()
        m = np.zeros((8, 8 * len(text)), bool)
        for i, ch in enumerate(text):
            src = self.d if (digits and ch in self.d) else self.g
            m[:, 8 * i:8 * i + 8] = src.get(ch, self.g['?'])
        return m

    def draw(self, img, x, y, text, colour=(255, 255, 255), digits=False, scale=1, shadow=None):
        m = self.mask(text, digits)
        if scale > 1:
            m = np.kron(m, np.ones((scale, scale), bool))
        for (dx, dy, col) in ([(scale, scale, shadow)] if shadow is not None else []) + [(0, 0, colour)]:
            h, w = m.shape
            y0, x0 = y + dy, x + dx
            ys, xs = slice(max(0, y0), min(img.shape[0], y0 + h)), slice(max(0, x0), min(img.shape[1], x0 + w))
            sub = m[ys.start - y0:ys.stop - y0, xs.start - x0:xs.stop - x0]
            region = img[ys, xs]
            region[sub, :3] = col
            if img.shape[2] == 4:
                region[sub, 3] = 255
        return 8 * len(text) * scale
