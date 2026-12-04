"""GPU bench rounds (LSWTCS_GPUBENCH=N) from a run's stdout.log: each change's GPU time against the same frame drawn plainly.

    python tools/bench_report.py <stdout.log> [--state S] [--from-replay N]

gpu_bench (gl_backend.cpp) draws one heavy frame again with one change at a time, each GPU-timed ([GLGPU] replay R BENCH <change>:
GPU X ms ...), then prints "[GPUBENCH] replay R, ... state S". The same frame each time, so the scene's +-10 % drops out. Per change:
the median over rounds of (change - plain), plain being the mean of the round's "plain" and "plain again" (their gap is printed as
the noise), with min and max. Negative = the change saves GPU time.

4 December 2026 (build 218: "dead clears off", "clear rectangles off" added to the variants).
"""
import argparse, re, statistics, collections

BENCH = re.compile(r"\[GLGPU\] replay (\d+) BENCH (.+?): GPU ([\d.]+) ms")
END =re.compile(r"\[GPUBENCH\] replay (\d+), (\d+) records, state (\S+):")


def rounds(path):
    out, cur = [], {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = BENCH.search(line)
        if m:
            label = m.group(2)
            if label == "plain":
                cur = {}
            cur[label] = float(m.group(3))
            continue
        m = END.search(line)
        if m and cur:
            out.append((int(m.group(1)), int(m.group(2)), m.group(3), cur))
            cur = {}
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--state", default=None, help="only rounds in this A/B state (full name)")
    ap.add_argument("--from-replay", type=int, default=0)
    a = ap.parse_args()
    rs = [r for r in rounds(a.log) if r[0] >= a.from_replay and (a.state is None or r[2] == a.state)]
    if not rs:
        print("no bench rounds"); return
    print(f"{len(rs)} rounds: replays {rs[0][0]}..{rs[-1][0]}, records {min(r[1] for r in rs)}..{max(r[1] for r in rs)}, "
          f"states {sorted(set(r[2] for r in rs))}")
    base, noise = [], []
    deltas = collections.defaultdict(list)
    order = []
    for _, _, _, d in rs:
        if "plain" not in d:
            continue
        p = (d["plain"] + d.get("plain again", d["plain"])) / 2
        base.append(p)
        if "plain again" in d:
            noise.append(d["plain again"] - d["plain"])
        for k, v in d.items():
            if k in ("plain", "plain again"):
                continue
            if k not in order:
                order.append(k)
            deltas[k].append(v - p)
    print(f"plain: median {statistics.median(base):.2f} ms GPU a frame; plain again - plain: median "
          f"{statistics.median(noise) if noise else 0:+.2f} ms (min {min(noise) if noise else 0:+.2f}, max {max(noise) if noise else 0:+.2f})")
    print(f"{'change':44s} {'median':>8s} {'min':>8s} {'max':>8s}  rounds")
    for k in order:
        v = deltas[k]
        print(f"{k:44s} {statistics.median(v):+8.2f} {min(v):+8.2f} {max(v):+8.2f}  {len(v)}")


if __name__ == "__main__":
    main()
