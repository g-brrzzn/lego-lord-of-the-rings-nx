"""Sharpness of pictures: variance of a 4-neighbour Laplacian on the luma, over the whole picture and in a 3x3 grid of regions.

usage: python tools/sharpness.py <png> [<png> ...]

Console gameplay 10 (2 December 2026, capture 5182): the composite's output (dumpps_*_1B9B267C) measured ~630, and after PS
5E91DF66 (draw #3152) ~180; every later step stayed there. Run it on a capture's dumpps_* files in draw order: the first step
where the number drops is the pass that softens the picture. Grid cells are in reading order (top-left to bottom-right).
"""
import sys
import numpy as np
from PIL import Image


def lap_var(y):
    lap = -4 * y[1:-1, 1:-1] + y[:-2, 1:-1] + y[2:, 1:-1] + y[1:-1, :-2] + y[1:-1, 2:]
    return float(lap.var())


for path in sys.argv[1:]:
    im = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
    y = 0.299 * im[..., 0] + 0.587 * im[..., 1] + 0.114 * im[..., 2]
    h, w = y.shape
    cells = []
    for gy in range(3):
        for gx in range(3):
            cells.append(lap_var(y[gy * h // 3:(gy + 1) * h // 3, gx * w // 3:(gx + 1) * w // 3]))
    print(f"{lap_var(y):8.1f}  grid " + " ".join(f"{c:7.1f}" for c in cells) + f"  {w}x{h}  {path.replace(chr(92), '/').split('/')[-1]}")
