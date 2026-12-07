#!/usr/bin/env python3

import argparse
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKRUN = os.environ.get("AKRUN") or os.path.join(ROOT, "build", "bin", "akrun")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")


def run(out, log, env_extra, a, extra):
    env = dict(os.environ)
    env["AK_WING_LOG"] = log
    env.update(env_extra)
    cmd = [AKRUN, "--rom", ROM, "--frames", str(a.frames)]
    if a.movie:
        cmd += ["--movie", a.movie]
    if a.args and os.path.exists(a.args):
        cmd += open(a.args).read().split()
    if a.art:
        cmd += ["--art", a.art]
    if a.state:
        cmd += ["--state", a.state]
    cmd += extra
    return subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=open(log + ".err", "w"))


def load(path):
    rows = []
    for ln in open(path):
        p = ln.split()
        if len(p) >= 15:
            rows.append(p)
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--movie", default=os.path.join(ROOT, "build", "route16", "e2", "play.movie"))
    ap.add_argument("--args", default=None)
    ap.add_argument("--frames", type=int, default=257000)
    ap.add_argument("--every", type=int, default=3000)
    ap.add_argument("--back", type=int, default=150)
    ap.add_argument("--art", default=None)
    ap.add_argument("--state", default=None)
    a, extra = ap.parse_known_args()
    extra = [x for x in extra if x != "--"]
    if a.args is None:
        a.args = os.path.join(os.path.dirname(a.movie), "play.args")
    os.makedirs(a.out, exist_ok=True)
    plain, rew = os.path.join(a.out, "plain.log"), os.path.join(a.out, "rewind.log")
    more = (a.frames // max(1, a.every) + 1) * a.back * 3
    p1 = run(a.out, plain, {}, a, extra)
    a2 = argparse.Namespace(**vars(a))
    a2.frames = a.frames + more
    p2 = run(a.out, rew, {"AK_REWIND_EVERY": "%d:%d" % (a.every, a.back)}, a2, extra)
    p1.wait(), p2.wait()
    ref = {}
    for p in load(plain):
        ref.setdefault(p[2], p)
    rows = load(rew)
    names = ["ram", "camera", "locked", "left wing", "middle", "right wing", "motion"]
    cols = [(1,), (3, 4), (5,), (6,), (7,), (8,), (9, 10, 11, 12)]
    compared = same = 0
    bad, moved = [], []
    last = None
    replay = False
    for p in rows:
        fr = int(p[2])
        back = last is not None and fr <= last
        last = fr
        if back:
            replay = True
            continue
        if not replay:
            continue
        r = ref.get(p[2])
        if r is None:
            continue
        compared += 1
        diff = [n for n, c in zip(names, cols) if any(r[i] != p[i] for i in c)]
        if len(r) > 16 and len(p) > 16:
            if r[15] != p[15]:
                diff.append("figures")
            elif not diff and r[16] != p[16]:
                moved.append((int(p[0]), fr))
        if diff:
            bad.append((int(p[0]), fr, diff))
        else:
            same += 1
    with open(os.path.join(a.out, "report.txt"), "w") as f:
        for t, fr, d in bad:
            f.write("tick %d, game frame %d: %s\n" % (t, fr, ", ".join(d)))
        for t, fr in moved:
            f.write("tick %d, game frame %d: the figures' motion only\n" % (t, fr))
        f.write("%d pictures played again after a rewind, %d the same as the straight run's, %d differ\n" % (compared, same, len(bad)))
        if moved:
            f.write("(%d of the same differ in the figures' motion only: from the rewind's own picture)\n" % len(moved))
    for t, fr, d in bad[:20]:
        print("tick %d, game frame %d: %s" % (t, fr, ", ".join(d)))
    print("%d pictures played again after a rewind, %d the same as the straight run's, %d differ" % (compared, same, len(bad)))
    if moved:
        print("(%d of the same differ in the figures' motion only: from the rewind's own picture)" % len(moved))
    return 1 if bad or compared == 0 else 0


if __name__ == "__main__":
    sys.exit(main())
