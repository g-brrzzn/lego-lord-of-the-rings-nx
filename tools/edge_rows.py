"""Mean brightness and dark share of the last rows (and columns) of pictures: finds an edge band that a resolution scale left
undrawn.

usage: python tools/edge_rows.py <png or dir> ... [--n 20] [--dark 2]

For each picture: the mean of R, G, B on each of the last n rows (top to bottom) and the share of pixels under --dark there; the
same for the last n columns with --cols. Gameplay 18: at 7/8 and 5/8 the last ~8 and ~11 rows were black in every capture and in
the composite's dump, none at 3/4 or full (a viewport truncated to 157 rows in storage of 158; recipe 30).
"""
import argparse, os
import numpy as np
from PIL import Image

ap = argparse.ArgumentParser()
ap.add_argument("paths", nargs="+")
ap.add_argument("--n", type=int, default=20)
ap.add_argument("--dark", type=float, default=2.0)
ap.add_argument("--cols", action="store_true")
a = ap.parse_args()
files = []
for p in a.paths:
    files += [os.path.join(p, f) for f in sorted(os.listdir(p)) if f.endswith(".png")] if os.path.isdir(p) else [p]
for f in files:
    m = np.asarray(Image.open(f).convert("RGB")).astype(float).mean(axis=2)
    if a.cols:
        m = m.T
    tail = m[-a.n:]
    print(f"{os.path.basename(f)} ({m.shape[1]}x{m.shape[0]}{', columns' if a.cols else ''}), last {a.n} rows, top to bottom:")
    print("  mean: " + " ".join(f"{x:.0f}" for x in tail.mean(axis=1)))
    print("  dark: " + " ".join(f"{x:.2f}" for x in (tail < a.dark).mean(axis=1)))
