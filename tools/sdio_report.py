"""Per-minute report of an LSWTCS_SDIO session (build 272+), and the LSWTCS_WRITEAB phases compared (build 273).

    python tools/sdio_report.py <stdout.log> [--skip N] [--min MS]

Each [SDIO] minute line is printed at the minute's end, so every line before it and after the previous one belongs to that
minute. Per minute: the phase (A batched / B as before, when WRITEAB), card write calls and time (all threads; the log writer and
bg_files apart), the longest single write, stuck GPU submits ([GPUSUBMIT] lines) split into "in a load" (replay inside a
[LOADEP] swap range of 1 MB+ read, +-2) and "play", time lost in [HITCH] lines of --min ms or more. Then A against B (B - A, rough
90 % interval, Welch) on the minutes after --skip (default 1: the boot), leaving out a minute with a capture ([CAPCOMBO] / [CAPSAVE])
and the minute after (its files reach the card then; 273p) unless --keepcap.
"""
import argparse
import math
import re
import statistics
import sys

MIN = re.compile(r"^\[SDIO\] minute (\d+) \(([\d.]+) to ([\d.]+) s\) \| stuck submits (\d+) \((\d+) ms\)(?: \| phase (A|B))?")
THR = re.compile(r"\| (\S+): r (\d+)/([\d.]+)MB/(\d+)ms w (\d+)/([\d.]+)MB/(\d+)ms\(max (\d+)\) c(\d+) m(\d+) d(\d+)/(\d+)ms "
                 r"o(\d+)/(\d+)ms f(\d+)/(\d+)ms")
SUB = re.compile(r"^\[GPUSUBMIT\] kickoff took ([\d.]+) ms")
HITCH = re.compile(r"^\[HITCH\] replay (\d+) t [\d.]+: (\d+) ms since the last \(normal (\d+)\)")
LOADEP = re.compile(r"^\[LOADEP\] #\d+ .*?\| swaps (\d+)-(\d+) \|.*?game read ([\d.]+) MB")
REPLAY = re.compile(r"replay (\d+)")


def welch90(xs, ys):
    if len(xs) < 2 or len(ys) < 2:
        return None
    d = statistics.mean(ys) - statistics.mean(xs)
    se = math.sqrt(statistics.variance(xs) / len(xs) + statistics.variance(ys) / len(ys))
    return d, d - 1.645 * se, d + 1.645 * se


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--skip", type=int, default=1)
    ap.add_argument("--min", type=int, default=100)
    ap.add_argument("--keepcap", action="store_true", help="keep minutes with a capture, and the next, in the comparison")
    a = ap.parse_args()
    mins, loads = [], []
    cur = dict(subs=[], hitch=[], cap=False)
    rep = 0
    for line in open(a.log, encoding="utf-8", errors="replace"):
        m = REPLAY.search(line)
        if m:
            rep = int(m.group(1))
        m = LOADEP.match(line)
        if m and float(m.group(3)) >= 1.0:
            loads.append((int(m.group(1)), int(m.group(2))))
        if line.startswith("[CAPCOMBO]") or line.startswith("[CAPSAVE]"):
            cur["cap"] = True
        m = SUB.match(line)
        if m:
            cur["subs"].append((rep, float(m.group(1))))
            continue
        m = HITCH.match(line)
        if m and int(m.group(2)) >= a.min:
            cur["hitch"].append((int(m.group(2)) - int(m.group(3))) / 1000)
            continue
        m = MIN.match(line)
        if m:
            w = dict(n=0, ms=0, max=0, log_ms=0, log_n=0, bg_ms=0, bg_n=0, meta=0, crd=0)
            for t in THR.findall(line):
                name, wn, wms, wmax = t[0], int(t[4]), int(t[6]), int(t[7])
                w["n"] += wn; w["ms"] += wms; w["max"] = max(w["max"], wmax)
                w["meta"] += int(t[11]); w["crd"] += int(t[8]) + int(t[9]) + int(t[10])
                if name == "log_writer":
                    w["log_ms"] += wms; w["log_n"] += wn
                if name == "bg_files":
                    w["bg_ms"] += wms; w["bg_n"] += wn
            cur.update(n=int(m.group(1)), t0=float(m.group(2)), t1=float(m.group(3)), phase=m.group(6) or "-", w=w)
            mins.append(cur)
            cur = dict(subs=[], hitch=[], cap=False)
    if not mins:
        print("no [SDIO] minute lines")
        return 1
    inl = lambda r: any(x - 2 <= r <= y + 2 for x, y in loads)
    print(f"{'min':>3s} {'ph':2s} {'writes':>6s} {'wr s':>5s} {'max s':>5s} {'log n':>5s} {'log s':>5s} {'bg n':>5s} {'bg s':>5s} "
          f"{'c+m+d':>5s} {'subs':>4s} {'load s':>6s} {'play s':>6s} {'hitch s':>7s} cap")
    for x in mins:
        w = x["w"]
        x["load_s"] = sum(s for r, s in x["subs"] if inl(r)) / 1000
        x["play_s"] = sum(s for r, s in x["subs"] if not inl(r)) / 1000
        x["sub_s"] = x["load_s"] + x["play_s"]
        x["lost"] = sum(x["hitch"])
        x["wr_s"] = w["ms"] / 1000
        x["log_s"] = w["log_ms"] / 1000
        x["bg_s"] = w["bg_ms"] / 1000
        x["writes"] = w["n"]
        print(f"{x['n']:3d} {x['phase']:2s} {w['n']:6d} {w['ms'] / 1000:5.1f} {w['max'] / 1000:5.1f} {w['log_n']:5d} {w['log_ms'] / 1000:5.1f} "
              f"{w['bg_n']:5d} {w['bg_ms'] / 1000:5.1f} {w['crd']:5d} {len(x['subs']):4d} {x['load_s']:6.1f} {x['play_s']:6.1f} {x['lost']:7.1f} {'yes' if x['cap'] else ''}")
    capped = {x["n"] for x in mins if x["cap"]} | {x["n"] + 1 for x in mins if x["cap"]}
    use = [x for x in mins if x["n"] >= a.skip and (a.keepcap or x["n"] not in capped)]
    xa = [x for x in use if x["phase"] == "A"]
    xb = [x for x in use if x["phase"] == "B"]
    if not xa or not xb:
        print("\nno WRITEAB phases (or too few minutes)")
        return 0
    print(f"\nA batched (n {len(xa)}) against B as before (n {len(xb)}), minutes from {a.skip}{'' if a.keepcap else ', minutes with a capture and the next left out'}; B - A, rough 90 % interval (Welch):")
    for key, label in (("writes", "card writes"), ("wr_s", "card write time s"), ("log_s", "log writer s"), ("bg_s", "bg_files s"),
                       ("sub_s", "stuck submits s"), ("play_s", "stuck submits in play s"), ("load_s", "stuck submits in loads s"),
                       ("lost", "lost in hitches s")):
        va, vb = [x[key] for x in xa], [x[key] for x in xb]
        r = welch90(va, vb)
        iv = f"{r[0]:+8.1f} ({r[1]:+.1f} .. {r[2]:+.1f})" if r else "  (n < 2)"
        print(f"  {label:26s} A {statistics.mean(va):8.1f}  B {statistics.mean(vb):8.1f}  {iv}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
