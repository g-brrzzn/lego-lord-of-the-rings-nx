"""Per-phase report of an LSWTCS_SDPACK_AB session (build 270): what each phase wrote (pack appends or files), the stuck GPU
submits, loads and hitches in it, and the two halves compared with a rough 90 % interval.

    python tools/sdpack_report.py <stdout.log> [--min MS] [--skip N]

[SDPACK] phase lines carry seconds from the pack's first tick but no replay, so every other line is binned by its position in
the log: lines after one phase line and up to the next belong to the next phase. [GPUSUBMIT] lines get the replay last seen in
any line and count as "in a load" when that replay falls in a [LOADEP] swap range (1 MB+ read, +-2), else "play".
--skip N leaves the first N phases out of the comparison (boot). Phase A writes new entries to the packs, phase B to files.
"""
import argparse
import math
import re
import statistics
import sys

PH = re.compile(r"^\[SDPACK\] phase (A pack|B files) ended: ([\d.]+) to ([\d.]+) s \| packed (\d+) \(([\d.]+) MB raw, ([\d.]+) MB "
                r"stored\), (\d+) appends ([\d.]+) MB in ([\d.]+) s \(longest (\d+) ms\) \| files (\d+) in ([\d.]+) s \(longest (\d+) ms\)"
                r" \| pack reads (\d+) \((\d+) ms\) \| submits of 100 ms\+ (\d+) \((\d+) ms\)")
SUB = re.compile(r"^\[GPUSUBMIT\] kickoff took ([\d.]+) ms")
KW = re.compile(r"^\[KICKWATCH\] kick on channel")
HITCH = re.compile(r"^\[HITCH\] replay (\d+) t [\d.]+: (\d+) ms since the last \(normal (\d+)\)")
LOADEP = re.compile(r"^\[LOADEP\] #\d+ .*?\| swaps (\d+)-(\d+) \|.*?game read ([\d.]+) MB")
REPLAY = re.compile(r"replay (\d+)")
CLOCK = re.compile(r"^\[CLOCK\] t=(\d+)ms .*?op=(\w+)")


def welch90(xs, ys):
    """Mean difference ys - xs and a rough 90 % interval (Welch, normal 1.645 for few points: indicative only)."""
    if len(xs) < 2 or len(ys) < 2:
        return None
    d = statistics.mean(ys) - statistics.mean(xs)
    se = math.sqrt(statistics.variance(xs) / len(xs) + statistics.variance(ys) / len(ys))
    return d, d - 1.645 * se, d + 1.645 * se


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--min", type=int, default=100, help="hitches of this many ms or more")
    ap.add_argument("--skip", type=int, default=0, help="leave the first N phases out of the comparison")
    a = ap.parse_args()
    phases, loads = [], []
    cur = dict(subs=[], kw=0, hitches=[], replays=[], clock=None, op=set())
    last_replay = 0
    for line in open(a.log, encoding="utf-8", errors="replace"):
        m = PH.match(line)
        if m:
            g = m.groups()
            cur.update(p=g[0][0], t0=float(g[1]), t1=float(g[2]), packed=int(g[3]), raw=float(g[4]), stored=float(g[5]),
                       appends=int(g[6]), app_mb=float(g[7]), app_s=float(g[8]), app_max=int(g[9]), files=int(g[10]),
                       file_s=float(g[11]), file_max=int(g[12]), sub_n=int(g[15]), sub_ms=int(g[16]), r_end=last_replay)
            phases.append(cur)
            cur = dict(subs=[], kw=0, hitches=[], replays=[], clock=None, op=set())
            continue
        m = LOADEP.match(line)
        if m and float(m.group(3)) >= 1.0:
            loads.append((int(m.group(1)), int(m.group(2)), float(m.group(3))))
        m = SUB.match(line)
        if m:
            cur["subs"].append((float(m.group(1)), last_replay))
        if KW.match(line):
            cur["kw"] += 1
        m = HITCH.match(line)
        if m:
            cur["hitches"].append((int(m.group(1)), int(m.group(2)), int(m.group(3))))
        m = CLOCK.match(line)
        if m:
            cur["op"].add(m.group(2))
        m = REPLAY.search(line)
        if m:
            r = int(m.group(1))
            if r >= last_replay and r < last_replay + 100000:
                last_replay = r
    if not phases:
        sys.exit("no [SDPACK] phase lines")

    def in_load(r):
        return any(s - 2 <= r <= e + 2 for s, e, _ in loads)

    r0 = 0
    print(f"{a.log}: {len(phases)} phases; hitches of {a.min} ms+; loads = [LOADEP] of 1 MB+ starting in the phase")
    print(f"{'ph':2s} {'secs':>11s} {'mode':8s} {'packed':>6s} {'app':>4s} {'app s':>6s} {'files':>5s} {'file s':>6s} {'max ms':>6s} "
          f"{'loads':>5s} {'MB':>6s} {'subs':>4s} {'sub s':>6s} {'inload':>6s} {'play s':>6s} {'kw':>3s} {'hitch':>5s} {'lost s':>6s} {'replays':>7s}")
    for ph in phases:
        r1 = ph["r_end"]
        ph["loads"] = [x for x in loads if r0 <= x[0] < r1]
        ph["replays"] = r1 - r0
        ph["sub_s"] = sum(ms for ms, _ in ph["subs"]) / 1000
        ph["sub_play_s"] = sum(ms for ms, r in ph["subs"] if not in_load(r)) / 1000
        ph["sub_load_n"] = sum(1 for _, r in ph["subs"] if in_load(r))
        hs = [(r, ms, n) for r, ms, n in ph["hitches"] if ms >= a.min]
        ph["lost"] = sum(ms - n for _, ms, n in hs) / 1000
        ph["lost_play"] = sum(ms - n for r, ms, n in hs if not in_load(r)) / 1000
        ph["n_hitch"] = len(hs)
        wmax = max(ph["file_max"], ph["app_max"])
        print(f"{ph['p']:2s} {ph['t0']:5.0f}-{ph['t1']:<5.0f} {'/'.join(sorted(ph['op'])) or '-':8s} {ph['packed']:6d} {ph['appends']:4d} "
              f"{ph['app_s']:6.2f} {ph['files']:5d} {ph['file_s']:6.2f} {wmax:6d} {len(ph['loads']):5d} "
              f"{sum(x[2] for x in ph['loads']):6.1f} {ph['sub_n']:4d} {ph['sub_ms'] / 1000:6.2f} {ph['sub_load_n']:6d} "
              f"{ph['sub_play_s']:6.2f} {ph['kw']:3d} {ph['n_hitch']:5d} {ph['lost']:6.1f} {ph['replays']:7d}")
        r0 = r1
    use = phases[a.skip:]
    print(f"\ncomparison over phases {a.skip + 1}-{len(phases)} (per phase of 60 s):")
    for key, label in (("sub_ms", "stuck submits s (the phase line)"), ("sub_play_s", "stuck submits s outside loads"),
                       ("lost", "seconds lost in hitches"), ("lost_play", "seconds lost in hitches outside loads"),
                       ("n_loads", "loads"), ("new", "new entries (packed, or files)")):
        def val(ph):
            if key == "sub_ms":
                return ph["sub_ms"] / 1000
            if key == "n_loads":
                return len(ph["loads"])
            if key == "new":
                return ph["packed"] if ph["p"] == "A" else ph["files"]
            return ph[key]
        xa = [val(ph) for ph in use if ph["p"] == "A"]
        xb = [val(ph) for ph in use if ph["p"] == "B"]
        w = welch90(xa, xb)
        extra = f"; B - A {w[0]:+.2f} (90 % {w[1]:+.2f} .. {w[2]:+.2f})" if w else ""
        print(f"  {label:40s} A {statistics.mean(xa) if xa else 0:6.2f} (n {len(xa)})  B {statistics.mean(xb) if xb else 0:6.2f} (n {len(xb)}){extra}")
    ta = sum(ph["app_s"] for ph in use if ph["p"] == "A")
    tb = sum(ph["file_s"] for ph in use if ph["p"] == "B")
    na = sum(ph["packed"] for ph in use if ph["p"] == "A")
    nb = sum(ph["files"] for ph in use if ph["p"] == "B")
    print(f"  write time: A {ta:.2f} s for {na} entries packed, B {tb:.2f} s for {nb} files")


if __name__ == "__main__":
    sys.exit(main())
