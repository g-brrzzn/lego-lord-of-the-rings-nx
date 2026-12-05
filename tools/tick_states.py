"""[TICKPROF] (C1, LSWTCS_TICKPROF=1) per profile tag: medians of the root's wall and CPU ms a tick and of each first-level part's
wall and CPU ms a tick, over windows of --min-secs or more from a given stdout line on.

usage: python tools/tick_states.py <stdout.log> [--from-line N] [--min-secs 4.5] [--min-ticks 30]

The tag is the A/B state's profile tag (`[ABCYCLE] state X from replay R, profile tag T`); a window that a state change cut short
is left out by --min-secs. Gameplay 18: the root sub_8277D1D8 covered 100 % of main's wall time; 82769148 and 82496408 > 82495BA8
held ~95 % of its CPU at every scale.
"""
import argparse, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
ap.add_argument("--min-secs", type=float, default=4.5)
ap.add_argument("--min-ticks", type=int, default=30)   # build 224, letter V: the window after the timers stop holds a few ticks
a = ap.parse_args()
tags = {}
root = collections.defaultdict(list)
parts = collections.defaultdict(lambda: collections.defaultdict(list))
tag = None
for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay \d+, profile tag (\d+)", line)
    if m:
        tags[int(m.group(2))] = m.group(1)
        continue
    m = re.match(r"\[TICKPROF\] window (\d+) tag (\d+): (\d+) ticks over ([\d.]+) s, ([\d.]+) ms each \(CPU ([\d.]+)\), ([\d.]+) %", line)
    if m:
        tag = int(m.group(2)) if i >= a.from_line and float(m.group(4)) >= a.min_secs and int(m.group(3)) >= a.min_ticks else None
        if tag is not None:
            root[tag].append((float(m.group(5)), float(m.group(6)), float(m.group(7))))
        continue
    if tag is not None:
        m = re.match(r"\[TICKPROF\]  ([0-9A-F]{8}) ([\d.]+) \(x([\d.]+), CPU ([\d.]+)\)", line)
        if m:
            parts[tag][m.group(1)].append((float(m.group(2)), float(m.group(4))))
for t in sorted(root):
    r = root[t]
    print(f"tag {t} ({tags.get(t, '?')}): {len(r)} windows, frame {statistics.median(x[0] for x in r):.1f} ms "
          f"(CPU {statistics.median(x[1] for x in r):.1f}), {statistics.median(x[2] for x in r):.0f} % of the wall in the root")
    for fn, v in sorted(parts[t].items(), key=lambda kv: -statistics.median(x[1] for x in kv[1])):
        if len(v) >= max(1, len(r) // 2):
            print(f"    {fn}  wall {statistics.median(x[0] for x in v):6.2f}  CPU {statistics.median(x[1] for x in v):6.2f}  ({len(v)} windows)")
