"""Generated-code changes that let a guest thread run beside the turn holder (A/B state m, route 1 of the CPU roadmap).

Run on nv/ after dirty_pages.py (step 10 of run_passes.py). Two changes, neither adds a branch (the PGO CFG checksums still match):

1. The quantum counter is per thread. PPC_FUNC_PROLOGUE incremented one global (`lswtcs_gil_ctr`) at every guest function
   entry; two threads on two cores would bounce its cache line on every call. Now `++ctx.gil_ctr` (a new PPCContext field);
   the quantum adds 1024 to the global total, which the reports read (kernel_stubs.cpp lswtcs_gil_quantum).
2. The guest's fences are hardware fences. XenonRecomp leaves `sync`, `lwsync` and `eieio` as comments, and
   make_nonvolatile_output.py puts a compiler barrier (LSW_GUEST_BARRIER) after each. Under the one turn that was enough: every
   hand-off goes through a host mutex. Two threads at once on the A57 (weakly ordered) need `dmb ish` there:
   LSW_GUEST_FENCE() = __atomic_thread_fence(seq_cst) + the barrier. 75 sites in LOTR (47 lwsync, 15 eieio, 13 sync).
   lwarx/stwcx. are already a compare-and-swap (__sync builtins: full barriers).

Usage: python tools/passes/parallel_guest.py <nv dir> [--check]
--check: exits 1 if a file is not in the rewritten form. Idempotent.
"""
import argparse, pathlib, re, sys

PROLOGUE_OLD = "if (__builtin_expect((((++lswtcs_gil_ctr) & 0x3FFu) == 0u), 0)) lswtcs_gil_quantum(); } while (0)"
PROLOGUE_NEW = "if (__builtin_expect((((++ctx.gil_ctr) & 0x3FFu) == 0u), 0)) lswtcs_gil_quantum(); } while (0)"
FIELD_ANCHOR = "    PPCFPSCRRegister fpscr;\n"
FIELD = ("    // parallel_guest.py: this thread's quantum counter (PPC_FUNC_PROLOGUE); one global counter would bounce between cores.\n"
         "    uint32_t gil_ctr = 0;\n")
BARRIER_DEF = '#define LSW_GUEST_BARRIER() __asm__ __volatile__("" : "+m"(*(uint8_t (*)[0x100000000ull])base))\n'
FENCE_DEF = ("// parallel_guest.py: the guest's sync/lwsync/eieio as a hardware fence (dmb ish), for threads beside the turn (state m).\n"
             "#define LSW_GUEST_FENCE() do { __atomic_thread_fence(__ATOMIC_SEQ_CST); LSW_GUEST_BARRIER(); } while (0)\n")
FENCE_COMMENT = re.compile(r"^\s*// (sync|lwsync|eieio)\b")


def rewrite_header(t):
    if PROLOGUE_OLD in t:
        t = t.replace(PROLOGUE_OLD, PROLOGUE_NEW)
    # quantum_tramp.py (step 13) later replaces the call with LSW_QUANTUM_CALL(); a --check of the final header sees that form.
    if PROLOGUE_NEW not in t and PROLOGUE_NEW.replace("lswtcs_gil_quantum()", "LSW_QUANTUM_CALL()") not in t:
        sys.exit("ppc_context.h: PPC_FUNC_PROLOGUE not found")
    if "uint32_t gil_ctr" not in t:
        if t.count(FIELD_ANCHOR) != 1:
            sys.exit("ppc_context.h: PPCContext fpscr anchor not unique")
        t = t.replace(FIELD_ANCHOR, FIELD_ANCHOR + FIELD)
    if "#define LSW_GUEST_FENCE()" not in t:
        if t.count(BARRIER_DEF) != 1:
            sys.exit("ppc_context.h: LSW_GUEST_BARRIER definition not found (run after make_nonvolatile_output.py)")
        t = t.replace(BARRIER_DEF, BARRIER_DEF + FENCE_DEF)
    return t


def rewrite_cpp(t, stats):
    lines = t.split("\n")
    for i in range(1, len(lines)):
        if lines[i].strip() == "LSW_GUEST_BARRIER();" and FENCE_COMMENT.match(lines[i - 1]):
            lines[i] = lines[i].replace("LSW_GUEST_BARRIER();", "LSW_GUEST_FENCE();")
            stats[FENCE_COMMENT.match(lines[i - 1]).group(1)] += 1
        elif lines[i].strip() == "LSW_GUEST_FENCE();" and FENCE_COMMENT.match(lines[i - 1]):
            stats["already"] += 1
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nv", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    stats = {"sync": 0, "lwsync": 0, "eieio": 0, "already": 0}
    bad, changed = [], 0
    for p in [a.nv / "ppc_context.h"] + sorted(a.nv.glob("ppc_recomp.*.cpp")):
        raw = p.read_bytes()
        crlf = b"\r\n" in raw
        t = raw.decode("utf-8").replace("\r\n", "\n")
        new = rewrite_header(t) if p.name == "ppc_context.h" else rewrite_cpp(t, stats)
        if new == t:
            continue
        if a.check:
            bad.append(p.name)
            continue
        p.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8"))
        changed += 1
    if a.check:
        print(f"{len(bad)} files not in the parallel form" + (f", e.g. {bad[:3]}" if bad else ""))
        sys.exit(1 if bad else 0)
    print(f"{changed} files: per-thread quantum counter; hardware fences at {stats['lwsync']} lwsync, {stats['eieio']} eieio, "
          f"{stats['sync']} sync ({stats['already']} already)")


if __name__ == "__main__":
    main()
