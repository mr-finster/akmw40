#!/usr/bin/env python3

import argparse, hashlib, importlib.util, json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "build", "tas")
ROM = os.path.join(ROOT, "build", "disasm", "rev1.sms")
AKTAS = os.path.join(ROOT, "build", "bin", "aktas")
AKRUN = os.path.join(ROOT, "build", "bin", "akrun")
DEFS = os.path.join(ROOT, "tools", "play", "tas.defs")

OPTS = ["goal", "score", "bucket", "per", "beam", "window", "acts", "hold", "max", "dead", "tie", "wx", "wy", "stages",
        "flow_goal", "flow_cost", "flow_body", "speeds", "report"]


def sha(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def load_route():
    spec = importlib.util.spec_from_file_location("tas_route", os.path.join(ROOT, "tools", "play", "tas_route.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m.STRETCHES


def start_values(text, state):
    while "{start:" in text:
        i = text.index("{start:")
        j = text.index("}", i)
        expr = text[i + 7:j]
        r = subprocess.run([AKTAS, "run", "--rom", ROM, "--defs", DEFS, "--frames", "1", "--print", expr] + (["--state", state] if state else ["--boot"]),
                           cwd=ROOT, capture_output=True, text=True)
        text = text[:i] + r.stdout.strip().split("\n")[-1].split()[2] + text[j + 1:]
    return text


def play(state, movie_bytes, tmp, exprs="gs", save=None):
    mp = os.path.join(tmp, "try.movie")
    open(mp, "wb").write(movie_bytes)
    cmd = [AKTAS, "run", "--rom", ROM, "--defs", DEFS, "--movie", mp, "--print", exprs] + (["--state", state] if state else ["--boot"])
    if save:
        cmd += ["--save", save]
    out = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True).stdout.strip().split("\n")[1:]
    return [[int(v) for v in l.split()[2:]] for l in out]


def pause_skip(d, start, follow, quiet):
    for k in range(1, len(follow) + 1):
        m = bytearray(follow) + bytearray(200)
        m[len(follow) - k] |= 0x80
        v = play(start, bytes(m), d)
        opened = next((i for i, r in enumerate(v) if r[0] == 11), None)
        if opened is None or opened > len(follow) + 2:
            continue
        for off in range(1, 12):
            m2 = bytearray(m)
            m2[opened + off] |= 0x80
            v = play(start, bytes(m2) + bytes(quiet), d, "gs")
            back = next((i for i, r in enumerate(v) if i > opened and r[0] == 10), None)
            if back is None:
                continue
            after = [r[0] for r in v[back:back + quiet]]
            if all(g == 10 or g == 9 for g in after):
                mv = bytes(m2[:back + 1])
                open(os.path.join(d, "best.movie"), "wb").write(mv)
                play(start, mv, d, "gs", save=os.path.join(d, "best.state"))
                return f"PAUSE: {len(mv)} frames: the pause {k} before the text, again {off} after the map came up, back in the game at {back}"
            break
    return None


def make_map(name, state, frames):
    d = os.path.join(OUT, "maps")
    os.makedirs(d, exist_ok=True)
    png = os.path.join(d, name + ".png")
    if not os.path.exists(png + ".txt"):
        cmd = [AKRUN, "--rom", ROM, "--gl", "--aspect", "3.5556", "--size", "1376x384", "--state", state, "--frames", str(frames),
               "--shot", str(frames - 1), "--out", os.path.join(d, "shot_" + name), "--dump-map", png]
        subprocess.run(cmd, cwd=ROOT, capture_output=True)
        if not os.path.exists(png + ".txt"):
            sys.exit(f"tas: no map {name} from {state} (akrun built with AKRUN_EGL=1?)")
    return png + ".txt"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="")
    ap.add_argument("--from", dest="frm", default="")
    ap.add_argument("--to", default="")
    ap.add_argument("--force", default="")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--rekey", action="store_true", help="what is in build/tas taken as each stretch's answer as it is (after a change to the keys)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    o = ap.parse_args()
    route = load_route()
    names = [s["name"] for s in route]
    if len(set(names)) != len(names):
        sys.exit("tas: two stretches with one name")
    only = set(o.only.split(",")) if o.only else None
    force = set(o.force.split(",")) if o.force else set()
    os.makedirs(OUT, exist_ok=True)
    state = None
    prev_start = None
    whole = b""
    rows = []
    started = not o.frm
    for s in route:
        name = s["name"]
        d = os.path.join(OUT, name)
        started = started or name == o.frm
        run_it = started and (only is None or name in only)
        args = [AKTAS, "search", "--rom", ROM, "--defs", DEFS, "--out", d, "--jobs", str(o.jobs)]
        n_fixed = len(args)
        this_start = state
        if "back" in s:
            k = int(s["back"])
            pm = rows[-1][3]
            os.makedirs(d, exist_ok=True)
            open(os.path.join(d, "follow.movie"), "wb").write(pm[len(pm) - k:] + bytes(s.get("after", 0)))
            open(os.path.join(d, "head.movie"), "wb").write(pm[:len(pm) - k])
            st = os.path.join(d, "start.state")
            subprocess.run([AKTAS, "run", "--rom", ROM, "--movie", os.path.join(d, "head.movie"), "--save", st] +
                           (["--state", prev_start] if prev_start else ["--boot"]), cwd=ROOT, capture_output=True)
            whole = whole[:len(whole) - k]
            rows[-1] = (rows[-1][0], rows[-1][1] - k, len(whole), pm[:len(pm) - k])
            state = st
            args += ["--follow", os.path.join(d, "follow.movie")]
        args += ["--state", state] if state else ["--boot"]
        if "map" in s:
            if not state:
                sys.exit("tas: a map needs a state to be made from")
            args += ["--flow", make_map(s["map"], state, s.get("map_frames", 30))]
            if s.get("flow_water"):
                args += ["--flow-water"]
        if "route" in s:
            args += ["--route", os.path.join(ROOT, s["route"])]
        for k in OPTS:
            if k in s:
                args += ["--" + k.replace("_", "-"), start_values(str(s[k]), state)]
        key = hashlib.sha1(json.dumps([args[n_fixed:], sha(state) if state else "boot"]).encode()).hexdigest()
        kf = os.path.join(d, "key")
        have = os.path.exists(kf) and open(kf).read().strip() == key and os.path.exists(os.path.join(d, "best.state"))
        if o.rekey and os.path.exists(os.path.join(d, "best.state")):
            open(kf, "w").write(key)
            have = True
        if o.list:
            print(f"{name:24s} {'kept' if have else 'to search'}")
        if not have or name in force:
            if o.list or not run_it:
                if not o.list:
                    print(f"tas: {name} is not searched yet (or its start changed): stopping here")
                break
            os.makedirs(d, exist_ok=True)
            if os.path.exists(kf):
                os.remove(kf)
            print(f"tas: {name} ...", flush=True)
            if s.get("kind") == "pause":
                last = pause_skip(d, state, open(os.path.join(d, "follow.movie"), "rb").read(), int(s.get("quiet", 90)))
                print(f"tas: {name}: {last}", flush=True)
                if not last:
                    sys.exit(f"tas: {name}: no pause skips the text")
                open(os.path.join(d, "log.txt"), "w").write(last + "\n")
            else:
                r = subprocess.run(args, cwd=ROOT, stdout=subprocess.DEVNULL)
                last = open(os.path.join(d, "log.txt")).read().strip().split("\n")[-1]
                print(f"tas: {name}: {last}", flush=True)
                if r.returncode != 0:
                    sys.exit(f"tas: {name} did not reach its goal")
            open(kf, "w").write(key)
        mv = open(os.path.join(d, "best.movie"), "rb").read()
        whole += mv
        rows.append((name, len(mv), len(whole), mv))
        prev_start = state
        state = os.path.join(d, "best.state")
        if name == o.to:
            break
    if o.list:
        return
    open(os.path.join(OUT, "run.movie"), "wb").write(whole)
    with open(os.path.join(OUT, "run.txt"), "w") as f:
        for name, n, tot, _ in rows:
            f.write(f"{name:24s} {n:6d} frames, {tot:6d} in all ({tot / 59.9227:7.2f} s)\n")
    print(open(os.path.join(OUT, "run.txt")).read(), end="")


if __name__ == "__main__":
    main()
