"""Group the [HITCH] lines of a run (LSWTCS_HITCHMS, gl_backend.cpp) by their likely cause; reads only the given stdout.log.

    python tools/hitch_report.py <stdout.log> [--state STATE] [--top N] [--from SECONDS] [--skip-captures]

--from leaves out hitches before that time (the load); --skip-captures leaves out the replays within 3 of a capture (the
dumpps_r<replay>_*.png / end_present_<replay>.png files next to stdout.log): the captures stop the game for seconds.

Each hitch is put under the first rule it meets (an indication, not a proof; hwprof band 3 with LSWTCS_HWPROF_STALLMS says
function by function):
  render: <category>  this replay took over half the interval; the category is its largest [GLPROF] part (program builds,
                      texture decode/upload, resolves ...)
  program hold        the frame waited for program builds (hold) over a third of the interval
  gpu wait            the render thread waited for the GPU over a third of the interval
  file load          the game read 256 KB or more from its files in the interval
  guest cpu: <thread> a guest thread used over half the interval on the CPU (game code or the walk)
  host cpu: <thread>  another thread did
  waiting             nobody used half the interval: locks, the turn, the GPU, I/O (see hwprof band 3)
Prints, per cause: hitches, total ms, ms beyond the normal frame, the median interval, and the five worst replays.
"""
import argparse, collections, re, statistics

LINE = re.compile(r"\[HITCH\] replay (\d+) t ([\d.]+): (\d+) ms since the last \(normal (\d+)\) \| game frame (\d+), swap interval (\d+)"
                  r" \| replay ([\d.]+):(.*?) \| gpu wait ([\d.]+), program hold ([\d.]+) \| draws (\d+)(?: \(repeat\))? \| file reads ([\d.]+) KB"
                  r" \| cpu ms:(.*?) \| (\S*)\s*$")


def classify(h):
    ms = h["ms"]
    if h["replay"] > ms / 2:
        top = h["cats"][0][0] if h["cats"] else "?"
        return f"render: {top}"
    if h["hold"] > ms / 3:
        return "program hold"
    if h["gpuwait"] > ms / 3:
        return "gpu wait"
    if h["file_kb"] >= 256:
        return "file load"
    if h["threads"] and h["threads"][0][1] > ms / 2:
        name = h["threads"][0][0]
        return ("guest cpu: " if name.startswith("guest_") else "host cpu: ") + name
    return "waiting"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--state")
    ap.add_argument("--top", type=int, default=5)
    ap.add_argument("--from", dest="t_from", type=float, default=0.0)
    ap.add_argument("--skip-captures", action="store_true")
    a = ap.parse_args()
    hitches, sums = [], []
    skip = set()
    if a.skip_captures:
        import pathlib
        for f in pathlib.Path(a.log).parent.iterdir():
            m = re.match(r"(?:dumpps_r|end_present_)(\d+)", f.name)
            if m:
                skip.update(range(int(m.group(1)) - 3, int(m.group(1)) + 4))
    for line in open(a.log, encoding="utf-8", errors="replace"):
        if "[HITCHSUM]" in line:
            sums.append(line.strip())
            continue
        m = LINE.search(line)
        if not m:
            continue
        cats = [(c, float(v)) for c, v in re.findall(r"(\w+) ([\d.]+)", m.group(8))]
        threads = [(n, float(v)) for n, v in re.findall(r"(\S+/-?\d+) ([\d.]+)", m.group(13))]
        h = dict(replay_no=int(m.group(1)), t=float(m.group(2)), ms=float(m.group(3)), normal=float(m.group(4)),
                 game=float(m.group(5)), swap=float(m.group(6)), replay=float(m.group(7)), cats=cats, gpuwait=float(m.group(9)),
                 hold=float(m.group(10)), draws=int(m.group(11)), file_kb=float(m.group(12)), threads=threads, state=m.group(14))
        if a.state and h["state"] != a.state:
            continue
        if h["t"] < a.t_from or h["replay_no"] in skip:
            continue
        hitches.append(h)
    if not hitches:
        print("no [HITCH] lines" + (f" in state {a.state}" if a.state else ""))
        return
    by = collections.defaultdict(list)
    for h in hitches:
        by[classify(h)].append(h)
    total = sum(h["ms"] for h in hitches)
    over = sum(h["ms"] - h["normal"] for h in hitches)
    print(f"{len(hitches)} hitches, {total / 1000:.1f} s in them, {over / 1000:.1f} s beyond the normal frame"
          + (f" (state {a.state})" if a.state else ""))
    print(f"{'cause':38} {'n':>5} {'total s':>8} {'beyond s':>9} {'median ms':>10}  worst (replay: ms)")
    for cause, hs in sorted(by.items(), key=lambda kv: -sum(h["ms"] - h["normal"] for h in kv[1])):
        worst = sorted(hs, key=lambda h: -h["ms"])[: a.top]
        print(f"{cause[:38]:38} {len(hs):5} {sum(h['ms'] for h in hs) / 1000:8.1f} {sum(h['ms'] - h['normal'] for h in hs) / 1000:9.1f}"
              f" {statistics.median(h['ms'] for h in hs):10.0f}  " + ", ".join(f"{h['replay_no']}: {h['ms']:.0f}" for h in worst))
    if sums:
        print("\nlast [HITCHSUM] lines:")
        for s in sums[-3:]:
            print(" ", s)


if __name__ == "__main__":
    main()
