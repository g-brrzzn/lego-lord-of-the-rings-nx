"""The main-thread timers' flat table ([TICKFLAT], build 227) folded to a median per A/B state.

usage: python tools/tick_flat.py <stdout.log> [--from-line N] [--tag T] [--top 40] [--min-ticks 30] [--skip-calls 800]

Each window prints, per timed function (any depth), its own time (wall time outside timed callees), its inclusive time (outermost
activations only) and its calls, per tick of the root sub_8277D1D8. A window counts when its [TICKPROF] header has at least
--min-ticks ticks. A function missing from a window (under the print threshold) counts as 0 there. Prints the functions by median
own time, then skip candidates for LSWTCS_TICKPROF_SKIP: at least --skip-calls calls a tick and under 0.5 us of own time a call
(each timed call costs ~0.2 us of main-thread CPU on the console, gameplay 19).
"""
import argparse, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
ap.add_argument("--tag", type=int, default=None)
ap.add_argument("--top", type=int, default=40)
ap.add_argument("--min-ticks", type=int, default=30)
ap.add_argument("--skip-calls", type=float, default=800)
a = ap.parse_args()
states = {}
wins = collections.defaultdict(list)     # tag -> [ {fn: (self, incl, calls)} ]
heads = collections.defaultdict(list)    # tag -> [timed calls a tick]
ticks_ok = False
cur = None
for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay \d+, profile tag (\d+)", line)
    if m:
        states[int(m.group(2))] = m.group(1)
        continue
    if i < a.from_line:
        continue
    m = re.match(r"\[TICKPROF\] window \d+ tag (\d+): (\d+) ticks", line)
    if m:
        ticks_ok = int(m.group(2)) >= a.min_ticks
        continue
    m = re.match(r"\[TICKFLAT\] window \d+ tag (\d+): .*?\| ([\d.]+) timed calls a tick", line)
    if m:
        t = int(m.group(1))
        cur = None
        if ticks_ok and (a.tag is None or t == a.tag):
            cur = {}
            wins[t].append(cur)
            heads[t].append(float(m.group(2)))
        continue
    m = re.match(r"\[TICKFLAT\]  ([0-9A-F]{8}) self ([\d.]+) incl ([\d.]+) \(x([\d.]+)\)", line)
    if m and cur is not None:
        cur[m.group(1)] = (float(m.group(2)), float(m.group(3)), float(m.group(4)))
for t in sorted(wins):
    ws = wins[t]
    fns = set().union(*[w.keys() for w in ws])
    med = {f: tuple(statistics.median(w.get(f, (0.0, 0.0, 0.0))[k] for w in ws) for k in range(3)) for f in fns}
    print(f"tag {t} ({states.get(t, '?')}): {len(ws)} windows, {statistics.median(heads[t]):.0f} timed calls a tick")
    print("  own ms  incl ms  calls a tick  us own a call  function")
    for f in sorted(med, key=lambda f: -med[f][0])[:a.top]:
        s, inc, c = med[f]
        print(f"  {s:6.2f}  {inc:7.2f}  {c:12.1f}  {1000.0 * s / c if c else 0.0:13.2f}  {f}")
    cand = [f for f in med if med[f][2] >= a.skip_calls and 1000.0 * med[f][0] / max(med[f][2], 1e-9) < 0.5]
    cand.sort(key=lambda f: -med[f][2])
    print("  skip candidates (LSWTCS_TICKPROF_SKIP=" + ",".join(cand) + f"): {sum(med[f][2] for f in cand):.0f} calls a tick")
