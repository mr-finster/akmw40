#!/usr/bin/env python3
"""
    python3 tools/check/pace_report.py FOLDER_OR_pace_log.csv [alexkidd.log]
"""

import csv, math, os, re, statistics, sys
from collections import Counter


def pct(xs, p):
    if not xs:
        return float('nan')
    xs = sorted(xs)
    return xs[min(len(xs) - 1, max(0, int(round(p / 100.0 * (len(xs) - 1)))))]


def load(path):
    rows = []
    with open(path, newline='') as f:
        r = csv.reader(f)
        head = next(r, None)
        if not head:
            return [], []
        for row in r:
            if len(row) < 13 or len(row) > len(head):
                continue
            d = {}
            for k, v in zip(head, row):
                try:
                    d[k] = float(v)
                except ValueError:
                    d[k] = v
            if len(d) == len(head):
                rows.append(d)
    return head, rows


def counted(rows):
    prev_phase = None
    for d in rows:
        n = int(d['lock_n'])
        if n > 0 and prev_phase is not None:
            d['r'] = int(d['due']) * n + int(d['ref_phase']) - prev_phase
        else:
            d['r'] = int(math.floor(d['dt_ms'] * d['refresh'] / 1000.0 + 0.5))
        prev_phase = int(d['ref_phase']) if n > 0 else None


def section(title, rows, log_info, out):
    p = out.append
    if len(rows) < 120:
        p(f"\n== {title}: only {len(rows)} loops counted, too few to say anything")
        return None
    hz = statistics.median(d['refresh'] for d in rows)
    ref = 1000.0 / hz
    secs = sum(d['dt_ms'] for d in rows) / 1000.0
    mins = secs / 60.0
    r = [d['r'] for d in rows]
    newer = 'own_ms' in rows[0]
    p(f"\n== {title}: {len(rows)} loops, {secs:.1f} s, the screen said to be {hz:.2f} Hz")
    near = [d['dt_ms'] for d in rows if 0.75 < d['dt_ms'] / ref < 1.25]
    typical = statistics.median(near) if near else float('nan')
    est = 1000.0 / typical if near else None
    real_hz = None
    link = [d for d in rows if newer and d.get('vsyncs', -1) >= 0]
    if len(link) > 100:
        vs = sum(d['vsyncs'] for d in link)
        real_hz = vs / (sum(d['dt_ms'] for d in link) / 1000.0)
        p(f"- the screen's own refreshes (its display link) over these loops: {real_hz:.3f} a second")
    if log_info.get('link_hz'):
        p(f"- the display link's measured rate in the log: {log_info['link_hz']}")
        try:
            real_hz = float(log_info['link_hz'].split()[0])
        except ValueError:
            pass
    p(f"- loops a second: {len(rows) / secs:.2f}; a typical loop {typical:.3f} ms (by that the screen runs at about "
      f"{est or float('nan'):.2f} Hz)")
    rate = real_hz or est
    if rate and abs(rate - hz) / hz > (0.0004 if real_hz else 0.004):
        p(f"- the screen runs at {rate:.3f} Hz, not the {hz:.2f} SDL says: the log's \"refreshes with no new picture\" "
          f"counts {(hz - rate) * 60.0:+.1f} a minute for that alone, with nothing to see (the game counts what it sees)")
    else:
        rate = None
    cr = Counter(r)
    p("- refreshes the game counted a loop: " + ", ".join(f"{k}: {cr[k]}" for k in sorted(cr)))
    jolts, screen, own, unknown, big = [], [], [], [], []
    for i in range(1, len(rows)):
        if r[i] < 2:
            continue
        nxt = r[i + 1] if i + 1 < len(rows) else None
        if r[i] == 2 and nxt == 0:
            jolts.append(i)
            continue
        if r[i] >= 3:
            big.append(i)
        if newer:
            prev = rows[i - 1]
            if prev['wait_ms'] > 0.5 * ref:
                screen.append(i)
            elif prev['own_ms'] + prev['worker_ms'] > 0.5 * ref:
                own.append(i)
            else:
                unknown.append(i)
        else:
            unknown.append(i)
    misses = len(screen) + len(own) + len(unknown)
    p(f"- hitches the screen had (a refresh with no new picture: a loop counted 2+, the next not 0): {misses} "
      f"({misses / mins:.1f} a minute)")
    if newer and misses:
        p(f"    the loop had waited for the screen (macOS's compositor or the GPU held it): {len(screen)}; the game's own "
          f"work ran late: {len(own)}; neither clear: {len(unknown)}")
    if big:
        p(f"    of them {len(big)} of 3 refreshes or more (a stall)")
    p(f"- the clock's jolts (counted 2 then 0: the picture jumped and stood where the screen likely showed each one in "
      f"time): {len(jolts)} ({len(jolts) / mins:.1f} a minute)")
    if newer and jolts:
        p(f"    the late loop's own work (the second core's waited for too): median "
          f"{statistics.median(rows[i - 1]['own_ms'] + rows[i - 1]['worker_ms'] for i in jolts):.1f} ms (a refresh is {ref:.2f})")
    app_rep = round(secs * hz) - len(rows)
    p(f"- as the log's 5 s line counts it (time x {hz:.0f} less the loops): {app_rep} refreshes with no new picture "
      f"({app_rep / mins:.1f} a minute)")
    if newer:
        own_t = [d['own_ms'] for d in rows]
        wait = [d['wait_ms'] for d in rows]
        wk = [d['worker_ms'] for d in rows]
        p(f"- the loop's own work (not waiting for the screen or the second core): median {statistics.median(own_t):.2f} ms, "
          f"99% under {pct(own_t, 99):.2f}, most {max(own_t):.2f}; over half a refresh: "
          f"{sum(1 for o in own_t if o > 0.5 * ref)}")
        p(f"- waiting for the second core's picture: median {statistics.median(wk):.2f} ms, 99% under {pct(wk, 99):.2f}, "
          f"most {max(wk):.2f}")
        p(f"- the wait for the window's picture: median {statistics.median(wait):.2f} ms, 1% under {pct(wait, 1):.2f}, "
          f"99% under {pct(wait, 99):.2f} (most of a refresh: the game ahead of the screen, as it should be; near 0 "
          f"most of the time: the GPU or the game can't keep up)")
        top = sorted(range(len(rows)), key=lambda i: -rows[i]['own_ms'])[:5]
        p("    the 5 slowest loops (own ms = events + game + drawing less its wait - second core waited): " +
          "; ".join(f"{rows[i]['own_ms']:.1f} = {rows[i]['events_ms']:.1f} + {rows[i]['game_ms']:.1f} + "
                    f"{max(0.0, rows[i]['draw_ms'] - rows[i]['wait_ms']):.1f} - {rows[i]['worker_ms']:.1f}" for i in top))
        ph = [d['phase_ms'] for d in rows if d.get('phase_ms', -1) >= 0]
        if len(ph) > 100:
            p(f"- where in the refresh the loops start (ms after the screen's refresh): median {statistics.median(ph):.2f}, "
              f"5% {pct(ph, 5):.2f}, 95% {pct(ph, 95):.2f}")
        vsr = [(d['vsyncs'], d['r']) for d in rows if d.get('vsyncs', -1) >= 0]
        if len(vsr) > 100:
            off = sum(1 for v, c in vsr if v != c)
            p(f"- loops whose counted refreshes differ from the screen's own between them: {off} of {len(vsr)} "
              f"(jitter pairs +1/-1 are harmless when the count didn't move: the jolts above are the ones that did)")
    sl = [d['slew'] for d in rows if 'slew' in d]
    if sl and any(x > 0 for x in sl):
        took = sum(1 for a, b in zip(sl, sl[1:]) if b > a + 0.5)
        behind = sum(1 for x in sl if x > 0)
        p(f"- AK_PACE_SLEW: {took} misses taken up as a held refresh only (no double step), the picture behind the clock "
          f"in {behind} loops ({100.0 * behind / len(sl):.1f}%), at most {max(sl):.2f} of a refresh")
    ph = [d for d in rows if 'pic_hz' in d and 'new' in d]
    if ph:
        hz = Counter(round(d['pic_hz'], 2) for d in ph).most_common(1)[0][0]
        new = sum(1 for d in ph if d['new'] > 0.5)
        p(f"- frame rate: pictures at {hz:g} a second ({'the screen' + chr(39) + 's own' if abs(hz - ph[0]['refresh']) < 0.01 else '60 (original) chosen'}), "
          f"{new} new pictures in {len(ph)} loops, the one before shown again in {len(ph) - new} by choice")
    ev =sorted(jolts + screen + own + unknown)
    if len(ev) >= 4:
        times, acc = [], 0.0
        for d in rows:
            acc += d['dt_ms']
            times.append(acc)
        gaps = [times[b] - times[a] for a, b in zip(ev, ev[1:])]
        g = Counter(int(round(x / 250.0)) * 250 for x in gaps)
        common = g.most_common(3)
        p("- time between hitches (to 0.25 s): " + ", ".join(f"{k / 1000:.2f} s x{v}" for k, v in common) +
          f" (median {statistics.median(gaps) / 1000:.2f} s)")
        if common and len(gaps) >= 6 and common[0][1] >= 0.5 * len(gaps):
            p(f"    a steady beat: most hitches {common[0][0] / 1000:.2f} s apart, something periodic")
    return {'mins': mins, 'misses': misses, 'jolts': len(jolts), 'screen': len(screen), 'own': len(own), 'hz': hz,
            'rate': rate}


def read_log(path):
    info = {'lines': []}
    if not path or not os.path.exists(path):
        return info
    keys = ('display:', 'window:', 'graphics:', 'frames in flight', 'SDL ', 'mac screen', 'mac layer', 'display link: counting',
            'display link: none', 'pacing:', 'pictures built a frame ahead', 'pictures waited for again', 'picture drawn at',
            'picture back to', 'picture kept smaller', 'system:', 'first window', 'AK_QUIT_AFTER', 'a frame ahead kept')
    for line in open(path, errors='replace'):
        s = line.rstrip('\n')
        body = s[10:].lstrip() if len(s) > 10 else s
        if any(body.startswith(k) or k in body[:60] for k in keys):
            info['lines'].append(s)
        m = re.search(r'display link: the screen measured at ([\d.]+) Hz \(nominal ([\d.]+)', s)
        if m:
            info['link_hz'] = f"{m.group(1)} Hz (nominal {m.group(2)})"
    return info


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    a = sys.argv[1]
    if os.path.isdir(a):
        csvp, logp = os.path.join(a, 'pace_log.csv'), os.path.join(a, 'alexkidd.log')
    else:
        csvp = a
        logp = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(a) or '.', 'alexkidd.log')
    head, rows = load(csvp)
    info = read_log(logp)
    out = [f"pace report: {csvp}"]
    if info['lines']:
        out.append("\nfrom the log:")
        out += ["  " + l for l in info['lines'][:40]]
    if not rows:
        out.append("no loops in the pace log")
        print("\n".join(out))
        return
    newer = 'own_ms' in head
    counted(rows)

    def ok(d):
        if d['vsync'] != 1 or d['dt_ms'] <= 0 or d['dt_ms'] > 100:
            return False
        if newer and (d['play'] != 1 or d['clock'] != 0 or (int(d['state']) & 0x0f) <= 1):
            return False
        return True
    use = [d for d in rows if ok(d)]
    res = []
    if newer:
        for fs, title in ((0, 'windowed'), (1, 'fullscreen')):
            part = [d for d in use if int(d['fullscreen']) == fs]
            if part:
                res.append((title, section(title, part, info, out)))
    else:
        res.append(('the whole log', section('the whole log', use, info, out)))
    if newer:
        clock = sum(1 for d in rows if d['clock'] == 1)
        if clock:
            out.append(f"\nloops paced by the clock (presents not held to the screen's refreshes: VRR, or vsync off): {clock}")
    out.append("\nin short:")
    if not any(s for _, s in res):
        out.append(f"- nothing to judge: of {len(rows)} loops {len(use)} were play or the attract demo paced by the screen's "
                   f"refreshes (the title, menus, a hidden window, clock pacing and stalls are left out)")
    for title, s in res:
        if not s:
            continue
        m, words = s['mins'], []
        if s['misses'] / m < 3 and s['jolts'] / m < 3:
            words.append("smooth: under 3 hitches a minute")
        if s['jolts'] / m >= 3:
            words.append(f"{s['jolts'] / m:.0f} a minute are the game's own count fooled by a loop's timing (the clock's "
                         f"jolts): AK_PACE_QUEUE=1 is made for those, compare a run with it")
        if s['screen'] / m >= 3:
            words.append(f"{s['screen'] / m:.0f} a minute the screen showed no new picture while the game sat waiting for it: "
                         f"macOS's compositor or the GPU (other apps, a scaled display mode, the window's size); "
                         f"windowed against fullscreen shows which")
        if s['own'] / m >= 3:
            words.append(f"{s['own'] / m:.0f} a minute the game's own work ran over a refresh: the slowest loops above say where")
        if s['rate']:
            words.append(f"the screen really runs at {s['rate']:.2f} Hz (SDL says {s['hz']:.2f}): harmless, but the log's "
                         f"\"no new picture\" counts it")
        if not words:
            words.append(f"{s['misses'] / m:.1f} hitches and {s['jolts'] / m:.1f} jolts a minute")
        out.append(f"- {title}: " + "; ".join(words))
    print("\n".join(out))


if __name__ == '__main__':
    main()
