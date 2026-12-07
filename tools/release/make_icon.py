#!/usr/bin/env python3
"""
    tools/release/make_icon.py [--rom ROM | --riceball] OUT_DIR  ->  OUT_DIR/icon.png (256 x 256), icon-128.png, OUT_DIR/AlexKidd.ico (16 to 256)
                                                     and OUT_DIR/AlexKidd.icns (the Mac app's, 16 to 1024)
"""

import math, os, struct, sys, zlib

G = 32

SKY_TOP, SKY_LOW = (0x55, 0xAA, 0xFF), (0x00, 0x55, 0xFF)
FRAME, FRAME_LIGHT = (0x00, 0x00, 0xAA), (0xAA, 0xFF, 0xFF)
SHADOW = (0x00, 0x00, 0x55)
INK, RICE, RICE_SHADE = (0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF), (0xAA, 0xAA, 0xAA)
NORI, NORI_LIGHT = (0x00, 0x55, 0x00), (0x00, 0xAA, 0x55)

def tri_sdf(px, py, a, b, c):
    def sub(p, q): return (p[0] - q[0], p[1] - q[1])
    def dot(p, q): return p[0] * q[0] + p[1] * q[1]
    p = (px, py)
    e = [sub(b, a), sub(c, b), sub(a, c)]
    v = [sub(p, a), sub(p, b), sub(p, c)]
    d = float('inf')
    for ei, vi in zip(e, v):
        t = max(0.0, min(1.0, dot(vi, ei) / dot(ei, ei)))
        q = (vi[0] - ei[0] * t, vi[1] - ei[1] * t)
        d = min(d, dot(q, q))
    s = [e[i][0] * v[i][1] - e[i][1] * v[i][0] for i in range(3)]
    inside = all(x >= 0 for x in s) or all(x <= 0 for x in s)
    return -math.sqrt(d) if inside else math.sqrt(d)

R = 3.2
A, B, C = (16.0, 5.0 + R), (5.0 + R, 25.0 - R), (27.0 - R, 25.0 - R)
def ball(x, y): return tri_sdf(x, y, A, B, C) - R

GOLD, GOLD_LIGHT, GOLD_SHADE, GOLD_DEEP = (0xFF, 0xFF, 0x00), (0xFF, 0xFF, 0xAA), (0xFF, 0xAA, 0x00), (0xAA, 0x55, 0x00)
STAR, STAR_LIGHT = (0xFF, 0xAA, 0x00), (0xFF, 0xFF, 0x55)
B0, B1 = 5, 26

def in_star(px, py, cx=16.0, cy=16.6, ro=9.0, ri=3.9):
    pts = [(cx + (ro if k % 2 == 0 else ri) * math.sin(k * math.pi / 5),
            cy - (ro if k % 2 == 0 else ri) * math.cos(k * math.pi / 5)) for k in range(10)]
    inside = False
    for i in range(10):
        (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % 10]
        if (y0 > py) != (y1 > py) and px < x0 + (py - y0) * (x1 - x0) / (y1 - y0):
            inside = not inside
    return inside

def block_pixel(x, y):
    if B0 <= x <= B1 and B0 <= y <= B1:
        if x in (B0, B1) or y in (B0, B1):
            return INK + (255,)
        cx, cy = x + 0.5, y + 0.5
        if in_star(cx, cy):
            if not all(in_star(cx + dx, cy + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                return INK + (255,)
            return (STAR_LIGHT if in_star(cx - 1.2, cy - 1.2) and not in_star(cx - 2.2, cy - 2.2) else STAR) + (255,)
        if x == B0 + 1 or y == B0 + 1:
            return GOLD_LIGHT + (255,)
        if x >= B1 - 2 or y >= B1 - 2:
            return (GOLD_DEEP if x == B1 - 1 or y == B1 - 1 else GOLD_SHADE) + (255,)
        return GOLD + (255,)
    if B0 + 2 <= x <= B1 + 2 and B0 + 2 <= y <= B1 + 2:
        return SHADOW + (255,)
    return None

BLOCK = True

def pixel(x, y):
    cx, cy = x + 0.5, y + 0.5
    cut = 3
    corner = min(x, G - 1 - x) + min(y, G - 1 - y)
    if corner < cut - 1:
        return (0, 0, 0, 0)
    edge = min(x, y, G - 1 - x, G - 1 - y)
    if edge == 0 or corner == cut - 1:
        return FRAME + (255,)
    if edge == 1 or corner == cut:
        return FRAME_LIGHT + (255,)
    if BLOCK:
        b = block_pixel(x, y)
        if b:
            return b
        d = 1.0
    else:
        d = ball(cx, cy)
    if d <= 0:
        if d > -1.0:
            return INK + (255,)
        if 12 <= x <= 19 and y >= 17:
            return (NORI_LIGHT if y == 17 else NORI) + (255,)
        if ball(cx + 1.5, cy + 1.5) > 0 and d > -2.6:
            return RICE_SHADE + (255,)
        return RICE + (255,)
    if not BLOCK and ball(cx - 2, cy - 2) <= 0:
        return SHADOW + (255,)
    t = y - 2
    low = t > 17 or (t > 13 and (x + y) % 2 == 0 and t > 15) or (t > 15 and (x + y) % 2 == 0)
    return (SKY_LOW if low else SKY_TOP) + (255,)

def grid():
    return [[pixel(x, y) for x in range(G)] for y in range(G)]

def scale(g, n):
    out = []
    if n % G == 0:
        k = n // G
        for y in range(n):
            out.append([g[y // k][x // k] for x in range(n)])
        return out
    ss = 4
    for y in range(n):
        row = []
        for x in range(n):
            acc = [0, 0, 0, 0]
            for sy in range(ss):
                for sx in range(ss):
                    gx = int((x + (sx + 0.5) / ss) * G / n)
                    gy = int((y + (sy + 0.5) / ss) * G / n)
                    r, gg, b, a = g[gy][gx]
                    acc[0] += r * a; acc[1] += gg * a; acc[2] += b * a; acc[3] += a
            a = acc[3]
            row.append((acc[0] // a, acc[1] // a, acc[2] // a, a // (ss * ss)) if a else (0, 0, 0, 0))
        out.append(row)
    return out

def png(img):
    h, w = len(img), len(img[0])
    raw = b''.join(b'\0' + bytes(c for p in row for c in p) for row in img)
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

def ico(images):
    head = struct.pack('<HHH', 0, 1, len(images))
    off = 6 + 16 * len(images)
    dirs, data = b'', b''
    for n, p in images:
        dirs += struct.pack('<BBBBHHII', n % 256, n % 256, 0, 0, 1, 32, len(p), off + len(data))
        data += p
    return head + dirs + data

def icns(images):
    types = {16: b'icp4', 32: b'icp5', 64: b'icp6', 128: b'ic07', 256: b'ic08', 512: b'ic09', 1024: b'ic10'}
    body = b''.join(types[n] + struct.pack('>I', 8 + len(p)) + p for n, p in images)
    return b'icns' + struct.pack('>I', 8 + len(body)) + body

def main():
    global BLOCK, G
    args = sys.argv[1:]
    real = None
    if args[:1] == ['--riceball']:
        BLOCK = False; args = args[1:]
    elif args[:1] == ['--rom']:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from starbox import unseal
        real = unseal(open(args[1], 'rb').read()); args = args[2:]
    if len(args) != 1:
        sys.exit(__doc__)
    out = args[0]
    os.makedirs(out, exist_ok=True)
    if real:
        G = len(real)
        g = [list(row) for row in real]
        for y in range(G):
            for x in range(G):
                if g[y][x][3] == 0:
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        if 0 <= x + dx < G and 0 <= y + dy < G and real[y + dy][x + dx][3]:
                            g[y][x] = real[y + dy][x + dx]; break
    else:
        g = grid()
    with open(os.path.join(out, 'icon.png'), 'wb') as f:
        f.write(png(scale(g, 256)))
    with open(os.path.join(out, 'AlexKidd.ico'), 'wb') as f:
        f.write(ico([(n, png(scale(g, n))) for n in (16, 24, 32, 48, 64, 128, 256)]))
    with open(os.path.join(out, 'icon-128.png'), 'wb') as f:
        f.write(png(scale(g, 128)))
    with open(os.path.join(out, 'AlexKidd.icns'), 'wb') as f:
        f.write(icns([(n, png(scale(g, n))) for n in (16, 32, 64, 128, 256, 512, 1024)]))

if __name__ == '__main__':
    main()
