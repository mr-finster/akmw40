import argparse
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
AKRUN = os.path.join(ROOT, "build/bin/akrun")
ROM = os.path.join(ROOT, "build/disasm/rev1.sms")
PACK = os.path.join(ROOT, "build/pack/alexkidd16.pack")
SHIMMER = os.path.join(ROOT, "tools/check/shimmer.py")
OLD = {"AK_SHARP_OLD": "1", "AK_EVEN_SCALE_OLD": "1", "AK_BD_COVER_OLD": "1", "AK_CANVAS_COVER_OLD": "1",
       "AK_INTSCALE_SCENE_OLD": "1"}
START = ["--press", "200:1:5", "--press", "400:1:5", "--press", "600:2:5"]


def walk(d="R", frames=1800):
    p = START + ["--press", "640:%s:%d" % (d, frames - 650)]
    for f in range(700, frames, 90):
        p += ["--press", "%d:1:14" % f]
    return p


def cases():
    c = []
    base = dict(art=True, aspect=32 / 9, size="2560x720", hz=120, axis="x", env={}, frames=1800, find="x", after=0)
    for lv in range(1, 18):
        c.append(dict(base, name="classic-l%d" % lv, args=([] if lv == 1 else ["--level", str(lv)]) + ["--invincible"] + walk(),
                      find="any", axis="auto"))
    l9 = ["--level", "9", "--invincible"] + walk()
    l2 = ["--level", "2", "--invincible"] + walk()
    c += [
        dict(base, name="wide-2.79-4096x1468", args=l2, aspect=2.79, size="4096x1468"),
        dict(base, name="32:9-5120x1440", args=l2, size="5120x1440"),
        dict(base, name="16:9-5120x2880", args=l2, aspect=16 / 9, size="5120x2880"),
        dict(base, name="16:9-2560x1440", args=l2, aspect=16 / 9, size="2560x1440"),
        dict(base, name="16:9-3840x2160", args=l2, aspect=16 / 9, size="3840x2160"),
        dict(base, name="21:9-3440x1440", args=l2, aspect=21 / 9, size="3440x1440"),
        dict(base, name="16:9-1280x720", args=l2, aspect=16 / 9, size="1280x720"),
        dict(base, name="144Hz", args=l2, hz=144),
        dict(base, name="90Hz", args=l2, hz=90),
        dict(base, name="60Hz-smooth-off", args=l2, hz=60, env={"AK_SUBPX": "0"}),
        dict(base, name="4:3-1440x1080", args=l2, aspect=4 / 3, size="1440x1080"),
        dict(base, name="16:9-1920x1080", args=l2, aspect=16 / 9, size="1920x1080"),
        dict(base, name="16:10-1680x1050", args=l2, aspect=16 / 10, size="1680x1050"),
        dict(base, name="21:9-2560x1080", args=l2, aspect=21 / 9, size="2560x1080"),
        dict(base, name="16:9-integer-1920x1080", args=l2, aspect=16 / 9, size="1920x1080", env={"AK_INTEGER_SCALE": "1"}),
        dict(base, name="8-bit-32:9", args=l2, art=False),
        dict(base, name="8-bit-16:9-1920x1080", args=l2, art=False, aspect=16 / 9, size="1920x1080"),
        dict(base, name="l2-after-rewind", args=l2, env={"AK_REWIND": "700:30"}, after=740),
        dict(base, name="l2-after-state-load", args=["--state", "STATE", "--invincible", "--press", "0:R:1200"], frames=1200,
             prep=l2 + ["--frames", "720", "--save-at", "720:STATE"], after=20),
        dict(base, name="boat-l9", args=l9),
        dict(base, name="miracle-s1-st11", args=["--miracle", "1", "--miracle-from", "10", "--invincible"] + walk()),
        dict(base, name="miracle-s2-st11", args=["--miracle", "2", "--miracle-from", "10", "--invincible"] + walk()),
        dict(base, name="miracle-s3-st9-left", args=["--miracle", "3", "--miracle-from", "8", "--invincible"] + START +
             ["--press", "640:L:1150"], find="-x"),
        dict(base, name="miracle-s3-st9-shaft", args=["--miracle", "3", "--miracle-from", "8", "--invincible"] + START +
             ["--press", "640:R:1150"], find="y", axis="y"),
        dict(base, name="miracle-s1-st9-peticopter", args=["--miracle", "1", "--miracle-from", "8", "--invincible"] + walk()),
        dict(base, name="arena-1", args=["--arena", "1"], aspect=16 / 9, size="1920x1080", find="any"),
    ]
    return c


def run(cmd, env, log=None):
    e = dict(os.environ)
    e.update(env)
    r = subprocess.run(cmd, env=e, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if log:
        with open(log, "w") as f:
            f.write(r.stderr)
    return r


def window(trace, n, how, after=0):
    rows = []
    for line in open(trace):
        p = line.split()
        if len(p) >= 5:
            rows.append((int(p[0]), int(p[3]), int(p[4])))
    best, at, vert = -1, None, False
    for i in range(1, len(rows) - n):
        if rows[i][0] < after:
            continue
        s = 0
        for j in range(i, i + n):
            dx, dy = rows[j][1] - rows[j - 1][1], rows[j][2] - rows[j - 1][2]
            if abs(dx) > 64 or abs(dy) > 64:
                s -= 100
            elif how == "x":
                s += dx > 0
            elif how == "-x":
                s += dx < 0
            elif how == "y":
                s += dy != 0
            else:
                s += dx != 0 or dy != 0
        if s > best:
            best, at = s, rows[i][0]
            vert = sum(abs(rows[j][2] - rows[j - 1][2]) for j in range(i, i + n)) > \
                sum(abs(rows[j][1] - rows[j - 1][1]) for j in range(i, i + n))
    return (at, at + n - 1, best, vert) if at is not None else (None, None, 0, False)


def summarise(js):
    b = [x for x in js["bands"] if not x.get("plain") and x["refreshes"] > 0]
    if not b:
        return dict(uneven=0, worst=0.0, mismatch=0.0, bands=0)
    return dict(uneven=sum(x["uneven"] for x in b), worst=max(x["max_off"] for x in b),
                mismatch=sum(x["mismatch"] for x in b) / len(b), bands=len(b), mixed=sum(x.get("mixed", 0) for x in b))


def motion(log):
    return [l.split(" spr")[0] for l in open(log) if l.startswith("motion")]


def one(c, out, nframes, old_env=OLD, old_bin=None):
    d = os.path.join(out, c["name"])
    os.makedirs(d, exist_ok=True)
    tr = os.path.join(d, "trace.txt")
    st = os.path.join(d, "start.state")
    args = [st if x == "STATE" else x for x in c["args"]]
    art = ["--art", PACK] if c["art"] else []
    if c.get("prep"):
        run([AKRUN, "--rom", ROM] + [x.replace("STATE", st) for x in c["prep"]] + art, {})
    common = ["--rom", ROM, "--frames", str(c["frames"])] + args + art
    run([AKRUN] + common + ["--trace", tr], c["env"])
    f0, f1, score, vert = window(tr, nframes, c["find"], c.get("after", 0))
    axis = ("y" if vert else "x") if c["axis"] == "auto" else c["axis"]
    res = dict(name=c["name"], frames=[f0, f1], moving=score, axis=axis)
    if f0 is None or score == 0:
        res["error"] = "no camera motion found"
        return res
    for way, env in (("old", old_env), ("new", {})):
        wd = os.path.join(d, way)
        shutil.rmtree(wd, ignore_errors=True)
        os.makedirs(wd)
        e = {"AK_SUBPX": "1", "AK_MOTION_LOG": "1", "AK_REFRESH_HZ": str(c["hz"])}
        e.update(c["env"])
        e.update(env)
        log = os.path.join(wd, "motion.txt")
        run([old_bin if way == "old" and old_bin else AKRUN] + common[:2] + ["--frames", str(f1 + 2)] + common[4:] +
            ["--gl", "--aspect", "%.4f" % c["aspect"], "--size", c["size"], "--shot", "%d-%d" % (f0, f1), "--out", wd],
            e, log)
        jp = os.path.join(wd, "shimmer.json")
        r = subprocess.run([sys.executable, "-I", SHIMMER, wd, "--quiet", "--tol", "0.5", "--bands", "32", "--axis", axis, "--json", jp],
                           capture_output=True, text=True)
        if r.returncode or not os.path.exists(jp):
            res[way] = dict(error=r.stderr.strip()[-200:])
            continue
        js = json.load(open(jp))
        res[way] = summarise(js)
        res[way]["game_px"] = js["game_px"]
        res[way + "_motion"] = motion(log)
    od, nd = os.path.join(d, "old"), os.path.join(d, "new")
    pics = sorted(p for p in os.listdir(nd) if p.startswith("gl_") and p.endswith(".png"))
    res["pics"] = len(pics)
    res["pics_differ"] = sum(1 for p in pics if not os.path.exists(os.path.join(od, p)) or
                             open(os.path.join(od, p), "rb").read() != open(os.path.join(nd, p), "rb").read())
    if "old_motion" in res and "new_motion" in res:
        a, b = res.pop("old_motion"), res.pop("new_motion")
        res["motion_same"] = a == b and len(a) > 0
        res["motion_lines"] = len(a)
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--only", default="")
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--frames", type=int, default=12)
    ap.add_argument("--clean", action="store_true")
    ap.add_argument("--old", default="", help="the old way as K=V,K=V (default: the shimmer fix's old ways)")
    ap.add_argument("--old-bin", default="", help="the old way drawn by this akrun (no switches unless --old)")
    a = ap.parse_args()
    old_env = dict(kv.split("=", 1) for kv in a.old.split(",")) if a.old else ({} if a.old_bin else OLD)
    cs = cases()
    if a.only:
        want = a.only.split(",")
        cs = [c for c in cs if any(w in c["name"] for w in want)]
    os.makedirs(a.out, exist_ok=True)
    with ThreadPoolExecutor(a.jobs) as ex:
        results = list(ex.map(lambda c: one(c, a.out, a.frames, old_env, a.old_bin or None), cs))
    with open(os.path.join(a.out, "report.json"), "w") as f:
        json.dump(results, f, indent=1)
    lines = ["%-28s %-11s | %-24s | %-24s | %s" % ("case", "frames", "old: uneven worst shimmer", "new: uneven worst shimmer",
                                                    "motion same, pictures differing")]
    for r in results:
        if "error" in r:
            lines.append("%-28s %s" % (r["name"], r["error"]))
            continue
        o, n = r.get("old", {}), r.get("new", {})
        fmt = lambda s: ("%6d %6.2f %8.4f" % (s["uneven"], s["worst"], s["mismatch"])) if "uneven" in s else s.get("error", "?")[:24]
        lines.append("%-28s %5d-%-5d | %-24s | %-24s | %s, %s of %s" % (r["name"] + (" (y)" if r.get("axis") == "y" else ""),
                                                                       r["frames"][0], r["frames"][1], fmt(o), fmt(n),
                                                                       r.get("motion_same"), r.get("pics_differ"), r.get("pics")))
        if a.clean:
            for w in ("old", "new"):
                for p in os.listdir(os.path.join(a.out, r["name"], w)):
                    if p.endswith(".png"):
                        os.remove(os.path.join(a.out, r["name"], w, p))
    txt = "\n".join(lines)
    print(txt)
    with open(os.path.join(a.out, "report.txt"), "w") as f:
        f.write(txt + "\n")


main()
