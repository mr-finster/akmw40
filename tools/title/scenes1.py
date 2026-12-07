import os, sys, math, tempfile
from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
D = os.path.join(ROOT, "build", "title", "src")
sys.path.insert(0, os.path.join(ROOT, "tools", "pack"))
import enhance16

SIZE = {1: (40, 48), 2: (80, 40), 3: (80, 112), 4: (32, 80), 5: (96, 32)}
K, W, GR, DG = (0, 0, 0), (255, 255, 255), (170, 170, 170), (85, 85, 85)
R, DR, Y, O, BR, DBR = (255, 0, 0), (170, 0, 0), (255, 255, 0), (255, 170, 0), (170, 85, 0), (85, 0, 0)
B, MB, LB, SKY, NAVY, DB = (0, 0, 255), (0, 85, 255), (85, 170, 255), (0, 170, 255), (0, 0, 85), (0, 0, 170)
G, LG, DGR, CREAM, PINK, MAG, CY = (0, 170, 0), (85, 255, 85), (0, 85, 0), (255, 255, 170), (255, 170, 170), (255, 0, 255), (0, 255, 255)
PURP = (85, 85, 170)


def spr(name):
    return Image.open(os.path.join(D, "spr", name + ".png")).convert("RGBA")


ALEX_STAND, ALEX_WALK, ALEX_PUNCH, ALEX_JUMP = "l1_01495_0", "l1_01350_0", "l1_01480_0", "title_3"
ALEX_BIKE, ALEX_COPTER, ALEX_SWIM, ALEX_BOAT, JANKEN, GHOST = "l1_00960_0", "title_2", "title_1", "title_5", "title_4", "ar_8"


def tile(src, x, y, w=16, h=16):
    return Image.open(os.path.join(D, src)).convert("RGB").crop((x, y, x + w, y + h))


T = {
    "q": ("src/ar8-6/shot_00400.png", 64, 160), "brk": ("src/ar8-6/shot_00400.png", 8, 128), "skull": ("src/ar8-6/shot_00400.png", 32, 128),
    "brick": ("src/ar8-6/shot_00400.png", 0, 176), "grass": ("da/l1/shot_01350.png", 0, 112), "rock": ("da/l1/shot_01350.png", 16, 128),
    "star": ("da/l1/shot_01350.png", 208, 96), "blue": ("src/mr8-3/shot_01100.png", 0, 0), "grey": ("src/ar8-1/shot_00400.png", 64, 144),
    "gold": ("src/ar8-1/shot_00400.png", 112, 80), "fgrass": ("src/mr8-10/shot_01100.png", 0, 120), "crystal": ("src/mr8-10/shot_01100.png", 64, 112),
}


def T_(k):
    s, x, y = T[k]
    return tile(s, x, y)


def recolour(im, frm, to):
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            p = px[x, y]
            if p[3] and p[:3] in frm:
                px[x, y] = to[frm.index(p[:3])] + (255,)
    return im


SUITS = {"red": [R, DR], "blue": [SKY, MB], "green": [LG, G], "yellow": [Y, O], "mag": [MAG, (170, 0, 170)]}


def suit(name, colour):
    return recolour(spr(name), [R, DR], SUITS[colour])


class C:
    def __init__(self, p, sky):
        self.w, self.h = SIZE[p]
        self.bg = Image.new("RGB", (self.w, self.h), sky)
        self.sp = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        self.b, self.s = ImageDraw.Draw(self.bg), ImageDraw.Draw(self.sp)

    def put(self, im, x, y, flip=False, layer="sp"):
        if flip:
            im = im.transpose(Image.FLIP_LEFT_RIGHT)
        if layer == "sp":
            self.sp.alpha_composite(im, (int(x), int(y))) if 0 <= x and 0 <= y and x + im.width <= self.w and y + im.height <= self.h else self._clip(im, x, y)
        else:
            self.bg.paste(im.convert("RGB"), (int(x), int(y)), im if im.mode == "RGBA" else None)

    def _clip(self, im, x, y):
        tmp = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        tmp.paste(im, (int(x), int(y)))
        self.sp.alpha_composite(tmp)

    def tile(self, k, x, y, rows=16):
        self.bg.paste(T_(k).crop((0, 0, 16, rows)), (x, y))

    def r(self, x0, y0, x1, y1, c, layer="b"):
        (self.b if layer == "b" else self.s).rectangle((x0, y0, x1, y1), fill=c)

    def px(self, x, y, c, layer="b"):
        if 0 <= x < self.w and 0 <= y < self.h:
            (self.bg.putpixel((x, y), c) if layer == "b" else self.sp.putpixel((x, y), c + (255,)))

    def art(self, x, y, rows, pal, layer="s"):
        for j, row in enumerate(rows):
            for i, ch in enumerate(row):
                if ch != "." and ch != " ":
                    self.px(x + i, y + j, pal[ch], layer)

    def cloud(self, x, y, layer="b"):
        self.art(x, y, ["..KKK.KK..", ".KWWWKWWK.", "KWWWWWWWWK", "KWWWWWWWLK", ".KKKKKKKK."], {"K": LB, "W": W, "L": (170, 255, 255)}, layer)

    def stars(self, n, seed=1, col=W, ymax=None):
        import random
        rnd = random.Random(seed)
        for _ in range(n):
            self.px(rnd.randrange(self.w), rnd.randrange(ymax or self.h), col)


DIE = ["......KKKKKKKKKKKKKKK.",
       ".....KGGGGGGGGGGGGGGKK",
       "....KGGGGGGGGGGGGGGKDK",
       "...KGGGGGGGGGGGGGGKDDK",
       "..KKKKKKKKKKKKKKKKDDDK",
       "..KWWWWWWWWWWWWWWKDDDK",
       "..KWKKWWWWWWWWWWWKDDDK",
       "..KWKKWWWWWWWWWWWKDKDK",
       "..KWWWWWWWWWWWWWWKDDDK",
       "..KWWWWWWWWWWWWWWKDDDK",
       "..KWWWWWWKKWWWWWWKDDDK",
       "..KWWWWWWKKWWWWWWKDDDK",
       "..KWWWWWWWWWWWWWWKDKDK",
       "..KWWWWWWWWWWWWWWKDDDK",
       "..KWWWWWWWWWWWKKWKDDK.",
       "..KWWWWWWWWWWWKKWKDK..",
       "..KWWWWWWWWWWWWWWKK...",
       "..KKKKKKKKKKKKKKKK....", ]
RICE = ["..KK..", ".KWWK.", "KWWWWK", "KWKKWK", "KKKKKK"]
TROPHY = ["KKKKKKKKKKKK",
          "KYYYYYYYYYOK",
          "KYWYYYYYYYOK",
          "KYWYYYYYYOOK",
          ".KYYYYYYYOK.",
          ".KYYYYYYOOK.",
          "..KYYYYOOK..",
          "...KKYOKK...",
          "....KYOK....",
          "....KYOK....",
          "...KYYOOK...",
          "..KBRBRBRK..",
          "..KRBRBRBK..",
          "..KKKKKKKK.."]
NOTE = ["..KK", "..KW", "..K.", "..K.", "KKK.", "KKK."]
CROWN = [".K..K..K.", "KYK.KYK.KY", "KYYKYYYKYY", "KYYYYYYYYK", "KRYYBYYRYK", "KKKKKKKKKK"]


def die_scene():
    c = C(1, SKY)
    c.cloud(2, 34)
    c.cloud(26, 6)
    c.art(12, 14, DIE, {"K": K, "W": W, "G": GR, "D": DG})
    for i, y in enumerate((20, 25, 30)):
        c.r(1 + i, y, 10, y, W)
    return c


def bike_scene():
    c = C(2, SKY)
    c.cloud(52, 4)
    c.cloud(10, 10)
    for i, k in enumerate(["grass", "grass", "rock", "grey", "blue", "brick"]):
        c.tile(k, i * 16, 28, 12) if k not in ("grass",) else c.tile(k, i * 16, 28, 12)
    c.put(spr(ALEX_BIKE), 30, 3)
    for y in (12, 16, 20):
        c.r(16, y, 26, y, W, "s")
    return c


def islands_scene():
    c = C(3, SKY)
    c.cloud(4, 6)
    c.cloud(56, 40)
    il = Image.open(os.path.join(D, "da/l1/shot_01350.png")).convert("RGB").crop((96, 160, 176, 192))
    c.put(il.convert("RGBA"), 0, 86, layer="bg")
    for i in range(2):
        c.tile("grey", 6 + i * 16, 60)
    c.tile("blue", 46, 26)
    c.tile("blue", 62, 26)
    c.tile("star", 34, 34)
    c.art(52, 17, CROWN, {"K": K, "Y": Y, "R": R, "B": B})
    c.put(spr(ALEX_JUMP), 24, 30 + 6)
    c.put(spr(ALEX_STAND), 10, 60 - 26 + 0) if False else None
    return c


def shaft_scene():
    c = C(4, PURP)
    for y in range(0, 80, 16):
        c.bg.paste(T_("blue").crop((0, 0, 6, 16)), (0, y))
        c.bg.paste(T_("blue").crop((10, 0, 16, 16)), (26, y))
    c.put(spr(ALEX_JUMP).transpose(Image.FLIP_TOP_BOTTOM) if False else spr(ALEX_JUMP), 7, 14)
    c.art(13, 66, RICE, {"K": K, "W": W})
    c.r(6, 74, 25, 79, LB)
    for y in (2, 6, 10):
        c.r(12 + (y % 4), y, 12 + (y % 4), y + 2, W, "s")
    return c


def path_scene():
    c = C(5, SKY)
    c.cloud(70, 2)
    for i in range(6):
        c.tile("grass", i * 16, 20, 12)
    c.put(spr(ALEX_WALK), 6, 20 - 24)
    for i, x in enumerate((36, 58, 80)):
        c.tile("star" if i != 1 else "q", x, 2, 16) if False else None
    c.tile("q", 40, 2)
    c.tile("star", 58, 2)
    c.art(80, 12, RICE, {"K": K, "W": W})
    return c


def trophy_scene():
    c = C(1, NAVY)
    c.stars(10, 3)
    c.art(14, 16, TROPHY, {"K": K, "Y": Y, "O": O, "W": W, "B": B, "R": R})
    c.r(8, 30, 31, 31, BR)
    c.r(10, 32, 29, 47, DBR)
    c.r(10, 32, 29, 32, BR)
    for x, y in ((6, 10), (33, 8), (30, 18)):
        c.px(x, y, W, "s"), c.px(x - 1, y, Y, "s"), c.px(x + 1, y, Y, "s"), c.px(x, y - 1, Y, "s"), c.px(x, y + 1, Y, "s")
    return c


def punch_scene():
    c = C(2, NAVY)
    c.stars(12, 4, ymax=20)
    for i in range(5):
        c.tile("brick", i * 16, 30, 10)
    c.put(suit(ALEX_PUNCH, "red"), 14, 30 - 25)
    c.put(suit(ALEX_STAND, "blue"), 46, 30 - 26, flip=True)
    c.art(38, 8, ["...Y...", "..YWY..", "YYWWWYY", ".YWWWY.", "YY.Y.YY"], {"Y": Y, "W": W})
    return c


def brawl_scene():
    c = C(3, NAVY)
    c.stars(25, 5, ymax=70)
    il = Image.open(os.path.join(D, "da/l1/shot_01350.png")).convert("RGB").crop((96, 160, 176, 192))
    c.put(il.convert("RGBA"), 0, 82, layer="bg")
    c.tile("q", 52, 40)
    c.tile("brk", 36, 40)
    c.put(spr(GHOST).crop((0, 0, 15, 20)) if False else spr("ar_8").crop((0, 8, 14, 32)), 4, 18)
    c.put(suit(ALEX_PUNCH, "green"), 4, 82 - 25)
    c.put(suit(ALEX_WALK, "yellow"), 52, 82 - 24, flip=True)
    c.put(suit(ALEX_JUMP, "mag"), 30, 50)
    c.put(suit(ALEX_JUMP, "red"), 50, 14, flip=True)
    for x, y in ((30, 66), (34, 64), (44, 30), (20, 40)):
        c.art(x, y, [".Y.", "YWY", ".Y."], {"Y": Y, "W": W})
    return c


def copter_scene():
    c = C(4, SKY)
    c.cloud(-4, 50)
    c.cloud(14, 66)
    c.cloud(10, 4)
    c.put(suit(ALEX_COPTER, "yellow"), 3, 18)
    return c


def race_scene():
    c = C(5, NAVY)
    c.stars(16, 6, ymax=8)
    for i in range(6):
        c.tile("brick", i * 16, 26, 6)
    for i, (col, x) in enumerate((("yellow", 4), ("green", 26), ("blue", 48), ("red", 70))):
        c._clip(suit(ALEX_WALK, col), x, 26 - 24)
    return c


def computer_scene():
    c = C(3, CREAM)
    for x in range(0, 80, 8):
        c.r(x, 0, x, 89, (255, 170, 85))
    c.r(6, 8, 33, 33, BR), c.r(8, 10, 31, 31, SKY), c.r(19, 10, 20, 31, BR), c.r(8, 20, 31, 21, BR)
    c.art(10, 13, [".WW.", "WWWW"], {"W": W})
    c.r(0, 90, 79, 111, BR)
    for y in (96, 104):
        c.r(0, y, 79, y, DBR)
    c.r(38, 78, 79, 81, BR), c.r(38, 78, 79, 78, O), c.r(42, 82, 44, 95, DBR), c.r(74, 82, 76, 95, DBR)
    c.r(46, 50, 75, 74, GR), c.r(46, 50, 75, 50, W), c.r(46, 50, 46, 74, W), c.r(75, 50, 75, 74, DG), c.r(46, 74, 75, 74, DG)
    c.r(49, 53, 72, 70, K)
    c.r(50, 54, 71, 64, SKY), c.r(50, 65, 71, 69, G), c.r(50, 65, 71, 65, LG)
    c.art(56, 60, [".R.", "RRR", ".B."], {"R": R, "B": B})
    c.art(64, 56, ["WW"], {"W": W})
    c.r(56, 75, 65, 77, DG)
    c.r(40, 76, 54, 77, GR), c.r(40, 76, 54, 76, W)
    for x in range(41, 54, 2):
        c.px(x, 77, DG)
    c.put(spr(ALEX_STAND), 26, 90 - 26 + 1)
    c.r(8, 80, 15, 89, DR), c.r(8, 80, 15, 80, R)
    c.art(6, 70, ["..GG..G.", ".GLLG.GG", "GLLGGLLG", ".GGLLGG.", "..GGGG..", "...G...."], {"G": G, "L": LG}, "b")
    return c


def pad_scene():
    c = C(1, LB)
    for i in range(14):
        c.px(20 + int(4 * math.sin(i / 2)), 4 + i, K)
    PAD = ["KKKKKKKKKKKKKKKKKKKKKK",
           "KDDDDDDDDDDDDDDDDDDDDK",
           "KDDDKKDDDDDDDDDDDDDDDK",
           "KDDKGGKDDDDDDDDDDDDDDK",
           "KDKGGGGKDDDDDDKKDDKKDK",
           "KDKGGGGKDDDDDKWWKKWWKK",
           "KDDKGGKDDDDDDKWWKKWWKK",
           "KDDDKKDDDDDDDDKKDDKKDK",
           "KDDDDDDDDDDDDDDDDDDDDK",
           "KKKKKKKKKKKKKKKKKKKKKK"]
    c.art(9, 20, PAD, {"K": K, "D": DG, "G": GR, "W": W})
    return c


def tv_scene():
    c = C(2, CREAM)
    for x in range(0, 80, 8):
        c.r(x, 0, x, 39, (255, 170, 85))
    c.r(0, 34, 79, 39, BR)
    c.r(22, 10, 57, 33, BR), c.r(22, 10, 57, 10, O)
    c.r(25, 13, 48, 30, K), c.r(26, 14, 47, 29, B)
    c.r(26, 14, 47, 24, SKY), c.r(26, 25, 47, 29, G), c.r(26, 25, 47, 25, LG)
    c.art(29, 16, [".WW.", "WWWW"], {"W": W})
    c.art(38, 19, [".KK.", "KOOK", ".RR.", "RRRR", ".BB."], {"K": BR, "O": O, "R": R, "B": B})
    c.r(51, 15, 54, 17, GR), c.r(51, 21, 54, 23, GR)
    for i in range(8):
        c.px(35 - i, 9 - i, K), c.px(44 + i, 9 - i, K)
    return c


def speaker_scene():
    c = C(4, PURP)
    c.r(4, 36, 27, 79, K), c.r(5, 37, 26, 78, DG)
    for cy, rr in ((48, 7), (66, 9)):
        c.b.ellipse((15 - rr, cy - rr, 16 + rr, cy + rr), fill=K)
        c.b.ellipse((16 - rr + 2, cy - rr + 2, 15 + rr - 2, cy + rr - 2), fill=GR)
        c.b.ellipse((14, cy - 1, 17, cy + 2), fill=K)
    for (x, y, col) in ((6, 22, Y), (18, 10, W), (10, 0, CY)):
        c.art(x, y, NOTE, {"K": col, "W": W})
    return c


def sliders_scene():
    c = C(5, DG)
    c.r(0, 0, 95, 0, GR)
    for i, (h, col) in enumerate([(10, R), (4, Y), (14, LG), (8, CY), (16, MAG), (6, W)]):
        x = 8 + i * 15
        c.r(x + 2, 6, x + 3, 27, K)
        c.px(x + 2, 3, LG if i % 2 == 0 else R)
        c.r(x, 6 + h, x + 5, 6 + h + 3, col, "s"), c.r(x, 6 + h, x + 5, 6 + h, W, "s")
    return c


def bed_scene():
    c = C(3, NAVY)
    c.r(8, 6, 41, 35, BR), c.r(10, 8, 39, 33, DB)
    c.art(28, 10, [".YY", "Y..", "Y..", ".YY"], {"Y": Y})
    for x, y in ((14, 12), (20, 26), (34, 28), (16, 30)):
        c.px(x, y, W)
    c.r(24, 8, 25, 33, BR), c.r(10, 20, 39, 21, BR)
    c.r(0, 96, 79, 111, DBR)
    c.r(4, 58, 9, 95, BR), c.r(4, 58, 9, 58, O)
    c.r(10, 80, 75, 92, BR), c.r(72, 74, 76, 95, BR)
    c.r(10, 70, 72, 80, W)
    c.r(10, 74, 25, 80, (170, 170, 255) if False else W)
    c.r(10, 62, 30, 69, W), c.r(10, 69, 30, 69, GR)
    head = spr(ALEX_STAND).crop((0, 0, 17, 13))
    hp = head.load()
    for y in range(7, 10):
        for x in range(9, 13):
            if hp[x, y][3] and hp[x, y][:3] in ((255, 255, 255), (0, 0, 0)):
                hp[x, y] = (255, 170, 0, 255)
    for x in (10, 11, 12):
        hp[x, 9] = (0, 0, 0, 255)
    c.put(head, 11, 54)
    c.r(14, 68, 72, 81, MB, "s"), c.r(14, 68, 72, 69, W, "s")
    for x in range(30, 72, 8):
        c.r(x, 71, x + 2, 81, LB, "s")
    c.art(28, 54, [".WW.", "W..W", "W..W", ".WW."], {"W": (170, 255, 255)})
    c.art(33, 47, ["WW", "WW"], {"W": (170, 255, 255)})
    c.px(37, 42, (170, 255, 255))
    return c


def moon_scene():
    c = C(1, NAVY)
    c.stars(14, 8)
    c.art(12, 10, ["...YYYY..", ".YYYO....", "YYYO.....", "YYO......", "YYO......", "YYO......", "YYYO.....", ".YYYO....", "...YYYY.."], {"Y": Y, "O": O})
    c.cloud(22, 34)
    return c


def town_scene():
    c = C(2, NAVY)
    c.stars(20, 9, ymax=20)
    for x, w, h, roof in ((2, 20, 14, DR), (26, 16, 20, BR), (46, 22, 12, DR), (70, 10, 16, BR)):
        c.r(x, 40 - h, x + w - 1, 39, DG)
        c.r(x - 1, 40 - h - 4, x + w, 40 - h - 1, roof)
        for wx in range(x + 3, x + w - 3, 6):
            c.r(wx, 40 - h + 3, wx + 2, 40 - h + 5, Y if (wx // 6) % 3 else O)
    return c


def candle_scene():
    c = C(4, NAVY)
    for rr, col in ((10, DB), (6, (85, 85, 0))):
        c.b.ellipse((16 - rr, 30 - rr, 16 + rr, 30 + rr), fill=col)
    c.art(13, 22, ["..W..", ".YWY.", ".YOY.", "YOOOY", ".YOY."], {"W": W, "Y": Y, "O": O})
    c.r(13, 32, 18, 62, W, "s"), c.r(17, 32, 18, 62, GR, "s"), c.px(13, 35, CREAM, "s"), c.px(13, 36, CREAM, "s")
    c.px(15, 31, K, "s"), c.px(15, 30, K, "s")
    c.r(6, 63, 25, 66, O), c.r(10, 67, 21, 70, BR), c.r(4, 71, 27, 74, O)
    return c


def owl_scene():
    c = C(5, NAVY)
    c.stars(16, 10)
    c.r(0, 24, 95, 27, BR), c.r(0, 24, 95, 24, O)
    c.art(70, 18, ["..GG..", ".GLLG.", "GGLGGG"], {"G": DGR, "L": G}, "b")
    c.art(12, 20, [".GG.G", "GLGGL"], {"G": DGR, "L": G}, "b")
    OWL = ["..K...........K..",
           ".KBK.........KBK.",
           ".KBBK.......KBBK.",
           ".KBBBKKKKKKKBBBK.",
           "KWWWWWBBBBBWWWWWK",
           "KWWYYYWBBBWYYYWWK",
           "KWYYKKYWBWYKKYYWK",
           "KWYYKKYWBWYKKYYWK",
           "KWWYYYWWOWWYYYWWK",
           "KBWWWWWWOWWWWWWBK",
           "KBBBCCCCCCCCCBBBK",
           "KBBCBCBCBCBCBCBBK",
           "KBBBCCCCCCCCCBBBK",
           ".KBBCBCBCBCBCBBK.",
           "..KBBBBBBBBBBBK..",
           "...KKOOKKKOOKK..."]
    c.art(40, 9, OWL, {"K": K, "B": BR, "W": W, "Y": Y, "O": O, "C": CREAM})
    return c


SCENES = {
    "miracle": {1: die_scene, 2: bike_scene, 3: islands_scene, 4: shaft_scene, 5: path_scene},
    "arena": {1: trophy_scene, 2: punch_scene, 3: brawl_scene, 4: copter_scene, 5: race_scene},
    "options": {1: pad_scene, 2: tv_scene, 3: computer_scene, 4: speaker_scene, 5: sliders_scene},
    "quit": {1: moon_scene, 2: town_scene, 3: bed_scene, 4: candle_scene, 5: owl_scene},
}


def render(mode, p, art):
    c = SCENES[mode][p]()
    if art == 8:
        out = c.bg.convert("RGBA")
        out.alpha_composite(c.sp)
        return out.convert("RGB")
    with tempfile.TemporaryDirectory() as td:
        bp, sp = os.path.join(td, "b_bg.png"), os.path.join(td, "s_spr.png")
        c.bg.save(bp), c.sp.save(sp)
        b = enhance16.enhance(bp, True).convert("RGBA")
        s = enhance16.enhance_sprite(sp).convert("RGBA")
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from scenes import black_edges
        s = black_edges(s, c.sp)
    b.alpha_composite(s)
    return b.convert("RGB")


if __name__ == "__main__":
    sheet = Image.new("RGB", (4 * 2 * 110 + 20, 5 * 120 + 10), (40, 40, 40))
    for mi, mode in enumerate(SCENES):
        for ai, art in enumerate((8, 16)):
            x0 = (mi * 2 + ai) * 110 + 4
            y = 4
            for p in (1, 2, 3, 4, 5):
                im = render(mode, p, art)
                sheet.paste(im, (x0, y))
                y += im.height + 4
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(D, "scenes_sheet.png"))
