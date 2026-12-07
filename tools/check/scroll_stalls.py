#!/usr/bin/env python3

import argparse
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

AKRUN = "build/bin/akrun"
ROM = "build/disasm/rev1.sms"


def stages(kind, seeds):
    r = subprocess.run([AKRUN, "--rom", ROM, "--miracle-check", str(seeds)], env={"AK_LIST_KIND": kind},
                       capture_output=True, text=True)
    out = r.stdout + r.stderr
    found = []
    for m in re.finditer(r"^kind \w+: seed (\d+) stage (\d+) ", out, re.M):
        found.append((int(m.group(1)), int(m.group(2))))
    return found


def stalls(seed, stage, frames=3400):
    cmd = [AKRUN, "--rom", ROM, "--miracle", str(seed), "--miracle-from", str(stage - 1), "--press", "100:1:3",
           "--press", "200:1:3", "--press", "300:1:3", "--press", f"400:R:{frames - 400}", "--frames", str(frames),
           "--bench"]
    r = subprocess.run(cmd, env={"AK_CAM_DEBUG": "1"}, capture_output=True, text=True)
    cam = [tuple(map(int, m.groups())) for m in re.finditer(r"^cam: (-?\d+) (-?\d+) locked", r.stderr, re.M)]
    found = []
    for axis in (0, 1):
        d = [cam[i][axis] - cam[i - 1][axis] for i in range(1, len(cam))]
        for i in range(1, len(d) - 1):
            if d[i] == 0 and abs(d[i - 1]) >= 2 and abs(d[i + 1]) >= 2 and (d[i - 1] > 0) == (d[i + 1] > 0):
                found.append((i + 1, "across" if axis == 0 else "down"))
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", type=int, default=12)
    ap.add_argument("--kinds", default="shaft,boat,water,land")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    todo = []
    for kind in a.kinds.split(","):
        todo += [(kind, s, st) for s, st in stages(kind, a.seeds)]
    bad = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for (kind, s, st), f in zip(todo, ex.map(lambda t: stalls(t[1], t[2]), todo)):
            if f:
                bad += 1
            print(f"{kind} seed {s} stage {st}: {len(f)} stalls" + (f" (frames {', '.join(str(x[0]) + ' ' + x[1] for x in f[:6])})" if f else ""))
    print(f"{len(todo)} stages, {bad} with stalls")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
