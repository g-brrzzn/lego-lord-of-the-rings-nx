"""[GLPROF] render-thread stages per A/B state, and optionally every interval in order.

usage: python tools/glprof_states.py <stdout.log> [--min-draws N] [--max-replay MS] [--list]

Pairs each [GLPROF] line (averages over 60 replays) with the [WORK] line after it (draws per replay), keeps intervals with
N+ draws (the level), and prints the median of each stage per state. `other` is replay time outside every named stage
(preemption, unscoped code). --list prints each interval in order with an approximate replay number: a jump that starts at
one point in time, whatever the state, is a leftover (console gameplay 10: `other` went from ~1 to 20-37 ms after the level
load because the main thread stayed on core 1), not a state's effect.
"""
import argparse, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("log"); ap.add_argument("--min-draws", type=int, default=1900)
ap.add_argument("--max-replay", type=float, default=1e9); ap.add_argument("--list", action="store_true")
a = ap.parse_args()

rows = collections.defaultdict(list)
pending = None; rep = 0
short = lambda s: s.replace("MPSHBIkwregdqn", "") or "-"
for raw in open(a.log, "rb"):
    line = raw.decode("utf-8", "replace").rstrip("\n")
    if line.startswith("[GLPROF] per replay"):
        m = re.search(r"wall=([\d.]+)ms replay=([\d.]+) \(max ([\d.]+), other=([\d.]+)\) \|(.*) ab=(\S+)", line)
        if not m: continue
        st = {k: float(v) for k, v in re.findall(r"(\w+)=([\d.]+)", m.group(5))}
        st.update(wall=float(m.group(1)), replay=float(m.group(2)), max=float(m.group(3)), other=float(m.group(4)))
        pending = (m.group(6), st)
        continue
    if line.startswith("[WORK] per replay") and pending:
        m = re.search(r"nvc0 draws (\d+), vertices ([\d.]+) k.*guest calls (\d+) k", line)
        st = pending[1]
        if m and int(m.group(1)) >= a.min_draws and st["replay"] <= a.max_replay:
            st.update(draws=int(m.group(1)), kverts=float(m.group(2)), kcalls=int(m.group(3)))
            rows[pending[0]].append(st)
            if a.list:
                print(f"~rep {rep:5}  {short(pending[0]):<7} wall {st['wall']:6.1f} replay {st['replay']:6.1f} max {st['max']:7.1f} "
                      f"other {st['other']:6.2f} draws {st['draws']}")
        pending = None
        continue
    m = re.search(r"\breplay (\d{3,6})\b", line)
    if m and line.startswith("["): rep = max(rep, int(m.group(1)))

keys = ["wall", "replay", "other", "upload", "program", "texsrc", "decode", "bind", "state", "draw", "resolve", "plan",
        "units", "loop", "tail", "fence", "swap", "gpuwait", "draws", "kverts", "kcalls"]
print(f"\n{'state':<7}{'n':>3} " + " ".join(f"{k[:7]:>7}" for k in keys))
for s, v in sorted(rows.items()):
    meds = [statistics.median(x.get(k, 0.0) for x in v) for k in keys]
    print(f"{short(s):<7}{len(v):>3} " + " ".join(f"{x:>7.1f}" if x < 1000 else f"{x:>7.0f}" for x in meds))
