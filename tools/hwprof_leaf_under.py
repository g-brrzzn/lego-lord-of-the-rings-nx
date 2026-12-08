#!/usr/bin/env python3
"""Leaf functions of the hwprof samples whose stack passes through a function, per window and thread (8 December 2026,
build 266).

    python tools/hwprof_leaf_under.py <run folder with hwprof.txt> <elf> <function> [--windows 1,2] [--top 8]

Tells whether a thread inside a call was blocked in the kernel (leaf in an svc wrapper such as svcSendSyncRequest or
svcWaitSynchronization) or busy in user code. Found with it: console 265p's 1-8 s GPU submits (recipe 57).
"""
import argparse
import bisect
import collections
import subprocess

NM = 'C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe'


def symbols(elf):
    out = subprocess.run([NM, '-S', '-C', '--defined-only', elf], capture_output=True, text=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split(None, 3)
        if len(p) == 4 and p[2] in 'tTwW':
            syms.append((int(p[0], 16), int(p[0], 16) + int(p[1], 16), p[3]))
    syms.sort()
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('run')
    ap.add_argument('elf')
    ap.add_argument('function')
    ap.add_argument('--windows', default='')
    ap.add_argument('--top', type=int, default=8)
    a = ap.parse_args()
    syms = symbols(a.elf)
    starts = [s[0] for s in syms]

    def name(addr):
        i = bisect.bisect_right(starts, addr) - 1
        if i >= 0 and syms[i][0] <= addr < syms[i][1]:
            return syms[i][2][:70]
        return f'?{addr:X}'
    lo = hi = None
    for s, e, n in syms:
        if n == a.function or n.startswith(a.function + '('):
            lo, hi = s, e
            break
    if lo is None:
        raise SystemExit(f'{a.function} not found')
    want = {int(x) for x in a.windows.split(',') if x} if a.windows else None
    w, th = -1, {}
    leaves = collections.defaultdict(collections.Counter)
    for line in open(a.run + '/hwprof.txt'):
        if line.startswith('window'):
            w += 1
            th = {}
            continue
        if line.startswith('thread '):
            p = line.split()
            th[p[1]] = p[2]
            continue
        if not line.startswith('s ') or (want is not None and w not in want):
            continue
        p = line.split()
        n, tname = int(p[4]), th.get(p[1], '?')
        frames = [int(x, 16) for x in p[5:] if x != '0']
        if not any(lo <= f < hi or lo <= f - 4 < hi for f in frames):
            continue
        leaf = name(frames[0]) if frames else '?'
        nxt = name(frames[1] - 4) if len(frames) > 1 else ''
        leaves[(w, tname)][f'{leaf} <- {nxt}'] += n
    for (wi, tname), c in sorted(leaves.items()):
        tot = sum(c.values())
        print(f'window {wi} {tname}: {tot} samples under {a.function}')
        for k, n in c.most_common(a.top):
            print(f'   {n:6d}  {k}')


if __name__ == '__main__':
    main()
