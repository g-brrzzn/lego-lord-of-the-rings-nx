"""Per A/B window statistics of a console run from frames.log: frames per second and frame-time p50 for the frames with N+ draws
(the level), each window one sample; mean per state, the difference against a base state and a 90 % interval (Welch).
Reads only frames.log.

    python tools/ab_windows.py <run dir> [--draws 1900] [--from 240] [--to 600] [--base STATE] [--min-frames 20] [--skip-gaps 1.0]
                               [--mode handheld|docked]

A window is the span between two `# ab` lines. Only frames with at least --draws recorded draws count, and only windows with
--min-frames such frames; --from skips the load and the scripted part (seconds from the start of frames.log). The difference of
--skip-gaps S drops every window holding a frame gap longer than S seconds (a capture freezes the game 4-9 s and slows the
windows after it while the files are written; console gameplay 11). The difference of
two means with Welch's interval, not a paired test: the windows of a state are spread over the session, so slow drift of the scene
averages out only when each state has several windows.
"""
import argparse, math, re, statistics, pathlib

T90 = {1: 6.31, 2: 2.92, 3: 2.35, 4: 2.13, 5: 2.02, 6: 1.94, 7: 1.89, 8: 1.86, 9: 1.83, 10: 1.81, 12: 1.78, 15: 1.75, 20: 1.72, 30: 1.70}


def t90(df):
    for k in sorted(T90):
        if df <= k:
            return T90[k]
    return 1.645


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run", type=pathlib.Path)
    ap.add_argument("--draws", type=int, default=1900)
    ap.add_argument("--from", dest="t_from", type=float, default=0.0)
    ap.add_argument("--base")
    ap.add_argument("--min-frames", type=int, default=20)
    ap.add_argument("--skip-gaps", type=float, default=0.0)
    ap.add_argument("--to", dest="t_to", type=float, default=float("inf"), help="ignore frames from this time on (s)")
    ap.add_argument("--mode", choices=["handheld", "docked"],
                    help="only windows wholly in this operation mode (the '# mode' lines of build 217 on)")
    a = ap.parse_args()
    windows, cur, state, prev_t, mode = [], None, None, None, None
    for line in open(a.run / "frames.log", encoding="utf-8", errors="replace"):
        mm = re.match(r"# mode (\S+) replay \d+ t ([\d.]+)", line)
        if mm:
            mode = mm.group(1)
            if cur:
                cur["modes"].add(mode)
            continue
        m = re.match(r"# ab (\S+) replay \d+ t ([\d.]+)", line)
        if m:
            if cur:
                windows.append(cur)
            state = m.group(1)
            cur = {"state": state, "t0": float(m.group(2)), "dts": [], "t_end": float(m.group(2)), "gap": 0.0, "modes": {mode}}
            continue
        if line.startswith("#") or cur is None:
            continue
        f = line.split("|")[0].split()
        if len(f) < 9:
            continue
        try:
            t, draws = float(f[2]), int(f[8])
        except ValueError:
            continue
        if prev_t is not None and t > cur["t0"]:
            cur["gap"] = max(cur["gap"], t - prev_t)
        if prev_t is not None and a.t_from <= t < a.t_to and draws >= a.draws and t > cur["t0"]:
            cur["dts"].append((t - prev_t) * 1000)
        prev_t = t
        cur["t_end"] = t
    if cur:
        windows.append(cur)
    if a.mode:
        mixed = [w for w in windows if len(w["modes"]) > 1 and a.mode in w["modes"]]
        windows = [w for w in windows if w["modes"] == {a.mode}]
        print(f"mode {a.mode}: {len(windows)} windows; dropped {len(mixed)} that straddle a mode change")
    if a.skip_gaps > 0:
        dropped = [w for w in windows if w["gap"] > a.skip_gaps and len(w["dts"]) >= a.min_frames]
        windows = [w for w in windows if w["gap"] <= a.skip_gaps]
        print(f"dropped {len(dropped)} windows with a frame gap over {a.skip_gaps} s: " +
              ", ".join(f"{w['state'][-4:]} t {w['t0']:.0f}" for w in dropped))
    per = {}
    for w in windows:
        if len(w["dts"]) < a.min_frames:
            continue
        fps = 1000 * len(w["dts"]) / sum(w["dts"])
        per.setdefault(w["state"], []).append((fps, statistics.median(w["dts"]), w["t0"]))
    if not per:
        print("no windows"); return
    base = a.base or max(per, key=lambda s: len(s))   # default: the shortest name = the default state, usually
    base = a.base or min(per, key=len)
    print(f"windows with {a.min_frames}+ frames of {a.draws}+ draws, from t {a.t_from:.0f} s; fps = frames / their time")
    print(f"{'state':22} {'n':>3} {'fps mean':>9} {'sd':>6} {'dt p50 ms':>10}  vs {base}: fps difference, 90 % interval")
    b = [x[0] for x in per[base]]
    for s in sorted(per, key=len):
        v = [x[0] for x in per[s]]
        dt = statistics.mean(x[1] for x in per[s])
        sd = statistics.stdev(v) if len(v) > 1 else 0.0
        line = f"{s:22} {len(v):3} {statistics.mean(v):9.2f} {sd:6.2f} {dt:10.0f}"
        if s != base and len(v) > 1 and len(b) > 1:
            mb, ms_ = statistics.mean(b), statistics.mean(v)
            vb, vs = statistics.variance(b) / len(b), statistics.variance(v) / len(v)
            se = math.sqrt(vb + vs)
            df = (vb + vs) ** 2 / ((vb ** 2) / (len(b) - 1) + (vs ** 2) / (len(v) - 1)) if vb + vs > 0 else 1
            d = ms_ - mb
            lo, hi = d - t90(df) * se, d + t90(df) * se
            line += f"  {100 * d / mb:+6.1f} %  ({100 * lo / mb:+.1f} to {100 * hi / mb:+.1f} %)" + ("  shown" if lo > 0 or hi < 0 else "")
        print(line)
    print("\nwindows in order (state: fps):")
    print("  " + ", ".join(f"{w['state'][-4:] if len(w['state']) > 14 else '-'}:{1000 * len(w['dts']) / sum(w['dts']):.1f}"
                         for w in windows if len(w["dts"]) >= a.min_frames))


if __name__ == "__main__":
    main()
