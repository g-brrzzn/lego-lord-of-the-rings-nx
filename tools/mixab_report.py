"""Per-phase totals of an LSWTCS_MIXAB session (build 267): time, loads, hitches, seconds lost, stuck GPU submits, and the two
halves compared (cores 0-3 vs 0-2, worker 1 on vs off).

    python tools/mixab_report.py <stdout.log> [--min MS]

[MIXAB] phase lines give each phase's replay range; [HITCH] lines are binned by replay; [LOADEP] loads (1 MB+ read) by their
first swap (swaps track replays closely; a label, not exact). Rates are per minute of the phase's own time, so phases of
different lengths compare. The phase the GPU bench ends is left out (its rounds hold the game). Loads drive most stuck submits (console 265p), so read the loads column beside them.
"""
import argparse
import re
import sys
from collections import defaultdict

MIX = re.compile(r"^\[MIXAB\] phase ([ABCD]) [^:]*?(ended|ended by the GPU bench): ([\d.]+) to ([\d.]+) s, replays (\d+)-(\d+), "
                 r"(\d+) frames, submits of 100 ms\+ (\d+) \((\d+) ms\)")
HITCH = re.compile(r"^\[HITCH\] replay (\d+) t [\d.]+: (\d+) ms since the last \(normal (\d+)\)")
LOADEP = re.compile(r"^\[LOADEP\] #\d+ .*?\| swaps (\d+)-(\d+) \|.*?game read ([\d.]+) MB")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--min", type=int, default=250)
    a = ap.parse_args()
    phases, hitches, loads = [], [], []
    for line in open(a.log, encoding="utf-8", errors="replace"):
        m = MIX.match(line)
        if m:
            if m.group(2) != "ended":   # the phase the bench cut short holds the bench's own 1 s rounds: left out
                continue
            phases.append(dict(p=m.group(1), secs=float(m.group(4)) - float(m.group(3)), r0=int(m.group(5)), r1=int(m.group(6)),
                               frames=int(m.group(7)), subs=int(m.group(8)), sub_ms=int(m.group(9))))
            continue
        m = HITCH.match(line)
        if m:
            hitches.append((int(m.group(1)), int(m.group(2)), int(m.group(3))))
            continue
        m = LOADEP.match(line)
        if m and float(m.group(3)) >= 1.0:
            loads.append(int(m.group(1)))
    if not phases:
        sys.exit("no [MIXAB] phase lines")
    tot = defaultdict(lambda: defaultdict(float))
    for ph in phases:
        t = tot[ph["p"]]
        t["phases"] += 1
        t["secs"] += ph["secs"]
        t["frames"] += ph["frames"]
        t["subs"] += ph["subs"]
        t["sub_ms"] += ph["sub_ms"]
        t["loads"] += sum(1 for s in loads if ph["r0"] <= s < ph["r1"])
        for r, ms, normal in hitches:
            if ph["r0"] <= r < ph["r1"] and ms >= a.min:
                t["hitches"] += 1
                t["lost"] += (ms - normal) / 1000.0
    names = {"A": "A cores 0-3, worker 1 on", "B": "B cores 0-2, worker 1 on", "C": "C cores 0-3, worker 1 off",
             "D": "D cores 0-2, worker 1 off"}
    print(f"{a.log}: {len(phases)} phases; hitches of {a.min} ms+")
    print(f"{'phase':28s} {'n':>3s} {'min':>6s} {'fps':>5s} {'loads':>5s} {'hitch':>5s} {'lost s':>7s} {'/min':>6s} {'subs':>5s} {'sub s':>6s} {'/min':>6s}")
    for k in "ABCD":
        t = tot.get(k)
        if not t:
            continue
        mins = t["secs"] / 60.0 or 1e-9
        print(f"{names[k]:28s} {int(t['phases']):3d} {mins:6.1f} {t['frames'] / t['secs']:5.1f} {int(t['loads']):5d} {int(t['hitches']):5d} "
              f"{t['lost']:7.1f} {t['lost'] / mins:6.2f} {int(t['subs']):5d} {t['sub_ms'] / 1000:6.1f} {t['sub_ms'] / 1000 / mins:6.2f}")
    for label, xs, ys in (("cores 0-3 (A+C) vs 0-2 (B+D)", "AC", "BD"), ("worker 1 on (A+B) vs off (C+D)", "AB", "CD")):
        def agg(keys):
            secs = sum(tot[k]["secs"] for k in keys if k in tot) or 1e-9
            return (sum(tot[k]["sub_ms"] for k in keys if k in tot) / 1000 / (secs / 60),
                    sum(tot[k]["lost"] for k in keys if k in tot) / (secs / 60),
                    sum(tot[k]["loads"] for k in keys if k in tot) / (secs / 60))
        s1, l1, d1 = agg(xs)
        s2, l2, d2 = agg(ys)
        print(f"{label}: stuck submits {s1:.2f} vs {s2:.2f} s/min, lost in hitches {l1:.2f} vs {l2:.2f} s/min, loads {d1:.2f} vs {d2:.2f} /min")


if __name__ == "__main__":
    sys.exit(main())
