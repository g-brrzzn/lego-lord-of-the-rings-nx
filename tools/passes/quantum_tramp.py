"""The prologue's rare quantum call goes through an assembly trampoline that saves every register, so leaf functions stay leaves.

Why: every generated function starts with `if ((++ctx.gil_ctr & 0x3FF) == 0) lswtcs_gil_quantum();`. That call, taken once in
1024 entries, makes every function a non-leaf for GCC: even a function that calls nothing saves x29/x30 and sets up a frame
record (`stp x29, x30, [sp, #-N]!; mov x29, sp`, then `ldp`/`ret`). Console samples (gameplay 6): 19 % of the guest code's
samples are in a function's first 20 or last 12 instructions. With the call hidden in an asm statement that clobbers only x16,
x17 and the flags, GCC sees no call: on one TU (ppc_recomp.30, build 195) 83 of 256 functions lose their frame record and the
TU has 1.2 % fewer instructions. The CFG is unchanged (the same cfg_checksum for all 256 functions), so a PGO profile still
matches.

What it changes in nv/ (run after base_fold.py): ppc_context.h only. LSW_QUANTUM_CALL(): with LSW_QUANTUM_TRAMP (compile time,
default 1) `adrp/add x17 = lsw_quantum_tramp; adr x16 = return; br x17` (no linker veneer: those may use x16/x17), with "memory"
in the clobbers (another thread may change guest memory while this one yields); 0 the plain call. lsw_quantum_tramp
(kernel_stubs.cpp) saves x0-x18, x29, x30 and q0-q31, calls lswtcs_gil_quantum, restores them and returns through x16.

Usage: python tools/passes/quantum_tramp.py <nv dir> [--check]
--check: exits 1 if the header is not in the rewritten form. Idempotent.
"""
import argparse, pathlib, sys

MARK = "// ---- quantum_tramp.py"
OLD = "lswtcs_gil_quantum(); } while (0)"
NEW = "LSW_QUANTUM_CALL(); } while (0)"
ANCHOR = "extern \"C\" void lswtcs_gil_quantum();\n"
HDR = MARK + """ (the prologue's quantum call through an asm trampoline; LSW_QUANTUM_TRAMP: 1 on, 0 a plain call) ----
#ifndef LSW_QUANTUM_TRAMP
#define LSW_QUANTUM_TRAMP 1
#endif
#if LSW_QUANTUM_TRAMP && defined(__aarch64__)
#define LSW_QUANTUM_CALL() __asm__ __volatile__("adrp x17, lsw_quantum_tramp\\n\\tadd x17, x17, :lo12:lsw_quantum_tramp\\n\\t" \\
    "adr x16, 1f\\n\\tbr x17\\n1:" ::: "x16", "x17", "memory", "cc")
#else
#define LSW_QUANTUM_CALL() lswtcs_gil_quantum()
#endif
"""


def rewrite(t):
    if MARK in t:
        return t
    if ANCHOR not in t or t.count(OLD) != 1:
        sys.exit("ppc_context.h: lswtcs_gil_quantum declaration or the prologue's call not found")
    return t.replace(ANCHOR, ANCHOR + HDR, 1).replace(OLD, NEW, 1)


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
        print("ppc_context.h " + ("in" if new == t else "not in") + " the quantum-trampoline form")
        sys.exit(0 if new == t else 1)
    if new != t:
        p.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8"))
    print("ppc_context.h: " + ("prologue quantum call through lsw_quantum_tramp" if new != t else "already rewritten"))


if __name__ == "__main__":
    main()
