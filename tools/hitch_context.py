"""Put each [HITCH] of a console session in its context: a load ([LOADEP] swap range), a menu or frozen scene ([MENUPROBE]),
or play, and the level then ([LEVEL]); prints the totals per context and the worst hitches with their parts.

    python tools/hitch_context.py <stdout.log> [--min MS] [--top N]

Build 266 (8 December 2026, console 265p sessions): the maintainer reported stutters "mostly in cutscenes"; [LOADEP] gives the swap
ranges of loads, [MENUPROBE] marks replays the probe saw as a frozen scene, the rest is play (cutscenes included: no marker).
"""
import argparse
import re
import sys
from collections import defaultdict

HITCH = re.compile(r"^\[HITCH\] replay (\d+) t ([\d.]+): (\d+) ms since the last \(normal (\d+)\).*?\| replay ([\d.]+):([^|]*)\|"
                   r" gpu wait ([\d.]+), program hold ([\d.]+) \| draws (\d+).*?\| file reads ([\d.]+) KB \| cpu ms:([^|]*)")
LOADEP = re.compile(r"^\[LOADEP\] #(\d+) .*?\| swaps (\d+)-(\d+) \| file calls over (\d+) ms \| game read ([\d.]+) MB")
LEVEL = re.compile(r"^\[LEVEL\] (\S+) \(frame (\d+)\)")
MENU = re.compile(r"^\[MENUPROBE\] replay (\d+): (frozen scene|.*?menu)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--min", type=int, default=100)
    ap.add_argument("--top", type=int, default=15)
    a = ap.parse_args()
    hitches, loads, levels, menus = [], [], [], set()
    for line in open(a.log, encoding="utf-8", errors="replace"):
        m = HITCH.match(line)
        if m:
            hitches.append(dict(replay=int(m.group(1)), t=float(m.group(2)), ms=int(m.group(3)), normal=int(m.group(4)),
                                rp=float(m.group(5)), parts=m.group(6).strip(), gpuwait=float(m.group(7)),
                                hold=float(m.group(8)), draws=int(m.group(9)), reads=float(m.group(10)), cpu=m.group(11).strip()))
            continue
        m = LOADEP.match(line)
        if m:
            if float(m.group(5)) >= 1.0:
                loads.append((int(m.group(2)), int(m.group(3))))
            continue
        m = LEVEL.match(line)
        if m:
            levels.append((int(m.group(2)), m.group(1)))
            continue
        m = MENU.match(line)
        if m:
            menus.add(int(m.group(1)))
    def ctx(h):
        r = h["replay"]
        for s, e in loads:
            if s - 2 <= r <= e + 2:
                return "load"
        if any(abs(r - x) <= 30 for x in menus):
            return "menu/frozen"
        return "play (cutscenes included)"
    def level(h):
        name = "?"
        for f, n in levels:
            if f <= h["replay"]:   # [LEVEL] frame is a game frame; replays track it closely enough for a label
                name = n
        return name
    tot = defaultdict(lambda: [0, 0.0])
    span_t = hitches[-1]["t"] if hitches else 0
    for h in hitches:
        if h["ms"] < a.min:
            continue
        c = ctx(h)
        tot[c][0] += 1
        tot[c][1] += (h["ms"] - h["normal"]) / 1000.0
    print(f"{a.log}: {len(hitches)} hitches over {span_t:.0f} s; loads with 1 MB+ read: {len(loads)}")
    for c, (n, s) in sorted(tot.items(), key=lambda kv: -kv[1][1]):
        print(f"  {c:28s} {n:4d} hitches of {a.min} ms+, {s:6.1f} s beyond the normal frame")
    print(f"worst {a.top} outside loads:")
    rest = sorted((h for h in hitches if ctx(h) != "load"), key=lambda h: -h["ms"])[: a.top]
    for h in rest:
        print(f"  t {h['t']:6.1f} replay {h['replay']:5d} {h['ms']:5d} ms [{ctx(h)[:4]}] {level(h)[-34:]:34s} | replay {h['rp']:.0f}: "
              f"{h['parts'][:60]} | gpuwait {h['gpuwait']:.0f} hold {h['hold']:.0f} | reads {h['reads']:.0f} KB | {h['cpu'][:70]}")


if __name__ == "__main__":
    sys.exit(main())
