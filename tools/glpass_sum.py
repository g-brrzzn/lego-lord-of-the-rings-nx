#!/usr/bin/env python3
"""GPU time per pass, averaged over a run's logged replays ([GLPASS] lines).

Usage: glpass_sum.py <stdout.log> [--from REPLAY] [--to REPLAY] [--top N] [--by index|sig]

Each [GLPASS] line is one pass of one logged replay: its draw time and its resolve time (GPU timestamps; a stamp holds
everything since the previous one, so a short pass's cost can land in the next one: recipe 24). Passes are grouped by
their index in the replay (default) or by their target signature (pitch, msaa, c0, c1, nrt, depth base), and the table
gives the mean draw and resolve ms a replay, draws and vertices, sorted by total time.
"""
import argparse
import re
import statistics
from collections import defaultdict

PAT = re.compile(r"\[GLPASS\] replay (\d+) pass (\d+): pitch (\d+) msaa (\d+) c0 (\S+) c1 (\S+) nrt (\d+) d (\S+) \| "
                 r"draws (\d+)/(\d+)/(\d+)/(\d+) verts (\d+) \| draw ([\d.]+) ms [\d.]+ Mpx \| resolves (\d+) ([\d.]+) ms to (\S+) fmt (\d+)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--from", dest="lo", type=int, default=0)
    ap.add_argument("--to", dest="hi", type=int, default=1 << 62)
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--by", choices=["index", "sig"], default="index")
    a = ap.parse_args()
    rows = defaultdict(lambda: defaultdict(list))   # key -> field -> per-replay values
    replays = defaultdict(lambda: [0.0, 0.0, 0])
    sigs = {}
    for line in open(a.log, encoding="utf-8", errors="replace"):
        m = PAT.search(line)
        if not m:
            continue
        rep, idx = int(m.group(1)), int(m.group(2))
        if not (a.lo <= rep <= a.hi):
            continue
        sig = "p%s m%s c0 %s c1 %s n%s d %s" % m.group(3, 4, 5, 6, 7, 8)
        key = idx if a.by == "index" else sig
        d, r = float(m.group(14)), float(m.group(16))
        draws = sum(int(m.group(i)) for i in (9, 10, 11, 12))
        rows[key][rep].append((d, r, draws, int(m.group(13)), int(m.group(15)), m.group(17)))
        sigs.setdefault(key, sig)
        replays[rep][0] += d
        replays[rep][1] += r
        replays[rep][2] += 1
    n = len(replays)
    if not n:
        print("no [GLPASS] lines in range")
        return
    tot_d = statistics.mean(v[0] for v in replays.values())
    tot_r = statistics.mean(v[1] for v in replays.values())
    print(f"{n} replays ({min(replays)}..{max(replays)}), passes a replay {statistics.mean(v[2] for v in replays.values()):.1f}; "
          f"draw {tot_d:.2f} ms + resolves {tot_r:.2f} ms = {tot_d + tot_r:.2f} ms a replay (sum of stamps)")
    out = []
    for key, per in rows.items():
        dd = sum(sum(x[0] for x in v) for v in per.values()) / n
        rr = sum(sum(x[1] for x in v) for v in per.values()) / n
        dr = sum(sum(x[2] for x in v) for v in per.values()) / n
        vt = sum(sum(x[3] for x in v) for v in per.values()) / n
        rs = sum(sum(x[4] for x in v) for v in per.values()) / n
        dst = sorted({x[5] for v in per.values() for x in v})
        out.append((dd + rr, dd, rr, dr, vt, rs, len(per), key, dst))
    out.sort(reverse=True)
    print(f"{'key':>5} {'ms':>6} {'draw':>6} {'resolv':>6} {'draws':>6} {'kverts':>7} {'res':>4} {'seen':>4}  signature / resolve dest")
    for t, dd, rr, dr, vt, rs, seen, key, dst in out[:a.top]:
        k = str(key) if a.by == "index" else "-"
        print(f"{k:>5} {t:6.2f} {dd:6.2f} {rr:6.2f} {dr:6.0f} {vt / 1000:7.0f} {rs:4.1f} {seen:4d}  {sigs[key]} -> {','.join(dst)[:40]}")


if __name__ == "__main__":
    main()
