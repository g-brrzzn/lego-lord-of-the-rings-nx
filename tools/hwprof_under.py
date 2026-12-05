"""Inclusive hwprof samples per guest function for one thread, optionally only below one function (build 226).

usage: python tools/hwprof_under.py <hwprof.txt> <elf> <thread name> <sched> [--under XXXXXXXX] [--top N] [--min PCT] [--list]

Each sample (weighted by its count) whose band is 2 counts once for every guest function in its chain (pc, lr, return addresses
found on the stack; hwprof keeps 8 frames). --under FN keeps only samples whose chain reaches FN (address without sub_) and only
the frames nearer the leaf than it: the functions below FN, any depth, as far as the chains reach. Shares are of all the thread's
samples; "self" is the leaf share. --list prints only the addresses (for tools/tick_prof_fns.txt). Gameplay 19: the functions
below 82811780 and 825C2D40 (build 226's timer list). Stale return addresses in stack slots can add false frames (recipe 31).
Main thread on the console: thread guest_00000000, sched 0.
"""
import argparse, bisect, collections, re, subprocess
BIN = r"C:\devkitPro\msys2\opt\devkitpro\devkitA64\bin"
ap = argparse.ArgumentParser()
ap.add_argument("hwprof"); ap.add_argument("elf"); ap.add_argument("thread"); ap.add_argument("sched", type=int)
ap.add_argument("--top", type=int, default=80); ap.add_argument("--min", type=float, default=0.0)
ap.add_argument("--under", default=None); ap.add_argument("--list", action="store_true")
a = ap.parse_args()
out = subprocess.run([BIN + r"\aarch64-none-elf-nm.exe", "-n", "--defined-only", a.elf], capture_output=True, text=True).stdout
addrs, names = [], []
for line in out.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        addrs.append(int(p[0], 16)); names.append(p[2])
cache = {}
def sym(x):
    if x in cache: return cache[x]
    i = bisect.bisect_right(addrs, x) - 1
    r = hex(x) if i < 0 else names[i]
    m = re.search(r"sub_([0-9A-F]{8})", r)
    r = m.group(1) if m else r[:60]
    cache[x] = r
    return r
tids = set(); total = 0; inc = collections.Counter(); selfc = collections.Counter(); reached = 0
for line in open(a.hwprof, errors="replace"):
    p = line.split()
    if not p: continue
    if p[0] == "thread" and len(p) >= 5:
        if p[2] == a.thread and int(p[4]) == a.sched: tids.add(int(p[1]))
        continue
    if p[0] != "s" or len(p) < 6: continue
    t, b, n = int(p[1]), int(p[2]), int(p[4])
    if t not in tids or (b & 15) != 2: continue
    fr = [int(x, 16) for x in p[5:] if x != "0"]
    total += n
    if not fr: continue
    syms = [sym(x if i == 0 else x - 4) for i, x in enumerate(fr)]
    if a.under:
        hit = next((i for i, s in enumerate(syms) if s == a.under), None)
        if hit is None: continue
        syms = syms[:hit]
    reached += n
    for s in set(syms): inc[s] += n
    if syms: selfc[syms[0]] += n
print(f"{total} samples, {reached} counted")
shown = 0
for s, n in inc.most_common():
    pct = 100.0 * n / max(total, 1)
    if pct < a.min or shown >= a.top: break
    shown += 1
    if a.list:
        if re.fullmatch(r"[0-9A-F]{8}", s): print(s)
    else:
        print(f"{n:7} {pct:5.2f} %  self {100.0 * selfc[s] / max(total, 1):5.2f} %  {s}")
