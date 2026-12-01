"""Guest accesses `reg + N` fold the register, not the sum: base + fold(reg) + N, so accesses through one pointer share its fold.

Why: after stack_fast.py the address fold (lsw_fold_fast: `(int32_t)x < 0 ? x & 0x9FFFFFFF : x`) is still on every other guest
access, ~415,000 `and`s in build 194's guest code, each with a cmp and a csel, then a register-offset access. Most sites are a
register plus a constant (struct fields: ~567,000 of ~620,000 non-stack sites). fold(r + N) = fold(r) + N unless r and r + N
lie on two sides of a 512 MB boundary at or above 0x80000000 (0x80000000, 0xA0000000, 0xC0000000, 0xE0000000); a field
offset does not cross one when the object does not. With the fold written without a branch (asr, and, bic) the compiler
computes base + fold(r) once per pointer value and each access is one load or store with an immediate offset.

What it changes in nv/ (run after stack_fast.py):
- ppc_context.h: lsw_fold_bl (the fold without a branch), LSW_RN_HOST(r, n), PPC_LOAD_RN_U8/16/32/64(r, n),
  PPC_STORE_RN_U8/16/32/64(r, n, y) (stores mark their page as dirty_pages.py's PPC_HOST_W does). LSW_BASE_FOLD at compile
  time: 1 (default) fold(r) + n; 0 the old PPC_HOST(r + n) / PPC_HOST_W(r + n), the CFG of a profile trained before the pass;
  2 as 1, but also computes fold(r + n) and on a difference prints [FOLDBAD] (lsw_fold_bad, kernel_stubs.cpp) and uses it.
- ppc_recomp.*.cpp: `PPC_LOAD_Un(R + N)` -> PPC_LOAD_RN_Un(R, N) and `PPC_STORE_Un(R + N, ` -> PPC_STORE_RN_Un(R, N, ), R being
  `ctx.rK.u32` or a register local `rK.u32`, N a decimal constant. Indexed (reg + reg), `ea` and vector sites keep the fold.

Usage: python tools/passes/base_fold.py <nv dir> [--check]
--check: exits 1 if a file is not in the rewritten form (the rewrite would change it). Idempotent.
"""
import argparse, pathlib, re, sys

MARK = "// ---- base_fold.py"
HDR = MARK + """ (reg + N accesses as base + fold(reg) + N; LSW_BASE_FOLD: 1 on, 0 the fold of the sum, 2 checked) ----
#ifndef LSW_BASE_FOLD
#define LSW_BASE_FOLD 1
#endif
extern "C" void lsw_fold_bad(uint32_t r, int32_t n);
static inline __attribute__((always_inline)) uint32_t lsw_fold_bl(uint32_t a) {
    return a & ~((uint32_t)((int32_t)a >> 31) & 0x60000000u);   // lsw_fold_fast without a branch
}
static inline __attribute__((always_inline)) uint64_t lsw_rn_addr(uint32_t r, int32_t n) {
    const uint64_t a = (uint64_t)lsw_fold_bl(r) + (int64_t)n;
#if LSW_BASE_FOLD == 2
    const uint32_t exact = lsw_fold_fast(r + (uint32_t)n);
    if (__builtin_expect(a != exact, 0)) { lsw_fold_bad(r, n); return exact; }
#endif
    return a;
}
static inline __attribute__((always_inline)) uint8_t* lsw_rn_host_w(uint8_t* b, uint32_t r, int32_t n) {
    const uint64_t a = lsw_rn_addr(r, n);
#if LSW_DIRTY_MARK == 2 && defined(__aarch64__)
    __asm__ __volatile__("strb wzr, [%0, %1]" :: "r"(lsw_page_clean), "r"((uint64_t)((uint32_t)a >> 12)));
#elif LSW_DIRTY_MARK
    lsw_page_clean[(uint32_t)a >> 12] = 0;
#endif
    return b + a;
}
#if LSW_BASE_FOLD
#define LSW_RN_HOST(r, n) (base + lsw_rn_addr((r), (n)))
#define LSW_RN_HOST_W(r, n) lsw_rn_host_w(base, (r), (n))
#else
#define LSW_RN_HOST(r, n) PPC_HOST((r) + (n))
#define LSW_RN_HOST_W(r, n) PPC_HOST_W((r) + (n))
#endif
#define PPC_LOAD_RN_U8(r, n)  (*(LSW_GV uint8_t*)LSW_RN_HOST(r, n))
#define PPC_LOAD_RN_U16(r, n) __builtin_bswap16(*(LSW_GV uint16_t*)LSW_RN_HOST(r, n))
#define PPC_LOAD_RN_U32(r, n) __builtin_bswap32(*(LSW_GV uint32_t*)LSW_RN_HOST(r, n))
#define PPC_LOAD_RN_U64(r, n) __builtin_bswap64(*(LSW_GV uint64_t*)LSW_RN_HOST(r, n))
#define PPC_STORE_RN_U8(r, n, y)  *(LSW_GV uint8_t*)LSW_RN_HOST_W(r, n) = (y)
#define PPC_STORE_RN_U16(r, n, y) *(LSW_GV uint16_t*)LSW_RN_HOST_W(r, n) = __builtin_bswap16(y)
#define PPC_STORE_RN_U32(r, n, y) *(LSW_GV uint32_t*)LSW_RN_HOST_W(r, n) = __builtin_bswap32(y)
#define PPC_STORE_RN_U64(r, n, y) *(LSW_GV uint64_t*)LSW_RN_HOST_W(r, n) = __builtin_bswap64(y)
"""
ANCHOR = "#define PPC_STORE_SF_U64(off, y) *(LSW_GV uint64_t*)LSW_SP_HOST(off) = __builtin_bswap64(y)\n"

REG = r"(ctx\.r\d+\.u32|(?<![\w.])r\d+\.u32)"
LOAD = re.compile(r"PPC_LOAD_U(8|16|32|64)\(" + REG + r" \+ (-?\d+)\)")
STORE = re.compile(r"PPC_STORE_U(8|16|32|64)\(" + REG + r" \+ (-?\d+), ")


def rewrite_header(t):
    if MARK in t:
        return t
    if ANCHOR not in t:
        sys.exit("ppc_context.h: stack_fast.py's PPC_STORE_SF_U64 not found (run after stack_fast.py)")
    return t.replace(ANCHOR, ANCHOR + "\n" + HDR, 1)


def rewrite_cpp(t, st):
    def ld(m):
        st["load"] += 1
        return f"PPC_LOAD_RN_U{m.group(1)}({m.group(2)}, {m.group(3)})"

    def sto(m):
        st["store"] += 1
        return f"PPC_STORE_RN_U{m.group(1)}({m.group(2)}, {m.group(3)}, "

    return STORE.sub(sto, LOAD.sub(ld, t))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nv", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    st = {"load": 0, "store": 0}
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
        print(f"{len(bad)} files not in the base-fold form" + (f", e.g. {bad[:3]}" if bad else ""))
        sys.exit(1 if bad else 0)
    print(f"{changed} files: reg + N loads {st['load']}, stores {st['store']}")


if __name__ == "__main__":
    main()
