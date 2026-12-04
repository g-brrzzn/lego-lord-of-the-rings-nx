"""One capture frame's passes, clear rectangles and resolves, in order, from a run's stdout.log ([GLDRAWCAP] lines).

    python tools/capture_passes.py <stdout.log> [--capture N] [--list]

--list prints each capture frame's index and number of draw lines; --capture N (1-based, default: the largest) prints that frame:
runs of draws with the same target (pitch, MSAA, colour base/format, depth base, number of render targets) collapsed into one line,
each clear rectangle (the clear VS 5586AD25909212EC) with its colour mask and depth control, and each resolve with its source,
rectangle, destination, format and the clears it does after the copy. Draws that write nothing (colour mask 0, no depth or stencil
write; skipped since build 213) are left out. Then the depth bases each clear writes against the depth bases the other draws use:
a clear whose depth base no other draw tests or writes is a dead depth clear on the host (colour and depth share EDRAM on the
360, but are separate host textures here; build 217's note in docs/progress-log.md).

4 December 2026 (gameplay 11's level capture 4: the clears at depth bases 512 and 1024 are written and never used).
"""
import argparse, re, collections

CLEAR_VS = "5586AD25909212EC"
DRAW = re.compile(r"#(\d+) prim (\d+) gs \d+ n=(\d+).*?pitch=(\d+) msaa=(\d+) col=(\S+) dep=(\d+) nrt=(\d+).*?cmask=(\w+) zctl=(\w+).*?vp=(\S+).*?vs=(\w+)")
RESOLVE = re.compile(r"#(\d+) RESOLVE src=(\d+) rect=(\S+) pitch=(\d+) -> 0x(\w+) (\d+x\d+) at (\S+) tfmt=(\d+) clr c(\d+) d(\d+)")


def frames(path):
    out, cur = [], None
    for line in open(path, encoding="utf-8", errors="replace"):
        if "[GLDRAWCAP] #" not in line:
            continue
        if "[GLDRAWCAP] #0 " in line:
            cur = []
            out.append(cur)
        if cur is not None:
            cur.append(line.rstrip("\n"))
    return out


def writes_nothing(cmask, zctl):
    z = int(zctl, 16)
    return cmask == "0" and not (z & 4 and z & 2) and not (z & 1)


def show(lines):
    prev, run, first = None, 0, None
    clear_depth, used_depth = collections.Counter(), collections.Counter()

    def flush():
        if prev and run:
            print(f"  draws #{first}..: {run:4d}  pitch={prev[0]} msaa={prev[1]} col={prev[2]} dep={prev[3]} nrt={prev[4]}")

    for l in lines:
        m = RESOLVE.search(l)
        if m:
            flush(); prev, run = None, 0
            i, src, rect, pitch, dst, size, at, tf, cc, cd = m.groups()
            print(f"RESOLVE #{i} src={src} rect={rect} pitch={pitch} -> {dst} {size} tfmt={tf} then clear colour={cc} depth={cd}")
            continue
        m = DRAW.search(l)
        if not m:
            continue
        i, prim, n, pitch, msaa, col, dep, nrt, cmask, zctl, vp, vs = m.groups()
        z = int(zctl, 16)
        if vs.upper() == CLEAR_VS:
            flush(); prev, run = None, 0
            if z & 6 == 6 or z & 1:
                clear_depth[int(dep)] += 1
            print(f"CLEARRECT #{i} n={n} pitch={pitch} msaa={msaa} col={col} dep={dep} cmask={cmask} zctl={zctl} vp={vp}")
            continue
        if writes_nothing(cmask, zctl):
            continue
        if z & 2 or z & 1:
            used_depth[int(dep)] += 1
        key = (pitch, msaa, col, dep, nrt)
        if key != prev:
            flush(); prev, run, first = key, 0, i
        run += 1
    flush()
    print("\ndepth bases written by clear rectangles (clears) against draws that test or write depth or stencil there (draws):")
    for b in sorted(set(clear_depth) | set(k for k in used_depth if k >= 0)):
        dead = "  <- no draw uses it: dead depth clear on the host" if clear_depth[b] and not used_depth[b] else ""
        print(f"  base {b:5d}: clears {clear_depth[b]:3d}, draws {used_depth[b]:5d}{dead}")
    print("(a depth resolve, src=4, reads the depth of the target bound at that point; check the RESOLVE lines above too)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("--capture", type=int, default=0)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    fs = frames(a.log)
    if not fs:
        print("no [GLDRAWCAP] frames"); return
    if a.list:
        for k, f in enumerate(fs, 1):
            print(f"capture {k}: {len(f)} draw lines")
        return
    k = a.capture or max(range(1, len(fs) + 1), key=lambda j: len(fs[j - 1]))
    print(f"capture {k} of {len(fs)}: {len(fs[k - 1])} draw lines")
    show(fs[k - 1])


if __name__ == "__main__":
    main()
