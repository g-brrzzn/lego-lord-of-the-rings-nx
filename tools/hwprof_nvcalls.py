"""Which nvservices calls each thread sat in, per hwprof window (build 269, console 268p).

Build 268's [KICKWATCH] showed that a stuck nvGpuChannelKickoff comes with the GPU idle and even a zero-timeout fence query
blocking for seconds: the whole GPU service stops answering. This tool asks which of our calls were inside nvservices at those
times: for every hwprof sample whose stack passes through an nv* / nouveau / drm function of libnx or libdrm, it names the
outermost such function (the call our code made) and the first caller outside them, per thread, weighted by the sample count.

    python tools/hwprof_nvcalls.py <hwprof.txt> <elf> [--windows 1,2,3] [--top 25]

Windows are numbered from 0 in file order (60 s each in a console session). Nothing is sent anywhere.
"""
import argparse, bisect, collections, re, subprocess

NM = "C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe"
NVRE = re.compile(r"^(nv[A-Z]\w*|_?nouveau_\w+|drm\w*|__nv\w*|nvIoctl\w*)$")


def load_syms(elf):
    out = subprocess.run([NM, "-C", "--defined-only", "-n", elf], capture_output=True, text=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        p = line.split(None, 2)
        if len(p) == 3 and p[1] in "tTwW":
            addrs.append(int(p[0], 16)); names.append(p[2])
    return addrs, names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("hwprof"); ap.add_argument("elf")
    ap.add_argument("--windows", default="")
    ap.add_argument("--top", type=int, default=25)
    a = ap.parse_args()
    want = {int(x) for x in a.windows.split(",") if x} if a.windows else None
    addrs, names = load_syms(a.elf)
    base = 0
    def name_of(off):
        i = bisect.bisect_right(addrs, off) - 1
        return names[i].split("(")[0] if i >= 0 else "?"
    win = -1; tname = {}
    tot = collections.Counter(); per = collections.Counter(); thread_nv = collections.Counter(); thread_all = collections.Counter()
    for line in open(a.hwprof, encoding="latin-1"):
        if line.startswith("window"):
            win += 1; continue
        if line.startswith("thread"):
            p = line.split(); tname[int(p[1])] = p[2]; continue
        if not line.startswith("s ") or (want is not None and win not in want):
            continue
        p = line.split()
        tid, n = int(p[1]), int(p[4])
        stack = [name_of(int(x, 16)) for x in p[5:] if x != "0"]
        thread_all[tname.get(tid, tid)] += n
        nv_idx = [i for i, f in enumerate(stack) if NVRE.match(f)]
        if not nv_idx:
            continue
        outer = nv_idx[-1]
        caller = stack[outer + 1] if outer + 1 < len(stack) else "(stack cut)"
        key = (tname.get(tid, tid), stack[outer], caller)
        per[key] += n; thread_nv[tname.get(tid, tid)] += n; tot[stack[outer]] += n
    print("outermost nv call: samples")
    for k, v in tot.most_common(a.top): print(f"  {v:8d} {k}")
    print("\nthread, nv call, caller: samples")
    for k, v in per.most_common(a.top): print(f"  {v:8d} {k[0]:18s} {k[1]:32s} <- {k[2]}")
    print("\nthread: samples in nv calls / all samples")
    for k, v in thread_nv.most_common(a.top): print(f"  {k:18s} {v:8d} / {thread_all[k]:8d}")


if __name__ == "__main__":
    main()
