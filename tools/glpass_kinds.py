#!/usr/bin/env python3
"""GL draws per pass kind from a run's [GLPASS] lines (LSWTCS_GLDIAG=1): what a frame spends its draws on. 7 December 2026
(246p-sync, open world: shadow cascades 36 %, depth pre-pass 17 %, G-buffer 25 %, a 512x512 scene render 17 %; recipe 49).

usage: python tools/glpass_kinds.py <stdout.log or run folder> [--every N]

Kinds (LOTR's frame; pitch and render-target count as [GLPASS] prints them):
  shadow   pitch 960, no MSAA, no colour target (the sun's cascades; build 248's letters " and \\ skip them)
  prepass  pitch 1280, no colour target, depth base 1536 (the depth pre-pass before the G-buffer)
  gbuffer  three colour targets (the G-buffer)
  early    passes 0-3 with one colour target at pitch 1280 (the open world's 512x512 scene render, resolved with a mip chain)
  other    the rest (post-processing, clears, HUD)
Each logged replay is one row (every Nth printed); the last line gives the median shares.
"""
import argparse
import collections
import re
import statistics
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("log", type=Path)
ap.add_argument("--every", type=int, default=1)
a = ap.parse_args()
log = a.log / "stdout.log" if a.log.is_dir() else a.log
pat = re.compile(r"\[GLPASS\] replay (\d+) pass (\d+): pitch (\d+) msaa (\d+) c0 \S+ c1 \S+ nrt (\d+) d (\d+)/\S+ \| "
                 r"draws (\d+)/(\d+)/(\d+)/(\d+)")
rows = collections.OrderedDict()
for line in open(log, errors="replace"):
    m = pat.search(line)
    if not m:
        continue
    r, p, pitch, msaa, nrt, d = (int(m[i]) for i in range(1, 7))
    n = sum(int(m[i]) for i in range(7, 11))
    if pitch == 960 and msaa == 0 and nrt == 0:
        kind = "shadow"
    elif pitch == 1280 and nrt == 0 and d == 1536:
        kind = "prepass"
    elif nrt == 3:
        kind = "gbuffer"
    elif p <= 3 and nrt == 1 and pitch == 1280:
        kind = "early"
    else:
        kind = "other"
    rows.setdefault(r, collections.Counter())[kind] += n
kinds = ["shadow", "prepass", "gbuffer", "early", "other"]
print(f"{'replay':>7} {'total':>6} " + " ".join(f"{k:>8}" for k in kinds))
shares = collections.defaultdict(list)
for i, (r, c) in enumerate(rows.items()):
    tot = sum(c.values())
    for k in kinds:
        shares[k].append(c[k] / tot if tot else 0)
    if i % a.every == 0:
        print(f"{r:7d} {tot:6d} " + " ".join(f"{c[k]:8d}" for k in kinds))
if rows:
    print(f"{'median':>7} {'':6} " + " ".join(f"{100 * statistics.median(shares[k]):7.1f}%" for k in kinds) + f"  ({len(rows)} replays)")
