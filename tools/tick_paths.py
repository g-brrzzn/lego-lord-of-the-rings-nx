"""[TICKPROF] calling-context tree (build 224, lotr_tick_prof.inc) per profile tag: the median over windows of each path's wall ms a
tick, calls a tick and self ms, printed as an indented tree.

usage: python tools/tick_paths.py <stdout.log> [--from-line N] [--min-secs 4.5] [--min-ticks 30] [--tag T] [--min-ms 0.3]
                                   [--self-top 30]

Lines read: the window header ("[TICKPROF] window W tag T: ..."), first-level nodes ("[TICKPROF]  <fn> <ms> (x<calls>, CPU <ms>)
self <ms>") and deeper nodes ("[TICKPROF]   d<depth> <fn1>><fn2>>...><fn> <ms> (x<calls>) self <ms>"). A node not printed in a window
(under 0.2 ms a tick there) counts as 0 in that window's median. With the A/B letter V, the window after a state that turned
the timers off still holds the few ticks that ran before they stopped: --min-ticks leaves those out (run 379). Menus and level
differ: start at a line inside the level (--from-line). --self-top: the paths with the most self time (wall time outside their
timed callees: their own code and untimed callees), the places to look at first.
"""
import argparse, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
ap.add_argument("--min-secs", type=float, default=4.5)
ap.add_argument("--min-ticks", type=int, default=30)
ap.add_argument("--tag", type=int, default=None)
ap.add_argument("--min-ms", type=float, default=0.3)
ap.add_argument("--self-top", type=int, default=30)
a = ap.parse_args()

states = {}
wins = collections.defaultdict(list)   # tag -> [ {path: (ms, calls, self, cpu)} ]
head = {}                              # tag -> [(frame ms, cpu ms, timed calls)]
cur = None
for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay \d+, profile tag (\d+)", line)
    if m:
        states[int(m.group(2))] = m.group(1)
        continue
    m = re.match(r"\[TICKPROF\] window \d+ tag (\d+): (\d+) ticks over ([\d.]+) s, ([\d.]+) ms each \(CPU ([\d.]+)\).*?\| ([\d.]+) timed calls", line)
    if m:
        t = int(m.group(1))
        cur = None
        if i >= a.from_line and float(m.group(3)) >= a.min_secs and int(m.group(2)) >= a.min_ticks and (a.tag is None or a.tag == t):
            cur = {}
            wins[t].append(cur)
            head.setdefault(t, []).append((float(m.group(4)), float(m.group(5)), float(m.group(6))))
        continue
    if cur is None:
        continue
    m = re.match(r"\[TICKPROF\]  ([0-9A-F]{8}) ([\d.]+) \(x([\d.]+), CPU ([\d.]+)\) self ([\d.]+)", line)
    if m:
        cur[(m.group(1),)] = (float(m.group(2)), float(m.group(3)), float(m.group(5)), float(m.group(4)))
        continue
    m = re.match(r"\[TICKPROF\]   d\d+ (\S+) ([\d.]+) \(x([\d.]+)\) self ([\d.]+)", line)
    if m:
        cur[tuple(m.group(1).split(">"))] = (float(m.group(2)), float(m.group(3)), float(m.group(4)), None)

for t in sorted(wins):
    ws = wins[t]
    h = head[t]
    print(f"tag {t} ({states.get(t, '?')}): {len(ws)} windows, frame {statistics.median(x[0] for x in h):.1f} ms "
          f"(CPU {statistics.median(x[1] for x in h):.1f}), {statistics.median(x[2] for x in h):.0f} timed calls a tick")
    paths = set().union(*[w.keys() for w in ws])
    med = {}
    for p in paths:
        vals = [w.get(p, (0.0, 0.0, 0.0, None)) for w in ws]
        cpu = [v[3] for v in vals if v[3] is not None]
        med[p] = (statistics.median(v[0] for v in vals), statistics.median(v[1] for v in vals), statistics.median(v[2] for v in vals),
                  statistics.median(cpu) if cpu else None)
    kids = collections.defaultdict(list)
    for p in med:
        kids[p[:-1]].append(p)

    def show(p, depth):
        ms, calls, self_ms, cpu = med[p]
        if ms < a.min_ms:
            return
        extra = f", CPU {cpu:.2f}" if cpu is not None else ""
        print(f"  {'  ' * (depth - 1)}{p[-1]}  {ms:6.2f} ms (x{calls:.1f}{extra}) self {self_ms:.2f}")
        for c in sorted(kids[p], key=lambda q: -med[q][0]):
            show(c, depth + 1)

    for p in sorted(kids[()], key=lambda q: -med[q][0]):
        show(p, 1)
    print(f"  most self time (path: self ms a tick, wall ms, calls a tick):")
    for p in sorted(med, key=lambda q: -med[q][2])[:a.self_top]:
        print(f"    {med[p][2]:6.2f}  {med[p][0]:6.2f}  x{med[p][1]:<8.1f} {'>'.join(p)}")
