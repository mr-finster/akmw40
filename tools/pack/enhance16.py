"""
    python3 -I tools/pack/enhance16.py --palette-out colours.txt DUMP_DIR... OUT_DIR
    python3 -I tools/pack/make_pack.py --out alexkidd16.pack --palette colours.txt dump:out ...  (pairs it prints)
"""

import argparse
import multiprocessing
import os
import sys

import numpy as np
from PIL import Image

DAC = np.array([0, 52, 87, 116, 144, 172, 206, 255])
SMS_TO_MD = {0: 0, 1: 2, 2: 5, 3: 7}


def md_of_sms(c):
    r, g, b = SMS_TO_MD[c & 3], SMS_TO_MD[(c >> 2) & 3], SMS_TO_MD[(c >> 4) & 3]
    if (r, g, b) == (0, 0, 7):
        g = 2
    elif (r, g, b) == (0, 7, 0):
        r, b = 2, 1
    elif (r, g, b) == (0, 5, 0):
        r = 1
    elif (r, g, b) == (0, 0, 5):
        g = 1
    return r, g, b


def rgb(md):
    return tuple(int(DAC[v]) for v in md)


SMS_RGB = {}
for c in range(64):
    lv = (0, 85, 170, 255)
    SMS_RGB[(lv[c & 3], lv[(c >> 2) & 3], lv[(c >> 4) & 3])] = c


def lighter(md):
    top = max(md)
    if top == 7:
        order = sorted(range(3), key=lambda i: -md[i])
        out = list(md)
        out[order[1]] = min(7, out[order[1]] + 1)
        return tuple(out)
    return tuple(min(7, v + 1) if v > 0 or top == 0 else 0 for v in md)


def darker(md):
    return tuple(max(1 if v > 1 else 0, v - 1) if v > 0 else 0 for v in md)


def luma(md):
    r, g, b = (DAC[v] for v in md)
    return 0.299 * r + 0.587 * g + 0.114 * b


def shifted(m, dy, dx, fill):
    h, w = m.shape
    out = np.full_like(m, fill)
    ys, yd = (slice(0, h - dy), slice(dy, h)) if dy >= 0 else (slice(-dy, h), slice(0, h + dy))
    xs, xd = (slice(0, w - dx), slice(dx, w)) if dx >= 0 else (slice(-dx, w), slice(0, w + dx))
    out[yd, xd] = m[ys, xs]
    return out


def run_of(m, axis):
    p = np.pad(m, ((2, 2), (0, 0)) if axis == 0 else ((0, 0), (2, 2)))
    def sh(k):
        return p[2 + k:p.shape[0] - 2 + k] if axis == 0 else p[:, 2 + k:p.shape[1] - 2 + k]
    return m & ((sh(-2) & sh(-1)) | (sh(-1) & sh(1)) | (sh(1) & sh(2)))


def opening(m, k):
    er = np.ones_like(m)
    for dy in range(k):
        for dx in range(k):
            er &= shifted(m, -dy, -dx, True)
    di = np.zeros_like(m)
    for dy in range(k):
        for dx in range(k):
            di |= shifted(er, dy, dx, False)
    return di & m


def box(m, k, any_):
    r = k // 2
    out = np.zeros_like(m) if any_ else np.ones_like(m)
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if any_:
                out |= shifted(m, dy, dx, False)
            else:
                out &= shifted(m, dy, dx, False)
    return out


def step(md, t):
    for _ in range(abs(int(t))):
        nxt = lighter(md) if t > 0 else darker(md)
        if max(nxt) == 0 and max(md) > 0:
            break
        md = nxt
    return md


def toward(md, to):
    return tuple(v + int(np.sign(t - v)) * max(1 if abs(t - v) >= 2 or max(abs(a - b) for a, b in zip(md, to)) < 2
                                             else 0, int(round(abs(t - v) * 0.34))) for v, t in zip(md, to))


def biggest(m):
    m = m.copy()
    best = 0
    for y0, x0 in zip(*np.where(m)):
        if not m[y0, x0]:
            continue
        m[y0, x0] = False
        stack, n = [(y0, x0)], 0
        while stack:
            y, x = stack.pop()
            n += 1
            for q in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if 0 <= q[0] < m.shape[0] and 0 <= q[1] < m.shape[1] and m[q]:
                    m[q] = False
                    stack.append(q)
        best = max(best, n)
    return best


def blobs(sms, skip):
    h, w = sms.shape
    lab = np.arange(h * w).reshape(h, w)
    ok = (sms >= 0) & ~np.isin(sms, list(skip))
    lab[~ok] = -1
    core = ok.copy()
    for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        core &= shifted(sms, dy, dx, -1) == sms
    lab[~core] = -1
    sides, grow = [], []
    for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        sides.append((dy, dx, core & shifted(core, dy, dx, False) & (shifted(sms, dy, dx, -1) == sms)))
        grow.append((dy, dx, ok & (shifted(sms, dy, dx, -1) == sms)))
    for _ in range(48):
        new = lab
        for dy, dx, same in sides:
            new = np.where(same, np.maximum(new, shifted(lab, dy, dx, -1)), new)
        if (new == lab).all():
            break
        lab = new
    bad = set()
    for dy, dx, same in sides:
        nb = shifted(lab, dy, dx, -1)
        diff = same & (nb != lab)
        bad.update(np.unique(lab[diff]).tolist())
        bad.update(np.unique(nb[diff]).tolist())
    for _ in range(2):
        new = lab
        for dy, dx, same in grow:
            new = np.where(same & (lab < 0), np.maximum(new, shifted(lab, dy, dx, -1)), new)
        lab = new
    yy, xx = np.mgrid[0:h, 0:w]
    flat = lab.ravel()
    sel = flat >= 0
    n = h * w
    cnt = np.bincount(flat[sel], minlength=n)
    y0 = np.full(n, h); y1 = np.full(n, -1); x0 = np.full(n, w); x1 = np.full(n, -1)
    np.minimum.at(y0, flat[sel], yy.ravel()[sel]); np.maximum.at(y1, flat[sel], yy.ravel()[sel])
    np.minimum.at(x0, flat[sel], xx.ravel()[sel]); np.maximum.at(x1, flat[sel], xx.ravel()[sel])
    bh, bw = y1 - y0 + 1, x1 - x0 + 1
    good = ((cnt >= 12) & (cnt <= 160) & (bh >= 4) & (bh <= 20) & (bw >= 4) & (bw <= 20) &
            (y0 > 0) & (x0 > 0) & (y1 < h - 1) & (x1 < w - 1) & (cnt * 2 >= bh * bw) &
            (cnt * 20 < bh * bw * 19))
    if bad:
        good[list(bad)] = False
    g = np.zeros((h, w), bool)
    g[lab >= 0] = good[lab[lab >= 0]]
    li = np.clip(lab, 0, None)
    ny = np.where(g, (yy - (y0[li] + y1[li]) / 2.0) / np.maximum(1.0, (y1[li] - y0[li]) / 2.0), np.nan)
    nx = np.where(g, (xx - (x0[li] + x1[li]) / 2.0) / np.maximum(1.0, (x1[li] - x0[li]) / 2.0), np.nan)
    return g, nx, ny, np.where(g, lab, -1)


def bricks_texture(sms, out, md, keep, back):
    h, w = sms.shape
    seen = np.zeros((h, w), bool)
    ok = (sms >= 0) & (sms != back)
    for c in set(int(v) for v in np.unique(sms[ok])):
        if c in keep or luma(md[c]) < 60 or luma(md[c]) >= 235:
            continue
        m = sms == c
        for y0, x0 in zip(*np.where(m & ~seen)):
            if seen[y0, x0]:
                continue
            stack, pts = [(y0, x0)], []
            seen[y0, x0] = True
            while stack and len(pts) <= 260:
                y, x = stack.pop()
                pts.append((y, x))
                for yy, xx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                    if 0 <= yy < h and 0 <= xx < w and m[yy, xx] and not seen[yy, xx]:
                        seen[yy, xx] = True
                        stack.append((yy, xx))
            if len(pts) > 240:
                continue
            ys = [p_[0] for p_ in pts]
            xs = [p_[1] for p_ in pts]
            ya, yb, xa, xb = min(ys), max(ys), min(xs), max(xs)
            bw, bh = xb - xa + 1, yb - ya + 1
            if not (6 <= bw <= 24 and 3 <= bh <= 10 and bw > bh) or len(pts) < 0.85 * bw * bh:
                continue
            ring = []
            if yb + 1 < h:
                ring += [int(sms[yb + 1, x]) for x in range(xa, xb + 1)]
            if xb + 1 < w:
                ring += [int(sms[y, xb + 1]) for y in range(ya, yb + 1)]
            if not ring:
                continue
            mort = max(set(ring), key=ring.count)
            if mort < 0 or mort == back or ring.count(mort) < 0.6 * len(ring) or luma(md[mort]) >= luma(md[c]):
                continue
            v = ((xa // 8) % 2) + 2 * ((ya // 4) % 4)
            v = (v + c) % 8
            tone = (0, -1, 0, 1, 0, -1, 0, 0)[v]
            pits = []
            if bw >= 8 and bh >= 4:
                spots = ((0.25, 0.5), (0.7, 0.3), (0.45, 0.7), (0.15, 0.3), (0.6, 0.6), (0.8, 0.5), (0.35, 0.4),
                         (0.55, 0.5))
                for k in ((v,), (v, (v + 3) % 8), (), (v,), ((v + 5) % 8,), (v, (v + 1) % 8), (), (v,))[v]:
                    fx_, fy_ = spots[k]
                    px_ = xa + 2 + int(fx_ * (bw - 5))
                    py_ = ya + 2 + int(fy_ * max(0, bh - 4))
                    pits += [(py_, px_), (py_, px_ + 1)]
            chip = []
            if bw >= 8 and bh >= 4 and v % 2 == 0:
                cx = xa + 2 + int((0.2, 0.55, 0.75, 0.35)[v // 2] * (bw - 5))
                chip = [(ya + 1, cx), (ya + 1, cx + 1)]
            base = np.array(out[ya:yb + 1, xa:xb + 1, :3])
            for y, x in pts:
                if tone:
                    cur = tuple(int(np.abs(DAC - v).argmin()) for v in out[y, x, :3])
                    out[y, x, :3] = rgb(step(cur, tone))
            for (y, x), t in [(q, -1) for q in pits] + [(q, 1) for q in chip]:
                if ya < y < yb and xa < x < xb and m[y, x]:
                    cur = tuple(int(np.abs(DAC - v).argmin()) for v in out[y, x, :3])
                    out[y, x, :3] = rgb(step(cur, t))
            del base


CAVE_ROCK = {-2: (3, 1, 0), -1: (4, 1, 0), 0: (5, 2, 0), 1: (6, 3, 0), 2: (7, 4, 1)}


def cave_floor(sms, out, back):
    if os.environ.get("AK_CAVE_FLOOR_OLD"):
        return
    hole_c, rock_c = SMS_RGB[(85, 0, 0)], SMS_RGB[(170, 85, 0)]
    if back != hole_c:
        return
    h, w = sms.shape
    def is_rock(ty, tx):
        if ty * 8 + 8 > h or tx * 8 + 8 > w:
            return False
        t = sms[ty * 8:ty * 8 + 8, tx * 8:tx * 8 + 8]
        return bool((t == rock_c).any() and (t == hole_c).any() and np.isin(t, (rock_c, hole_c)).all())
    for ty in range(0, h // 8, 2):
        for tx in range(w // 8):
            if not is_rock(ty, tx):
                continue
            rows = 16 if is_rock(ty + 1, tx) else 8
            hole = sms[ty * 8:ty * 8 + rows, tx * 8:tx * 8 + 8] == hole_c
            dash = hole & ((shifted(hole, 0, 1, False) | shifted(hole, 0, -1, False)))
            for by in range(rows):
                for x in range(8):
                    if hole[by, x]:
                        continue
                    t = 0
                    if by > 0 and dash[by - 1, x]:
                        t += 1
                    if by + 1 < rows and dash[by + 1, x]:
                        t -= 1
                    if by == 0:
                        t += 2
                    if by >= rows - 4:
                        t -= 1
                    if by == rows - 1:
                        t -= 1
                    out[ty * 8 + by, tx * 8 + x, :3] = rgb(CAVE_ROCK[max(-2, min(2, t))])


def enhance(path, bg):
    im = np.array(Image.open(path).convert("RGBA"))
    h, w = im.shape[:2]
    sms = np.full((h, w), -1, int)
    for (r, g, b), c in SMS_RGB.items():
        sms[(im[:, :, 0] == r) & (im[:, :, 1] == g) & (im[:, :, 2] == b) & (im[:, :, 3] >= 128)] = c
    out = im.copy()
    present = [c for c in np.unique(sms) if c >= 0]
    if not present:
        return Image.fromarray(out)
    md = {c: md_of_sms(c) for c in present}
    shined = np.zeros((h, w), bool)
    if bg:
        vals, counts = np.unique(sms[sms >= 0], return_counts=True)
        skip = {int(vals[np.argmax(counts)])} | {c for c in present if luma(md[c]) >= 200 or luma(md[c]) < 60}
        thin = {c: (sms == c) & ~opening(sms == c, 2) for c in present}
        trial = sms.copy()
        cand = np.zeros((h, w), bool)
        nbs = [shifted(sms, dy, dx, -1) for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1))]
        for s_ in present:
            if luma(md[s_]) < 200 or not thin[s_].any():
                continue
            for c in present:
                if c in skip or c == s_:
                    continue
                k = thin[s_] & np.logical_and.reduce([(n == c) | (n == s_) for n in nbs]) & \
                    np.logical_or.reduce([n == c for n in nbs])
                if k.sum() >= 4:
                    trial[k] = c
                    cand |= k
        if cand.any():
            good = blobs(trial, skip)[0]
            near = np.zeros((h, w), int)
            for dy in range(-2, 3):
                for dx in range(-2, 3):
                    near += shifted(cand, dy, dx, False)
            shined = cand & good & (near >= 3)
            sms[shined] = trial[shined]
        present = [c for c in np.unique(sms) if c >= 0]
    pad = np.pad(sms, 1, mode="edge")
    n_up, n_dn, n_lf, n_rt = pad[:-2, 1:-1], pad[2:, 1:-1], pad[1:-1, :-2], pad[1:-1, 2:]
    d1, d2, d3, d4 = pad[:-2, :-2], pad[:-2, 2:], pad[2:, :-2], pad[2:, 2:]
    chk = ((n_up == n_dn) & (n_up == n_lf) & (n_up == n_rt) & (n_up != sms) & (sms >= 0) & (n_up >= 0) &
           (d1 == sms) & (d2 == sms) & (d3 == sms) & (d4 == sms))
    blend = {}
    region = np.zeros_like(chk)
    speck = {}
    cp = np.pad(chk, 1)
    lone = chk & ~(cp[:-2, :-2] | cp[:-2, 2:] | cp[2:, :-2] | cp[2:, 2:])
    for y, x in zip(*np.where(chk)):
        a, b = int(sms[y, x]), int(n_up[y, x])
        if lone[y, x]:
            speck[(y, x)] = b
            continue
        for yy, xx in ((y, x), (y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
            if 0 <= yy < h and 0 <= xx < w and int(sms[yy, xx]) in (a, b):
                blend[(yy, xx)] = (a, b)
                region[yy, xx] = True
    keep = set()
    if bg:
        vals, counts = np.unique(sms[sms >= 0], return_counts=True)
        keep.add(int(vals[np.argmax(counts)]))
    darkest = min(present, key=lambda c: luma(md[c]))
    if luma(md[darkest]) < 60:
        keep.add(darkest)

    pad = np.pad(sms, 1, mode="edge")
    up, down = pad[:-2, 1:-1].copy(), pad[2:, 1:-1].copy()
    left, right = pad[1:-1, :-2].copy(), pad[1:-1, 2:].copy()
    if bg:
        inside = np.zeros((h, w, 64), bool)
        for ty in range(0, h, 8):
            for tx in range(0, w, 8):
                t = sms[ty:ty + 8, tx:tx + 8]
                cs = np.unique(t[t >= 0])
                inside[ty:ty + 8, tx:tx + 8, cs] = True
        yy, xx = np.mgrid[0:h, 0:w]
        def own(nb):
            return inside[yy, xx, np.clip(nb, 0, 63)] & (nb >= 0)
        field = np.zeros((h, w), bool)
        for ty in range(0, h, 8):
            for tx in range(0, w, 8):
                t = sms[ty:ty + 8, tx:tx + 8]
                v_, n_ = np.unique(t[t >= 0], return_counts=True)
                if len(v_) and n_.max() * 2 >= t.size:
                    c_ = int(v_[np.argmax(n_)])
                    g_ = md_of_sms(c_)
                    if g_[1] > g_[0] and g_[1] > g_[2]:
                        field[ty:ty + 8, tx:tx + 8] = t == c_
        for nb, edge in ((up, yy % 8 == 0), (down, yy % 8 == 7), (left, xx % 8 == 0), (right, xx % 8 == 7)):
            cut = edge & (~own(nb) | field) & (sms >= 0)
            nb[cut] = sms[cut]
    lum = np.full((h, w), -1.0)
    for c in present:
        lum[sms == c] = luma(md[c])
    lpad = np.pad(lum, 1, mode="edge")
    lup, lleft = lpad[:-2, 1:-1], lpad[1:-1, :-2]
    lit = ((up != sms) & (lup < lum)) | ((left != sms) & (lleft < lum))
    shade = ((down != sms) | (right != sms)) & ~lit
    if luma(md[darkest]) < 60:
        bev_lit = (up == darkest) | (left == darkest)
        bev_sh = ((down == darkest) | (right == darkest)) & ~bev_lit
    else:
        bev_lit = bev_sh = np.zeros_like(lit)
    yy, xx = np.mgrid[0:h, 0:w]
    back = -1
    blob = np.zeros((h, w), bool)
    texture = np.zeros((h, w), bool)
    tone_add = np.zeros((h, w), int)
    calm = {}
    if bg:
        vals, counts = np.unique(sms[sms >= 0], return_counts=True)
        back = int(vals[np.argmax(counts)])
        whites = {c for c in present if luma(md[c]) >= 230}
        golds = {SMS_RGB[(255, 255, 0)], SMS_RGB[(255, 170, 0)]}
        blob, bnx, bny, blab = blobs(sms, keep | whites | golds |
                                     {c for c in present if luma(md[c]) >= 200 or luma(md[c]) < 60})
        spot = np.zeros((h, w), bool)
        if shined.any():
            ids = np.unique(blab[shined & (blab >= 0)])
            spot = np.isin(blab, ids) & (blab >= 0)
        zmask = region.copy()
        op3 = {c: opening(sms == c, 3) for c in present}
        thin2 = {c: (sms == c) & ~opening(sms == c, 2) for c in present}
        op5 = {c: opening(sms == c, 5) for c in present}
        for ty in range(0, h, 8):
            for tx in range(0, w, 8):
                t = sms[ty:ty + 8, tx:tx + 8]
                solid = (t >= 0) & (t != back)
                n = int(solid.sum())
                tl = (slice(ty, ty + 8), slice(tx, tx + 8))
                if n < 48 or (blob[tl] | zmask[tl]).sum() > 0.3 * n:
                    continue
                if np.isin(t, list(keep - {back})).sum() > 4:
                    continue
                solid &= ~np.isin(t, list(keep))
                cs, cn = np.unique(t[solid], return_counts=True)
                if len(cs) < 2 or np.sort(cn)[-2] < 0.08 * n:
                    continue
                main = int(cs[np.argmax(cn)])
                if not all(md[int(c)][1] >= md[int(c)][0] and md[int(c)][1] > md[int(c)][2] for c in cs):
                    continue
                strokes = solid & (t != main)
                if sum((thin2[int(c)][tl] & (t == c)).sum() for c in cs if c != main) < 0.8 * strokes.sum():
                    continue
                if max(biggest(t == c) for c in cs if c != main) > 8:
                    continue
                solid = (t >= 0) & (t != back)
                if op5[main][tl].sum() > 0.1 * n or sum(op3[int(c)][tl].sum() for c in cs if c != main) > 0.1 * n:
                    continue
                other = solid & (t != main)
                if cn.max() > 0.85 * n or (other.all(axis=0) | False).any() or other.all(axis=1).any():
                    continue
                lines = False
                for c in cs:
                    k = t == c
                    if c != main and (k.all(axis=0).any() or k.all(axis=1).any()):
                        lines = True
                if lines:
                    continue
                texture[ty:ty + 8, tx:tx + 8] = solid
                second = int(cs[np.argsort(cn, kind="stable")[-2]])
                hi = main if luma(md[main]) >= luma(md[second]) else second
                for c in cs:
                    c = int(c)
                    if c == hi or c in whites or c in keep:
                        continue
                    calm[(ty // 8, tx // 8, c)] = toward(md[c], md[hi])
        green = np.zeros(64, bool)
        for c in present:
            r_, g_, b_ = md[c]
            green[c] = g_ > r_ and g_ > b_ and c != back and c not in keep
        isg = green[np.clip(sms, 0, 63)] & (sms >= 0)
        lipok = isg
        sky = sms == back
        d1 = shifted(sky, 1, 0, False) & (yy % 8 >= 1)
        d2 = shifted(sky, 2, 0, False) & (yy % 8 >= 2) & shifted(lipok, 1, 0, False)
        d3 = shifted(sky, 3, 0, False) & (yy % 8 >= 3) & shifted(lipok, 1, 0, False) & shifted(lipok, 2, 0, False)
        tone_add[lipok & d1] = 2
        tone_add[lipok & ~d1 & (d2 | d3)] = 1
        earth = (sms >= 0) & ~isg & ~sky & ~texture & ~np.isin(sms, list(whites | golds | keep))
        u1 = shifted(isg, 1, 0, False) & (yy % 8 >= 1)
        u2 = shifted(isg, 2, 0, False) & (yy % 8 >= 2) & (shifted(sms, 1, 0, -1) == sms)
        cast = earth & (u1 | u2)
        tone_add[cast] = -1
    for c in present:
        m = sms == c
        base = rgb(md[c])
        out[m, 0], out[m, 1], out[m, 2] = base
        if bg and texture[m].any() and luma(md[c]) < 230:
            for y, x in zip(*np.where(m & texture)):
                col = calm.get((y // 8, x // 8, c), md[c])
                out[y, x, :3] = rgb(step(col, tone_add[y, x]))
        if c in keep:
            continue
        if luma(md[c]) >= 230:
            if min(md[c]) < 7:
                continue
            pd = np.pad(m, 1)
            u_, d_, l_, r_ = pd[:-2, 1:-1], pd[2:, 1:-1], pd[1:-1, :-2], pd[1:-1, 2:]
            ul, ur, dl, dr = pd[:-2, :-2], pd[:-2, 2:], pd[2:, :-2], pd[2:, 2:]
            wb = m & ((r_ & d_ & dr) | (l_ & d_ & dl) | (r_ & u_ & ur) | (l_ & u_ & ul))
            edge = wb & (~d_ | ~r_) & opening(m, 3)
            g = rgb(tuple(max(v - 1, 0) for v in md[c]))
            out[edge, 0], out[edge, 1], out[edge, 2] = g
            continue
        body = opening(m, 3)
        bl, bs = m & bev_lit, m & bev_sh
        tone = np.zeros((h, w), int)
        for mask, t in (((body & lit) | bl, 1), (((body & shade) | bs) & ~bl, -1)):
            mask = mask & (run_of(mask, 1) | run_of(mask, 0))
            tone[mask] = t
        if bg:
            big = opening(m, 5) if luma(md[c]) >= 60 else np.zeros_like(m)
            low = big & (tone == -1) & (down != sms)
            low = low & run_of(low, 1)
            above = m & shifted(low, -1, 0, False) & (tone == 0)
            tone[low] = -2
            tone[above & run_of(above, 1)] = -1
            bc = m & blob
            if bc.any():
                lgt = -(0.55 * bnx + 0.85 * bny)
                band = np.zeros((h, w), int)
                band[bc & (lgt >= 0.62)] = 1
                band[bc & (lgt <= -0.5)] = -1
                band[bc & (lgt <= -1.05)] = -2
                sd = (bnx + 0.17) ** 2 + (bny + 0.17) ** 2
                band[bc & spot & (sd <= 0.3)] = 1
                band[bc & spot & (sd <= 0.08)] = 2
                for t in (1, -2, -1):
                    k = bc & ((band <= t) if t < 0 else (band >= t))
                    k = k & (run_of(k, 1) | run_of(k, 0) | (band == 2))
                    if t == -2:
                        band[bc & (band == -2) & ~k] = -1
                    elif t == -1:
                        band[bc & (band == -1) & ~k] = 0
                    else:
                        band[bc & (band == 1) & ~k] = 0
                tone[bc] = np.where(band[bc] < 0, np.minimum(tone[bc], band[bc]),
                                    np.where(tone[bc] < 0, tone[bc], np.maximum(tone[bc], band[bc])))
            tone[m & ~texture] += tone_add[m & ~texture]
            tone[m & texture] = 0
            tone = np.clip(tone, -2, 2)
        for t in (-3, -2, -1, 1, 2, 3):
            k = m & (tone == t) & ~texture
            if k.any():
                out[k, 0], out[k, 1], out[k, 2] = rgb(step(md[c], t))
    if bg:
        bricks_texture(sms, out, md, keep, back)
        nbs = [shifted(sms, dy, dx, -1) for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1))]
        lone_dot = (sms >= 0) & (sms != back) & ~texture & np.logical_and.reduce([n != sms for n in nbs])
        for y, x in zip(*np.where(lone_dot)):
            c = int(sms[y, x])
            around = [int(n[y, x]) for n in nbs]
            b_ = max(set(around), key=around.count)
            if b_ < 0 or b_ == back or around.count(b_) < 3 or luma(md[c]) >= 230 or c in keep or (y, x) in blend or (y, x) in speck:
                continue
            out[y, x, :3] = rgb(toward(md[c], md[b_]))
    if luma(md[darkest]) < 60:
        dk = sms == darkest
        rim = {}
        for dy, dx, t in ((1, 0, 0.5), (0, 1, 0.5), (-1, 0, 0.3), (0, -1, 0.3)):
            nb = pad[1 + dy:h + 1 + dy, 1 + dx:w + 1 + dx]
            op = pad[1 - dy:h + 1 - dy, 1 - dx:w + 1 - dx]
            s1 = pad[1 + dx:h + 1 + dx, 1 + dy:w + 1 + dy]
            s2 = pad[1 - dx:h + 1 - dx, 1 - dy:w + 1 - dy]
            p2 = np.pad(sms, 2, mode="edge")
            beyond = p2[2 - 2 * dy:h + 2 - 2 * dy, 2 - 2 * dx:w + 2 - 2 * dx]
            hit = (dk & (op == darkest) & (nb != darkest) & (nb >= 0) & (s1 == darkest) & (s2 == darkest) &
                   ((beyond == darkest) | np.isin(beyond, list(keep)) | (beyond < 0)))
            for c in np.unique(nb[hit]):
                if int(c) in keep:
                    continue
                m = hit & (nb == c)
                col = rgb(tuple(int(round(a + (b - a) * t)) for a, b in zip(md[darkest], md[int(c)])))
                for y, x in zip(*np.where(m)):
                    if (y, x) not in rim or t > rim[(y, x)][0]:
                        rim[(y, x)] = (t, col)
        for (y, x), (_, col) in rim.items():
            out[y, x, 0], out[y, x, 1], out[y, x, 2] = col
    yel, ora, wht = SMS_RGB.get((255, 255, 0)), SMS_RGB.get((255, 170, 0)), SMS_RGB.get((255, 255, 255))
    blk = SMS_RGB.get((0, 0, 0), -2)
    if yel is not None and ora is not None and wht is not None:
        iw = sms == wht
        near = [np.zeros((h, w), bool) for _ in range(4)]
        for k in range(1, 13):
            for i, (dy, dx) in enumerate(((-k, 0), (k, 0), (0, -k), (0, k))):
                near[i] |= shifted(iw, -dy, -dx, False)
        face = (sms == yel) & (near[0] | (shifted(sms, 1, 0, -1) == yel)) & near[1] & near[2] & near[3]
        out[face, 0], out[face, 1], out[face, 2] = rgb(md_of_sms(yel))
        p3 = np.pad(sms, 3, mode="edge")
        def at(dy, dx):
            return p3[3 + dy:h + 3 + dy, 3 + dx:w + 3 + dx]
        for c, dirs, col in ((yel, ((-1, 0), (0, -1)), rgb((7, 7, 4))), (ora, ((1, 0), (0, 1)), rgb((6, 4, 0)))):
            for dy, dx in dirs:
                band = ((sms == c) & (at(dy, dx) != c) & (at(dy, dx) != blk) & (at(-dy, -dx) == c) &
                        (at(-2 * dy, -2 * dx) == wht))
                out[band, 0], out[band, 1], out[band, 2] = col
    if bg and keep:
        back = min(keep, key=lambda c: -int((sms == c).sum()))
        gold = {SMS_RGB[(255, 255, 0)], SMS_RGB[(255, 170, 0)]}
        isb = sms == back
        pb = np.pad(isb, 1, constant_values=False)
        for dy, dx in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
            v = pb[1 + dy:1 + dy + h, 1:1 + w]
            hh = pb[1:1 + h, 1 + dx:1 + dx + w]
            d = pb[1 + dy:1 + dy + h, 1 + dx:1 + dx + w]
            isgold = np.isin(sms, list(gold | {SMS_RGB[(255, 255, 255)]}))
            corner = (np.isin(sms, list(gold)) & v & hh & d & shifted(isgold, 5 * dy, 0, False) &
                      shifted(isgold, 0, 5 * dx, False))
            out[corner, 3] = 1
    for (y, x), b in speck.items():
        out[y, x, :3] = out[y - 1, x, :3] if y > 0 else rgb(md_of_sms(b))
    seen = set()
    for start in list(blend):
        if start in seen:
            continue
        pair = blend[start]
        comp, stack = [], [start]
        seen.add(start)
        while stack:
            y, x = stack.pop()
            comp.append((y, x))
            for q in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if q not in seen and q in blend and blend[q] in (pair, pair[::-1]):
                    seen.add(q)
                    stack.append(q)
        a, b = pair
        ys = [y for y, _ in comp]
        y0, y1 = min(ys), max(ys)
        tops = [int(sms[y - 1, x]) for y, x in comp if y > 0 and (y - 1, x) not in blend]
        na, nb = tops.count(a), tops.count(b)
        first = a if na > nb else b if nb > na else (a if luma(md_of_sms(a)) >= luma(md_of_sms(b)) else b)
        other = b if first == a else a
        l1, l2 = md_of_sms(first), md_of_sms(other)
        for y, x in comp:
            t = 0.5 if y1 - y0 < 3 else 0.3 + 0.45 * (y - y0) / (y1 - y0)
            out[y, x, :3] = rgb(tuple(int(round(p + (q - p) * t)) for p, q in zip(l1, l2)))
    wc, bc = SMS_RGB.get((255, 255, 255)), SMS_RGB.get((0, 0, 0))
    if wc is not None:
        wm = sms == wc
        thin = wm & ~opening(wm, 4)
        other = (sms != wc) & (sms != bc) & (sms >= 0)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                thin &= ~shifted(other, dy, dx, False)
        if thin.any():
            out[thin, 0], out[thin, 1], out[thin, 2] = rgb(md_of_sms(wc))
            near = np.zeros_like(thin)
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    near |= shifted(thin, dy, dx, False)
            blk = near & (sms == bc)
            out[blk, 0], out[blk, 1], out[blk, 2] = rgb(md_of_sms(bc))
    fc, cc, kc = SMS_RGB.get((0, 170, 0)), SMS_RGB.get((255, 255, 170)), SMS_RGB.get((0, 0, 0))
    vals, counts = np.unique(sms[sms >= 0], return_counts=True)
    if bg and len(vals) and int(vals[np.argmax(counts)]) == kc and (sms == cc).sum() >= 500 and (sms == fc).sum() >= 500:
        m = sms == fc
        out[m, 0], out[m, 1], out[m, 2] = rgb(md_of_sms(fc))
    if bg:
        cave_floor(sms, out, int(vals[np.argmax(counts)]))
    return Image.fromarray(out)


def warm(md):
    r, g, b = md
    if max(md) < 7:
        return (min(7, r + 1) if r or not (g or b) else 0, min(7, g + 1) if g or not (r or b) else 0, b)
    return (r, min(7, g + 1), min(7, b + 1)) if (r, g) == (7, 7) else (min(7, r + 1), min(7, g + 1), b)


def cool(md):
    r, g, b = md
    return (max(0, r - 1), max(0, g - 1), max(0, b - 1) if b > max(r, g) else b) if max(md) > 1 else md


def enhance_sprite(path):
    im = np.array(Image.open(path).convert("RGBA"))
    h, w = im.shape[:2]
    sms = np.full((h, w), -1, int)
    for (r, g, b), c in SMS_RGB.items():
        sms[(im[:, :, 0] == r) & (im[:, :, 1] == g) & (im[:, :, 2] == b) & (im[:, :, 3] >= 128)] = c
    out = im.copy()
    present = [c for c in np.unique(sms) if c >= 0]
    if not present:
        return Image.fromarray(out)
    md = {c: md_of_sms(c) for c in present}
    darkest = min(present, key=lambda c: luma(md[c]))
    outline = darkest if luma(md[darkest]) < 60 else -2
    pad = np.pad(sms, 1, constant_values=-1)
    nb = {(dy, dx): pad[1 + dy:1 + dy + h, 1 + dx:1 + dx + w] for dy in (-1, 0, 1) for dx in (-1, 0, 1)}
    for c in present:
        m = sms == c
        out[m, 0], out[m, 1], out[m, 2] = rgb(md[c])
    for c in present:
        if c == outline:
            continue
        m = sms == c
        body = opening(m, 2)
        if luma(md[c]) >= 200:
            continue
        lit = body & (nb[(-1, 0)] != c)
        shade = body & (nb[(1, 0)] != c) & ~lit
        out[lit, 0], out[lit, 1], out[lit, 2] = rgb(warm(md[c]))
        out[shade, 0], out[shade, 1], out[shade, 2] = rgb(cool(md[c]))
    if outline >= 0:
        ys, xs = np.where(sms == outline)
        for y, x in zip(ys, xs):
            outer = any(nb[k][y, x] == -1 for k in ((-1, 0), (1, 0), (0, -1), (0, 1)))
            faces_bg = nb[(1, 0)][y, x] == -1 or nb[(0, 1)][y, x] == -1
            if not outer or faces_bg:
                continue
            near = [nb[k][y, x] for k in ((-1, 0), (1, 0), (0, -1), (0, 1)) if nb[k][y, x] not in (-1, outline)]
            if not near:
                continue
            c = max(set(near), key=near.count)
            r, g, b = md[c]
            dark = (r // 3, g // 3, b // 3)
            if max(dark) == 0:
                continue
            out[y, x, :3] = rgb(dark)
    return Image.fromarray(out)


def one(job):
    src, dst = job
    (enhance(src, True) if src.endswith("_bg.png") else enhance_sprite(src)).save(dst)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--palette-out")
    ap.add_argument("dirs", nargs="+")
    a = ap.parse_args()
    *dumps, out_dir = a.dirs
    if a.palette_out:
        with open(a.palette_out, "w") as f:
            f.write("# the Master System's 64 colours as the Mega Drive's (tools/pack/enhance16.py)\n")
            for c in range(64):
                r, g, b = rgb(md_of_sms(c))
                f.write("%02x %02x%02x%02x\n" % (c, r, g, b))
    pairs, jobs = [], []
    for d in dumps:
        od = os.path.join(out_dir, os.path.basename(os.path.normpath(d)))
        os.makedirs(od, exist_ok=True)
        for name in sorted(os.listdir(d)):
            if not (name.endswith("_bg.png") or name.endswith("_spr.png")):
                continue
            src, dst = os.path.join(d, name), os.path.join(od, name)
            jobs.append((src, dst))
            pairs.append("%s:%s" % (src, dst))
    with multiprocessing.Pool() as pool:
        pool.map(one, jobs, chunksize=16)
    print("\n".join(pairs))
    print("%d pictures" % len(pairs), file=sys.stderr)


if __name__ == "__main__":
    main()
