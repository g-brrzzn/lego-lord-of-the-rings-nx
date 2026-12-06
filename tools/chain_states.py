#!/usr/bin/env python3
"""Medians of the [CHAIN] spans per A/B state, from a line on (recipe 37: who holds the frame).

usage: python tools/chain_states.py <stdout.log> [--from-line N]

Each [CHAIN] line covers 60 level frames of one state: swap-to-swap, the game's span (posted..next swap), the wait for the previous
frame, the render thread's replay, present+swap, swap..done, and how many frames found the render thread idle when the game posted.
If "render idle when posted" is ~100 % and the game's span equals swap-to-swap, the game side (the main thread and what it waits on)
sets the frame, not the replay or the GPU. Gameplay 22: 49.5 ms swap-to-swap, game 49.2, idle 60/60 in every state.
"""
import argparse, re, statistics as st
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
a = ap.parse_args()
keys = [("s2s", r"swap-to-swap"), ("game", r"game \(posted\.\.next swap\)"), ("waitprev", r"wait for previous frame"),
        ("replay", r"replay"), ("present", r"present\+swap"), ("swapdone", r"swap\.\.done")]
d = defaultdict(lambda: defaultdict(list))
for i, l in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    if i <= a.from_line or "[CHAIN]" not in l:
        continue
    m = re.search(r"ab=(\S+)", l)
    if not m:
        continue
    ab = m.group(1)
    for name, k in keys:
        m = re.search(k + r" ([\d.]+)/([\d.]+)", l)
        if m:
            d[ab][name].append(float(m.group(1)))
    m = re.search(r"render idle when posted (\d+)/(\d+)", l)
    if m:
        d[ab]["idle"].append(int(m.group(1)) / int(m.group(2)))
for ab, v in sorted(d.items()):
    print(ab, len(v["s2s"]), "  ".join(f"{k} {st.median(x):.2f}" for k, x in v.items()))
