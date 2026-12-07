import os
import random

import numpy as np
from PIL import Image, ImageDraw

from levels import ROOT, Level

RL = os.path.join(ROOT, 'build', 'randlevel')
S3 = 3


def _spr(name):
    return np.array(Image.open(os.path.join(RL, 'sprites', name + '.png')).convert('RGBA'))


def _paste(img, spr, x, y):
    h, w = spr.shape[:2]
    x, y = int(x), int(y)
    m = spr[..., 3] > 0
    reg = img[y:y + h, x:x + w]
    mm = m[:reg.shape[0], :reg.shape[1]]
    reg[mm] = spr[:reg.shape[0], :reg.shape[1]][mm][:, :3]


def _fit(spr, size):
    h, w = spr.shape[:2]
    if h <= size and w <= size:
        return spr
    k = max(h, w) / size
    ys = (np.arange(int(h / k)) * k).astype(int)
    xs = (np.arange(int(w / k)) * k).astype(int)
    return spr[ys][:, xs]


NODES = [
    ('1', 'climb', 'MT ETERNAL', (108, 30), 0),
    ('2', 'water', 'LAKE FATHOM', (80, 52), 1),
    ('3', 'bike', 'ROCK PLAINS', (148, 38), 1),
    ('4', 'shop', 'NAMUI SHOP', (114, 54), 2),
    ('5', 'janken', 'STONE HEAD', (128, 78), 3),
    ('6', 'sky', 'OVER THE LAKE', (88, 76), 4),
    ('7', 'walk', 'THE BLAKWOODS', (150, 82), 4),
    ('8', 'river', 'THE RIVER', (163, 56), 5),
    ('9', 'water', 'CRAGG LAKE', (188, 96), 6),
    ('10', 'shop', 'NIBANA SHOP', (196, 46), 6),
    ('11', 'janken', 'SCISSORS HEAD', (152, 108), 7),
    ('12', 'castle', 'RADACTIAN CASTLE', (117, 106), 8),
]
EDGES = [('1', '2', 'walk'), ('1', '3', 'bike'), ('2', '4', 'walk'), ('3', '4', 'bike'), ('4', '5', 'walk'),
         ('5', '6', 'peti'), ('5', '7', 'walk'), ('6', '8', 'peti'), ('7', '8', 'walk'), ('8', '9', 'walk'),
         ('8', '10', 'peti'), ('9', '11', 'walk'), ('10', '11', 'peti'), ('11', '12', 'walk')]
ROUTE = {'walk': (255, 255, 255), 'bike': (255, 170, 0), 'peti': (85, 255, 255)}
KIND_ICON = {'climb': 'alex_jump', 'water': 'alex_swim', 'bike': 'alex_bike', 'shop': None, 'janken': 'stone_head',
             'sky': 'alex_peticopter', 'walk': 'scorpion', 'river': 'alex_boat', 'castle': 'castle_icon'}


def _dash(d, a, b, col, w, on=4, off=3):
    import math
    L = math.hypot(b[0] - a[0], b[1] - a[1])
    n = max(1, int(L / (on + off)))
    for i in range(n):
        t0, t1 = i / n, (i + on / (on + off)) / n
        p = (a[0] + (b[0] - a[0]) * t0, a[1] + (b[1] - a[1]) * t0)
        q = (a[0] + (b[0] - a[0]) * t1, a[1] + (b[1] - a[1]) * t1)
        d.line([p, q], fill=col, width=w)


def runmap(seed, font):
    pm = np.array(Image.open(os.path.join(RL, 'pause', 'f00950_bg.png')).convert('RGB'))
    img = np.zeros((240, 256, 3), np.uint8)
    img[:140] = pm[:140]
    bag = Level(6).tiles[4]
    bag = np.dstack([bag, np.where((bag == Level(6).bg).all(axis=2), 0, 255).astype(np.uint8)])
    kind_col = {'shop': (170, 0, 170), 'janken': (170, 85, 0), 'castle': (170, 0, 0)}
    pos = {n[0]: n[3] for n in NODES}
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im)
    for a, b, r in EDGES:
        A, B = pos[a], pos[b]
        _dash(d, (A[0] + 1, A[1] + 1), (B[0] + 1, B[1] + 1), (0, 0, 0), 2, 4, 2)
        _dash(d, A, B, ROUTE[r], 2, 4, 2)
    img = np.array(im)
    for (nid, kind, name, (x, y), col) in NODES:
        w = 8 * len(nid) + 4
        x0, y0 = x - w // 2, y - 6
        img[y0 - 1:y0 + 13, x0 - 1:x0 + w + 1] = (0, 0, 0)
        img[y0:y0 + 12, x0:x0 + w] = (255, 255, 255)
        img[y0 + 1:y0 + 11, x0 + 1:x0 + w - 1] = kind_col.get(kind, (0, 0, 170))
        font.draw(img, x0 + 2, y0 + 2, nid, (255, 255, 255), digits=True)
    x = 8
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im)
    for r, txt in (('walk', 'WALK'), ('bike', 'BIKE'), ('peti', 'PETICOPTER')):
        _dash(d, (x, 148), (x + 14, 148), ROUTE[r], 2, 4, 2)
        x += 20 + 8 * len(txt) + 12
    img = np.array(im)
    x = 8
    for r, txt in (('walk', 'WALK'), ('bike', 'BIKE'), ('peti', 'PETICOPTER')):
        x += 20
        x += font.draw(img, x, 144, txt, ROUTE[r]) + 12
    x = 8
    for kc, txt in (((0, 0, 170), 'STAGE'), ((170, 0, 170), 'SHOP'), ((170, 85, 0), 'JANKEN'), ((170, 0, 0), 'BOSS')):
        img[155:164, x:x + 9] = (255, 255, 255)
        img[156:163, x + 1:x + 8] = kc
        x += 13
        x += font.draw(img, x, 156, txt, (255, 255, 255)) + 10
    cols = {}
    for n in NODES:
        cols.setdefault(n[4], []).append(n)
    centers = {}
    for c, nodes in sorted(cols.items()):
        for i, n in enumerate(nodes):
            centers[n[0]] = (16 + c * 28, 204 + (i - (len(nodes) - 1) / 2) * 30)
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im)
    for a, b, r in EDGES:
        _dash(d, centers[a], centers[b], ROUTE[r], 2, 4, 2)
    img = np.array(im)
    for (nid, kind, name, _, c) in NODES:
        cx, cy = centers[nid]
        x0, y0 = int(cx - 12), int(cy - 12)
        img[y0 - 1:y0 + 25, x0 - 1:x0 + 25] = (255, 255, 255)
        img[y0:y0 + 24, x0:x0 + 24] = kind_col.get(kind, (0, 0, 120))
        icon = _fit(_spr(KIND_ICON[kind]), 22) if KIND_ICON[kind] else bag
        h, w = icon.shape[:2]
        _paste(img, icon, int(cx - w / 2), int(cy - h / 2) + 1)
        font.draw(img, x0 + 1, y0 + 1, nid, (255, 255, 85), digits=True, shadow=(0, 0, 0))
    return Image.fromarray(img).resize((256 * S3, 240 * S3), Image.NEAREST)


ITEMS = [
    ('SUKOPAKO', 'MOTORCYCLE', 'shop7', 11, 200),
    ('PETICOPTER', '', 'shop3', 11, 200),
    ('POWER', 'BRACELET', 'shop2', 15, 100),
    ('CANE OF', 'FLIGHT', 'shop7', 19, 120),
    ('MAGIC CAPSULE A', 'INVINCIBLE', 'shop3', 15, 120),
    ('EXTRA', 'LIFE', 'shop3', 19, 500),
    ('TELEPATHY', 'BALL', 'shop2', 19, 100),
]


def shop(font):
    bg = np.array(Image.open(os.path.join(RL, 'shop2', 'f21300_bg.png')).convert('RGB'))[:192].copy()
    bd = bg[64:120, 72:184].copy()
    bg[0:24, 0:40] = bg[0:24, 255:215:-1]
    inner = bd[12, 50].copy()
    for x in range(72, 184):
        bg[64:120, x] = bg[64:120, 184 + ((x - 184) % 16)]
    BW, BH = 26, 10
    nb = np.zeros((BH * 8, BW * 8, 3), np.uint8)
    nb[:] = inner
    nb[:8, :8], nb[:8, -8:] = bd[:8, :8], bd[:8, -8:]
    nb[-16:, :8], nb[-16:, -8:] = bd[-16:, :8], bd[-16:, -8:]
    for x in range(1, BW - 1):
        nb[:8, x * 8:x * 8 + 8] = bd[:8, 48:56]
        nb[-16:, x * 8:x * 8 + 8] = bd[-16:, 48:56]
    for y in range(1, BH - 2):
        nb[y * 8:y * 8 + 8, :8] = bd[16:24, :8]
        nb[y * 8:y * 8 + 8, -8:] = bd[16:24, -8:]
    bx, by = 3 * 8, 2 * 8
    bg[by:by + BH * 8, bx:bx + BW * 8] = nb
    sel = 4
    for i, (n1, n2, src, col, price) in enumerate(ITEMS):
        row, k = (0, i) if i < 4 else (1, i - 4)
        per = 4 if row == 0 else 3
        slot = (BW * 8 - 16) // per
        x = bx + 8 + slot * k + slot // 2 - 12
        y = by + 8 + row * 30
        sb = np.array(Image.open(os.path.join(RL, src, 'f21300_bg.png')).convert('RGB'))
        icon = sb[88:104, col * 8:col * 8 + 24]
        bg[y + 10:y + 26, x:x + 24] = icon
        font.draw(bg, x, y, '%3d' % price, (255, 255, 255), digits=True)
        if i == sel:
            bg[y + 8:y + 9, x:x + 24] = (255, 255, 255)
    pic = Image.fromarray(bg).resize((256 * 2, 192 * 2), Image.NEAREST)
    side = np.zeros((192, 168, 3), np.uint8)
    font.draw(side, 8, 6, 'RUN SHOP', (255, 255, 85))
    font.draw(side, 8, 16, 'NEW STOCK EACH VISIT', (170, 170, 170))
    y = 32
    for i, (n1, n2, src, col, price) in enumerate(ITEMS):
        c = (255, 255, 255) if i != sel else (85, 255, 255)
        font.draw(side, 8, y, n1, c)
        font.draw(side, 8, y + 9, n2 if n2 else ' ', (170, 170, 170))
        font.draw(side, 168 - 8 - 24, y, '%d' % price, (255, 214, 85), digits=True)
        y += 22
    out = Image.new('RGB', (512 + 168 * 2, 384), (0, 0, 0))
    out.paste(pic, (0, 0))
    out.paste(Image.fromarray(side).resize((336, 384), Image.NEAREST), (512, 0))
    return out
