#!/usr/bin/env python3

import argparse
import collections
import csv
import sys

KIND_NAMES = {
    0x1d: "gooseka", 0x1e: "chokkinna", 0x1f: "parplin", 0x20: "bat", 0x22: "merman bubble", 0x23: "merman", 0x24: "octopus arm", 0x29: "monkey leaf",
    0x2b: "smoke puff", 0x2c: "plant", 0x2d: "monster bird", 0x2e: "killer fish", 0x30: "small fish", 0x31: "sea horse",
    0x32: "sea horse", 0x33: "monster bird", 0x34: "small fish", 0x35: "killer fish", 0x36: "bat", 0x37: "frog",
    0x38: "debris", 0x39: "debris", 0x3a: "debris", 0x3b: "debris", 0x3c: "money bag", 0x3d: "circling flame",
    0x3e: "flame/scorpion", 0x3f: "flame/scorpion", 0x40: "dark cloud", 0x41: "lightning", 0x44: "rice ball",
    0x4d: "life", 0x4e: "bracelet", 0x4f: "ghost",
}


def name(t):
    return KIND_NAMES.get(t, "")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--aspect", type=float, default=2.37)
    ap.add_argument("--list", type=int, default=40, help="findings listed per kind")
    ap.add_argument("--csv", help="every finding, a row each")
    ap.add_argument("--from", dest="f0", type=int, default=0)
    ap.add_argument("--to", dest="f1", type=int, default=1 << 40)
    a = ap.parse_args()
    side = (192.0 * a.aspect - 256) / 2
    findings = []
    fine = []
    ok = collections.Counter()
    last = {}
    run = {}
    prev_frame = None
    prev_cam = None
    prev_key = None
    frames = 0

    def vbox(box, L, R):
        if box is None:
            return None
        x0, y0, x1, y1 = box
        if x1 <= L or x0 >= R or y0 >= 192 or y1 <= -16:
            return None
        return box

    def near_p(objs_, typ, b, dcx, kinds="P"):
        for v in objs_.values():
            if v[1] in kinds and v[2] == typ and v[6]:
                q = v[6]
                if abs(q[0] - dcx - b[0]) <= 3 and abs(q[1] - b[1]) <= 3:
                    return True
        return False

    def zone(box):
        cx = (box[0] + box[2]) / 2
        return "wing" if cx < 0 or cx >= 256 else "screen edge"

    def add(what, f, oid, kind, typ, box, note=""):
        findings.append({"what": what, "frame": f, "id": oid, "kind": kind, "type": typ, "box": box, "note": note,
                         "frames": 1, "zone": zone(box) if box else ""})
        return findings[-1]

    cur = None
    objs = []

    def flush():
        nonlocal prev_frame, prev_cam, prev_key, last, frames
        if cur is None:
            return
        f, state, mp, cx, cy, wl, wr = cur
        if f < a.f0 or f > a.f1:
            return
        frames += 1
        L, R = max(-side, wl), min(256 + side, wr)
        key = (state & 0x0f, mp)
        broken = (prev_frame is None or f != prev_frame + 1 or key != prev_key or prev_cam is None or
                  abs(cx - prev_cam[0]) > 24 or abs(cy - prev_cam[1]) > 24 or (state & 0x0f) not in (2, 8, 10))
        now = {}
        for (oid, kind, typ, wx, wy, al, box, born) in objs:
            if born >= 256 + side + 8 or born <= -side - 16:
                al = 1.0
            now[oid] = (f, kind, typ, wx, wy, al, box)
        if broken:
            if prev_frame is not None and key != prev_key:
                ok["scene changes"] += 1
            last = now
            run.clear()
            prev_frame, prev_cam, prev_key = f, (cx, cy), key
            return
        dcx = cx - prev_cam[0]
        for oid, (f_, kind, typ, wx, wy, al, box) in now.items():
            b = vbox(box, L, R)
            p = last.get(oid)
            pb = vbox(p[6], L + dcx, R + dcx) if p else None
            if b and not pb:
                at_edge = b[0] <= L + 2 or b[2] >= R - 2 or b[1] <= 2 or b[3] >= 190
                if at_edge:
                    ok["in at the view's edge"] += 1
                elif al < 0.6:
                    ok["in by a dissolve"] += 1
                    fine.append(("in by a dissolve", f, oid, kind, typ, b))
                elif b[0] >= 4 and b[2] <= 252:
                    ok["in on the game's screen (its own)"] += 1
                elif near_p(last, typ, b, dcx):
                    ok["the octopus's arm, the game's where it was drawn before"] += 1
                else:
                    add("pop", f, oid, kind, typ, b, "%s%s" % (kind, " (was %s)" % p[1] if p else ""))
            if b and pb and p:
                in_wing = (b[2] <= 0 or b[0] >= 256) and (pb[2] - dcx <= 0 or pb[0] - dcx >= 256)
                dx, dy = wx - p[3], wy - p[4]
                if in_wing and (abs(dx) > 12 or abs(dy) > 12):
                    add("jump", f, oid, kind, typ, b, "%+.0f,%+.0f" % (dx, dy))
                elif in_wing and kind in "GFA" and p[1] == kind and abs(dx) + abs(dy) > 0.3:
                    what = "slide" if kind == "G" else "moves"
                    r = run.get((oid, what))
                    if r and r["last"] == f - 1:
                        r["frames"] += 1
                        r["last"] = f
                        r["dist"] += abs(dx) + abs(dy)
                        r["note"] = "%.0f px over %d frames" % (r["dist"], r["frames"])
                    else:
                        r = add(what, f, oid, kind, typ, b)
                        r["last"], r["dist"] = f, abs(dx) + abs(dy)
                        r["note"] = "%.0f px over 1 frame" % r["dist"]
                        run[(oid, what)] = r
        for oid, p in last.items():
            pb = vbox(p[6], L + dcx, R + dcx)
            if not pb:
                continue
            q = now.get(oid)
            b = vbox(q[6], L, R) if q else None
            if b:
                continue
            sb = (pb[0] - dcx, pb[1], pb[2] - dcx, pb[3])
            if sb[0] <= L + 6 or sb[2] >= R - 6 or sb[1] <= 2 or sb[3] >= 188:
                ok["out at the view's edge"] += 1
            elif p[5] < 0.35:
                ok["out by a dissolve"] += 1
                fine.append(("out by a dissolve", f, oid, p[1], p[2], sb))
            elif p[2] == 0x2b:
                ok["a puff of smoke's end"] += 1
            elif sb[0] >= 4 and sb[2] <= 252:
                ok["out on the game's screen (its own)"] += 1
            elif p[1] == "P" and near_p(now, p[2], sb, 0, kinds="LF"):
                ok["the octopus's arm, the game's where it was drawn before"] += 1
            else:
                note = p[1] + ("->" + q[1] if q else " gone")
                add("vanish", f, oid, p[1], p[2], sb, note)
        last = now
        prev_frame, prev_cam, prev_key = f, (cx, cy), key

    with open(a.trace) as fh:
        for line in fh:
            if line.startswith("F "):
                flush()
                v = line.split()
                cur = (int(v[1]), int(v[2]), int(v[3]), int(v[4]), int(v[5]), int(v[6]), int(v[7]))
                objs = []
            elif line.startswith("O "):
                v = line.split()
                if len(v) not in (8, 9, 12, 13):
                    continue
                born = float(v[7]) if len(v) in (9, 13) else 0.0
                k = 8 if len(v) in (9, 13) else 7
                box = (int(v[k]), int(v[k + 1]), int(v[k + 2]), int(v[k + 3])) if len(v) >= 12 else None
                objs.append((int(v[1]), v[2], int(v[3], 16), float(v[4]), float(v[5]), float(v[6]), box, born))
    flush()

    by = collections.defaultdict(list)
    for x in findings:
        by[x["what"]].append(x)
    print("%d frames, aspect %.2f (wings %.0f px)" % (frames, a.aspect, side))
    print("fine: " + ", ".join("%s %d" % kv for kv in sorted(ok.items())))
    for what in ("pop", "vanish", "slide", "moves", "jump"):
        xs = by.get(what, [])
        types = collections.Counter("%02x%s" % (x["type"], (" " + name(x["type"])) if name(x["type"]) else "") for x in xs)
        zones = collections.Counter(x["zone"] for x in xs)
        print("%-7s %5d   by kind: %s   where: %s" % (what, len(xs), ", ".join("%s %d" % kv for kv in types.most_common(8)),
                                                     ", ".join("%s %d" % kv for kv in zones.most_common())))
        for x in xs[: a.list]:
            print("    frame %7d  type %02x %-14s %s x %d..%d y %d..%d  %s" % (x["frame"], x["type"], name(x["type"]), x["kind"],
                                                                          x["box"][0], x["box"][2], x["box"][1], x["box"][3],
                                                                          x["note"]))
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.writer(fh)
            w.writerow(["what", "frame", "id", "kind", "type", "x0", "y0", "x1", "y1", "zone", "note"])
            for x in findings:
                w.writerow([x["what"], x["frame"], x["id"], x["kind"], "%02x" % x["type"]] + list(x["box"]) + [x["zone"], x["note"]])
            for (what, f, oid, kind, typ, b) in fine:
                w.writerow([what, f, oid, kind, "%02x" % typ] + list(b) + ["", ""])
    return 1 if any(by.get(k) for k in ("pop", "vanish", "slide", "jump")) else 0


if __name__ == "__main__":
    sys.exit(main())
