"""Per A/B state medians of [GLSPAN] (GPU ms a frame: swap-to-swap, draws..present, idle gap; the p50 of each 60-frame line) and
of [THREADCPU] (CPU ms a replay per thread), from stdout.log, from a given stdout line on (the script's end: the still view).

usage: python tools/span_states.py <stdout.log> [--from-line N] [--threads name/sched,...]

The state of a [GLSPAN] line is the last `[ABCYCLE] state X` line before it; [THREADCPU] lines name their state. Gameplay 18
(A1): the GPU's draws..present fell with the scale while swap-to-swap did not and the idle gap grew: the frame was held by the
CPU (recipe 30).
"""
import argparse, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("--from-line", type=int, default=0)
ap.add_argument("--threads", default="render/-1,guest_00000000/0,guest_82D1CB50/1,guest_8244C688/7,mesa_worker/-1,guest_82CD4B40/10")
a = ap.parse_args()
names = a.threads.split(",")
state = None
span = collections.defaultdict(lambda: collections.defaultdict(list))
cpu = collections.defaultdict(lambda: collections.defaultdict(list))
for i, line in enumerate(open(a.log, encoding="utf-8", errors="replace"), 1):
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay (\d+)", line)
    if m:
        state = m.group(1)
        continue
    if i < a.from_line or state is None:
        continue
    if line.startswith("[GLSPAN]"):
        for k, v in re.findall(r"(swap-to-swap|draws\.\.present|idle gap) ([\d.]+)/", line):
            span[state][k].append(float(v))
    m = re.match(r"\[THREADCPU\] state (\S+): (\d+) replays, CPU ms per replay \(name/scheduler id\): (.*?) \|", line)
    if m:
        for name, v in re.findall(r"(\S+) ([\d.]+)", m.group(3)):
            cpu[m.group(1)][name].append(float(v))


def med(v):
    return statistics.median(v) if v else float("nan")


print("[GLSPAN] medians of the lines' p50, ms")
for s in sorted(span):
    d = span[s]
    print(f"  {s:28} n={len(d['draws..present']):3}  swap-to-swap {med(d['swap-to-swap']):5.1f}  draws..present "
          f"{med(d['draws..present']):5.1f}  idle gap {med(d['idle gap']):5.1f}")
print("[THREADCPU] medians, CPU ms a replay")
print("  " + " " * 28 + " ".join(f"{n[:16]:>17}" for n in names))
for s in sorted(cpu):
    print(f"  {s:28}" + " ".join(f"{med(cpu[s][n]):17.2f}" for n in names) + f"   (n={max(len(v) for v in cpu[s].values())})")
