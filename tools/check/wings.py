#!/usr/bin/env python3

import argparse
import collections
import multiprocessing
import signal
import os
import subprocess
import sys
import time

import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKRUN = os.environ.get("AKRUN") or os.path.join(ROOT, "build", "bin", "akrun")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")
W, H, WING = 384, 192, 64
if os.environ.get("AK_WINGS_W"):
    W = int(os.environ["AK_WINGS_W"]) // 16 * 16
    WING = (W - 256) // 2
CW, CH = 8192, 4096
LAG = 400
PLAY = (10, 9, 7, 4, 5, 8)


def wrap8(d):
    return ((d + 128) & 255) - 128


def wrap224(d):
    return d - 224 if d > 112 else d + 224 if d < -112 else d


def spans_of(frames):
    spans, start, prev = [], None, None
    for f in frames:
        if start is None:
            start = prev = f
        elif f != prev + 1:
            spans.append((start, prev))
            start = prev = f
        else:
            prev = f
    if start is not None:
        spans.append((start, prev))
    return spans


def stack(rows, path, scale=2):
    w = max(r.shape[1] for r in rows)
    h = sum(r.shape[0] for r in rows) + 4 * (len(rows) - 1)
    im = Image.new("RGB", (w, h))
    y = 0
    for r in rows:
        im.paste(Image.fromarray(r.astype(np.uint8)), (0, y))
        y += r.shape[0] + 4
    im.resize((w * scale, h * scale), Image.NEAREST).save(path)


class Scene:
    def __init__(self):
        self.first = np.zeros((CH, CW, 3), np.uint8)
        self.last = np.zeros((CH, CW, 3), np.uint8)
        self.seen = np.zeros((CH, CW), np.int32)
        self.n = 1
        self.x = self.y = 0

    def reset(self):
        self.n += 1
        self.x, self.y = CW // 2, CH // 2

    def _idx(self, x0, x1, y0=0, y1=H):
        ys = (self.y + np.arange(y0, y1)) % CH
        xs = (self.x + np.arange(x0, x1)) % CW
        return np.ix_(ys, xs)

    def lay(self, mid):
        ix = self._idx(8, 248)
        new = self.seen[ix] != self.n
        part = mid[:, 8:248]
        f = self.first[ix]
        f[new] = part[new]
        self.first[ix] = f
        self.last[ix] = part
        self.seen[ix] = self.n

    def at(self, cam, x0, x1):
        ys = (cam[1] + np.arange(0, H)) % CH
        xs = (cam[0] + np.arange(x0, x1)) % CW
        ix = np.ix_(ys, xs)
        return self.first[ix], self.last[ix], self.seen[ix] == self.n


def worker(job):
    k, base, frames, rows, out, art = job
    tmp = os.environ.get("AK_WINGS_TMP")
    pics = os.path.join(tmp, os.path.abspath(out).strip("/").replace("/", "_") + "_frames%d" % k) if tmp else os.path.join(out, "frames%d" % k)
    os.makedirs(pics, exist_ok=True)
    wanted = set(frames)
    shot = ",".join("%d-%d" % s for s in spans_of(frames))
    cmd = base + ["--frames", str(frames[-1] + 2), "--gl", "--aspect", str(W / 192), "--size", "%dx%d" % (W, H), "--fx", "off",
                  "--shot", shot, "--out", pics]
    if art:
        cmd += ["--art", art]
    def with_me():
        try:
            import ctypes
            ctypes.CDLL("libc.so.6").prctl(1, signal.SIGKILL)
        except Exception:
            pass
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, preexec_fn=with_me)

    def sig(n):
        try:
            os.kill(proc.pid, n)
        except ProcessLookupError:
            pass
    gl = lambda f: os.path.join(pics, "gl_%05d.png" % f)
    sh = lambda f: os.path.join(pics, "shot_%05d.png" % f)

    def read(path):
        for _ in range(50):
            try:
                return np.asarray(Image.open(path).convert("RGB"), dtype=np.uint8)
            except Exception:
                time.sleep(0.1)
        return None

    found = []
    best = {}
    open_ev = {}

    def note(kind, f, score, text, picture):
        ev = open_ev.get(kind)
        if ev is None or f > ev[1] + 3:
            ev = (f, f)
        open_ev[kind] = (ev[0], f)
        found.append((kind, ev[0], f, score, text))
        if score > best.get((kind, ev[0]), (-1, 0))[0]:
            old = best.get((kind, ev[0]))
            if old:
                try:
                    os.remove(os.path.join(out, "%s_%06d.png" % (kind, old[1])))
                except OSError:
                    pass
            best[(kind, ev[0])] = (score, f)
            picture(os.path.join(out, "%s_%06d.png" % (kind, f)))

    scene = Scene() if not art else None
    wait = collections.deque()
    last8 = collections.deque(maxlen=8)
    flat_hist = collections.deque(maxlen=3)
    prev2 = None
    prev = None
    prev_f = -10
    screen_off_prev = False

    def truth_check(item):
        f, pic, cam, n = item
        if n != scene.n:
            return
        cells_bad = 0
        cells_known = 0
        masks = {}
        for side, (x0, x1) in (("left", (-WING, 0)), ("right", (256, 256 + WING))):
            first, last, known = scene.at(cam, x0, x1)
            wing = pic[:, x0 + WING:x1 + WING]
            bad = known & (np.abs(wing.astype(np.int16) - first).max(axis=2) > 24) & \
                (np.abs(wing.astype(np.int16) - last).max(axis=2) > 24)
            kb = known.reshape(H // 8, 8, WING // 8, 8).mean(axis=(1, 3)) > 0.9
            bb = bad.reshape(H // 8, 8, WING // 8, 8).mean(axis=(1, 3)) > 0.4
            cells_known += kb.sum()
            cells_bad += (bb & kb).sum()
            masks[side] = (bad, first, known)
        if cells_bad >= 10:
            def picture(path, pic=pic, masks=masks):
                want = pic.copy()
                red = pic.copy()
                for side, x0 in (("left", 0), ("right", W - WING)):
                    bad, first, known = masks[side]
                    w = want[:, x0:x0 + WING]
                    w[known] = first[known]
                    w[~known] = (w[~known] // 3)
                    r = red[:, x0:x0 + WING]
                    r[bad] = (255, 0, 0)
                stack([pic, want, red], path)
            note("truth", f, int(cells_bad), "%d squares of the wings unlike what the game shows there (of %d known)" %
                 (cells_bad, cells_known), picture)

    order = sorted(wanted)
    stopped = False
    for i, f in enumerate(order):
        nxt = order[i + 1] if i + 1 < len(order) else None
        while not ((nxt is not None and os.path.exists(gl(nxt))) or proc.poll() is not None):
            if stopped:
                sig(signal.SIGCONT)
                stopped = False
            time.sleep(0.05)
        if i % 64 == 0 and proc.poll() is None:
            waiting = len(os.listdir(pics))
            if waiting > 400 and not stopped:
                sig(signal.SIGSTOP)
                stopped = True
            elif waiting < 100 and stopped:
                sig(signal.SIGCONT)
                stopped = False
        if not os.path.exists(gl(f)):
            prev = None
            continue
        cur = read(gl(f))
        own = read(sh(f)) if (not art and os.path.exists(sh(f))) else None
        for p in (gl(f), sh(f)):
            try:
                os.remove(p)
            except OSError:
                pass
        if cur is None or cur.shape != (H, W, 3):
            prev = None
            continue
        st, hs, vs = rows[f]
        dx = dy = 0
        jump = True
        if f - 1 in rows:
            dx = -wrap8(hs - rows[f - 1][1])
            dy = wrap224(vs - rows[f - 1][2])
            jump = abs(dx) > 8 or abs(dy) > 8
        c16 = cur.astype(np.int16)
        q = cur[::2, ::2].reshape(-1, 3)
        _, qn = np.unique(q, axis=0, return_counts=True)
        flat_hist.append((f, qn.max() / len(q), cur))
        if len(flat_hist) == 3 and flat_hist[0][0] + 2 == flat_hist[2][0]:
            (f0, a0, _), (f1, a1, p1), (f2, a2, _) = flat_hist
            if a1 > max(a0, a2) + 0.25:
                def picture(path, a1=p1):
                    stack([a1], path)
                note("flat", f1, a1 - max(a0, a2), "one frame %.0f%% one colour (the frames either side %.0f%%, %.0f%%), state %d" %
                     (a1 * 100, a0 * 100, a2 * 100, rows[f1][0] if f1 in rows else -1), picture)
        last8.append(cur)
        mid = cur[:, WING:W - WING]

        fg = 0.0
        if prev is not None and prev_f == f - 1 and not jump:
            x0, x1 = max(0, dx), W + min(0, dx)
            y0, y1 = max(0, dy), H + min(0, dy)
            a = prev[y0:y1, x0:x1].astype(np.int16)
            b = c16[y0 - dy:y1 - dy, x0 - dx:x1 - dx]
            diff = np.abs(a - b).max(axis=2) > 24
            cols = np.arange(x0 - dx, x1 - dx)
            left = (cols < WING - 2) & (cols >= 2)
            right = (cols >= W - WING + 2) & (cols < W - 2)
            game = (cols >= WING + 4) & (cols < W - WING - 4)
            fl, fr, fg = diff[:, left].mean(), diff[:, right].mean(), diff[:, game].mean()
            worst = max(fl, fr)
            n_wing = int(diff[:, left | right].sum())
            col = diff[:, left | right].mean(axis=0).max() if (left | right).any() else 0.0
            if fg < 0.15 and (worst > max(0.04, 3 * fg) or (col > 0.6 and fg < 0.05)) and n_wing > 30:
                def picture(path, a0=prev, a1=cur, diff=diff, o=(y0 - dy, y1 - dy, x0 - dx, x1 - dx)):
                    red = a1.copy()
                    r = red[o[0]:o[1], o[2]:o[3]]
                    r[diff] = (255, 0, 0)
                    stack([a0, a1, red], path)
                note("wing", f, worst, "%s wing %.0f%% changed (the game's screen %.0f%%), scroll %d,%d, state %d" %
                     ("left" if fl >= fr else "right", worst * 100, fg * 100, dx, dy, st), picture)
            if prev2 is not None and prev2[1] == f - 2:
                ex, ey = dx + prev2[2], dy + prev2[3]
                if abs(ex) <= 16 and abs(ey) <= 16:
                    cy0, cy1 = max(0, -dy, -ey), H + min(0, -dy, -ey)
                    cx0, cx1 = max(0, -dx, -ex), W + min(0, -dx, -ex)
                    cc = c16[cy0:cy1, cx0:cx1]
                    p1 = prev[cy0 + dy:cy1 + dy, cx0 + dx:cx1 + dx].astype(np.int16)
                    p2 = prev2[0][cy0 + ey:cy1 + ey, cx0 + ex:cx1 + ex].astype(np.int16)
                    aba = (np.abs(cc - p1).max(axis=2) > 24) & (np.abs(cc - p2).max(axis=2) <= 24)
                    ccols = np.arange(cx0, cx1)
                    wl = aba[:, (ccols >= 2) & (ccols < WING - 2)].sum()
                    wr = aba[:, (ccols >= W - WING + 2) & (ccols < W - 2)].sum()
                    wm = aba[:, (ccols >= WING + 8) & (ccols < W - WING - 8)].sum()
                    n_f = int(max(wl, wr)) if not art else int(max(wl, wr, wm))
                    if n_f >= 60 and (art or max(wl, wr) > 2 * wm * 124 / 480):
                        def picture(path, a1=cur, aba=aba, o=(cy0, cy1, cx0, cx1), last=list(last8)[-4:]):
                            red = a1.copy()
                            r = red[o[0]:o[1], o[2]:o[3]]
                            r[aba] = (255, 0, 0)
                            gap = np.zeros((H, 4, 3), np.uint8)
                            stack([np.concatenate([a1, gap, red], axis=1)] +
                                  [np.concatenate(sum(([x, gap] for x in last[i:i + 2]), []), axis=1) for i in range(0, len(last), 2)], path)
                        note("flicker", f, n_f, "%d pixels there, gone and there again in 3 frames (left wing %d, right %d, the screen %d), state %d" %
                             (n_f, wl, wr, wm, st), picture)

        if st in PLAY:
            for side, wing, edge in (("left", cur[:, 2:WING - 2], mid[:, 8:40]), ("right", cur[:, W - WING + 2:W - 2], mid[:, 216:248])):
                c = wing[0, 0]
                if (wing == c).all():
                    busy = (np.abs(edge.astype(np.int16) - c).max(axis=2) > 24).mean()
                    busy_mid = (np.abs(mid.astype(np.int16) - c).max(axis=2) > 24).mean()
                    rows_busy = (np.abs(edge.astype(np.int16) - c).max(axis=2) > 24).any(axis=1).mean()
                    if busy > 0.3 and busy_mid > 0.3 and rows_busy > 0.6:
                        def picture(path, a1=cur):
                            stack([a1], path)
                        note("empty", f, busy, "%s wing empty, the screen beside it %.0f%% scenery, state %d" %
                             (side, busy * 100, st), picture)
                        break

        if not art:
            off = ((cur % 85) != 0).any(axis=2)
            n_off = int(off.sum())
            if n_off > 8:
                xs = np.where(off.any(axis=0))[0]
                def picture(path, a1=cur, off=off):
                    red = a1.copy()
                    red[off] = (255, 0, 255)
                    stack([a1, red], path)
                note("blend", f, n_off, "%d pixels not the Master System's colours (columns %d-%d), state %d" %
                     (n_off, xs.min(), xs.max(), st), picture)
            if own is not None and own.shape == (H, 256, 3):
                d = np.abs(mid.astype(np.int16) - own).max(axis=2) > 24
                d[:, :8] = False
                d[:, -8:] = False
                if st in (5, 7):
                    d[168:, :] = False
                off_now = d.sum() > 4
                if off_now and screen_off_prev:
                    def picture(path, g=mid, o=own, d=d):
                        red = g.copy()
                        red[d] = (255, 0, 0)
                        stack([np.concatenate([o, np.zeros((H, 4, 3), np.uint8), g, np.zeros((H, 4, 3), np.uint8), red], axis=1)], path)
                    note("screen", f, float(d.mean()), "the screen %.2f%% unlike the game's own picture, state %d" %
                         (d.mean() * 100, st), picture)
                screen_off_prev = off_now
            if jump or st not in PLAY or prev_f != f - 1:
                while wait:
                    truth_check(wait.popleft())
                scene.reset()
            else:
                scene.x += dx
                scene.y += dy
            if st in PLAY and mid.any():
                if st == 10:
                    scene.lay(mid)
                wait.append((f, cur, (scene.x, scene.y), scene.n))
            while wait and wait[0][0] <= f - LAG:
                truth_check(wait.popleft())
        prev2 = (prev, prev_f, dx, dy) if prev is not None and not jump else None
        prev, prev_f = cur, f
    if scene is not None:
        while wait:
            truth_check(wait.popleft())
    if stopped:
        sig(signal.SIGCONT)
    proc.wait()
    try:
        os.rmdir(pics)
    except OSError:
        pass
    return found, {("%s_%06d.png" % (k[0], v[1])): k for k, v in best.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("movie")
    ap.add_argument("out")
    ap.add_argument("--frames", type=int, default=0)
    ap.add_argument("--before", type=int, default=60)
    ap.add_argument("--after", type=int, default=300)
    ap.add_argument("--art")
    ap.add_argument("--args", help="a file of akrun options the movie needs (akplay's OUT/play.args)")
    ap.add_argument("--worst", type=int, default=40, help="pictures kept of each kind")
    ap.add_argument("--every", type=int, default=0, help="and 120 frames of play every N frames")
    ap.add_argument("--all", action="store_true", help="every frame")
    ap.add_argument("--also", default="", help="and these frames: F0-F1,F0-F1 (tools/check/sweep.py: round a dive)")
    ap.add_argument("--from", dest="f0", type=int, default=1)
    ap.add_argument("--to", dest="f1", type=int, default=0)
    ap.add_argument("--jobs", type=int, default=max(1, min(3, (os.cpu_count() or 2) - 1)))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    frames = a.frames or os.path.getsize(a.movie)
    base = [AKRUN, "--rom", ROM] + (["--movie", a.movie] if a.movie != "-" else [])
    if a.args:
        base += open(a.args).read().split()

    trace = os.path.join(a.out, "trace.txt")
    subprocess.run(base + ["--frames", str(frames), "--fast", "--trace", trace], stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL, check=True)
    rows = {}
    for line in open(trace):
        p = line.split()
        h = next(int(x[1:]) for x in p if x.startswith("h"))
        v = next(int(x[1:]) for x in p if x.startswith("v"))
        rows[int(p[0])] = (int(p[1]) & 15, h, v)
    lo, hi = max(1, a.f0), min(frames - 1, a.f1 or frames - 1)
    moments = [f for f in range(lo, hi) if f in rows and f - 1 in rows and rows[f][0] != rows[f - 1][0]]
    wanted = set()
    if a.all:
        wanted.update(range(lo, hi))
    else:
        for m in moments:
            wanted.update(range(max(lo, m - a.before), min(hi, m + a.after) + 1))
        if a.every:
            for f0 in range(lo + a.every, hi - 120, a.every):
                wanted.update(range(f0, f0 + 120))
    for w in filter(None, a.also.split(",")):
        f0, _, f1 = w.partition("-")
        wanted.update(range(max(lo, int(f0)), min(hi, int(f1 or f0)) + 1))
    wanted = sorted(f for f in wanted if f in rows)
    print("%d moments, %d frames to look at" % (len(moments), len(wanted)), file=sys.stderr)
    if not wanted:
        return 0

    n = max(1, min(a.jobs, len(wanted) // 2000 + 1))
    share = (len(wanted) + n - 1) // n
    jobs = [(k, base, wanted[k * share:(k + 1) * share], rows, a.out, a.art) for k in range(n) if wanted[k * share:(k + 1) * share]]
    if len(jobs) == 1:
        results = [worker(jobs[0])]
    else:
        with multiprocessing.Pool(len(jobs)) as pool:
            results = pool.map(worker, jobs)
    notes, pictures = [], {}
    for found, pics in results:
        notes += found
        pictures.update(pics)

    ev = {}
    for kind, first, f, score, text in notes:
        e = ev.setdefault((kind, first), [first, f, score, f, text])
        e[1] = max(e[1], f)
        if score > e[2]:
            e[2], e[3], e[4] = score, f, text
    kinds = ["empty", "truth", "wing", "blend", "flicker", "screen", "flat"]
    by_kind = {k: sorted((e for (kk, _), e in ev.items() if kk == k), key=lambda e: -(e[2] * (1 + min(e[1] - e[0], 60)))) for k in kinds}
    keep = set()
    with open(os.path.join(a.out, "report.txt"), "w") as rep:
        for k in kinds:
            rep.write("%s: %d findings\n" % (k, len(by_kind[k])))
            for i, (first, last, score, f, text) in enumerate(by_kind[k]):
                name = "%s_%06d.png" % (k, f)
                if i < a.worst:
                    keep.add(name)
                rep.write("  frames %d-%d (%d): worst %d: %s%s\n" % (first, last, last - first + 1, f, text,
                                                                  "  [%s]" % name if i < a.worst else ""))
    for name in pictures:
        if name not in keep:
            try:
                os.remove(os.path.join(a.out, name))
            except OSError:
                pass
    total = sum(len(v) for v in by_kind.values())
    print("%d findings (%s); %s" % (total, ", ".join("%s %d" % (k, len(by_kind[k])) for k in kinds),
                                    os.path.join(a.out, "report.txt")), file=sys.stderr)
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
