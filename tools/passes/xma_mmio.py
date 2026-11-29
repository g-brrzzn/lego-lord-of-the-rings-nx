"""XMA register writes of the game's XAudio library -> lswtcs_xma_mmio_store (xma/lsw_xma.cc), as TCS's generated code has them.

The XMA hardware is driven by `stwbrx` stores into the register block at 0x7FEA0000 (kick 0x650, lock 0x690, clear 0x6A0; the game computes the
address as ((id >> 5) + 0x1FFB0000 + offset) << 2, with `addis ...,8187`). XenonRecomp turns them into plain guest-memory stores, so the decoder never
sees a kick: LOTR run 159 had XMA kicks=0, enabled=0 although the game had created 3 contexts. TCS's generated code calls
`lswtcs_xma_mmio_store(base, addr, value)` at these sites (value = the logical register value; the function does the raw store itself).

A site here: a `stwbrx` whose PPC_MM_STORE_U32 line is within 14 lines of an `addis` with 536543232 (0x1FFB0000) or of a `lis ... 2146041856`
(0x7FEA0000). In LOTR these are the three stwbrx in sub_82CABA30 (clear), sub_82CAC258 (lock) and sub_82CAC3C8 (kick) of ppc_recomp.186.cpp.

Usage: python tools/passes/xma_mmio.py <output dir> [--check]   (run on out/ before make_nonvolatile_output, and on nv/ if that is already built)
--check: exits 1 if a stwbrx site is still a plain store. Idempotent.
"""
import argparse, pathlib, re, sys

DECL = 'extern "C" void lswtcs_xma_mmio_store(uint8_t* base, uint32_t addr, uint32_t value);   // XMA register write (xma/lsw_xma.cc)\n'
SITE = re.compile(r'(\t// stwbrx [^\n]*\n)\tPPC_MM_STORE_U32\(([^\n]+?), __builtin_bswap32\(([^\n]+?)\)\);\n')
HINTS = ('536543232', '2146041856')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("output", type=pathlib.Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    changed = sites = bad = 0
    for p in sorted(a.output.glob("ppc_recomp.*.cpp")):
        raw = p.read_bytes()
        if b"stwbrx" not in raw:
            continue
        crlf = b"\r\n" in raw
        t = raw.decode("utf-8").replace("\r\n", "\n")
        out, pos, n = [], 0, 0
        for m in SITE.finditer(t):
            head = t[max(0, m.start() - 1400):m.start()]
            if not any(h in "\n".join(head.split("\n")[-14:]) for h in HINTS):
                continue
            out.append(t[pos:m.start()])
            out.append(f'{m.group(1)}\tlswtcs_xma_mmio_store(base, {m.group(2)}, {m.group(3)});   // XMA register write\n')
            pos = m.end(); n += 1
        if a.check:
            bad += n
            continue
        if not n:
            continue
        out.append(t[pos:])
        t = "".join(out)
        if DECL not in t:
            first, rest = t.split("\n", 1)
            t = first + "\n" + DECL + rest
        p.write_bytes((t.replace("\n", "\r\n") if crlf else t).encode("utf-8"))
        changed += 1; sites += n
    if a.check:
        print(f"{bad} XMA register stores still plain")
        sys.exit(1 if bad else 0)
    print(f"{sites} XMA register stores in {changed} files")


if __name__ == "__main__":
    main()
