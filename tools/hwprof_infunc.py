#!/usr/bin/env python3
"""Samples per hwprof window and thread whose stack passes through a function (8 December 2026, build 264).

    python tools/hwprof_infunc.py <run folder with hwprof.txt> <elf> <function> [<function> ...]

Each function's address range comes from the ELF's symbol table (nm -S; C names, or mangled C++ names). A sample counts
when any frame of its stack (leaf or return address) falls inside the range. Prints, per window, the samples by thread
and, with the window's own sample count for that thread, the approximate seconds (60 s / samples of the thread).

Found with it: in console 263p the render thread had 1,581, 641 and 237 samples (windows 0-2, the level loads) inside
nouveau_bo_ref, i.e. libdrm's fence wait when Mesa freed a buffer the GPU was still using (docs/06-analysis-recipes.md 55).
"""
import collections
import subprocess
import sys

NM = 'C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe'


def ranges(elf, names):
    out = subprocess.run([NM, '-S', elf], capture_output=True, text=True).stdout
    want, got = set(names), {}
    for line in out.splitlines():
        p = line.split()
        if len(p) == 4 and p[3] in want:
            got[p[3]] = (int(p[0], 16), int(p[0], 16) + int(p[1], 16))
    for n in names:
        if n not in got:
            sys.exit(f'{n}: not in the symbol table (with a size) of {elf}')
    return got


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    run, elf, names = sys.argv[1], sys.argv[2], sys.argv[3:]
    rg = ranges(elf, names)
    w, th, total = -1, {}, collections.Counter()
    hits = collections.Counter()
    for line in open(run + '/hwprof.txt'):
        if line.startswith('window'):
            w += 1
            th = {}
            continue
        if line.startswith('thread '):
            p = line.split()
            th[p[1]] = p[2]
            continue
        if not line.startswith('s '):
            continue
        p = line.split()
        n, name = int(p[4]), th.get(p[1], '?')
        total[(w, name)] += n
        frames = [int(a, 16) for a in p[5:] if a != '0']
        for f, (lo, hi) in rg.items():
            if any(lo <= a < hi or lo <= a - 4 < hi for a in frames):
                hits[(w, name, f)] += n
    for (wi, name, f), n in sorted(hits.items()):
        tot = total[(wi, name)]
        print(f'window {wi} {name:16s} {f}: {n} samples of {tot} (~{60.0 * n / tot:.1f} s)')


if __name__ == '__main__':
    main()
