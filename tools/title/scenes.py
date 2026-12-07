import os, sys, math, random, tempfile
import numpy as np
from PIL import Image, ImageDraw, ImageChops

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
D = os.path.join(ROOT, "build", "title", "src")
sys.path.insert(0, os.path.join(ROOT, "tools", "pack"))
import enhance16

SIZE = {1: (40, 48), 2: (80, 40), 3: (80, 112), 4: (32, 80), 5: (96, 32)}
PIN = {1: (8, 8, 48, 56), 2: (168, 8, 248, 48), 3: (8, 72, 88, 184), 4: (216, 64, 248, 144), 5: (104, 120, 200, 152)}
K, W, GR, DG = (0, 0, 0), (255, 255, 255), (170, 170, 170), (85, 85, 85)
R, DR, Y, O, BR, DBR = (255, 0, 0), (170, 0, 0), (255, 255, 0), (255, 170, 0), (170, 85, 0), (85, 0, 0)
B, MB, LB, SKY, NAVY, DB = (0, 0, 255), (0, 85, 255), (85, 170, 255), (0, 170, 255), (0, 0, 85), (0, 0, 170)
G, LG, CREAM, CY, MAG = (0, 170, 0), (85, 255, 85), (255, 255, 170), (0, 255, 255), (255, 0, 255)

_cache = {}


def _img(p):
    if p not in _cache:
        _cache[p] = Image.open(os.path.join(D, p)).convert("RGBA" if p.startswith("ss/") or p.startswith("spr/") else "RGB")
    return _cache[p]


def level(name, art):
    if name == "title":
        return _img("da/title/shot_00300.png") if art == 8 else n16("fm16-0/gl_00300.png")
    if name in ("L16b", "shop"):
        return _img("lv/%s_n%d.png" % (name, art))
    return _img("lv/%s/n%d.png" % (name[1:], art))


def n16(p):
    key = "n16:" + p
    if key not in _cache:
        g = _img(p)
        out = Image.new("RGB", (256, 192))
        gp, o = g.load(), out.load()
        for y in range(192):
            for x in range(256):
                o[x, y] = gp[4 * x + 2, 4 * y + 2]
        _cache[key] = out
    return _cache[key]


def crop(name, art, x, y, w, h):
    return level(name, art).crop((x, y, x + w, y + h))


def cut(name, art, x, y, w, h):
    m8 = crop(name, 8, x, y, w, h)
    bgc = max(level(name, 8).getcolors(65536))[1]
    im = crop(name, art, x, y, w, h).convert("RGBA")
    a = Image.eval(ImageChops.difference(m8, Image.new("RGB", m8.size, bgc)).convert("L"), lambda v: 255 if v else 0)
    im.putalpha(a)
    return im


WALL_X, WALL_Y = 182, 128


def boxed(im):
    im = im.convert("RGBA")
    px = im.load()
    w, h = im.size
    for cx, cy, dx, dy in ((0, 0, 1, 1), (w - 1, 0, -1, 1), (0, h - 1, 1, -1), (w - 1, h - 1, -1, -1)):
        c0 = px[cx, cy]
        for k in range(2):
            for x, y in ((cx + k * dx, cy), (cx, cy + k * dy)):
                if px[x, y][:3] == c0[:3]:
                    px[x, y] = (0, 0, 0, 0)
    return im


def black_edges(s16, s8):
    if s16.size != s8.size:
        return s16
    a, b = s16.convert("RGBA"), s8.convert("RGBA")
    pa, pb = a.load(), b.load()
    for y in range(a.height):
        for x in range(a.width):
            q = pb[x, y]
            if q[3] < 128:
                pa[x, y] = (0, 0, 0, 0)
            elif q[:3] == (0, 0, 0):
                pa[x, y] = (0, 0, 0, 255)
    return a


def ss(i):
    if i % 2 == 1:
        return black_edges(_img("ss/%d.png" % i), _img("ss/%d.png" % (i - 1)))
    return _img("ss/%d.png" % i)


PAIRS = {"stand": (4, 5), "walk": (6, 7), "punch": (18, 19), "jump": (16, 17), "copter": (266, 267), "boat": (186, 187),
         "owl": (160, 161), "flame": (260, 261), "ghost": (278, 279), "rice": (276, 277), "mstand": (236, 237)}


def sprite(name, art):
    a, b = PAIRS[name]
    im = ss(a if art == 8 else b)
    bb = im.getbbox()
    return im.crop(bb)


def full_jump(art):
    im = ss(12 if art == 8 else 13).convert("RGBA")
    im = im.crop(im.getbbox())
    im.putalpha(largest(im.split()[3]))
    return im.crop(im.getbbox())


def crown(art):
    if "crown8" not in _cache:
        m = _img("iconsm/gl_00299.png")
        reg = m.crop((466, 900, 512, 948))
        bb = Image.eval(reg.convert("L"), lambda v: 255 if v > 30 else 0).getbbox()
        reg = reg.crop(bb)
        s = Image.new("RGBA", (reg.width // 2, reg.height // 2))
        for y in range(s.height):
            for x in range(s.width):
                p = reg.getpixel((2 * x, 2 * y))
                if sum(p) > 30:
                    s.putpixel((x, y), p + (255,))
        _cache["crown8"] = snap(s)
    c8 = _cache["crown8"]
    return c8 if art == 8 else spr16(c8)


def snap(im):
    lv = [0, 85, 170, 255]
    q = lambda v: min(lv, key=lambda L: abs(L - v))
    out = im.copy()
    px = out.load()
    for y in range(out.height):
        for x in range(out.width):
            p = px[x, y]
            px[x, y] = (q(p[0]), q(p[1]), q(p[2])) + tuple(p[3:])
    return out


def spr16(im):
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "s.png")
        im.save(p)
        return black_edges(enhance16.enhance_sprite(p).convert("RGBA"), im)


def bg16(im):
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "b.png")
        im.save(p)
        return enhance16.enhance(p, True).convert("RGBA")


SUIT8 = {"red": [R, DR], "blue": [SKY, MB], "green": [LG, G], "yellow": [Y, O], "purple": [MAG, (170, 0, 170)]}
SUIT16 = {"red": (255, 40, 40), "blue": (60, 150, 255), "green": (70, 230, 90), "yellow": (255, 230, 60), "purple": (230, 70, 230)}


def suit(name, colour, art):
    return suit_im(sprite(name, art), colour, art)


def suit_im(im, colour, art):
    im = im.copy()
    if colour == "red":
        return im
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if not a:
                continue
            if art == 8:
                if (r, g, b) in (R, DR):
                    px[x, y] = SUIT8[colour][(r, g, b) == DR] + (255,)
            elif r > 90 and g <= r * 0.26 and b <= r * 0.26:
                t, k = SUIT16[colour], r / 255
                px[x, y] = (int(t[0] * k), int(t[1] * k), int(t[2] * k), a)
    return im


def pips(c, x, y, n, colour):
    col = SUIT8[colour][0]
    for i in range(n):
        c.art(x + i * 6, y, [".KKK.", "KCCCK", "KCCCK", "KCCCK", ".KKK."], {"K": K, "C": col}, "s")


def night(im, art):
    if art == 8:
        lv = [0, 85, 170, 255]
        out = im.copy()
        px = out.load()
        for y in range(out.height):
            for x in range(out.width):
                p = px[x, y][:3]
                if p[2] > 150 and p[0] < 90 and p[1] < 90:
                    px[x, y] = NAVY
                else:
                    px[x, y] = tuple(lv[max(0, lv.index(min(lv, key=lambda L: abs(L - v))) - 1)] for v in p)
        return out
    r, g, b = im.convert("RGB").split()
    return Image.merge("RGB", (r.point(lambda v: v * 32 // 100), g.point(lambda v: v * 36 // 100), b.point(lambda v: min(255, v * 52 // 100 + 12))))


class P:
    def __init__(self, p, art):
        self.p, self.style = p, art
        self.w, self.h = SIZE[p]
        self.base = Image.new("RGB", (self.w, self.h), K)
        self.dbg = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        self.items = []
        self.top = []
        self.dsp = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        self.flat = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        self.d = {"b": ImageDraw.Draw(self.dbg), "s": ImageDraw.Draw(self.dsp), "f": ImageDraw.Draw(self.flat)}

    def paste(self, im, x, y):
        self.base.paste(im.convert("RGB"), (x, y), im if im.mode == "RGBA" else None)

    def tile(self, im, x0, y0, x1, y1):
        for y in range(y0, y1, im.height):
            for x in range(x0, x1, im.width):
                self.paste(im.crop((0, 0, min(im.width, x1 - x), min(im.height, y1 - y))), x, y)

    def put(self, im, x, y, flip=False):
        self.items.append((im.transpose(Image.FLIP_LEFT_RIGHT) if flip else im, int(x), int(y)))

    def r(self, x0, y0, x1, y1, c, layer="b"):
        self.d[layer].rectangle((x0, y0, x1, y1), fill=c + (255,))

    def px(self, x, y, c, layer="b"):
        lay = {"b": self.dbg, "s": self.dsp, "f": self.flat}[layer]
        if 0 <= x < self.w and 0 <= y < self.h:
            lay.putpixel((x, y), c + (255,))

    def art(self, x, y, rows, pal, layer="s"):
        for j, row in enumerate(rows):
            for i, ch in enumerate(row):
                if ch not in ". ":
                    self.px(x + i, y + j, pal[ch], layer)

    def render(self):
        out = self.base.convert("RGBA")
        out.alpha_composite(self.dbg if self.style == 8 else bg16(self.dbg))
        for im, x, y in self.items:
            tmp = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
            tmp.paste(im, (x, y))
            out.alpha_composite(tmp)
        out.alpha_composite(self.dsp if self.style == 8 else spr16(self.dsp))
        out.alpha_composite(self.flat)
        for im, x, y in self.top:
            tmp = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
            tmp.paste(im, (x, y))
            out.alpha_composite(tmp)
        return out.convert("RGB")


def stars(c, n, seed, ymax=None, xs=None):
    rnd = random.Random(seed)
    for _ in range(n):
        c.px(rnd.randrange(c.w), rnd.randrange(ymax or c.h), W, "f")


def classic(p, art):
    t8 = level("title", 8).crop(PIN[p])
    if art == 8:
        return t8
    t16 = level("title", 16).crop(PIN[p])
    spm = Image.open(os.path.join(D, "da/title/f00300_spr.png")).convert("RGBA").crop(PIN[p]).split()[3]
    sky8 = max(t8.getcolors(4096))[1]
    out = Image.new("RGB", t8.size)
    if p == 1:
        back = crop("L1", 16, 100, 4, 40, 48)
    elif p == 2:
        back = crop("L3", 16, 96, 40, 80, 40)
    elif p == 3:
        back = crop("L10", 16, 0, 0, 80, 112)
    elif p == 4:
        back = crop("L1", 16, 120, 0, 32, 80)
    else:
        strip = Image.new("RGB", (32, 32))
        strip.paste(crop("L9", 16, 96, 98, 32, 22), (0, 0))
        strip.paste(crop("L9", 16, 96, 160, 32, 10), (0, 22))
        back = Image.new("RGB", (96, 32))
        for bx in range(0, 96, 32):
            back.paste(strip, (bx, 0))
    out.paste(back)
    shaded = bg16(t8.convert("RGBA")).convert("RGB")
    rock = crop("L1", 16, 0, 128, 16, 16)
    a8, s, o, sm = t8.load(), shaded.load(), out.load(), spm.load()
    t16p = t16.load()
    for y in range(t8.height):
        for x in range(t8.width):
            c = a8[x, y]
            if sm[x, y] and p == 5 and x >= 32:
                continue
            elif sm[x, y]:
                o[x, y] = t16p[x, y]
            elif p == 5:
                continue
            elif p == 3 and y < 8 and x >= 32:
                continue
            elif p == 2 and (c == sky8 or c == W or c == CY):
                continue
            elif c == (170, 85, 0) and p == 3:
                o[x, y] = rock.getpixel((x % 16, y % 16))
            elif c != sky8:
                o[x, y] = s[x, y]
    return out


G5 = {"4": ["..##", ".#.#", "#..#", "####", "..##"], "0": [".##.", "#..#", "#..#", "#..#", ".##."],
      "O": [".##.", "#..#", "#..#", "#..#", ".##."], "Y": ["#.#", "#.#", ".#.", ".#.", ".#."],
      "E": ["####", "#...", "###.", "##..", "####"], "A": [".##.", "#..#", "####", "##.#", "##.#"],
      "R": ["###.", "#..#", "###.", "##.#", "##.#"], "D": ["###.", "#..#", "#..#", "#..#", "###."],
      "I": ["#.", "#.", "##", "##", "##"], "T": ["####", ".#..", ".##.", ".##.", ".##."],
      "N": ["#..#", "##.#", "#.##", "#..#", "#..#"]}


def edition(im, x0, y0, word="40 YEAR EDITION", span=73):
    tw = -1 + sum(3 if ch == " " else len(G5[ch][0]) + 1 for ch in word)
    ink = set()
    x = x0 + (span - tw) // 2
    for ch in word:
        if ch == " ":
            x += 3
            continue
        for yy, row in enumerate(G5[ch]):
            for xx, v in enumerate(row):
                if v == "#":
                    ink.add((x + xx, y0 + yy))
        x += len(G5[ch][0]) + 1
    px = im.load()
    for (x, y) in ink:
        if (x + 1, y + 1) not in ink and x + 1 < im.width and y + 1 < im.height:
            r, g, b = px[x + 1, y + 1][:3]
            px[x + 1, y + 1] = (int(r * 0.64), int(g * 0.64), int(b * 0.64))
    for (x, y) in ink:
        px[x, y] = W


class liquids:
    DAC = [0, 52, 87, 116, 144, 172, 206, 255]
    HOT = [(116, 0, 0), (206, 0, 0), (255, 87, 0), (255, 172, 0), (255, 230, 87), (255, 255, 206)]

    @staticmethod
    def md(c):
        return tuple(min(liquids.DAC, key=lambda d: abs(d - v)) for v in c)

    @staticmethod
    def sms_rgb(c):
        return ((0, 85, 170, 255)[c & 3], (0, 85, 170, 255)[(c >> 2) & 3], (0, 85, 170, 255)[(c >> 4) & 3])

    @staticmethod
    def indices(pat):
        return [[sum(((pat[y * 4 + k] >> (7 - x)) & 1) << k for k in range(4)) for x in range(8)] for y in range(8)]


def lava(art, w, bubbles=(), frame=2):
    key = ("lava", art, w, tuple(bubbles), frame)
    if key in _cache:
        return _cache[key]
    rom = open(os.path.join(ROOT, "build", "disasm", "rev1.sms"), "rb").read()
    h = open(os.path.join(D, "lv/7/f01400_bg.txt")).readline().split()[2]
    cram = [int(h[i:i + 2], 16) for i in range(0, 64, 2)]
    base = 0x17D53 + frame * 0x60

    def tile(t, flip=False):
        pat = rom[base + t * 32:base + t * 32 + 32]
        idx = liquids.indices(pat)
        used = sorted({c for row in idx for c in row}, key=lambda c: sum(liquids.sms_rgb(cram[c])))
        im = Image.new("RGBA", (8, 8), (0, 0, 0, 0))
        for y in range(8):
            for x in range(8):
                ci = idx[y][x]
                if ci == 0:
                    continue
                c = liquids.sms_rgb(cram[ci])
                if art == 16:
                    rank = used.index(ci)
                    c = liquids.md(liquids.HOT[min(len(liquids.HOT) - 1, 1 + rank * (len(liquids.HOT) - 2) // max(1, len(used) - 1))])
                im.putpixel((7 - x if flip else x, y), c + (255,))
        return im
    out = Image.new("RGBA", (w, 24), (0, 0, 0, 0))
    s1, s2 = tile(1), tile(2)
    for x in range(0, w, 16):
        out.alpha_composite(s1, (x, 8)), out.alpha_composite(s2, (x + 8, 8)) if x + 8 < w else None
    body = Image.new("RGBA", (16, 8))
    for y in range(8):
        for yy, src_ in ((y, 4 + y % 4),):
            body.paste(s1.crop((0, src_, 8, src_ + 1)), (0, yy)), body.paste(s2.crop((0, src_, 8, src_ + 1)), (8, yy))
    for x in range(0, w, 16):
        out.alpha_composite(body, (x, 16))
    for bx in bubbles:
        out.alpha_composite(tile(0), (bx, 0)), out.alpha_composite(tile(0, True), (bx + 8, 0))
    _cache[key] = out
    return out


def mr(p, art):
    c = P(p, art)
    if p == 1:
        c.paste(crop("L16b", art, 140, 0, 40, 48), 0, 0)
        cp = ss(94 if art == 8 else 95)
        cp = cp.crop(cp.getbbox())
        c.put(cp, 9, 14)
    elif p == 2:
        c.paste(crop("L5", art, 150, 56, 80, 40), 0, 0)
        for i in range(6):
            c.paste(crop("L10", art, 32, 160, 16, 12), i * 16 - 8, 31)
        bike = _img("spr/bike_ride.png")
        bike = bike.crop(bike.getbbox())
        c.put(bike if art == 8 else spr16(bike), 26, 32 - bike.height)
    elif p == 3:
        c.paste(crop("L5", art, 176, 0, 80, 112), 0, 0)
        c.paste(cut("L1", art, 96, 160, 80, 32), 0, 80)
        c.paste(boxed(crop("L1", art, 208, 96, 16, 16)), 6, 52)
        q8 = crop("L3", 8, 16, 112, 16, 16)
        c.paste(boxed(q8 if art == 8 else bg16(q8.convert("RGBA")).convert("RGB")), 22, 52)
        c.paste(crop("L16b", art, 32, 160, 16, 16), 48, 28)
        c.paste(crop("L16b", art, 48, 160, 16, 16), 64, 28)
        fr = ss(54 if art == 8 else 55)
        fr = fr.crop(fr.getbbox())
        c.put(fr, 64 - fr.width // 2, 28 - fr.height)
        j = sprite("jump", art)
        c.put(j, 28, 22)
    elif p == 4:
        bgc = crop("L7", art, 112, 120, 32, 32)
        c.tile(bgc, 0, 0, 32, 80)
        c.paste(crop("L7", art, 128, 16, 32, 16), 0, 0)
        lv = _img("lava/lava_%d.png" % art)
        c.paste(lv.crop((0, 0, 32, lv.height)), 0, 80 - lv.height)
        j = full_jump(art)
        c.put(j, 16 - j.width // 2, 22)
    else:
        c.paste(crop("L12", art, 128, 136, 96, 32), 0, 0)
        q8 = crop("L3", 8, 16, 112, 16, 16)
        c.paste(boxed(q8 if art == 8 else bg16(q8.convert("RGBA")).convert("RGB")), 52, 2)
        c.paste(boxed(crop("L1", art, 208, 96, 16, 16)), 68, 2)
        w = sprite("walk", art)
        c.put(w, 18, 24 - w.height)
    return c.render()


def over(c, im, x, foot, colour, n):
    c.put(im, x, foot - im.height)
    w = n * 6 - 1
    pips(c, x + (im.width - w) // 2, foot - im.height - 7, n, colour)


BIG_FIST = ["....666666......", "...63333336.....", "..6333333336....", ".633333333336...", "63333333333336..",
            "63333333333336..", "33333333333336..", "33333333333336..", "33333666633336..", "33336333333336..",
            "63363333333336..", "63363333333336..", ".633633333336...", "..6336333336....", "...63633336.....",
            "....666666......"]


def big_fist(art):
    at = lambda x, y: BIG_FIST[y][x] if 0 <= x < 16 and 0 <= y < 16 else "."
    line = lambda x, y: at(x, y) == "6" and ((at(x - 1, y) == "3" and at(x + 1, y) == "3") or (at(x, y - 1) == "3" and at(x, y + 1) == "3"))
    edge = lambda x, y: at(x, y) in ".6" and not line(x, y)
    col16 = {1: (0, 0, 0), 2: (116, 87, 0), 3: (255, 206, 0), 4: (255, 172, 0), 5: (206, 144, 0), 6: (172, 116, 0)}
    im = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    for y in range(16):
        for x in range(16):
            ch = at(x, y)
            if ch == ".":
                continue
            if art == 8:
                im.putpixel((x, y), (K if ch == "6" else O) + (255,))
                continue
            if ch == "6":
                code = 2 if line(x, y) else 1
            else:
                code = 4
                if edge(x, y - 1) or edge(x - 1, y): code = 3
                if edge(x, y + 1) or edge(x + 1, y): code = 5
                if (edge(x, y + 1) and edge(x + 1, y)) or (edge(x + 1, y + 1) and (edge(x, y + 2) or edge(x + 2, y))): code = 6
                if line(x, y + 1): code = 5
                if line(x, y - 1): code = 3
            im.putpixel((x, y), col16[code] + (255,))
    return im


def with_big_fist(punch, art):
    out = Image.new("RGBA", (max(punch.width, 15 + 16), punch.height), (0, 0, 0, 0))
    out.paste(punch, (0, 0))
    f = big_fist(art)
    out.alpha_composite(f, (15, 3))
    return out


def arena(p, art):
    c = P(p, art)
    if p == 1:
        sky = crop("L11", art, 40, 4, 40, 48)
        if art == 16:
            ref, sp = level("L11", 16), sky.load()
            for y in range(sky.height):
                row = (ref.getpixel((0, y + 4)), ref.getpixel((1, y + 4)))
                for x in range(sky.width):
                    if sp[x, y] not in row:
                        sp[x, y] = row[(40 + x) & 1]
        c.paste(sky, 0, 0)
        trunk = crop("L8", art, 112, 96, 16, 32)
        c.paste(trunk.crop((0, 0, 16, 26)), 12, 22)
        c.r(6, 20, 33, 21, BR), c.r(6, 20, 33, 20, O), c.r(6, 21, 33, 21, DBR)
        cr = crown(art)
        c.put(cr, 20 - cr.width // 2, 21 - cr.height)
    elif p == 2:
        c.paste(crop("L10", art, 176, 128, 80, 40), 0, 0)
        over(c, with_big_fist(suit("punch", "red", art), art), 10, 32, "red", 3)
        st = suit("stand", "blue", art).transpose(Image.FLIP_LEFT_RIGHT)
        over(c, st, 48, 32, "blue", 2)
    elif p == 3:
        c.tile(crop("L11", art, WALL_X, WALL_Y, 16, 16), 0, 0, 80, 96)
        c.paste(crop("L11", art, 112, 176, 80, 16), 0, 96)
        q8 = crop("L3", 8, 16, 112, 16, 16)
        c.paste(boxed(q8 if art == 8 else bg16(q8.convert("RGBA")).convert("RGB")), 8, 48)
        c.paste(boxed(crop("L1", art, 208, 96, 16, 16)), 24, 48)
        c.put(sprite("ghost", art), 56, 8)
        over(c, suit("stand", "blue", art), 24, 48, "blue", 2)
        over(c, suit("jump", "red", art), 50, 50, "red", 3)
        bike = _img("spr/bike_ride.png")
        bike = bike.crop(bike.getbbox())
        bk = suit_im(bike, "green", 8)
        bk = bk if art == 8 else spr16(bk)
        over(c, bk, 2, 96, "green", 3)
        over(c, suit("punch", "yellow", art).transpose(Image.FLIP_LEFT_RIGHT), 54, 96, "yellow", 1)
    elif p == 4:
        c.paste(crop("L10", art, 224, 0, 32, 80), 0, 0)
        cp = suit("copter", "yellow", 8)
        cp = cp if art == 8 else spr16(cp)
        c.put(cp, 16 - cp.width // 2, 30)
    else:
        c.paste(crop("L8", art, 120, 136, 96, 32), 0, 0)
        for i, (col, x) in enumerate((("yellow", 4), ("green", 27), ("blue", 50), ("red", 73))):
            w = suit("walk", col, art)
            c.put(w, x, 25 - w.height)
    return c.render()


def largest(a):
    w, h = a.size
    px = a.load()
    seen, best = set(), []
    for y in range(h):
        for x in range(w):
            if px[x, y] and (x, y) not in seen:
                part, st = [], [(x, y)]
                seen.add((x, y))
                while st:
                    u, v = st.pop()
                    part.append((u, v))
                    for du in (-1, 0, 1):
                        for dv in (-1, 0, 1):
                            q = (u + du, v + dv)
                            if 0 <= q[0] < w and 0 <= q[1] < h and px[q] and q not in seen:
                                seen.add(q), st.append(q)
                if len(part) > len(best):
                    best = part
    out = Image.new("L", a.size, 0)
    for q in best:
        out.putpixel(q, 255)
    return out


def darker(im, art):
    if art == 8:
        lv = [0, 85, 170, 255]
        return im.point([lv[max(0, min(range(4), key=lambda k: abs(lv[k] - v)) - 1)] for v in range(256)] * 3)
    return im.point(lambda v: v * 62 // 100)


def grainy(im, art):
    import statistics
    g = im.convert("L")
    m = statistics.mean(g.getdata())
    dk = darker(im, art)
    mask = g.point(lambda v: 255 if v < m - 6 else 0)
    return Image.composite(dk, im, mask)


def wallpaper(c, art, y1=None, dark=False):
    t = crop("shop", art, 64, 120, 16, 16)
    c.tile(darker(t, art) if dark else t, 0, 0, c.w, y1 or c.h)


def woodgrain(art, w, h, across=False):
    t = crop("L8", art, 112, 96, 16, 32)
    if across:
        t = t.transpose(Image.ROTATE_90)
    out = Image.new("RGB", (w, h))
    for y in range(0, h, t.height):
        for x in range(0, w, t.width):
            out.paste(t, (x, y))
    return out


def screen_scene(c, x0, y0, x1, y1):
    c.r(x0, y0, x1, y1, SKY, "f")
    c.r(x0, y1 - 3, x1, y1, G, "f"), c.r(x0, y1 - 4, x1, y1 - 4, LG, "f")
    c.art(x0 + 2, y0 + 2, [".WW.", "WWWW"], {"W": W}, "f")
    c.art(x0 + 6, y1 - 9, [".KK.", "KOOK", ".RR.", "RRRR", ".BB."], {"K": BR, "O": O, "R": R, "B": B}, "f")
    for gx in (x1 - 9, x1 - 5):
        c.art(gx, y1 - 9, ["YYYY", "YOOY", "YOOY", "OOOO"], {"Y": Y, "O": O}, "f")


PAD = ["..KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK..",
       ".KDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDK.",
       "KDKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK",
       "KDKDDDDDDDDDDDKKKKKKKKKKKKLKKKKKLLLK",
       "KDKDKKKGGGKKKDKKKKKKKKKKKLLKKKKKKKLK",
       "KDKDKKKGGGKKKDKKKKKKKKKKKKLKKKKKLLLK",
       "KDKDKKKGGGKKKDKKKKKKKKKKKKLKKKKKLKKK",
       "KDKDGGGGGGGGGDKKKKKKKKKKKLLLKKKKLLLK",
       "KDKDGGGGKGGGGDKKKKKKKKKKKKKKKKKKKKKK",
       "KDKDGGGGGGGGGDKKKKKKGGGGGDKKGGGGGDKK",
       "KDKDKKKGGGKKKDKKKKKKGDDDDKKKGDDDDKKK",
       "KDKDKKKGGGKKKDKKKKKKGDDDDKKKGDDDDKKK",
       "KDKDKKKGGGKKKDKKKKKKGDDDDKKKGDDDDKKK",
       "KDKDDDDDDDDDDDKKKKKKDKKKKKKKDKKKKKKK",
       "KDKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK",
       ".KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.",
       "..KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.."]


def options(p, art):
    c = P(p, art)
    if p == 1:
        c.paste(crop("L1", art, 44, 12, 40, 48), 0, 0)
        if art == 16:
            c.paste(bg16(cut("L1", 8, 44, 12, 40, 48)), 0, 0)
        c.paste(crop("L12", art, 128, 160, 40, 12), 0, 36)
        cord = [(4, 24), (4, 23), (5, 22), (6, 21), (7, 20), (8, 19), (9, 19), (10, 18), (11, 17), (12, 16), (12, 15),
                (12, 14), (11, 13), (10, 12), (10, 11), (11, 10), (12, 9), (13, 8), (14, 7), (15, 6), (15, 5),
                (15, 4), (14, 3), (13, 2), (13, 1), (14, 0)]
        for x, y in cord:
            c.px(x, y, K, "s")
        c.art(2, 24, PAD, {"K": K, "D": DG, "G": GR, "L": K}, "s")
    elif p == 2:
        wallpaper(c, art)
        c.tile(woodgrain(art, 80, 6, across=True), 0, 34, 80, 40)
        c.r(0, 32, 79, 32, O), c.r(0, 33, 79, 33, BR), c.r(0, 34, 79, 34, DBR)
        c.r(22, 9, 57, 31, DBR), c.r(22, 9, 57, 9, BR)
        c.r(25, 12, 48, 29, K)
        screen_scene(c, 26, 13, 47, 28)
        c.r(51, 14, 54, 16, GR), c.r(51, 20, 54, 22, GR)
        for i in range(8):
            c.px(35 - i, 8 - i, K, "s"), c.px(44 + i, 8 - i, K, "s")
    elif p == 3:
        wallpaper(c, art, 90, dark=True)
        c.r(6, 8, 33, 33, BR, "f"), c.r(8, 10, 31, 31, SKY, "f"), c.r(19, 10, 20, 31, BR, "f"), c.r(8, 20, 31, 21, BR, "f")
        c.art(10, 13, [".WW.", "WWWW"], {"W": W}, "f")
        c.paste(woodgrain(art, 80, 22, across=True), 0, 90)
        c.r(0, 90, 79, 90, O), c.r(0, 91, 79, 91, DBR)
        c.r(38, 78, 79, 81, BR), c.r(38, 78, 79, 78, O), c.r(42, 82, 44, 95, DBR), c.r(74, 82, 76, 95, DBR)
        c.r(46, 50, 75, 74, GR), c.r(46, 74, 75, 74, DG), c.r(75, 50, 75, 74, DG)
        c.r(49, 53, 72, 70, K)
        screen_scene(c, 50, 54, 71, 69)
        c.r(56, 75, 65, 77, DG)
        c.r(40, 76, 54, 77, GR)
        m8 = crop("L3", 8, 176, 64, 24, 32)
        leaf = crop("L3", art, 176, 64, 24, 32).convert("RGBA")
        a = Image.new("L", m8.size, 0)
        mp, ap, lp = m8.load(), a.load(), leaf.load()
        for y in range(m8.height):
            for x in range(m8.width):
                ok = True
                for (r, g, b) in (mp[x, y], lp[x, y][:3]):
                    ok = ok and ((g > r and g > b + 20) or max(r, g, b) < 40)
                ap[x, y] = 255 if ok else 0
        leaf.putalpha(largest(a))
        leaf = leaf.crop(leaf.getbbox())
        al = np.asarray(leaf.getchannel("A")) > 0
        mid = range(leaf.width // 3, 2 * leaf.width // 3)
        split = min(mid, key=lambda x: (al[:, x].sum(), abs(x - leaf.width // 2)))
        moved = Image.new("RGBA", (leaf.width + 2, leaf.height), (0, 0, 0, 0))
        moved.alpha_composite(leaf.crop((split, 0, leaf.width, leaf.height)), (split, 0))
        left_part = leaf.crop((0, 0, split, leaf.height))
        moved.alpha_composite(left_part, (2, 0))
        c.put(moved, 1, 80 - leaf.height)
        c.r(3, 80, 16, 89, DR, "s"), c.r(3, 80, 16, 81, R, "s"), c.r(5, 89, 14, 89, DBR, "s")
        s = sprite("stand", art)
        c.put(s, 20, 90 - s.height)
    elif p == 4:
        wallpaper(c, art)
        c.paste(darker(woodgrain(art, 24, 46), art), 4, 34)
        c.r(4, 34, 27, 34, O, "f"), c.r(4, 79, 27, 79, DBR, "f"), c.r(4, 35, 4, 78, O, "f"), c.r(27, 35, 27, 78, DBR, "f")
        for cy, rr in ((46, 7), (66, 9)):
            c.d["s"].ellipse((15 - rr, cy - rr, 16 + rr, cy + rr), fill=K + (255,))
            c.d["s"].ellipse((16 - rr + 2, cy - rr + 2, 15 + rr - 2, cy + rr - 2), fill=DG + (255,))
            c.d["s"].ellipse((16 - rr + 4, cy - rr + 4, 15 + rr - 4, cy + rr - 4), fill=GR + (255,))
            c.d["s"].ellipse((14, cy - 1, 17, cy + 2), fill=K + (255,))
        NOTE = ["..KK", "..KW", "..K.", "..K.", "KKK.", "KKK."]
        for (x, y, col) in ((9, 22, Y), (26, 11, W), (11, 1, CY)):
            c.art(x, y, NOTE, {"K": col, "W": W}, "s")
    else:
        c.paste(grainy(woodgrain(art, 96, 32, across=True), art), 0, 0)
        c.r(0, 0, 95, 0, O, "f"), c.r(0, 31, 95, 31, DBR, "f")
        for i, (h, col) in enumerate([(10, R), (4, Y), (14, LG), (8, CY), (16, MAG), (6, W)]):
            x = 8 + i * 15
            c.r(x + 1, 4, x + 4, 28, DBR, "b"), c.r(x + 2, 5, x + 3, 27, K, "b")
            c.r(x - 1, 4 + h, x + 6, 4 + h + 5, K, "s"), c.r(x, 5 + h, x + 5, 4 + h + 4, col, "s"), c.r(x, 5 + h, x + 5, 5 + h, W, "s")
    return c.render()


def quit_(p, art):
    c = P(p, art)
    if p == 1:
        m = crop("L16b", 16, 108, 30, 40, 48)
        if art == 8:
            m = snap(m)
            px = m.load()
            for y in range(m.height):
                for x in range(m.width):
                    r, g, b = px[x, y]
                    if b > r + 60 and b > g + 60:
                        px[x, y] = NAVY
        else:
            px = m.load()
            for y in range(m.height):
                for x in range(m.width):
                    r, g, b = px[x, y]
                    if b > r + 40 and b > g + 40:
                        px[x, y] = (r * 40 // 100, g * 40 // 100, b * 52 // 100)
        c.paste(m, 0, 0)
    elif p == 2:
        if art == 16:
            return md(quit_(2, 8))
        h = night(crop("L12", art, 96, 52, 80, 40), art)
        src_ = crop("L12", art, 96, 52, 80, 40).load()
        hp = h.load()
        for y in range(40):
            for x in range(80):
                r, g, b = src_[x, y]
                if b > 150 and g > 120 and r < 120 and y > 8:
                    hp[x, y] = Y if art == 8 else (255, 220, 90)
        c.paste(h, 0, 0)
    elif p == 3:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import scenes1
        im = scenes1.render("quit", 3, art)
        if art == 16:
            im.paste(md(scenes1.render("quit", 3, 8).crop((8, 6, 42, 36))), (8, 6))
            px = im.load()
            for x in range(20, 25):
                if px[x, 64] == (255, 255, 255):
                    px[x, 64] = (255, 172, 0)
        return im
    elif p == 4:
        c.paste(Image.new("RGB", (32, 80), NAVY if art == 8 else (10, 14, 60)), 0, 0)
        c.r(13, 34, 18, 62, W, "s"), c.r(17, 34, 18, 62, GR, "s")
        c.r(6, 63, 25, 66, O, "s"), c.r(10, 67, 21, 70, BR, "s"), c.r(4, 71, 27, 74, O, "s"), c.r(4, 74, 27, 74, BR, "s")
        f = sprite("flame", art)
        c.top.append((f, 15 - f.width // 2, 36 - f.height))
    else:
        c.paste(night(crop("L8", art, 136, 36, 96, 32), art), 0, 0)
        bird = ss(196 if art == 8 else 197).convert("RGBA")
        bird = shut_eye(bird.crop(bird.getbbox()), art)
        c.put(bird, 38, 6)
    return c.render()


def md(im):
    lv = [0, 52, 87, 116, 144, 172, 206, 255]
    lut = [min(lv, key=lambda L: abs(L - v)) for v in range(256)]
    return im.convert("RGB").point(lut * 3)


def shut_eye(b, art):
    b = b.copy()
    body = (170, 170, 0) if art == 8 else (172, 172, 52)
    for (x, y) in ((5, 3), (6, 3), (4, 4), (5, 4), (6, 4), (4, 5), (5, 5)):
        b.putpixel((x, y), body + (255,))
    for x in (4, 5, 6):
        b.putpixel((x, 4), (0, 0, 0, 255))
    return b


MODES = {"classic": classic, "miracle": mr, "arena": arena, "options": options, "quit": quit_}


def render(mode, p, art):
    return MODES[mode](p, art)


if __name__ == "__main__":
    out = os.path.join(ROOT, "build", "title", "panels")
    os.makedirs(out, exist_ok=True)
    sheet = Image.new("RGB", (5 * 2 * 104 + 10, 5 * 118 + 10), (40, 40, 40))
    for mi, mode in enumerate(MODES):
        for ai, art in enumerate((8, 16)):
            y = 4
            for p in (1, 2, 3, 4, 5):
                im = render(mode, p, art).convert("RGB")
                im.save(os.path.join(out, "%s_%d_%d.png" % (mode, art, p)))
                sheet.paste(im, ((mi * 2 + ai) * 104 + 4, y))
                y += im.height + 4
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(out, "sheet.png"))
    print("scenes: build/title/panels")
