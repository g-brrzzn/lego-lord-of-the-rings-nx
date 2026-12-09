"""The flush-to-zero toggles read a run-time mask, so one switch can leave FZ off and skip every `msr fpcr` they would issue.

Why: XenonRecomp brackets VMX float ops with ctx.fpscr.enableFlushMode() (the 360's VMX flushes denormals) and FPU ops with
disableFlushMode() (the FPU does not). Each change writes FPCR (`msr fpcr`), which serializes the core. The generated code
holds 65,076 conditional disables, 620 conditional enables, 625 unconditional enables and 530 unconditional disables (an
unconditional one where the recompiler knows the state changed inside a block). Console gameplay 20 (build 227p): 3.74 % of
the main thread's hwprof samples sit at or just after an `msr fpcr`.

What it changes in nv/ (run after quantum_tramp.py): ppc_context.h only.
- `extern "C" uint32_t lsw_flush_mask;` (kernel_stubs.cpp): 0 leaves FZ off (the default since build 230, after console
  gameplay 21: main-thread CPU -4.0 to -4.6 %); FZ|FZ16 = the toggles as generated (LSWTCS_FPCRFIXED=0, except in states with
  the A/B letter '!'). With 0, VMX float ops keep denormals where the 360 flushes them.
- enableFlushMode(): `if ((csr & m) != m)` with m = lsw_flush_mask; with m = 0 it never writes FPCR.
- enableFlushModeUnconditional(): writes only when m != 0.
- disableFlushModeUnconditional(): the conditional form (writes only when csr has FZ). csr mirrors FPCR in the thread, so with
  the default mask it writes exactly when the generated form did.
- disableFlushMode(): unchanged (with m = 0 a thread left with FZ on clears it at its next FPU op).

Build 276, stage 2 (its own mark): `LSW_FPCR_CONST` (CMake option, GameCode only, default ON) makes all four toggles empty at
compile time: `if constexpr (LSW_FPCR_CONST != 0) return;` at the top of each. FZ is then never set by guest code, so the
disables have nothing to clear. Why: with the run-time mask each of the ~67,000 sites still loads the mask and ctx.fpscr.csr
and branches (273p: the csr load 0.9 % of the main thread's guest-code samples) and adds code to fetch. LSWTCS_FPCRFIXED=0 has
no effect in such a build (kernel_stubs.cpp says so); build with -DLSW_FPCR_CONST=OFF for the toggles.

Usage: python tools/passes/flush_mask.py <nv dir> [--check]
--check: exits 1 if the header is not in the rewritten form. Idempotent.
"""
import argparse, pathlib, sys

MARK = "// ---- flush_mask.py"
ANCHOR = "struct PPCFPSCRRegister\n"
HDR = MARK + """ (FZ toggles read lsw_flush_mask: FZ|FZ16 = as generated, 0 = FZ stays off; kernel_stubs.cpp) ----
extern "C" uint32_t lsw_flush_mask;
"""
EDITS = [
    ("""    inline void enableFlushModeUnconditional() noexcept
    {
        csr |= FlushMask;
        setcsr(csr);
    }
""", """    inline void enableFlushModeUnconditional() noexcept
    {
        const uint32_t m = lsw_flush_mask;
        if (m) { csr |= m; setcsr(csr); }
    }
"""),
    ("""    inline void disableFlushModeUnconditional() noexcept
    {
        csr &= ~FlushMask;
        setcsr(csr);
    }
""", """    inline void disableFlushModeUnconditional() noexcept
    {
        if ((csr & FlushMask) != 0) { csr &= ~FlushMask; setcsr(csr); }
    }
"""),
    ("""    inline void enableFlushMode() noexcept
    {
        if ((csr & FlushMask) != FlushMask) [[unlikely]]
        {
            csr |= FlushMask;
            setcsr(csr);
        }
    }
""", """    inline void enableFlushMode() noexcept
    {
        const uint32_t m = lsw_flush_mask;
        if ((csr & m) != m) [[unlikely]]
        {
            csr |= m;
            setcsr(csr);
        }
    }
"""),
]


MARK2 = "// ---- flush_mask.py stage 2"
HDR2 = MARK2 + """ (LSW_FPCR_CONST: the toggles empty at compile time; GameCode sets it, the runtime does not) ----
#ifndef LSW_FPCR_CONST
#define LSW_FPCR_CONST 0
#endif
"""
METHODS = ("enableFlushModeUnconditional", "disableFlushModeUnconditional", "enableFlushMode", "disableFlushMode")


def stage2(t):
    if MARK2 in t:
        return t
    t = t.replace(ANCHOR, HDR2 + ANCHOR, 1)
    for m in METHODS:
        head = f"    inline void {m}() noexcept\n    {{\n"
        if t.count(head) != 1:
            sys.exit(f"ppc_context.h: {m} not found once")
        t = t.replace(head, head + "        if constexpr (LSW_FPCR_CONST != 0) return;\n", 1)
    return t


def rewrite(t):
    if MARK in t:
        return stage2(t)
    if t.count(ANCHOR) != 1:
        sys.exit("ppc_context.h: PPCFPSCRRegister not found once")
    t = t.replace(ANCHOR, HDR + ANCHOR, 1)
    for old, new in EDITS:
        if t.count(old) != 1:
            sys.exit("ppc_context.h: a flush-mode method is not in the generated form:\n" + old)
        t = t.replace(old, new, 1)
    return stage2(t)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nv", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    p = a.nv / "ppc_context.h"
    raw = p.read_bytes()
    crlf = b"\r\n" in raw
    t = raw.decode("utf-8").replace("\r\n", "\n")
    new = rewrite(t)
    if a.check:
        print("ppc_context.h " + ("in" if new == t else "not in") + " the flush-mask form")
        sys.exit(0 if new == t else 1)
    if new != t:
        p.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8"))
    print("ppc_context.h: " + ("flush toggles read lsw_flush_mask" if new != t else "already rewritten"))


if __name__ == "__main__":
    main()
