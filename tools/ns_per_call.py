"""Guest CPU per guest call (ns) from the [THREADCPU] lines of one or more runs, by A/B state: the across-session CPU measure
(CLAUDE.md). Sums the guest threads' CPU ms per replay and divides by the guest calls per replay, per [THREADCPU] line (one per A/B
window); prints mean, sd and n per state. Reads only the given stdout.log files.

    python tools/ns_per_call.py <stdout.log> [<stdout.log> ...] [--min-calls 100] [--from-line TEXT]

--min-calls (thousands per replay) leaves out menu and load windows; --from-line starts after the first line containing TEXT
(e.g. "log in the level").
"""
import argparse, re, statistics


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--min-calls", type=float, default=100.0)
    ap.add_argument("--from-line", default="log in the level")
    a = ap.parse_args()
    for path in a.logs:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
        start = next((i for i, l in enumerate(lines) if a.from_line in l), 0)
        per = {}
        for l in lines[start:]:
            if "[THREADCPU]" not in l:
                continue
            m = re.search(r"state (\S+): (\d+) replays", l)
            c = re.search(r"guest calls per replay ([\d.]+) k", l)
            if not m or not c or float(c.group(1)) < a.min_calls:
                continue
            g = sum(float(x) for x in re.findall(r"guest_[0-9A-F]+/\d+ ([\d.]+)", l))
            per.setdefault(m.group(1), []).append(g * 1e6 / (float(c.group(1)) * 1e3))
        print(path)
        for s, v in sorted(per.items(), key=lambda kv: len(kv[0])):
            sd = statistics.stdev(v) if len(v) > 1 else 0.0
            print(f"  {s:22} n {len(v):2}  ns per guest call {statistics.mean(v):6.1f}  sd {sd:5.1f}")


if __name__ == "__main__":
    main()
