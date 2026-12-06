#!/usr/bin/env python3
"""[GLGPU] frame parts per A/B state: GPU total, plain draws, clear rectangles, resolves (ms a frame), per window and per state.

Usage: glgpu_parts.py <stdout.log> [--from-line N] [--min-draws 1300] [--base STATE]

[GLGPU] replay N lines carry the frame's GPU time split by kind ("plain 27.38 (1646) ... resolves 9.19 (39) ..."). The state of a
replay comes from the [ABCYCLE] "state S from replay R" lines. Each window's median is one sample; the state's line gives the mean
of its window medians and the difference against the first state with a rough 90 % interval (Welch, normal approximation).
"""
import argparse
import math
import re
import statistics
from collections import defaultdict

AB = re.compile(r"\[ABCYCLE\] state (\S+) from replay (\d+)")
GG = re.compile(r"\[GLGPU\] replay (\d+): GPU ([\d.]+) ms, (\d+) verts \| plain ([\d.]+) \((\d+)\).*?rects ([\d.]+) \((\d+)\).*?"
                r"resolves ([\d.]+) \((\d+)\)")
PARTS = ("gpu", "plain", "rects", "resolves")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--from-line", type=int, default=0)
    ap.add_argument("--min-draws", type=int, default=1300)
    ap.add_argument("--base", help="the state to compare against (default: the first one seen)")
    a = ap.parse_args()
    state, win = None, -1
    per_win = defaultdict(lambda: defaultdict(list))   # (win, state) -> part -> values
    order = []
    for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
        m = AB.search(line)
        if m:
            state = m.group(1)
            win += 1
            continue
        if i < a.from_line or state is None:
            continue
        m = GG.search(line)
        if not m or int(m.group(5)) < a.min_draws:
            continue
        key = (win, state)
        if key not in per_win:
            order.append(key)
        for part, g in zip(PARTS, (2, 4, 6, 8)):
            per_win[key][part].append(float(m.group(g)))
    states = []
    by_state = defaultdict(lambda: defaultdict(list))
    for key in order:
        w, s = key
        if s not in states:
            states.append(s)
        for part in PARTS:
            vals = per_win[key][part]
            if len(vals) >= 2:
                by_state[s][part].append(statistics.median(vals))
    base = a.base if a.base in states else (states[0] if states else None)
    print(f"{'state':<28} {'win':>3} " + " ".join(f"{p:>16}" for p in PARTS))
    for s in states:
        row = f"{s:<28} {len(by_state[s]['gpu']):>3} "
        for p in PARTS:
            v = by_state[s][p]
            if not v:
                row += f"{'-':>16} "
                continue
            mean = statistics.mean(v)
            cell = f"{mean:6.2f}"
            if s != base and len(v) >= 2 and len(by_state[base][p]) >= 2:
                b = by_state[base][p]
                d = mean - statistics.mean(b)
                se = math.sqrt(statistics.variance(v) / len(v) + statistics.variance(b) / len(b))
                cell += f" {d:+5.2f}±{1.645 * se:4.2f}"
            row += f"{cell:>16} "
        print(row)
    print("± = 1.645 standard errors of the difference of window medians (rough: few windows)")


if __name__ == "__main__":
    main()
