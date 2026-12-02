"""Where one host thread's hwprof samples sit inside one function: by source line (addr2line) or by caller chain.

usage: python tools/hwprof_where.py <hwprof.txt> <elf> <thread name> <function substring>
           [--band N] [--tag N] [--frame K] [--chains] [--depth D] [--top N]

  --frame 0   the sampled pc (default); 1 = the return address of its caller (the call site), 2 = one further, ...
  --chains    print caller chains (symbol names) instead of source lines
  --tag       the A/B state's profile tag ([ABCYCLE] lines: "profile tag N"); -1 = all states

Used on console gameplay 10 (2 December 2026) to tell apart which of several XXH3 copies the render thread spent its time in
(frame 1 resolved with addr2line -i gave gl_backend.cpp:4457, the frozen-scene detector). Samples are weighted by the
line's count field (identical samples are aggregated by the profiler). addr2line runs once on all addresses.
"""
import argparse, bisect, collections, re, subprocess, sys

BIN = r"C:\devkitPro\msys2\opt\devkitpro\devkitA64\bin"
ap = argparse.ArgumentParser()
ap.add_argument("hwprof"); ap.add_argument("elf"); ap.add_argument("thread"); ap.add_argument("function")
ap.add_argument("--band", type=int, default=2); ap.add_argument("--tag", type=int, default=-1)
ap.add_argument("--frame", type=int, default=0); ap.add_argument("--chains", action="store_true")
ap.add_argument("--depth", type=int, default=5); ap.add_argument("--top", type=int, default=15)
ap.add_argument("--inline", type=int, default=0, help="also print the whole inline chain (addr2line -f -C -i) of the N hottest addresses")
a = ap.parse_args()

out = subprocess.run([BIN + r"\aarch64-none-elf-nm.exe", "-n", "--defined-only", a.elf], capture_output=True, text=True).stdout
addrs, names = [], []
for line in out.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in "tTwW":
        addrs.append(int(p[0], 16)); names.append(p[2])

def sym(x):
    i = bisect.bisect_right(addrs, x) - 1
    if i < 0: return hex(x)
    m = re.match(r"_Z\d+(sub_[0-9A-F]+)R10PPCContextPh$", names[i])
    return (m.group(1) if m else names[i])[:80]

tids = set(); tot = 0
pcs = collections.Counter(); chains = collections.Counter()
for line in open(a.hwprof, errors="replace"):
    p = line.split()
    if not p: continue
    if p[0] == "thread" and len(p) >= 3:
        if p[2] == a.thread: tids.add(int(p[1]))
        continue
    if p[0] != "s" or len(p) < 6: continue   # s <thread> <band | tag << 4> <holds turn> <count> <pc> <chain...>
    t, b, n = int(p[1]), int(p[2]), int(p[4])
    if t not in tids or (a.band >= 0 and (b & 15) != a.band) or (a.tag >= 0 and (b >> 4) != a.tag): continue
    fr = [int(x, 16) for x in p[5:]]
    if a.function not in sym(fr[0]): continue
    tot += n
    if a.chains:
        chains[" <- ".join(sym(x) for x in fr[1:a.depth + 1])] += n
    elif len(fr) > a.frame:
        pcs[fr[a.frame] - (4 if a.frame else 0)] += n

print(f"{tot} samples of {a.thread} in {a.function} (band {a.band}, tag {a.tag})")
if a.chains:
    for c, n in chains.most_common(a.top): print(f"  {n:6} {100.0 * n / max(tot, 1):5.1f} %  {c}")
    sys.exit()
if not pcs: sys.exit()
items = list(pcs.items())
res = subprocess.run([BIN + r"\aarch64-none-elf-addr2line.exe", "-e", a.elf] + [hex(x) for x, _ in items],
                     capture_output=True, text=True).stdout.splitlines()
lines = collections.Counter()
for (x, n), loc in zip(items, res):
    lines[re.sub(r" \(discriminator \d+\)", "", re.sub(r".*[\\/]", "", loc.strip()))] += n
for loc, n in lines.most_common(a.top):
    print(f"  {n:6} {100.0 * n / tot:5.1f} %  {loc}")
if a.inline:
    for x, n in pcs.most_common(a.inline):
        ch = subprocess.run([BIN + r"\aarch64-none-elf-addr2line.exe", "-f", "-C", "-i", "-e", a.elf, hex(x)], capture_output=True, text=True).stdout.splitlines()
        print(f"  {hex(x)} {n} samples:")
        for k in range(0, len(ch) - 1, 2): print(f"      {ch[k][:90]}  {re.sub(r'.*[\\/]', '', ch[k + 1])}")
print("(an inlined call site shows the header line; run addr2line -f -C -i on the top address for the whole chain)")
