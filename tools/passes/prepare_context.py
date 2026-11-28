"""Runtime-facing edits to the generated ppc_context.h, taken from the TCS port's cumulative generated-code patch.

TCS (lswtcs-nx) made these edits by hand in `source/Convert 360/LSWTCS/output/ppc_context.h`; its runtime
(LSWTCSRuntime, copied into this repo) depends on them. LOTR's generator writes the same raw header (XenonUtils'
ppc_context.h), so the same edits apply word for word. Each edit is an OLD -> NEW replacement of one exact block:

  prologue  GIL fairness counter in PPC_FUNC_PROLOGUE (lswtcs_gil_ctr / lswtcs_gil_quantum, kernel_stubs.cpp)
  host      the address fold: PPC_HOST, ppc_fold, ppc_view_base; tune_context.py --fold-fast replaces the table form
  loads     the eight scalar PPC_LOAD_* / PPC_STORE_* macros through PPC_HOST
  dispatch  the function table above the 4 GB guest space (PPC_FUNC_TABLE_BASE), and indirect calls that check the
            target and log instead of crashing (ppc_indirect_skip_log)
  tail      #include "lsw_guest_memory_ppc.h" at the end (the runtime's optional guest-memory observer)

Not taken: TCS's game-specific declarations next to the indirect call (its HLSL compiler hooks, heap self-tests).

Usage: python tools/passes/prepare_context.py <output dir> [--check | --revert]
--check reports each edit as applied / original and exits 1 unless all are applied. Idempotent.
"""
import argparse
import pathlib
import sys

EDITS = [
    ("prologue",
     """#define PPC_FUNC_PROLOGUE() __builtin_assume(((size_t)base & 0x1F) == 0)
""",
     """// GIL fairness (LSWTCS_GIL): a cheap racy counter incremented on every guest function
// entry; every 1024th entry calls the (gated) quantum yield so a pure guest spin-wait
// — which never hits a kernel primitive — still periodically releases the GIL, letting
// the worker threads run. Zero-cost when GIL is off (lswtcs_gil_quantum early-returns,
// and the inc+branch is predicted-not-taken). Defined in kernel_stubs.cpp.
extern "C" unsigned lswtcs_gil_ctr;
extern "C" void lswtcs_gil_quantum();
#define PPC_FUNC_PROLOGUE() do { __builtin_assume(((size_t)base & 0x1F) == 0); \\
    if (__builtin_expect((((++lswtcs_gil_ctr) & 0x3FFu) == 0u), 0)) lswtcs_gil_quantum(); } while (0)

// LSWTCS address fold (LSW_ADDR_FOLD, default 1). The 360's 512 MB of physical memory appears at
// guest 0x80000000, 0xA0000000 and 0xC0000000. Switch homebrew cannot map one block at several
// writable addresses (Eden probe #1, 2026-10-06), so every guest access folds the two physical views
// 0xA0000000-0xDFFFFFFF onto 0x80000000 + (addr & 0x1FFFFFFF): one host copy, branch-free (cmov).
// LSW_ADDR_FOLD=0 = the old direct base + addr (needs the three host views mapped).
#ifndef LSW_ADDR_FOLD
#define LSW_ADDR_FOLD 1
#endif
static inline uint32_t ppc_fold(uint32_t a) {
#if LSW_ADDR_FOLD
    return (a - 0xA0000000u) < 0x40000000u ? ((a & 0x1FFFFFFFu) | 0x80000000u) : a;
#else
    return a;
#endif
}
// Host pointer for a guest address. Every generated guest access (scalar macros below, vector
// load/store, lwarx/stwcx, dcbz) goes through this. Table form of ppc_fold: ppc_view_base[i] is the
// host base for guest region i (512 MB each, addr >> 29), set at startup (main.cpp): base for most
// regions, base - 0x20000000 / base - 0x40000000 for the 0xA0000000 / 0xC0000000 views when folding.
// Shift + load + add (~2 instructions over base + x) instead of compare + cmov (+20% guest CPU time
// measured on PC, 2026-10-06). LSW_ADDR_FOLD_CMOV=1 selects the compare form for comparison.
extern "C" uint8_t* ppc_view_base[8];
#if defined(LSW_ADDR_FOLD_CMOV) && LSW_ADDR_FOLD_CMOV
#define PPC_HOST(x) (base + ppc_fold((uint32_t)(x)))
#else
#define PPC_HOST(x) (ppc_view_base[(uint32_t)(x) >> 29] + (uint32_t)(x))
#endif
"""),
    ("dispatch",
     """#define PPC_LOOKUP_FUNC(x, y) *(PPCFunc**)(x + PPC_IMAGE_BASE + PPC_IMAGE_SIZE + (uint64_t(uint32_t(y) - PPC_CODE_BASE) * 2))

#ifndef PPC_CALL_INDIRECT_FUNC
#define PPC_CALL_INDIRECT_FUNC(x) (PPC_LOOKUP_FUNC(base, x))(ctx, base)
#endif
""",
     """// Dispatch table lives OUTSIDE guest-usable memory. The XenonRecomp default
// (PPC_IMAGE_BASE + PPC_IMAGE_SIZE) overlaps the guest main stack and heaps: host function
// pointers would pre-seed guest heap blocks and guest writes would clobber dispatch slots
// (TCS, October 2026). It sits above the 4 GB guest space instead.
#define PPC_FUNC_TABLE_BASE 0x100000000ull  // above the 4GB guest space (0xC0000000 is now a physical-memory alias view)
#define PPC_LOOKUP_FUNC(x, y) *(PPCFunc**)(x + PPC_FUNC_TABLE_BASE + (uint64_t(uint32_t(y) - PPC_CODE_BASE) * 2))

#ifndef PPC_CALL_INDIRECT_FUNC
// Guarded indirect dispatch: a corrupt/uninitialized guest function pointer
// (e.g. 0xFFFFFFFF from an unpopulated vtable/callback slot) would index the
// function table out of bounds and AV. Validate the target is within the
// recompiled code range and the resolved host pointer is non-null before
// calling; otherwise skip the call rather than crash.
extern "C" void ppc_indirect_skip_log(uint32_t target, uint32_t lr);
#define PPC_CALL_INDIRECT_FUNC(x) do { \\
    uint32_t _ppc_it = (uint32_t)(x); \\
    if (_ppc_it >= PPC_CODE_BASE && _ppc_it < (PPC_CODE_BASE + PPC_CODE_SIZE)) { \\
        PPCFunc* _ppc_if = PPC_LOOKUP_FUNC(base, _ppc_it); \\
        if (_ppc_if) { _ppc_if(ctx, base); } \\
        else { ppc_indirect_skip_log(_ppc_it, (uint32_t)ctx.lr); } \\
    } else { ppc_indirect_skip_log(_ppc_it, (uint32_t)ctx.lr); } \\
} while (0)
#endif
"""),
    # OLD is a prefix of NEW here (pass_livein_regs.py later inserts its struct before the final #endif)
    ("tail",
     """#   error "Missing implementation for __rdtsc()"
#endif
""",
     """#   error "Missing implementation for __rdtsc()"
#endif

// Explicit guest access boundaries (Deko instrumentation).
#include "lsw_guest_memory_ppc.h"
"""),
]
# the eight scalar access macros, matched with their macro head so each block is unique
for bits, t in ((8, "uint8_t"), (16, "uint16_t"), (32, "uint32_t"), (64, "uint64_t")):
    swap = "" if bits == 8 else f"__builtin_bswap{bits}("
    for name, head in ((f"load{bits}", f"#define PPC_LOAD_U{bits}(x) {swap}"), (f"store{bits}", f"#define PPC_STORE_U{bits}(x, y) ")):
        EDITS.append((name, f"{head}*(volatile {t}*)(base + (x))", f"{head}*(volatile {t}*)PPC_HOST(x)"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("output", type=pathlib.Path)
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--check", action="store_true")
    g.add_argument("--revert", action="store_true")
    a = ap.parse_args()
    path = a.output / "ppc_context.h"
    raw = path.read_bytes()
    crlf = b"\r\n" in raw
    text = raw.decode("utf-8").replace("\r\n", "\n")
    applied = 0
    sys.path.insert(0, str(pathlib.Path(__file__).parent))
    from tune_context import HOST_OLD, HOST_NEW   # tune_context.py --fold-fast rewrites part of the prologue block
    for name, old, new in EDITS:
        n_old, n_new = text.count(old), text.count(new)
        if HOST_OLD in new and not n_new and text.count(new.replace(HOST_OLD, HOST_NEW)) == 1:
            if a.revert:
                sys.exit(f"{name}: revert tune_context.py --fold-fast first")
            new, n_new = new.replace(HOST_OLD, HOST_NEW), 1
        if old in new:
            n_old -= n_new         # the OLD prefix inside an applied NEW block
        if n_old + n_new != 1:
            sys.exit(f"{name}: expected exactly one block, found {n_old} original and {n_new} edited")
        state = "applied" if n_new else "original"
        if a.check:
            print(f"{name}: {state}")
            applied += bool(n_new)
            continue
        if a.revert and n_new:
            text = text.replace(new, old)
        elif not a.revert and not n_new:
            text = text.replace(old, new)
    if a.check:
        print(f"{applied} of {len(EDITS)} edits applied")
        return 0 if applied == len(EDITS) else 1
    path.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("utf-8"))
    print(f"{path}: {len(EDITS)} edits {'reverted' if a.revert else 'applied'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
