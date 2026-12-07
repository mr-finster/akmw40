#!/usr/bin/env python3
"""
    python3 -I tools/check/sweep.py [OUT] [--seeds 1-2] [--castle-seeds 1] [--long-seeds 1] [--long-length 30]
                                    [--jobs 4] [--only boat,water] [--stages 1,5,0] [--no-wings] [--arts alt|both]
                                    [--summarize]
"""

import argparse
import json
import multiprocessing
import os
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKRUN = os.environ.get("AKRUN") or os.path.join(ROOT, "build", "bin", "akrun")
AKPLAY = os.environ.get("AKPLAY") or os.path.join(ROOT, "build", "bin", "akplay")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")
WINGS = os.path.join(ROOT, "tools", "check", "wings.py")
TITLE = 640
EXTRA = 900
CASTLES = ("castle", "finale")
SYM = {}


def sym(name):
    h = os.path.join(ROOT, "build", "gen", "ak_syms.h")
    for line in open(h):
        m = re.search(r"\b%s\s*=\s*(0x[0-9A-Fa-f]+|\d+)" % re.escape(name), line)
        if m:
            return int(m.group(1), 0)
    raise SystemExit("sweep: %s not in %s" % (name, h))


def parse_list(s):
    out = []
    for part in s.split(","):
        part = part.strip()
        if "-" in part:
            a, b = part.split("-")
            out += list(range(int(a), int(b) + 1))
        elif part:
            out.append(int(part))
    return out


def kinds_of(seed, length):
    env = dict(os.environ, AK_CHECK_KINDS="1", AK_CHECK_FROM=str(seed), AK_CHECK_LEN=str(length))
    r = subprocess.run([AKRUN, "--rom", ROM, "--miracle-check", "1"], env=env, capture_output=True, text=True)
    k = {}
    for line in r.stdout.splitlines():
        m = re.match(r"kind: seed (\d+) stage (\d+) (\w+) level (\d+)", line)
        if m and int(m.group(1)) == seed:
            k[int(m.group(2)) - 1] = (m.group(3), int(m.group(4)))
    return k


def run(cmd, log, env=None, timeout=None):
    with open(log, "w") as f:
        try:
            rc = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env, timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            rc = -9
            f.write("\nsweep: timed out\n")
        f.write("\nsweep: exit %d\n" % rc)
        return rc


def play(a, d, seed, length, k, budget, bot_seed, tries, frames, ride):
    env = dict(os.environ, AKPLAY_DEADLINE=str(budget))
    if ride:
        env["AKPLAY_BOAT_RIDE"] = str(ride)
    rc = run([AKPLAY, "--rom", ROM, "--out", d, "--miracle", str(seed), "--length", str(length), "--miracle-from", str(k),
         "--invincible", "--stages", "1", "--frames", str(TITLE + frames), "--seed", str(bot_seed), "--tries", str(tries)],
        os.path.join(d, "akplay.log"), env=env, timeout=budget * 3 + 120)
    for fn in os.listdir(d):
        if fn.endswith(".state") or (fn.startswith("stage") and fn.endswith(".movie")):
            os.remove(os.path.join(d, fn))
    try:
        return rc < 0 or "deadline" in open(os.path.join(d, "akplay.log")).read()
    except OSError:
        return True


def replay(d, movie, run_args, n, k, length):
    trace = os.path.join(d, "trace.txt")
    run([AKRUN, "--rom", ROM, "--movie", movie] + run_args +
        ["--frames", str(n + EXTRA), "--fast", "--trace", trace, "--peek", "%x" % SYM["stage"], "--peek", "%x" % SYM["level"],
         "--peek", "d800", "--peek", "%x" % SYM["vscreen"]], os.path.join(d, "akrun.log"), timeout=1200)
    rows = []
    try:
        for line in open(trace):
            p = line.split()
            rows.append((int(p[0]), int(p[1]), int(p[7]), int(p[8]), int(p[9]), int(p[10])))
        os.remove(trace)
    except (OSError, ValueError, IndexError):
        pass
    want, nxt = 0x80 | k, 0x80 | (k + 1)
    started = next((r[0] for r in rows if r[2] == want and (r[1] & 0x8F) == 0x8A), None)
    ended = next_on = finale = None
    if started is not None:
        if k >= length:
            finale = next((r[0] for r in rows if r[0] > started and r[3] == 17 and r[4] and (r[1] & 15) == 8), None)
        else:
            ended = next((r[0] for r in rows if r[0] > started and r[2] == nxt), None)
            if ended is not None:
                next_on = next((r[0] for r in rows if r[0] > ended and r[2] == nxt and (r[1] & 0x8F) == 0x8A), None)
    return rows, started, ended, next_on, finale


def wings_findings(a, rep, art, name, where, started):
    fails = []
    kind_now = None
    wd = os.path.dirname(rep)
    for line in open(rep):
        m = re.match(r"(\w+): \d+ findings", line)
        if m:
            kind_now = m.group(1)
            continue
        m = re.match(r"\s+frames (\d+)-(\d+) \((\d+)\): worst (\d+): (.*?)(?:  \[(\S+)\])?$", line)
        if not m or kind_now not in ("wing", "empty", "truth"):
            continue
        f0, f1, span, text, png = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(5), m.group(6)
        st = re.search(r"state (\d+)", text)
        if kind_now in ("wing", "empty") and (not st or int(st.group(1)) != 10):
            continue
        if kind_now == "wing" and float(re.search(r"wing (\d+)%", text).group(1)) < a.wing_min:
            continue
        if kind_now == "truth" and (int(text.split()[0]) < a.truth_min or span < a.truth_frames):
            continue
        pic = None
        if png and os.path.exists(os.path.join(wd, png)):
            pic = os.path.join(a.out, "fail", "wings_%s_%s_%s" % (art, name, png))
            shutil.copy(os.path.join(wd, png), pic)
        fails.append(("wings", where, "%s art, %s, frames %d-%d (%d into the stage): %s" %
                      (art, kind_now, f0, f1, f0 - (started or TITLE), text), pic))
    return fails


def job(j):
    seed, length, k, kind, level, a = j
    name = "s%d_L%d_%s" % (seed, length, "final" if k >= length else "%02d" % (k + 1))
    where = "seed %d stage %s/%d (%s, level %d)" % (seed, "FINAL" if k >= length else k + 1, length, kind, level)
    d = os.path.join(a.out, "jobs", name)
    os.makedirs(d, exist_ok=True)
    fails = []
    t0 = time.time()
    info = {}
    run_args = ["--miracle", str(seed), "--run-length", str(length), "--miracle-from", str(k), "--invincible"]
    with open(os.path.join(d, "run.args"), "w") as f:
        f.write(" ".join(run_args) + "\n")
    movie = os.path.join(d, "play.movie")

    budget0 = a.castle_budget if kind in CASTLES else a.budget * (2 if kind == "boat" and a.boat_ride else 1)
    ways = [(a.bot_seed, a.tries, 1), (a.bot_seed + 1, 24, 2)][:1 + (a.retries if kind not in CASTLES else a.castle_retries)]
    for attempt, (bs, tr, more) in enumerate(ways):
        budget, frames = budget0 * more, a.frames * (2 if kind in CASTLES else 1) * more
        gave_up = play(a, d, seed, length, k, budget, bs, tr, frames, int(budget * 0.75) if kind == "boat" and a.boat_ride else 0)
        if not os.path.exists(movie):
            return name, where, kind, [("end", where, "akplay wrote no movie (%s)" % os.path.join(d, "akplay.log"), None)], info, time.time() - t0
        n = os.path.getsize(movie)
        rows, started, ended, next_on, finale = replay(d, movie, run_args, n, k, length)
        ok = (finale is not None) if k >= length else (next_on is not None)
        info["attempts"] = attempt + 1
        if ok or ended is not None:
            break
    info.update(frames=n - TITLE, ok=ok, play_s=round(time.time() - t0))
    if not ok:
        last = max(0, n - 1)
        run([AKRUN, "--rom", ROM, "--movie", movie] + run_args + ["--frames", str(last + 1), "--fast", "--shot", str(last), "--out", d],
            os.path.join(d, "shot.log"), timeout=600)
        shot = os.path.join(d, "shot_%05d.png" % last)
        pic = os.path.join(a.out, "fail", "end_%s.png" % name)
        if os.path.exists(shot):
            shutil.move(shot, pic)
        else:
            pic = None
        tried = " (the bot gave up after %d s%s)" % (budget, ", its second try" if len(ways) > 1 else "") if gave_up else \
            " (the bot's %d frames ran out)" % frames if n - TITLE >= frames else \
            " (the bot stopped: %s)" % os.path.join(d, "akplay.log")
        if started is None:
            what = "never started: no play with the run's stage byte at %02x" % (0x80 | k)
        elif k >= length:
            what = "stuck: no crown and ending in %d frames of play%s" % (n - TITLE, tried)
        elif ended is None:
            what = "stuck: the stage didn't end in %d frames of play%s" % (n - TITLE, tried)
        else:
            what = "no next: the stage ended at frame %d but the next stage's play never started" % ended
        fails.append(("end", where, what, pic))

    also = ["%d-%d" % (rows[i][0] - 20, rows[i][0] + (1500 if kind in ("boat", "water") else 240)) for i in range(1, len(rows))
            if rows[i][5] != rows[i - 1][5] and (rows[i][1] & 15) == 10 and (started or TITLE) <= rows[i][0] < n]
    most = 6 if kind in ("boat", "water") else 3
    if len(also) > most:
        also = also[::(len(also) + most - 1) // most]
    arts = []
    if not a.no_wings and n > TITLE + 60:
        if a.arts == "both" or kind in ("boat", "water"):
            arts = ["orig", "16"]
        else:
            arts = [("orig", "16")[(seed + k) % 2]]
    huds = []
    for art in arts:
        wd = os.path.join(d, "wings_" + art)
        hud = os.path.join(d, "hud_%s.txt" % art)
        huds.append(hud)
        cmd = [sys.executable, "-I", WINGS, movie, wd, "--args", os.path.join(d, "run.args"), "--jobs", "1",
               "--from", str(max(1, (started or TITLE) - 30)), "--frames", str(n + (EXTRA if ok else 0)), "--before", "20", "--after", "120",
               "--worst", "40"]
        if a.wings_every:
            cmd += ["--every", str(a.wings_every)]
        if also:
            cmd += ["--also", ",".join(also)]
        if art == "16":
            cmd += ["--art", a.art]
        run(cmd, os.path.join(d, "wings_%s.log" % art), env=dict(os.environ, AK_HUD_CHECK=hud), timeout=1800)
        rep = os.path.join(wd, "report.txt")
        if os.path.exists(rep):
            fails += wings_findings(a, rep, art, name, where, started)
        elif " 0 frames to look at" not in open(os.path.join(d, "wings_%s.log" % art)).read():
            fails.append(("wings", where, "%s art: wings.py wrote no report (%s)" % (art, os.path.join(d, "wings_%s.log" % art)), None))
        if os.path.isdir(wd):
            for fn in os.listdir(wd):
                if fn.endswith(".png") or fn == "trace.txt":
                    os.remove(os.path.join(wd, fn))
    info["arts"] = arts
    if not huds:
        hud = os.path.join(d, "hud.txt")
        huds.append(hud)
        run([AKRUN, "--rom", ROM, "--movie", movie] + run_args + ["--frames", str(n + (EXTRA if ok else 0)), "--trace", os.devnull],
            os.path.join(d, "hud.log"), env=dict(os.environ, AK_HUD_CHECK=hud), timeout=1200)
    bad, checked = [], 0
    for hud in huds:
        try:
            for line in open(hud):
                if line.startswith("hud: frame"):
                    bad.append(line.strip())
                m = re.match(r"hud: (\d+) frames checked", line)
                if m:
                    checked += int(m.group(1))
        except OSError:
            pass
    info["hud_frames"] = checked
    if bad:
        fails.append(("hud", where, "%d frames differ from the RAM, the first: %s" % (len(bad), bad[0][5:]), None))
    r = (name, where, kind, fails, info, time.time() - t0)
    with open(os.path.join(d, "result.json"), "w") as f:
        json.dump(r, f)
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("out", nargs="?", default=os.path.join(ROOT, "build", "sweep"))
    ap.add_argument("--seeds", default="1-2", help="runs of --length (a list: 1,5,9-12)")
    ap.add_argument("--castle-seeds", default="1", help="of those, the seeds whose castles and finale are played too (the bot "
                    "takes minutes over each): a list, or all")
    ap.add_argument("--length", type=int, default=12)
    ap.add_argument("--long-seeds", default="1", help="runs of --long-length: their stages past --length, and the finale")
    ap.add_argument("--long-length", type=int, default=30)
    ap.add_argument("--stages", default="", help="only these stage numbers (1 the first; 0 the finale)")
    ap.add_argument("--only", default="", help="only these kinds (land,leftward,boat,water,shaft,flown,castle,finale)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--budget", type=int, default=60, help="seconds the bot has for a stage")
    ap.add_argument("--castle-budget", type=int, default=420, help="seconds the bot has for a castle or the finale")
    ap.add_argument("--tries", type=int, default=8, help="akplay's bursts tried from each place (its own default, 24, is slower)")
    ap.add_argument("--retries", type=int, default=1, help="a stage the bot gave up on played once more another way")
    ap.add_argument("--castle-retries", type=int, default=0)
    ap.add_argument("--frames", type=int, default=30000, help="frames of play the bot has for a stage")
    ap.add_argument("--bot-seed", type=int, default=1)
    ap.add_argument("--no-wings", action="store_true")
    ap.add_argument("--no-boat-ride", dest="boat_ride", action="store_false",
                    help="boat stages played as the bot likes (it wrecks on the first rocks), not ridden to the surface's end")
    ap.add_argument("--arts", choices=("alt", "both"), default="alt")
    ap.add_argument("--wings-every", type=int, default=0, help="and 120 frames every N (0: only round the changes)")
    ap.add_argument("--wing-min", type=float, default=20, help="wing findings under this per cent are a figure moving in a wing")
    ap.add_argument("--truth-min", type=int, default=100, help="truth findings under this many squares: the known tolerance")
    ap.add_argument("--truth-frames", type=int, default=3, help="and lasting fewer frames")
    ap.add_argument("--summarize", action="store_true", help="play nothing: the summary again from OUT/jobs/*/result.json "
                    "(a sweep stopped part way: what it had done)")
    ap.add_argument("--art", default=os.path.join(ROOT, "build", "pack", "alexkidd16.pack"))
    a = ap.parse_args()
    SYM.update(level=sym("v_level"), stage=sym("v_level") + 1, vscreen=sym("v_verticalScreenNumber"))
    if not a.no_wings and not os.path.exists(a.art):
        raise SystemExit("sweep: no art pack at %s (--art, or --no-wings)" % a.art)
    for sub in ("jobs", "fail") if not a.summarize else ():
        if os.path.exists(os.path.join(a.out, sub)):
            shutil.rmtree(os.path.join(a.out, sub))
    os.makedirs(os.path.join(a.out, "fail"), exist_ok=True)
    only = set(x for x in a.only.split(",") if x)
    stages = set(parse_list(a.stages)) if a.stages else None
    jobs, skipped = [], []
    castle_seeds = set(parse_list(a.castle_seeds)) if a.castle_seeds != "all" else set()
    for seeds, length, first in ((parse_list(a.seeds), a.length, 0), (parse_list(a.long_seeds), a.long_length, a.length)):
        for seed in seeds:
            ks = kinds_of(seed, length)
            for k in range(first, length + 1):
                kind, level = ks.get(k, ("?", 0))
                if (only and kind not in only) or (stages is not None and (0 if k >= length else k + 1) not in stages):
                    continue
                if kind in CASTLES and a.castle_seeds != "all" and (seed not in castle_seeds or (first and kind == "castle")):
                    skipped.append("seed %d %s (stage %s/%d)" % (seed, kind, "FINAL" if k >= length else k + 1, length))
                    continue
                jobs.append((seed, length, k, kind, level, a))
    cost = {"finale": 0, "castle": 1, "boat": 2, "water": 2, "shaft": 3}
    jobs.sort(key=lambda j: (cost.get(j[3], 5), j[0], j[1], j[2]))
    print("sweep: %d stages, %d at once; %s" % (len(jobs), a.jobs, a.out), file=sys.stderr)
    t0 = time.time()
    results = []
    if a.summarize:
        for name in sorted(os.listdir(os.path.join(a.out, "jobs"))):
            try:
                results.append(tuple(json.load(open(os.path.join(a.out, "jobs", name, "result.json")))))
            except (OSError, ValueError):
                pass
        jobs = []
    with multiprocessing.Pool(a.jobs) as pool:
        for i, r in enumerate(pool.imap_unordered(job, jobs)):
            results.append(r)
            name, where, kind, fails, info, dt = r
            print("  [%d/%d %.0fs] %s: %s (%.0f s, %s)" % (i + 1, len(jobs), time.time() - t0, where,
                                                         "ok" if not fails else "; ".join("%s: %s" % (c, w[:160]) for c, _, w, _ in fails),
                                                         dt, info), file=sys.stderr)
    took = time.time() - t0
    by_kind = {}
    for name, where, kind, fails, info, dt in results:
        e = by_kind.setdefault(kind, [0, 0])
        e[0] += 1
        e[1] += info.get("ok", False)
    all_fails = [f for r in sorted(results, key=lambda r: r[0]) for f in r[3]]
    hud_frames = sum(r[4].get("hud_frames", 0) for r in results)
    lines = ["Miracle Run sweep: %d stages (seeds %s, runs of %d; %s, runs of %d past the %dth), %.1f min, %d jobs at once" %
             (len(results), a.seeds or "none", a.length, a.long_seeds or "none", a.long_length, a.length, took / 60, a.jobs),
             "end to end, finished by kind: " + ", ".join("%s %d/%d" % (k, v[1], v[0]) for k, v in sorted(by_kind.items())),
             "HUD frames checked: %d" % hud_frames]
    if skipped:
        lines.append("not played (--castle-seeds %s): %s" % (a.castle_seeds, ", ".join(skipped)))
    for check in ("end", "wings", "hud"):
        fs = [f for f in all_fails if f[0] == check]
        lines.append("%s: %d failures" % (check.upper(), len(fs)))
        for _, where, what, pic in fs:
            lines.append("  %s: %s%s" % (where, what, "  [%s]" % os.path.relpath(pic, a.out) if pic else ""))
    if a.no_wings:
        lines.append("(wings not checked: --no-wings)")
    text = "\n".join(lines) + "\n"
    open(os.path.join(a.out, "summary.txt"), "w").write(text)
    print(text)
    return 1 if all_fails else 0


if __name__ == "__main__":
    sys.exit(main())
