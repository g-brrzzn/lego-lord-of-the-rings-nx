"""Guest stack accesses (address `r1 + N`) skip the address fold: base + sp + N, with sp a function-local copy of r1.

Why: every guest access computes base + lsw_fold_fast(x), where the fold is `(int32_t)x < 0 ? x & 0x9FFFFFFF : x` (add, cmp, and,
csel, then a register-offset access: 5 instructions). In build 193's PGO ELF, 643,000 of the 12.4 million guest-code
instructions are the fold's `and`, so the fold is about a sixth of the guest code. Stack sites (r1 + constant) are ~29 % of the
memory sites. The fold is the identity below 0xA0000000, and every guest stack is placed there (the runtime folds the stack
pointers it hands out: kernel_stubs.cpp lsw_stack_va). So a stack access needs no fold. With r1 in a local
the compiler keeps base + sp in a register and each access becomes one load or store with an immediate offset.

What it changes in nv/ (run after dirty_pages.py and parallel_guest.py):
- ppc_context.h: LSW_SP_HOST(off), PPC_LOAD_SF_U8/16/32/64(off), PPC_STORE_SF_U8/16/32/64(off, y). LSW_STACK_FAST at compile
  time: 1 (default) base + sp + off; 0 the old folded address (PPC_HOST(ctx.r1.u32 + off)), the same CFG as before this pass, so
  an older PGO profile still matches; 2 as 1 with a range check that reports through lsw_stack_bad (kernel_stubs.cpp) and falls
  back to the fold (an emulator check of the assumption).
- ppc_recomp.*.cpp, in every function:
  - `uint32_t lsw_sp = ctx.r1.u32;` after PPC_FUNC_PROLOGUE();
  - `lsw_sp = ctx.r1.u32;` after each write to ctx.r1 (stwu, addi r1, the frame-pointer restore, the back-chain load, the two
    context restores) and after each call (direct, import, indirect). A callee restores r1 by the ABI; the reload keeps the
    two context-restore functions (longjmp-like) exact as well. ctx.r1 stays the real register: every other read uses it.
  - `PPC_LOAD_Un(ctx.r1.u32 + N)` -> PPC_LOAD_SF_Un(N); `PPC_STORE_S_Un(ctx.r1.u32 + N, ` -> PPC_STORE_SF_Un(N, ; stwu
    (`ea = N + ctx.r1.u32;` then `PPC_STORE_S_Un(ea, `) -> PPC_STORE_SF_Un(N, . Stack vector accesses and r1-update loads
    keep the fold.
  With LSW_STACK_FAST=1 the fold's branch is gone from these sites, so the CFG of nearly every function changes: a PGO
  profile trained before this pass no longer matches those functions (GCC drops their counts): retrain.

Usage: python tools/passes/stack_fast.py <nv dir> [--check]
--check: exits 1 if a file is not in the rewritten form (the rewrite would change it). Idempotent.
"""
import argparse, pathlib, re, sys

MARK = "// ---- stack_fast.py"
HDR = MARK + """ (stack accesses r1 + N without the fold; LSW_STACK_FAST: 1 on, 0 the fold, 2 checked) ----
#ifndef LSW_STACK_FAST
#define LSW_STACK_FAST 1
#endif
extern "C" void lsw_stack_bad(uint32_t sp, int32_t off);
static inline __attribute__((always_inline)) uint8_t* lsw_sp_host(uint8_t* b, uint32_t sp, int32_t off) {
#if LSW_STACK_FAST == 2
    const uint64_t a = (uint64_t)sp + (int64_t)off;
    if (__builtin_expect(a < 0x1000u || a >= 0xA0000000u, 0)) { lsw_stack_bad(sp, off); return b + lsw_fold_fast(sp + (uint32_t)off); }
#endif
    return b + (uint64_t)sp + (int64_t)off;
}
#if LSW_STACK_FAST
#define LSW_SP_HOST(off) lsw_sp_host(base, lsw_sp, (off))
#else
#define LSW_SP_HOST(off) PPC_HOST(ctx.r1.u32 + (off))
#endif
#define PPC_LOAD_SF_U8(off)  (*(LSW_GV uint8_t*)LSW_SP_HOST(off))
#define PPC_LOAD_SF_U16(off) __builtin_bswap16(*(LSW_GV uint16_t*)LSW_SP_HOST(off))
#define PPC_LOAD_SF_U32(off) __builtin_bswap32(*(LSW_GV uint32_t*)LSW_SP_HOST(off))
#define PPC_LOAD_SF_U64(off) __builtin_bswap64(*(LSW_GV uint64_t*)LSW_SP_HOST(off))
#define PPC_STORE_SF_U8(off, y)  *(LSW_GV uint8_t*)LSW_SP_HOST(off) = (y)
#define PPC_STORE_SF_U16(off, y) *(LSW_GV uint16_t*)LSW_SP_HOST(off) = __builtin_bswap16(y)
#define PPC_STORE_SF_U32(off, y) *(LSW_GV uint32_t*)LSW_SP_HOST(off) = __builtin_bswap32(y)
#define PPC_STORE_SF_U64(off, y) *(LSW_GV uint64_t*)LSW_SP_HOST(off) = __builtin_bswap64(y)
"""
ANCHOR = "#define PPC_STORE_S_U64(x, y) *(LSW_GV uint64_t*)PPC_HOST(x) = __builtin_bswap64(y)\n"

PROLOGUE = "\tPPC_FUNC_PROLOGUE();"
DECL = "\tuint32_t lsw_sp = ctx.r1.u32;"
LOAD = re.compile(r"PPC_LOAD_U(8|16|32|64)\(ctx\.r1\.u32 \+ (-?\d+)\)")
STORE = re.compile(r"PPC_STORE_S_U(8|16|32|64)\(ctx\.r1\.u32 \+ (-?\d+), ")
EA_R1 = re.compile(r"^\tea = (-?\d+) \+ ctx\.r1\.u32;$")
EA_STORE = re.compile(r"^\tPPC_STORE_S_U(8|16|32|64)\(ea, ")
R1_WRITE = re.compile(r"^(\t+)ctx\.r1\.(?:u32|u64|s64) = [^;]*;$")
CALL = re.compile(r"^(\t+)(?:[A-Za-z_]\w*\(ctx, base\)|PPC_CALL_INDIRECT_FUNC\([^;]*\));$")


def rewrite_header(t):
    if MARK in t:
        return t
    if ANCHOR not in t:
        sys.exit("ppc_context.h: dirty_pages.py's PPC_STORE_S_U64 not found (run after dirty_pages.py)")
    return t.replace(ANCHOR, ANCHOR + "\n" + HDR, 1)


def rewrite_cpp(t, st):
    if DECL in t:
        return t   # already rewritten (idempotent)
    out = []
    lines = t.split("\n")
    for i, ln in enumerate(lines):
        if "PPC_" in ln:
            ln2 = LOAD.sub(lambda m: f"PPC_LOAD_SF_U{m.group(1)}({m.group(2)})", ln)
            st["load"] += ln2 != ln
            ln3 = STORE.sub(lambda m: f"PPC_STORE_SF_U{m.group(1)}({m.group(2)}, ", ln2)
            st["store"] += ln3 != ln2
            if i and EA_STORE.match(ln3):
                m = EA_R1.match(lines[i - 1])
                if m:
                    ln3 = EA_STORE.sub(lambda s: f"\tPPC_STORE_SF_U{s.group(1)}({m.group(1)}, ", ln3, count=1)
                    st["stwu"] += 1
            ln = ln3
        out.append(ln)
        if ln == PROLOGUE:
            out.append(DECL)
            st["functions"] += 1
            continue
        m = R1_WRITE.match(ln) or CALL.match(ln)
        if m:
            out.append(f"{m.group(1)}lsw_sp = ctx.r1.u32;")
            st["write" if ln.lstrip().startswith("ctx.r1.") else "call"] += 1
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nv", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    st = dict.fromkeys(("functions", "load", "store", "stwu", "write", "call"), 0)
    bad, changed = [], 0
    for p in [a.nv / "ppc_context.h"] + sorted(a.nv.glob("ppc_recomp.*.cpp")):
        raw = p.read_bytes()
        crlf = b"\r\n" in raw
        t = raw.decode("utf-8").replace("\r\n", "\n")
        new = rewrite_header(t) if p.name == "ppc_context.h" else rewrite_cpp(t, st)
        if new == t:
            continue
        if a.check:
            bad.append(p.name)
            continue
        p.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8"))
        changed += 1
    if a.check:
        print(f"{len(bad)} files not in the stack-fast form" + (f", e.g. {bad[:3]}" if bad else ""))
        sys.exit(1 if bad else 0)
    print(f"{changed} files: {st['functions']} functions; stack loads {st['load']}, stores {st['store']} + stwu {st['stwu']}; "
          f"sp reloads after r1 writes {st['write']}, after calls {st['call']}")


if __name__ == "__main__":
    main()
