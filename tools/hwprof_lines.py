#!/usr/bin/env python3
"""Runtime hot lines of one or more threads from hwprof.txt: leaf samples by source line (addr2line), and for library leaves
(memmove, memcmp, memset, memchr, XXH3) the calling line one frame up. 7 December 2026 (246p-sync: where the turn's walk and record
spend, sched 1 + sched 7).

usage: python tools/hwprof_lines.py <run folder> --elf <elf> [--sched 1,7] [--state NAME] [--band 2] [--top 40] [--fn SUBSTR]

--fn keeps only leaves whose function name contains SUBSTR (e.g. pm4_extract_ib). Shares are of all samples of the chosen threads
(blocked included), so they compare with tools/hwprof_classes.py. Guest code (generated sub_ functions) is one row.
"""
import argparse
import bisect
import collections
import re
import subprocess
from pathlib import Path

BIN = "C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/"
LIB = ("memmove", "memcpy", "memcmp", "memset", "memchr", "XXH3", "XXH64", "__memcpy", "__memset")

ap = argparse.ArgumentParser()
ap.add_argument("run", type=Path)
ap.add_argument("--elf", type=Path, required=True)
ap.add_argument("--sched", default="1,7")
ap.add_argument("--state")
ap.add_argument("--band", type=int, default=2)
ap.add_argument("--top", type=int, default=40)
ap.add_argument("--fn")
ap.add_argument("--inner", action="store_true", help="name lines by the innermost inlined frame (default: the real function's line)")
a = ap.parse_args()

out = subprocess.run([BIN + "aarch64-none-elf-nm.exe", "-n", "--defined-only", str(a.elf)], capture_output=True, text=True,
                     check=True).stdout
addrs, names = [], []
for l in out.splitlines():
    p = l.split()
    if len(p) == 3 and p[1] in "tTwW":
        addrs.append(int(p[0], 16)); names.append(p[2])


def fname(pc):
    i = bisect.bisect_right(addrs, pc) - 1
    return names[i] if i >= 0 else hex(pc)


tags = None
if a.state:
    txt = (a.run / "stdout.log").read_text(errors="replace")
    tags = {int(m[2]) for m in re.finditer(r"\[ABCYCLE\] state (\S+) from replay \d+, profile tag (\d+)", txt) if m[1] == a.state}
want = set(a.sched.split(","))
tids = set()
total = 0
leaf = collections.Counter()      # pc -> weight
caller = collections.Counter()    # (lib name, caller pc) -> weight
for l in open(a.run / "hwprof.txt", errors="replace"):
    p = l.split()
    if not p:
        continue
    if p[0] == "thread" and len(p) > 4 and p[4] in want:
        tids.add(int(p[1]))
    elif p[0] == "s" and int(p[1]) in tids:
        band = int(p[2])
        if band & 15 != a.band or (tags is not None and band >> 4 not in tags):
            continue
        w = int(p[4]); total += w
        pc = int(p[5], 16)
        leaf[pc] += w
        n = fname(pc)
        if any(n.startswith(x) or x in n for x in LIB) and len(p) > 6 and int(p[6], 16) > 4:
            caller[(n, int(p[6], 16))] += w

pcs = [pc for pc in leaf if not a.fn or a.fn in fname(pc)]
pcs = [pc for pc in pcs if not re.match(r"(__imp__)?sub_[0-9A-F]+$|_Z\d+sub_", fname(pc))]


def lines_of(pcs_in):
    pcs_in = sorted(set(pcs_in))
    if not pcs_in:
        return {}
    # -i: inline chains; each address's block ends where the next address's output starts (-a prints the address first). The
    # outermost frame (last pair) is the real function and its line the call site inside it; with --inner the innermost.
    res = subprocess.run([BIN + "aarch64-none-elf-addr2line.exe", "-e", str(a.elf), "-a", "-f", "-C", "-i"] + [hex(x) for x in pcs_in],
                         capture_output=True, text=True, check=True).stdout.splitlines()
    m, i, k = {}, 0, -1
    blocks = []
    for l in res:
        if re.match(r"^0x[0-9a-f]+$", l):
            blocks.append([])
        else:
            blocks[-1].append(l)
    for pc, b in zip(pcs_in, blocks):
        pairs = [(b[j], b[j + 1]) for j in range(0, len(b) - 1, 2)]
        fn, loc = pairs[0] if a.inner else pairs[-1]
        loc = re.sub(r".*/(source|include)/", "", loc).split(" ")[0]
        m[pc] = (fn[:60], loc)
    return m


lm = lines_of(pcs)
by_line = collections.Counter()
for pc in pcs:
    by_line[lm[pc]] += leaf[pc]
guest = sum(w for pc, w in leaf.items() if re.match(r"(__imp__)?sub_[0-9A-F]+$|_Z\d+sub_", fname(pc)))
print(f"sched {a.sched}, band {a.band}, state {a.state or 'all'}: {total} samples; guest code {100 * guest / max(total, 1):.1f} %")
print("runtime leaf lines:")
for (fn, loc), w in by_line.most_common(a.top):
    print(f"  {100 * w / total:5.2f} %  {loc:45s} {fn}")
if not a.fn:
    cm = lines_of([pc - 4 for (_, pc) in caller])
    by_call = collections.Counter()
    for (n, pc), w in caller.items():
        by_call[(n[:24], cm[pc - 4][1], cm[pc - 4][0][:40])] += w
    print("library leaves by calling line:")
    for (n, loc, fn), w in by_call.most_common(20):
        print(f"  {100 * w / total:5.2f} %  {n:24s} <- {loc:40s} {fn}")
