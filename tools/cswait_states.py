#!/usr/bin/env python3
"""[CSWAIT] per A/B state: one thread's contended critical-section waits in ms a replay, per window and median (recipe 39).

usage: python tools/cswait_states.py <stdout.log> [--from-line N] [--waiter 0] [--cs 83010AB4] [--build231]

Each [CSWAIT] line (build 231 on, printed per A/B window right after [THREADCPU]) sums the window's contended waits by section,
holder and waiter. --cs keeps one section (default the D3D lock 83010AB4; '' = all). --build231: that build divided by the running
replay total instead of the window's replays; the window's count is read from the [THREADCPU] line before it and the ms rescaled.
Gameplay 23 (231p): the main thread on the D3D lock 1.83 ms a replay in the default, +0.50 with &, +0.58 with = (both shown).
"""
import argparse, re, statistics as st
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
ap.add_argument("--waiter", default="0")
ap.add_argument("--cs", default="83010AB4")
ap.add_argument("--build231", action="store_true")
a = ap.parse_args()
cs = re.escape(a.cs) if a.cs else r"[0-9A-F]+"
pat = re.compile(r"CS " + cs + r" holder sid \S+ lr \S+ waiter sid " + re.escape(a.waiter) + r" lr \S+ ([\d.]+) ms")
cum = 0
n = 0
d = defaultdict(list)
for i, l in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    if "[THREADCPU]" in l:
        m = re.search(r": (\d+) replays", l)
        if m:
            n = int(m.group(1))
            cum += n
    elif "[CSWAIT]" in l and i > a.from_line:
        k = (cum / n) if (a.build231 and n) else 1.0
        s = re.search(r"state (\S+):", l).group(1)
        d[s].append(sum(float(x) for x in pat.findall(l)) * k)
for s, v in sorted(d.items()):
    print(f"{s}: n={len(v)} median {st.median(v):.2f} ms a replay; windows " + " ".join(f"{x:.2f}" for x in v))
