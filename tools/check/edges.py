#!/usr/bin/env python3

import argparse
import collections
import glob
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKRUN = os.environ.get("AKRUN") or os.path.join(ROOT, "build", "bin", "akrun")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")


def scan(out, args):
    if os.path.exists(out):
        os.remove(out)
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, AK_EDGE_SCAN=out)
        subprocess.run([AKRUN, "--rom", ROM, "--frames", "1000", "--gl", "--size", "320x180", "--press", "100:1:3",
                        "--press", "200:1:3", "--press", "300:1:3", "--shot", "999", "--out", d] + args,
                       env=env, capture_output=True)
    return out if os.path.exists(out) else None


def load(f):
    for line in open(f):
        p = line.split()
        yield dict(key=p[0], i=int(p[1]), col=int(p[2], 16), n=int(p[3]), same=int(p[4]), open=int(p[5]), c=int(p[6]),
                   r=int(p[7]), e=p[8], lv=int(p[9]), same_open=int(p[12]))


def span(s):
    a, _, b = s.partition("-")
    return list(range(int(a), int(b or a) + 1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default=os.path.join(ROOT, "build", "edges"))
    ap.add_argument("--seeds", default="1-10")
    ap.add_argument("--stages", default="1-6")
    ap.add_argument("--run", type=int, action="append", default=[])
    ap.add_argument("--list", type=int, default=0)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--no-scan", action="store_true", help="only count what was scanned before")
    a = ap.parse_args()
    refd, made = os.path.join(a.out, "ref"), os.path.join(a.out, "made")
    os.makedirs(refd, exist_ok=True), os.makedirs(made, exist_ok=True)
    jobs = []
    if not a.no_scan:
        jobs += [(os.path.join(refd, "l%d.txt" % n), [] if n == 0 else ["--level", str(n)]) for n in range(0, 18)]
    runs = [(s, k) for s in span(a.seeds) for k in span(a.stages)] + [(s, k) for s in a.run for k in range(1, 14)]
    if not a.no_scan:
        for f in glob.glob(os.path.join(made, "*.txt")):
            os.remove(f)
        jobs += [(os.path.join(made, "s%d_%d.txt" % (s, k)), ["--miracle", str(s), "--miracle-from", str(k - 1)]) for s, k in runs]
    with ThreadPoolExecutor(a.jobs) as ex:
        list(ex.map(lambda j: scan(*j), jobs))
    ref = collections.defaultdict(lambda: [0, 0, 0, 0])
    for f in glob.glob(os.path.join(refd, "*.txt")):
        for x in load(f):
            r = ref[(x["key"], x["i"])]
            r[0] += x["n"]
            r[1] += x["same"]
            r[2] += x["open"]
            r[3] += x["same_open"]
    files = sorted(glob.glob(os.path.join(made, "*.txt")))
    px, maps, sides, first = collections.Counter(), collections.defaultdict(set), collections.Counter(), {}
    for f in files:
        for x in load(f):
            if not x["open"]:
                continue
            r = ref.get((x["key"], x["i"]))
            if not r or r[0] < 2 or r[1] < 0.9 * r[0] or r[2]:
                continue
            kind = "background" if r[3] * 2 >= r[1] else "cut"
            px[kind] += x["open"]
            maps[kind].add(f)
            k = (kind, x["lv"], x["e"], "URDL"[x["i"] // 8], x["col"])
            sides[k] += x["open"]
            first.setdefault(k, (os.path.basename(f), x["c"], x["r"]))
    print("edges: %d made maps against %d of the game's own" % (len(files), len(glob.glob(os.path.join(refd, "*.txt")))))
    for kind in ("background", "cut"):
        print("  %s: %d pixels in %d maps (%d tile sides)" % (kind, px[kind], len(maps[kind]),
                                                             sum(1 for k in sides if k[0] == kind)))
    for k, n in sides.most_common(a.list):
        print("  %-10s level %2d entry %s side %s colour %02x: %4d pixels, first %s %d,%d" % (k + (n,) + first[k]))


if __name__ == "__main__":
    sys.exit(main())
