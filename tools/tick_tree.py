"""Direct callees of a guest function, and of those, from the generated code (for the main-thread timers, C1 of docs/08).

usage: python tools/tick_tree.py [root] [--fn 825070B8] [--levels 2]

Reads private/gen/output_nv (the build's generated code) for PPC_FUNC_IMPL bodies and their direct calls `sub_XXXXXXXX(ctx, base)`
(tail calls included; indirect calls through the function table are not seen). Prints one line per function: level, address, the
number of direct callees, and the callers it was reached from.
"""
import argparse, glob, re

ap = argparse.ArgumentParser()
ap.add_argument("root", nargs="?", default="private/gen/output_nv")
ap.add_argument("--fn", default="825070B8")
ap.add_argument("--levels", type=int, default=2)
a = ap.parse_args()

bodies = {}
head = re.compile(r"^PPC_FUNC_IMPL\(__imp__sub_([0-9A-F]{8})\) \{", re.M)
for p in glob.glob(a.root + "/ppc_recomp.*.cpp"):
    s = open(p, encoding="latin1").read()
    ms = list(head.finditer(s))
    for i, m in enumerate(ms):
        end = ms[i + 1].start() if i + 1 < len(ms) else len(s)
        bodies[m.group(1)] = s[m.end():end]
call = re.compile(r"\bsub_([0-9A-F]{8})\(ctx, base\)")


def callees(f):
    out = []
    for c in call.findall(bodies.get(f, "")):
        if c != f and c not in out:
            out.append(c)
    return out


level = {a.fn: 0}
parents = {a.fn: []}
frontier = [a.fn]
for lv in range(1, a.levels + 1):
    nxt = []
    for f in frontier:
        for c in callees(f):
            parents.setdefault(c, []).append(f)
            if c not in level:
                level[c] = lv
                nxt.append(c)
    frontier = nxt
for f, lv in sorted(level.items(), key=lambda kv: (kv[1], kv[0])):
    print(lv, f, len(callees(f)), ",".join(parents[f]))
