#!/usr/bin/env python3
"""Quick emulator tests for LOTR: one named kind per question (docs/05-test-toolbox.md). 1 December 2026.

A toolbox, not a routine: pick the kind that answers the question at hand, the shortest one that can.

    python tools/quick_test.py boot                      does it start? (~2-3 min)
    python tools/quick_test.py level                     does it reach the Prologue level? time to it (~4-5 min)
    python tools/quick_test.py picture [--dumpps H,H]    one full capture in the level, with the post chain right
                                                         (resolves through the CPU from the level on; ~5-6 min)
    python tools/quick_test.py play [--secs 60]          scripted moves in the level: crashes in play, sound (~5-7 min)
    python tools/quick_test.py perf --states A,B [--secs 120] [--cycle 10]
                                                         A/B of states at a still view, relative speed (~6-8 min)

Common options: --env KEY=VALUE (repeatable, after the kind's own), --nro (default build/switch/lotr.nro), --timeout.

Each kind writes its script to tests/scripts/_quick_<kind>.txt (not in Git), runs tools/emu_run.py with profiles/lotr-quick.env,
and prints a summary for that kind after emu_run's own: the result, the time to the level, crash lines, and per kind the dumps
(picture), the sound counters (play) or a table per A/B state (perf). Nothing is sent anywhere; the emulator runs locally.
The emulator says "nothing broke" and gives relative numbers; console speed is measured on the console (CLAUDE.md).
"""
import argparse
import re
import statistics
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_STATE = "MPSHBIkwregdqnbmyz"   # LOTR's measured default A/B state (gl_backend.cpp ab_cycle_tick; yz since build 212)

# To the level: Start, A and Y in turn every 2 s from frame 150 until the frames draw 3000+ for 8 s from load episode 18 on (menus
# ~840 draws; the level 3,400-4,300, reached at 21+ loads). Quick picture 2: without the loads condition it stopped in the intro
# cutscene at 3 loads, which also draws 3000+. Quick picture 3: waiting for 15 loads without pressing took 278 s (the title
# screen idles); pressing from frame 150 reached the level in 200-272 s.
TO_LEVEL = [
    "log start",
    "waitframe 150 240",
    "log to the level: Start, A, Y in turn until the frames draw 3000+ for 8 s from 18 loads on",
    "waitdraws 3000 8000 600 START A Y LOADS=18",
    "log in the level",
]
PLAY_ROUND = [   # ~14 s of moves, repeated to fill --secs
    "stick L 0 1", "wait 3000", "stick L 0 0",
    "repeat 2", "press A 300", "wait 1000", "end",
    "repeat 4", "press X 200", "wait 500", "end",
    "stick L 1 0", "wait 2500", "stick L 0 0",
    "stick R 1 0", "wait 1500", "stick R 0 0",
    "stick L -1 0", "wait 2500", "stick L 0 0",
]


def script_for(kind, secs, warm=60):
    if kind == "boot":
        return ["log start", "waitframe 200 240", "log boot: 200 frames drawn", "done"]
    if kind == "level":
        return TO_LEVEL + ["wait 3000", "done"]
    if kind == "picture":
        # resolvecpu on: the emulator's GPU-side reads of render targets are stale and cropped (open problem 2); CPU copies from here
        # on make the post chain right. The first quick picture waited 5 s, only 5 frames at the CPU copies' ~1 frame/s, and the
        # composite came out as noise: --warm seconds before the capture. 30 s still gave noise in 3 of 5 runs (365-369, 5 December
        # 2026); 60 s gave a whole picture (run 370): default 60.
        return TO_LEVEL + ["resolvecpu on", f"wait {int(warm * 1000)}", "log capture", "capturefull", "wait 8000", "resolvecpu off", "done"]
    if kind == "play":
        rounds = max(1, round(secs / 14))
        return TO_LEVEL + ["log play"] + [f"repeat {rounds}"] + PLAY_ROUND + ["end", "mark", "wait 2000", "done"]
    if kind == "perf":
        return TO_LEVEL + ["log perf: still view, A/B states", f"wait {int(secs * 1000)}", "done"]
    raise ValueError(kind)


def run(cmd):
    """emu_run.py with its output shown as it comes and kept for the summary."""
    print("$", " ".join(str(c) for c in cmd), flush=True)
    p = subprocess.Popen(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
    kept = []
    for line in p.stdout:
        print(line, end="", flush=True)
        kept.append(line)
    p.wait()
    return "".join(kept)


def level_time(lines):
    for l in lines:
        m = re.search(r"\[SCRIPT\] line \d+ log in the level at ([\d.]+) s .*frame (\d+)", l)
        if m:
            return float(m.group(1)), int(m.group(2))
    return None, None


def after_level(lines):
    for i, l in enumerate(lines):
        if "[SCRIPT]" in l and "log in the level" in l:
            return lines[i:]
    return []


def perf_table(lines, states):
    """Per A/B state: [CHAIN] swap-to-swap p50 (frames of 1300+ draws) and [THREADCPU] guest CPU ms and ns per guest call per replay."""
    chain, cpu = {}, {}
    # The first window of each kind after the level is reached still spans the load (run 244: 178 ms of guest CPU per replay
    # against 80-90 in the later windows), so it is left out.
    first_chain = first_cpu = True
    for l in after_level(lines):
        m = re.search(r"\[CHAIN\] \d+ frames of 1300\+ draws.*swap-to-swap ([\d.]+)/([\d.]+).*\| ab=(\S+)", l)
        if m:
            if first_chain:
                first_chain = False
                continue
            chain.setdefault(m.group(3), []).append(float(m.group(1)))
            continue
        m = re.search(r"\[THREADCPU\] state (\S+): (\d+) replays, CPU ms per replay \(name/scheduler id\): (.*)\| guest calls per replay (\d+) k", l)
        if m:
            if first_cpu:
                first_cpu = False
                continue
            guest = sum(float(v) for name, v in re.findall(r"(guest_[0-9A-F]+/\d+) ([\d.]+)", m.group(3)))
            calls = int(m.group(4)) * 1000
            cpu.setdefault(m.group(1), []).append((guest, guest * 1e6 / calls if calls else 0.0, int(m.group(2))))
    print("\nperf (emulator, relative only; windows after the level is reached):")
    print(f"{'state':<24} {'chain n':>7} {'swap p50 ms':>12} {'cpu n':>6} {'guest ms/replay':>16} {'ns/guest call':>14}")
    base = None
    for s in states + sorted((set(chain) | set(cpu)) - set(states)):
        c = chain.get(s, [])
        g = cpu.get(s, [])
        sw = statistics.mean(c) if c else float("nan")
        gm = statistics.mean(x[0] for x in g) if g else float("nan")
        ns = statistics.mean(x[1] for x in g) if g else float("nan")
        rel = ""
        if base is None and c:
            base = sw
        elif base and c:
            rel = f"  ({(sw / base - 1) * 100:+.1f} % swap vs {states[0]})"
        print(f"{s:<24} {len(c):>7} {sw:>12.1f} {len(g):>6} {gm:>16.1f} {ns:>14.1f}{rel}")
    print("A difference counts only if it is larger than the spread between windows of one state; the console decides.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("kind", choices=["boot", "level", "picture", "play", "perf"])
    ap.add_argument("--secs", type=float, default=None, help="play: seconds of moves (default 45); perf: seconds at the still view (default 120)")
    ap.add_argument("--states", default=None, help="perf: A/B states, comma separated (default: LOTR's default state alone)")
    ap.add_argument("--cycle", type=int, default=10, help="perf: seconds per state window (default 10)")
    ap.add_argument("--warm", type=float, default=60, help="picture: seconds of CPU copies before the capture (default 60)")
    ap.add_argument("--dumpps", default="auto", help="picture: pixel shaders whose output is dumped (LSWTCS_GLDUMPPS; default auto = the level's composite chain)")
    ap.add_argument("--env", action="append", default=[], help="extra KEY=VALUE for env.txt (after the kind's own)")
    ap.add_argument("--leveldraws", type=int, default=2000,
                    help="draws a frame that mean 'in the level' (default 2000 since build 268: with the default shadow skip the Prologue "
                         "draws ~2,300-2,450, so 3000 never came and a level run pressed Start/Y in play for 600 s; the pause menu draws ~410)")
    ap.add_argument("--nro", default=str(ROOT / "build/switch/lotr.nro"))
    ap.add_argument("--timeout", type=int, default=None)
    ap.add_argument("--system-language", metavar="NAME", help="the emulated Switch's system language (emu_run.py)")
    a = ap.parse_args()

    secs = a.secs if a.secs is not None else (45 if a.kind == "play" else 120)
    lines = script_for(a.kind, secs, a.warm)
    if a.leveldraws != 3000:
        lines = [l.replace("waitdraws 3000 ", f"waitdraws {a.leveldraws} ").replace("draw 3000+", f"draw {a.leveldraws}+") for l in lines]
    script = ROOT / "tests/scripts" / f"_quick_{a.kind}.txt"
    script.write_text(f"# Generated by tools/quick_test.py {a.kind} (not in Git; docs/05-test-toolbox.md)\n" + "\n".join(lines) + "\n",
                      encoding="utf-8", newline="\n")

    env = []
    states = [DEFAULT_STATE]
    if a.kind == "picture":
        env.append(f"LSWTCS_GLDUMPPS={a.dumpps}")
    if a.kind == "perf":
        states = [s.strip() for s in (a.states or DEFAULT_STATE).split(",") if s.strip()]
        env += [f"LSWTCS_ABCYCLE={a.cycle}", f"LSWTCS_ABSTATES={','.join(states)}"]
    env += a.env
    timeout = a.timeout or {"boot": 300, "level": 600, "picture": 720, "play": 600 + int(secs), "perf": 600 + int(secs)}[a.kind]

    cmd = [sys.executable, str(ROOT / "tools/emu_run.py"), "--profile", str(ROOT / "profiles/lotr-quick.env"), "--script", script.name,
           "--nro", a.nro, "--timeout", str(timeout), "--out", str(ROOT / "private/emu-runs")]
    for e in env:
        cmd += ["--env", e]
    if a.system_language:
        cmd += ["--system-language", a.system_language]
    out = run(cmd)

    m = re.search(r"^logs: (.+)$", out, re.M)
    if not m:
        print("quick_test: no log folder (see above)")
        return 1
    folder = Path(m.group(1).strip())
    if not folder.is_absolute():
        folder = ROOT / folder
    log = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace").splitlines()

    print(f"\n==== quick_test {a.kind}: {folder}")
    res = re.search(r"^result: (.+)$", out, re.M)
    print("result:", res.group(1) if res else "?")
    t, fr = level_time(log)
    if a.kind != "boot":
        print("in the level:", f"{t:.0f} s, frame {fr}" if t is not None else "not reached")
    crash = [l for l in log if any(k in l for k in ("[CRASH]", "[FATAL]", "bad_alloc", "terminate called", "[EXCEPTION]"))]
    print("crash lines:", len(crash))
    for l in crash[:5]:
        print("  ", l[:200])
    for tag in ("[GAMEOOM]", "[XACREDIT]", "[DIRTYMISS]"):
        hits = [l for l in log if tag in l]
        if hits:
            print(f"{tag} lines: {len(hits)}")
            if tag == "[DIRTYMISS]":   # A/B state b: a page changed by a writer that does not mark (kernel_stubs.cpp gpu_shm_track)
                for l in hits[:8]:
                    print("  ", l[:200])
    gp = [l for l in after_level(log) if l.startswith("[GPUPAGES] per frame")]
    for l in gp[-3:]:
        print(l[:240])
    if a.kind == "picture":
        print("[RESOLVECPU] lines:", sum(1 for l in log if "[RESOLVECPU]" in l))
        for p in sorted(folder.glob("dumpps_*.png")) + sorted(folder.glob("post_*_rgb.png")) + sorted(folder.glob("shot_*.png")):
            print("  ", p.name)
        print("the composite's output (whole picture in the emulator): dumpps_*_1B9B267C.png; shot_* is still cropped there")
    if a.kind == "play":
        aw = [l for l in log if "[XAWAIT]" in l]
        if aw:
            print(aw[-1][:200])
        au = [l for l in log if l.startswith("[AUDIO]")]
        if au:
            print(au[-1][:200])
    if a.kind == "perf":
        perf_table(log, states)
    return 0


if __name__ == "__main__":
    sys.exit(main())
