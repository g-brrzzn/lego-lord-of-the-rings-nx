"""Per A/B window GPU time against the window's draw count, in time order, and a draws-matched comparison per state.

Usage: glgpu_windows.py <stdout.log> [--min-draws 1300] [--base STATE]

Free play moves through scenes of very different weight, so a state's mean GPU time mostly says where the player was (242p
combined test, 7 December 2026: every letter looked 7-17 ms "worse" than the default, whose 3 windows fell in light scenes). This
prints each window's median GPU ms, median draws and GPU ms per 1000 draws, then per state the mean of GPU ms per 1000 draws and the
difference against the base with a rough 90 % interval (Welch, normal approximation). GPU per draw is still only a proxy: it
assumes a letter does not change the draw count itself (check the draws column; a cut that removes draws shows there).
Reads [GLGPU] replay lines and [ABCYCLE] "state S from replay R" lines. docs/06-analysis-recipes.md recipe 46.
"""
import argparse
import math
import re
import statistics
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--min-draws", type=int, default=1300)
ap.add_argument("--base", default=None)
a = ap.parse_args()

re_cyc = re.compile(r"\[ABCYCLE\] state (\S*) from replay (\d+)")
re_gpu = re.compile(r"\[GLGPU\] replay (\d+): GPU ([\d.]+) ms.*?\| plain [\d.]+ \((\d+)\) points [\d.]+ \((\d+)\) rects [\d.]+ \((\d+)\) quads [\d.]+ \((\d+)\)")

windows = []   # [state, start replay, [(gpu, draws)]]
with open(a.log, "rb") as f:
    for raw in f:
        line = raw.decode("utf-8", "replace")
        m = re_cyc.search(line)
        if m:
            windows.append([m.group(1), int(m.group(2)), []])
            continue
        m = re_gpu.search(line)
        if m and windows:
            draws = sum(int(m.group(i)) for i in range(3, 7))
            if draws >= a.min_draws:
                windows[-1][2].append((float(m.group(2)), draws))

print(f"{'state':30} {'replay':>7} {'n':>4} {'gpu ms':>7} {'draws':>6} {'ms/1k draws':>11}")
per = defaultdict(list)
for st, r, xs in windows:
    if len(xs) < 5:
        continue
    g = statistics.median(x[0] for x in xs)
    d = statistics.median(x[1] for x in xs)
    k = 1000.0 * g / d
    per[st].append(k)
    print(f"{st:30} {r:7d} {len(xs):4d} {g:7.2f} {d:6.0f} {k:11.2f}")

base = a.base if a.base is not None else (windows[0][0] if windows else "")
print(f"\nper state, GPU ms per 1000 draws (base {base!r}):")
bk = per.get(base, [])
for st, ks in per.items():
    mean = statistics.mean(ks)
    line = f"{st:30} n {len(ks):2d}  {mean:6.2f}"
    if st != base and len(ks) > 1 and len(bk) > 1:
        diff = mean - statistics.mean(bk)
        se = math.sqrt(statistics.variance(ks) / len(ks) + statistics.variance(bk) / len(bk))
        line += f"  {100 * diff / statistics.mean(bk):+6.1f} %  (90 %: {100 * (diff - 1.645 * se) / statistics.mean(bk):+.1f} to {100 * (diff + 1.645 * se) / statistics.mean(bk):+.1f} %)"
    print(line)
