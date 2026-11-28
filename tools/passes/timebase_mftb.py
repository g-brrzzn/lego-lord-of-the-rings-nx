"""mftb as the 50 MHz guest time base (the generated code's `__rdtsc()` -> `lsw_guest_timebase()`), as TCS's generated code has it.

XenonRecomp emits `mftb` as `__rdtsc()`, which ppc_context.h implements as `mrs cntvct_el0`. Two things are wrong with that on the Switch:
  1. Horizon does not let EL0 read the VIRTUAL counter (cntvct_el0): the first mftb (sub_82CFC278 in LOTR) is an illegal instruction, console run 1
     (28 November 2026) crashed there after 4 s. The emulator allows it, so no emulator run could show it. (The physical counter, cntpct_el0, is readable.)
  2. The counter runs at 19.2 MHz, while the game converts time-base ticks with the 360's 50 MHz: game time ran at 0.384x.
TCS's generated code calls `lsw_guest_timebase()` (kernel_stubs.cpp: QueryPerformanceCounter scaled to 50 MHz); its files declare
`extern "C" uint64_t lsw_guest_timebase(void);` on line 2. This pass does the same for every ppc_recomp.N.cpp that uses `__rdtsc()`.
ppc_context.h is not touched (its inline __rdtsc is then unused by the generated code).

Usage: python tools/passes/timebase_mftb.py <output dir> [--check]
--check: exits 1 unless no file uses `__rdtsc()` and every file that calls lsw_guest_timebase() declares it. Idempotent.
"""
import argparse, pathlib, re, sys

DECL = 'extern "C" uint64_t lsw_guest_timebase(void);   // mftb: 360 time base rate (kernel_stubs.cpp)\n'

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("output", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    changed = bad = 0
    for p in sorted(a.output.glob("ppc_recomp.*.cpp")):
        raw = p.read_bytes()
        crlf = b"\r\n" in raw
        t = raw.decode("utf-8").replace("\r\n", "\n")
        if "__rdtsc()" in t:
            if a.check:
                bad += 1
                continue
            t = t.replace("__rdtsc()", "lsw_guest_timebase()")
            # after the file's first line (`#include "ppc_context.h"`), as in TCS's output
            first, rest = t.split("\n", 1)
            t = first + "\n" + DECL + rest
            p.write_bytes((t.replace("\n", "\r\n") if crlf else t).encode("utf-8"))
            changed += 1
        elif "lsw_guest_timebase()" in t and DECL not in t:
            bad += 1
    if a.check:
        print(f"{bad} files not converted" if bad else "applied in every file")
        return 1 if bad else 0
    print(f"{changed} files converted")
    return 0

if __name__ == "__main__":
    sys.exit(main())
