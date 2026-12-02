"""Thread placement over a session: each [THREADS] line (core/mask/priority/CPU at the end of an hwprof window) with the A/B
state it was taken in, flagging guest threads that are not where guest threads start (mask 7, priority 0x3B), and
[PLACEMENT] repairs.

usage: python tools/placement_report.py <stdout.log> [--all]

Console gameplay 10 (2 December 2026): the main thread (guest_00000000) showed c1/m2 (core 1 only, beside the render thread)
in every bm window after a bmWyz window, while z was off. Whether a state's placement comes back is part of any A/B that
moves threads: check this before reading the windows' numbers.
"""
import re, sys

path = sys.argv[1]; show_all = "--all" in sys.argv
ab = "?"
for raw in open(path, "rb"):
    line = raw.decode("utf-8", "replace").rstrip("\n")
    m = re.match(r"\[ABCYCLE\] state (\S+) from replay (\d+)", line)
    if m: ab = f"{m.group(1).replace('MPSHBIkwregdqn', '') or '-'} (from {m.group(2)})"; continue
    if line.startswith("[PLACEMENT]"): print("   ", line); continue
    if not line.startswith("[THREADS]"): continue
    odd = []
    for f in line.split()[1:]:
        m = re.match(r"(.+):c(-?\d+)/m([0-9a-f]+)/p([0-9a-f]*)/(-?\d+)%", f)
        if not m: continue
        name, core, mask, prio, cpu = m.group(1), int(m.group(2)), m.group(3), m.group(4), m.group(5)
        if name.startswith("guest_") and (mask != "7" or prio != "3b") or show_all:
            odd.append(f"{name}:c{core}/m{mask}/p{prio}/{cpu}%")
    print(f"{ab:<28} " + (" ".join(odd) if odd else "all guest threads at mask 7, priority 0x3B"))
