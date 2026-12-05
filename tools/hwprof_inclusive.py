"""Inclusive hwprof samples of one function, split by the callee each sample went through (C1 of docs/08-plan-30fps-handheld.md).

usage: python tools/hwprof_inclusive.py <hwprof.txt> <elf> <thread name> <function> [--sched N] [--band N] [--tag N] [--top N]

For each sample of the thread (weighted by its count), the call chain (pc, lr, return addresses found on the stack) is searched
for a frame inside <function> (a guest function as sub_XXXXXXXX, or any symbol substring). The frame just before it, nearer the
leaf, is the callee the sample went through; a sample whose pc is in <function> itself counts as "self". Samples whose chain does
not reach <function> are counted apart ("not reached"): hwprof keeps 8 frames (hw_profiler.cpp kFrames), so deep samples fall
there, and the split is of the reached part only. Stack scanning can also pick up stale return addresses: treat shares as
estimates; the native timers (LSWTCS_TICKPROF, lotr_tick_prof.inc, build 223) give the real split.
"""
import argparse, bisect, collections, re, subprocess

BIN = r"C:\devkitPro\msys2\opt\devkitpro\devkitA64\bin"
ap = argparse.ArgumentParser()
ap.add_argument("hwprof"); ap.add_argument("elf"); ap.add_argument("thread"); ap.add_argument("function")
ap.add_argument("--sched", type=int, default=None, help="only the thread line with this sched id")
ap.add_argument("--band", type=int, default=2); ap.add_argument("--tag", type=int, default=-1)
ap.add_argument("--top", type=int, default=25)
a = ap.parse_args()

out = subprocess.run([BIN + r"\aarch64-none-elf-nm.exe", "-n", "--defined-only", a.elf], capture_output=True, text=True).stdout
addrs, names = [], []
for line in out.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        addrs.append(int(p[0], 16)); names.append(p[2])


def sym(x):
    i = bisect.bisect_right(addrs, x) - 1
    if i < 0:
        return hex(x)
    m = re.search(r"(sub_[0-9A-F]{8})", names[i])
    return (m.group(1) if m else names[i])[:80]


tids = set(); total = 0; reached = 0; self_n = 0
by_child = collections.Counter(); depth_hist = collections.Counter()
for line in open(a.hwprof, errors="replace"):
    p = line.split()
    if not p:
        continue
    if p[0] == "thread" and len(p) >= 5:
        if p[2] == a.thread and (a.sched is None or int(p[4]) == a.sched):
            tids.add(int(p[1]))
        continue
    if p[0] != "s" or len(p) < 6:   # s <thread> <band | tag << 4> <holds turn> <count> <pc> <chain...>
        continue
    t, b, n = int(p[1]), int(p[2]), int(p[4])
    if t not in tids or (a.band >= 0 and (b & 15) != a.band) or (a.tag >= 0 and (b >> 4) != a.tag):
        continue
    fr = [int(x, 16) for x in p[5:] if x != "0"]
    total += n
    if not fr:
        continue
    syms = [sym(x if i == 0 else x - 4) for i, x in enumerate(fr)]
    hit = next((i for i, s in enumerate(syms) if a.function in s), None)
    if hit is None:
        continue
    reached += n
    depth_hist[hit] += n
    if hit == 0:
        self_n += n
    else:
        by_child[syms[hit - 1]] += n

print(f"{total} samples of {a.thread}{'' if a.sched is None else ' sched %d' % a.sched} (band {a.band}, tag {a.tag}); "
      f"{reached} ({100.0 * reached / max(total, 1):.1f} %) have {a.function} in their 8 frames")
print("  frames between the pc and it: " + ", ".join(f"{d}: {n}" for d, n in sorted(depth_hist.items())))
print(f"  self (pc in {a.function}): {self_n} ({100.0 * self_n / max(reached, 1):.1f} % of reached)")
for c, n in by_child.most_common(a.top):
    print(f"  {n:7} {100.0 * n / max(reached, 1):5.1f} % of reached  {c}")
