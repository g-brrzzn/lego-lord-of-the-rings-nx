#!/usr/bin/env python3
"""glthread finishes per GL call and per A/B state, from a run's stdout.log (7 December 2026, runs 431-433).

With LSWTCS_GLSYNCLOG=1 the render thread prints, every 60 replays, `[GLSYNC] per replay: Func Nx Tms ...` (the top 8 calls that
glthread could not queue: Mesa's _mesa_glthread_finish_before hook, gl_backend.cpp glsync_report). This tool gives each line to the
A/B state current when it was printed ([ABCYCLE] / [ABTOGGLE] lines), drops the first line after each switch (its 60 replays
straddle two states) and the lines before --from-replay, and prints per state the mean count and ms a replay of each call.
Counts hold for the console; in the emulator the times only rank (the first finish of a replay pays for Mesa's whole queue).

    python tools/glsync_states.py <run folder or stdout.log> [--from-replay 3000] [--tail 2]
"""
import argparse
import collections
import os
import re
import sys

AB = re.compile(r"\[AB(?:CYCLE|TOGGLE)\].*?state (\S+) from replay (\d+)")
SYNC = re.compile(r"\[GLSYNC\] per replay:(.*)")
ITEM = re.compile(r"(\w+) ([\d.]+)x ([\d.]+)ms")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("path")
    ap.add_argument("--from-replay", type=int, default=3000, help="ignore lines before this replay (loading, menus)")
    ap.add_argument("--tail", type=int, default=0, help="name states by their last N characters (0: whole)")
    a = ap.parse_args()
    path = os.path.join(a.path, "stdout.log") if os.path.isdir(a.path) else a.path
    state, replay, skip = "?", 0, True
    lines = collections.Counter()
    cnt = collections.defaultdict(lambda: collections.defaultdict(float))
    ms = collections.defaultdict(lambda: collections.defaultdict(float))
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = AB.search(line)
            if m:
                if m.group(1) != state:
                    skip = True
                state, replay = m.group(1), int(m.group(2))
                continue
            m = SYNC.search(line)
            if not m:
                continue
            if skip or replay < a.from_replay:
                skip = False
                continue
            name = state[-a.tail:] if a.tail else state
            lines[name] += 1
            for func, c, t in ITEM.findall(m.group(1)):
                cnt[name][func] += float(c)
                ms[name][func] += float(t)
    if not lines:
        sys.exit("no [GLSYNC] lines after replay %d (LSWTCS_GLSYNCLOG=1?)" % a.from_replay)
    for name in sorted(lines):
        n = lines[name]
        total = sum(ms[name].values()) / n
        print(f"state {name}: {n} lines of 60 replays, {total:.2f} ms waited a replay (top 8 calls)")
        for func in sorted(ms[name], key=lambda k: -ms[name][k]):
            print(f"  {func:28s} {cnt[name][func] / n:6.2f} a replay  {ms[name][func] / n:7.3f} ms")


if __name__ == "__main__":
    main()
