"""Launches of an LSWTCS_SDPACK_BOOTAB session (build 272): one row per launch, then the old-files launches against the packs
launches with a rough 90 % interval. Launch 1 (it migrates) is listed and left out of the comparison.

    python tools/boot_ab.py <log folder> [<log folder> ...] [--secs 120]

Per launch (one folder each, stdout.log): the [BOOTAB] way; the boot reader's line ([GLPROG] ... queued ... in N ms, from files /
from the pack); [BOOT] guest frame 300; stuck GPU submits ([GPUSUBMIT] lines) and time lost in [HITCH] lines of 100 ms+ in the
first --secs seconds (by the [CLOCK] t= clock); [SDIO] card reads in the first minute (all threads). As TCS's tools/boot_ab.py
(log141), written anew for LOTR's lines.
"""
import argparse
import math
import pathlib
import re
import statistics
import sys

BOOTAB = re.compile(r"^\[BOOTAB\] launch (\d+): shader caches read (from the old files|from the packs)")
READER = re.compile(r"^\[GLPROG\] (\d+) saved programs queued for background compile in (\d+) ms.*?(\d+) from the pack(?: \| (\d+) from files"
                    r" \| reading files (\d+) ms, the pack (\d+) ms)?")
F300 = re.compile(r"^\[BOOT\] (\d+) ms guest frame 300")
CLOCK = re.compile(r"^\[CLOCK\] t=(\d+)ms")
SUB = re.compile(r"^\[GPUSUBMIT\] kickoff took ([\d.]+) ms")
HITCH = re.compile(r"^\[HITCH\] replay \d+ t ([\d.]+): (\d+) ms since the last \(normal (\d+)\)")
SDIO = re.compile(r"^\[SDIO\] minute 0 ")
SDIO_R = re.compile(r"\| (\S+): r (\d+)/([\d.]+)MB/(\d+)ms")


def launch(folder, secs):
    r = dict(folder=folder.name, n=0, way="?", progs=0, reader_ms=None, files_ms=None, pack_ms=None, f300=None, subs=0, sub_s=0.0,
             lost=0.0, reads=0, read_mb=0.0, read_ms=0)
    t0 = tnow = None
    for line in open(folder / "stdout.log", encoding="utf-8", errors="replace"):
        m = BOOTAB.match(line)
        if m:
            r["n"], r["way"] = int(m.group(1)), "files" if "old files" in m.group(2) else "packs"
            continue
        m = READER.match(line)
        if m and r["reader_ms"] is None:
            r["progs"], r["reader_ms"] = int(m.group(1)), int(m.group(2))
            if m.group(5):
                r["files_ms"], r["pack_ms"] = int(m.group(5)), int(m.group(6))
            continue
        m = F300.match(line)
        if m:
            r["f300"] = int(m.group(1))
            continue
        m = CLOCK.match(line)
        if m:
            tnow = int(m.group(1))
            t0 = t0 if t0 is not None else tnow
            continue
        m = SUB.match(line)
        if m and (t0 is None or tnow - t0 <= secs * 1000):
            r["subs"] += 1
            r["sub_s"] += float(m.group(1)) / 1000
            continue
        m = HITCH.match(line)
        if m and float(m.group(1)) <= secs and int(m.group(2)) >= 100:
            r["lost"] += (int(m.group(2)) - int(m.group(3))) / 1000
            continue
        if SDIO.match(line):
            for name, n, mb, ms in SDIO_R.findall(line):
                r["reads"] += int(n)
                r["read_mb"] += float(mb)
                r["read_ms"] += int(ms)
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folders", nargs="+")
    ap.add_argument("--secs", type=int, default=120)
    a = ap.parse_args()
    rows = sorted((launch(pathlib.Path(f), a.secs) for f in a.folders), key=lambda r: (r["n"], r["folder"]))
    print(f"{'launch':>6s} {'way':6s} {'progs':>5s} {'reader s':>8s} {'files s':>7s} {'pack s':>6s} {'f300 s':>6s} {'subs':>4s} "
          f"{'sub s':>6s} {'lost s':>6s} {'reads m0':>8s} {'MB':>6s}  folder   (first {a.secs} s)")
    def s(v, d=1000):
        return f"{v / d:.1f}" if v is not None else "-"
    for r in rows:
        print(f"{r['n']:6d} {r['way']:6s} {r['progs']:5d} {s(r['reader_ms']):>8s} {s(r['files_ms']):>7s} {s(r['pack_ms']):>6s} "
              f"{s(r['f300']):>6s} {r['subs']:4d} {r['sub_s']:6.1f} {r['lost']:6.1f} {r['reads']:8d} {r['read_mb']:6.1f}  {r['folder']}")
    use = [r for r in rows if r["n"] > 1]
    print(f"\nfiles against packs, launch 1 left out (packs - files, rough 90 % interval, Welch):")
    for key, label in (("reader_ms", "reader s"), ("f300", "frame 300 s"), ("sub_s", "stuck submits s"), ("lost", "lost in hitches s"),
                       ("read_mb", "card MB read, minute 0")):
        xa = [r[key] / (1000 if key in ("reader_ms", "f300") else 1) for r in use if r["way"] == "files" and r[key] is not None]
        xb = [r[key] / (1000 if key in ("reader_ms", "f300") else 1) for r in use if r["way"] == "packs" and r[key] is not None]
        if not xa or not xb:
            print(f"  {label:24s} files n {len(xa)}, packs n {len(xb)}: not enough")
            continue
        d = statistics.mean(xb) - statistics.mean(xa)
        iv = ""
        if len(xa) > 1 and len(xb) > 1:
            se = math.sqrt(statistics.variance(xa) / len(xa) + statistics.variance(xb) / len(xb))
            iv = f" (90 % {d - 1.645 * se:+.1f} .. {d + 1.645 * se:+.1f})"
        print(f"  {label:24s} files {statistics.mean(xa):7.1f} (n {len(xa)})  packs {statistics.mean(xb):7.1f} (n {len(xb)})  {d:+.1f}{iv}")


if __name__ == "__main__":
    sys.exit(main())
