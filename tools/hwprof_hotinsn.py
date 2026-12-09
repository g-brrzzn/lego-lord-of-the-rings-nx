#!/usr/bin/env python3
"""The hottest instructions of one function in hwprof.txt, with the instructions just before each and the generated source line
(9 December 2026, build 275: the main thread's loads, 67 % of its guest code in 273p).

    python tools/hwprof_hotinsn.py <run folder> --elf <elf> --fn sub_82512620 [--sched 0] [--band 2] [--top 12] [--before 6]

Leaf pc samples (weighted) of the chosen thread inside the function's symbol range (nm -S), the top pcs with objdump's
instructions from --before instructions earlier (a load's latency is usually blamed on its first consumer), and addr2line's
file:line for the hot pc (the generated ppc_recomp.N.cpp line, when the ELF has line info). Shares are of the function's
samples. Leaf only: time spent in callees is not here.
"""
import argparse
import collections
import pathlib
import re
import subprocess

BIN = "C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("run")
    ap.add_argument("--elf", required=True)
    ap.add_argument("--fn", required=True)
    ap.add_argument("--sched", type=int, default=0)
    ap.add_argument("--band", type=int, default=2)
    ap.add_argument("--top", type=int, default=12)
    ap.add_argument("--before", type=int, default=6)
    a = ap.parse_args()
    nm = subprocess.run([BIN + "nm", "-S", "--defined-only", a.elf], capture_output=True, text=True, check=True).stdout
    lo = hi = None
    for line in nm.splitlines():
        p = line.split()
        if len(p) == 4 and (p[3] == a.fn or p[3].endswith(a.fn) or re.search(r"\b" + re.escape(a.fn) + r"R10PPCContext", p[3])):
            lo, hi = int(p[0], 16), int(p[0], 16) + int(p[1], 16)
            name = p[3]
            break
    if lo is None:
        raise SystemExit(f"{a.fn}: not in the symbol table")
    tid = None
    pcs = collections.Counter()
    total = 0
    for line in open(pathlib.Path(a.run) / "hwprof.txt"):
        p = line.split()
        if not p:
            continue
        if p[0] == "thread" and "sched" in p and int(p[p.index("sched") + 1]) == a.sched and tid is None:
            tid = int(p[1])
        elif p[0] == "s" and tid is not None and int(p[1]) == tid and (int(p[2]) & 15) == a.band:
            pc = int(p[5], 16)
            if lo <= pc < hi:
                pcs[pc] += int(p[4])
                total += int(p[4])
    print(f"{name}: {total} samples in [{lo:#x}, {hi:#x}) ({(hi - lo) // 4} instructions)")
    for pc, n in pcs.most_common(a.top):
        start = max(lo, pc - 4 * a.before)
        dis = subprocess.run([BIN + "objdump", "-d", "--no-show-raw-insn", f"--start-address={start:#x}", f"--stop-address={pc + 4:#x}", a.elf],
                             capture_output=True, text=True).stdout
        src = subprocess.run([BIN + "addr2line", "-e", a.elf, f"{pc:#x}"], capture_output=True, text=True).stdout.strip()
        print(f"\n{100 * n / total:5.1f} %  pc {pc:#x}  {src}")
        for l in dis.splitlines():
            if re.match(r"\s+[0-9a-f]+:", l):
                print("   " + l.strip())


if __name__ == "__main__":
    main()
