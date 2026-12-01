"""Guest stores mark their 4 KB page as written (lsw_page_clean), so the PM4 walk re-hashes only pages written since their
last hash (kernel_stubs.cpp gpu_shm_track, A/B state b).

Why: gameplay 6 (heavy band) spent 31 % of the guest turn in the native PM4 walk, and page hashing (XXH3 over 4 KB pages, once
per page per frame with H) was ~13-14 % of the turn: thousands of unchanged texture and vertex pages hashed every frame.

What it changes in nv/ (run after make_nonvolatile_output.py):
- ppc_context.h: `lsw_page_clean` (1 byte per 4 KB page of the 4 GB guest space, defined in kernel_stubs.cpp; 0 = written) and
  PPC_HOST_W(x): PPC_HOST(x) that also clears the page's byte (lsr + strb wzr). The scalar PPC_STORE_U8/16/32/64 use it.
  PPC_STORE_S_U8/16/32/64 are the same stores without the mark, for stack stores. LSW_DIRTY_MARK=0 at compile time turns
  every mark off (cost A/B); 2 makes the mark an asm store.
- ppc_recomp.*.cpp:
  - stack stores (address `ctx.r1.u32 + N`, or `ea` set from `N + ctx.r1.u32` on the line before: stwu) -> PPC_STORE_S_*.
    About a third of the store sites. The GPU never reads guest stacks; the walk's sampled check would report it if it did.
  - vector stores `simde_mm_store_si128((simde__m128i*)(PPC_HOST(`, dcbz `memset(PPC_HOST(`, and the stwcx./stdcx.
    compare-and-swap sites -> PPC_HOST_W. (stvlx/stvrx/stvewx are byte/word loops over PPC_STORE_U8/U32: marked by the macros.)
  No branch is added (the fold's select is shared), so the PGO profile's CFG checksums still match.
  Static cost (two TUs compiled with -O3, 1 December 2026): +2.5 % and +0.1 % instructions with C marks, +2.6 % and -0.5 %
  with asm marks; a mark is `lsr` + `strb wzr, [table, idx]`, the table address hoisted per function.

Runtime writers of guest memory (file reads, native memcpy/memset, decompressors) clear the bytes in lsw_guest::WriteScope
(lsw_guest_memory_access.h), after the write; CP writes in gpu_shm_invalidate.

Usage: python tools/passes/dirty_pages.py <nv dir> [--check]
--check: exits 1 if a file is not in the rewritten form (the rewrite would change it). Idempotent.
"""
import argparse, pathlib, re, sys

MARK = "// ---- dirty_pages.py"
HDR = MARK + """ (lsw_page_clean: guest stores clear their 4 KB page's byte; kernel_stubs.cpp gpu_shm_track) ----
// lsw_page_clean[a >> 12] is 1 while the page is unchanged since the walk last hashed it; a store clears it (0 = written,
// so the mark is `strb wzr`: no constant register). LSW_DIRTY_MARK: 0 no marks (cost A/B), 1 a C store, 2 an asm store.
// A C store aliases guest memory for GCC (-fno-strict-aliasing, `base` may point anywhere): guest stores around it can no
// longer pair or merge. The asm store is invisible to alias analysis.
#ifndef LSW_DIRTY_MARK
#define LSW_DIRTY_MARK 1
#endif
extern "C" __attribute__((visibility("hidden"))) uint8_t lsw_page_clean[1u << 20];
static inline __attribute__((always_inline)) uint8_t* lsw_host_w(uint8_t* b, uint32_t x) {
    const uint32_t a = lsw_fold_fast(x);
#if LSW_DIRTY_MARK == 2 && defined(__aarch64__)
    __asm__ __volatile__("strb wzr, [%0, %1]" :: "r"(lsw_page_clean), "r"((uint64_t)(a >> 12)));
#elif LSW_DIRTY_MARK
    lsw_page_clean[a >> 12] = 0;
#endif
    return b + a;
}
#define PPC_HOST_W(x) lsw_host_w(base, (uint32_t)(x))
// Stack stores (r1): not marked.
#define PPC_STORE_S_U8(x, y)  *(LSW_GV uint8_t*)PPC_HOST(x) = (y)
#define PPC_STORE_S_U16(x, y) *(LSW_GV uint16_t*)PPC_HOST(x) = __builtin_bswap16(y)
#define PPC_STORE_S_U32(x, y) *(LSW_GV uint32_t*)PPC_HOST(x) = __builtin_bswap32(y)
#define PPC_STORE_S_U64(x, y) *(LSW_GV uint64_t*)PPC_HOST(x) = __builtin_bswap64(y)
"""
HOST_DEF = "#define PPC_HOST(x) (base + lsw_fold_fast((uint32_t)(x)))\n"
STORE_DEF = re.compile(r"(#define PPC_STORE_U(?:8|16|32|64)\(x, y\) \*\(LSW_GV uint(?:8|16|32|64)_t\*\))PPC_HOST\(x\)")

STACK = re.compile(r"PPC_STORE_U(8|16|32|64)\(ctx\.r1\.u32 \+ ")
EA_R1 = re.compile(r"^\tea = -?\d+ \+ ctx\.r1\.u32;$")
EA_STORE = re.compile(r"^\tPPC_STORE_U(8|16|32|64)\(ea, ")
SITES = (
    ("simde_mm_store_si128((simde__m128i*)(PPC_HOST(", "simde_mm_store_si128((simde__m128i*)(PPC_HOST_W("),
    ("memset(PPC_HOST(", "memset(PPC_HOST_W("),
    ("reinterpret_cast<uint32_t*>(PPC_HOST(", "reinterpret_cast<uint32_t*>(PPC_HOST_W("),
    ("reinterpret_cast<uint64_t*>(PPC_HOST(", "reinterpret_cast<uint64_t*>(PPC_HOST_W("),
)


def rewrite_header(t):
    if MARK not in t:
        if HOST_DEF not in t:
            sys.exit("ppc_context.h: PPC_HOST definition not found (run after tune_context.py --fold-fast)")
        t = t.replace(HOST_DEF, HOST_DEF + "\n" + HDR, 1)
    t, n = STORE_DEF.subn(r"\1PPC_HOST_W(x)", t)
    return t


def rewrite_cpp(t, stats):
    lines = t.split("\n")
    for i, ln in enumerate(lines):
        if "PPC_" not in ln and "memset(" not in ln:
            continue
        if "PPC_STORE_U" in ln:
            ln2 = STACK.sub(lambda m: f"PPC_STORE_S_U{m.group(1)}(ctx.r1.u32 + ", ln)
            if ln2 != ln:
                stats["stack"] += 1
            elif i and EA_STORE.match(ln) and EA_R1.match(lines[i - 1]):
                ln2 = EA_STORE.sub(lambda m: f"\tPPC_STORE_S_U{m.group(1)}(ea, ", ln, count=1)
                stats["stwu"] += 1
            lines[i] = ln = ln2
        for old, new in SITES:
            if old in ln:
                k = ln.count(old)
                ln = ln.replace(old, new)
                stats[new.split("(")[0]] += k
        lines[i] = ln
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nv", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    stats = {"stack": 0, "stwu": 0, "simde_mm_store_si128": 0, "memset": 0, "reinterpret_cast<uint32_t*>": 0,
             "reinterpret_cast<uint64_t*>": 0}
    bad, changed = [], 0
    files = [a.nv / "ppc_context.h"] + sorted(a.nv.glob("ppc_recomp.*.cpp"))
    for p in files:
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
        print(f"{len(bad)} files not in the dirty-page form" + (f", e.g. {bad[:3]}" if bad else ""))
        sys.exit(1 if bad else 0)
    marked = sum(v for k, v in stats.items() if k not in ("stack", "stwu"))
    print(f"{changed} files: stack stores unmarked {stats['stack']} + stwu {stats['stwu']}; marked non-scalar sites {marked} "
          f"(vector {stats['simde_mm_store_si128']}, dcbz {stats['memset']}, "
          f"cas {stats['reinterpret_cast<uint32_t*>'] + stats['reinterpret_cast<uint64_t*>']})")


if __name__ == "__main__":
    main()
