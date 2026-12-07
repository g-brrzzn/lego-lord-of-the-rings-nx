"""Game frames a second over a console session, in fixed windows (recipe 51). 7 December 2026.

    python tools/fps_stretches.py <frames.log> [--win 30] [--from S --to S]

frames.log's second column is the game frame's serial; the first counts replays, and a replay can repeat a frame, so frames/s
here = serial difference / time. Per window: frames/s, the slowest one-second slot (p10) and the median draws a frame (the draw
count tells areas apart when the log has no level names: LOTR's open world ~3,200-3,600, the Prologue / a story level ~2,100-2,500).
"""
import argparse, statistics

ap = argparse.ArgumentParser()
ap.add_argument('frames')
ap.add_argument('--win', type=float, default=30.0)
ap.add_argument('--from', dest='t0', type=float, default=None)
ap.add_argument('--to', dest='t1', type=float, default=None)
a = ap.parse_args()
rows = []
for line in open(a.frames, errors='replace'):
    if line.startswith('#'):
        continue
    p = line.split()
    try:
        rows.append((float(p[2]), int(p[1]), int(p[8])))
    except (IndexError, ValueError):
        pass
if a.t0 is not None or a.t1 is not None:
    lo = a.t0 if a.t0 is not None else -1
    hi = a.t1 if a.t1 is not None else 1e18
    seg = [r for r in rows if lo <= r[0] < hi]
    dt = seg[-1][0] - seg[0][0]
    print(f'{seg[0][0]:.0f}-{seg[-1][0]:.0f} s: {(seg[-1][1] - seg[0][1]) / dt:.1f} frames/s, '
          f'draws p50 {statistics.median(r[2] for r in seg):.0f}')
    raise SystemExit
i = 0
while i < len(rows):
    j = i
    while j < len(rows) and rows[j][0] < rows[i][0] + a.win:
        j += 1
    seg = rows[i:j]
    if len(seg) > 2 and seg[-1][0] > seg[0][0]:
        secs = {}
        for t, s, _ in seg:
            secs.setdefault(int(t), set()).add(s)
        per = sorted(len(v) for v in secs.values())
        print(f'{seg[0][0]:5.0f}-{seg[-1][0]:4.0f} s  {(seg[-1][1] - seg[0][1]) / (seg[-1][0] - seg[0][0]):5.1f} frames/s'
              f'  (1 s p10 {per[len(per) // 10]:2d})  draws p50 {statistics.median(r[2] for r in seg):5.0f}')
    i = max(j, i + 1)
