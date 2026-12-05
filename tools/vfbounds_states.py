"""Vertex over-reads ([VFBOUNDS], LSWTCS_VFBOUNDS_EVERY=1) and the stretched-triangle fix's counter ([VSIMEM]) per A/B state.

usage: python tools/vfbounds_states.py <stdout.log> [--from-line N]

Each `[VFBOUNDS] frame F: ... N read past a fetch size ... | frames with over-reads A of B` line is a frame (with every-frame mode
on, frames with over-reads print up to 200 times, then only every 3000 checked frames). The state of a line is the last
`[ABCYCLE] state X` before it. Prints per state: frames with over-reads seen and over-reading draws, and the running totals
(A of B) at the first and last line, whose difference over the run is the rate. `[VSIMEM]` lines (build 225: letter 0 or
LSWTCS_VSIMEM=1; every 1,000,000 draws checked) give draws that ran a VS slot whose bytes changed after its IM_LOAD.
Build 225 (letter 0, the IM_LOAD's copy, from the side session's LSWTCS_VSIMEM).
"""
import argparse, collections, re

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
a = ap.parse_args()
state = "?"
over_frames = collections.Counter()
over_draws = collections.Counter()
windows = collections.Counter()
last_total = None
vsimem = []
for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay", line)
    if m:
        state = m.group(1)
        if i >= a.from_line:
            windows[state] += 1
        continue
    if i < a.from_line:
        continue
    m = re.match(r"\[VFBOUNDS\] frame (\d+): (\d+) indexed draws checked, (\d+) read past .* frames with over-reads (\d+) of (\d+)", line)
    if m:
        n = int(m.group(3))
        if n:
            over_frames[state] += 1
            over_draws[state] += n
        last_total = (int(m.group(4)), int(m.group(5)))
        continue
    m = re.match(r"\[VSIMEM\] (\d+) draws checked: (\d+) ran a VS slot whose bytes changed after its IM_LOAD \(([^)]*)\)", line)
    if m:
        vsimem.append((state, int(m.group(1)), int(m.group(2)), m.group(3)))
print(f"windows per state: {dict(windows)}")
for s in sorted(set(windows) | set(over_frames)):
    print(f"  {s}: {over_frames[s]} frames with over-reads printed, {over_draws[s]} over-reading draws")
if last_total:
    print(f"  run totals at the last line: frames with over-reads {last_total[0]} of {last_total[1]} checked "
          f"(lines stop after 200 such frames but for every 3000th)")
for s, chk, chg, how in vsimem:
    print(f"  [VSIMEM] in {s}: {chk} draws checked, {chg} ran a changed slot ({how})")
