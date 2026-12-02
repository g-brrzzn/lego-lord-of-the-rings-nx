"""Per A/B state means of the console's [CLOCK] gpu_load and [GLGPU] GPU ms, from stdout.log, after a given replay.

    python tools/state_metrics.py <run dir> [--from-replay N]

The state is the last `[ABCYCLE] state X from replay R` line before each sample (stdout order). Gameplay 12: tells whether a
faster state became GPU-bound (handheld, GPU 460.8 MHz).
"""
import argparse, re, statistics, collections, pathlib

ap = argparse.ArgumentParser()
ap.add_argument("run")
ap.add_argument("--from-replay", type=int, default=0)
a = ap.parse_args()
p = next(pathlib.Path(a.run).rglob("stdout.log"))
state, replay = None, 0
load, gpu = collections.defaultdict(list), collections.defaultdict(list)
for line in p.open(encoding="utf-8", errors="replace"):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay (\d+)", line)
    if m:
        state, replay = m.group(1), int(m.group(2)); continue
    if replay < a.from_replay or state is None:
        continue
    m = re.search(r"gpu_load=([\d.]+)%", line)
    if line.startswith("[CLOCK]") and m:
        load[state].append(float(m.group(1)))
    m = re.match(r"\[GLGPU\] replay \d+: GPU ([\d.]+) ms", line)
    if m:
        gpu[state].append(float(m.group(1)))
for s in sorted(set(load) | set(gpu)):
    l, g = load.get(s, []), gpu.get(s, [])
    print(f"{s:24s} gpu_load n {len(l):3d} mean {statistics.mean(l) if l else 0:5.1f} %   [GLGPU] n {len(g):3d} p50 {statistics.median(g) if g else 0:6.1f} ms")
