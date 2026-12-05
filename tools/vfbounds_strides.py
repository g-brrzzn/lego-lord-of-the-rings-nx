#!/usr/bin/env python3
"""[VFBOUNDS] over-reads grouped by VS address, with the stride the buffer actually fits.

4 December 2026 (the stretched triangles): a draw that reads past its vertex fetch size because its VS has the wrong vfetch
stride shows a fetch size that is an exact multiple of (max index + base + 1) x another stride. Run 360: the VS slot at
840433A0 came as five microcodes (strides 6, 7, 10, 11 words) and F67EE481 (11 words) drew 112 times from a buffer of exactly
24 bytes a vertex: D3D re-patches the slot in place, and the walk read a later patch (docs/progress-log.md, side session).

Usage: python tools/vfbounds_strides.py <stdout.log> [...]
Needs the "| VS at XXXXXXXX" tail of the [VFBOUNDS] draw line (build of 4 December 2026 on); older logs print "?" there.
"""
import collections
import re
import sys

PAT = re.compile(r"\[VFBOUNDS\]   draw VS (\w+): (\d+) indices .*max index (\d+) \+ base (\d+), fetch \d+ stride (\d+) words: "
                 r"needs (\d+) bytes, size (\d+) at (\w+)(?: \| VS at (\w+))?")


def main(paths):
    rows = collections.Counter()
    for path in paths:
        with open(path, errors="replace") as f:
            for line in f:
                m = PAT.search(line)
                if not m:
                    continue
                key, _n, mx, base, stride, _need, size, _va, vs = m.groups()
                verts = int(mx) + int(base) + 1
                size = int(size)
                rows[(vs or "?", key[:8], int(stride), size, verts)] += 1
    if not rows:
        print("no [VFBOUNDS] draw lines")
        return 1
    print(" draws  VS at     key       stride  fetch size  vertices  bytes a vertex  fits exactly")
    for (vs, key, stride, size, verts), c in sorted(rows.items()):
        per = size / verts
        exact = f"{int(per) // 4} words" if size % verts == 0 and int(per) % 4 == 0 else ""
        print(f"{c:6d}  {vs:8s}  {key}  {stride:3d} w  {size:10d}  {verts:8d}  {per:14.2f}  {exact}")
    by_vs = collections.defaultdict(set)
    for (vs, key, stride, _s, _v) in rows:
        by_vs[vs].add((key, stride))
    for vs, keys in sorted(by_vs.items()):
        if len(keys) > 1:
            print(f"VS address {vs}: {len(keys)} microcodes: " + ", ".join(f"{k} ({s} words)" for k, s in sorted(keys)))
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1:]))
