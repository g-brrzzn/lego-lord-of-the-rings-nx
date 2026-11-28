"""Count operations the generator left empty: an assembly comment followed directly by another comment, a label or the
end of the function, so the instruction does nothing.

TCS found about 8,600 of these (VMX ops XenonRecomp had no case for) and filled them after generation
(workspace-tools/fill_tcs360_movie_ops.py, whose detection this copies). For LOTR the generator itself implements every
instruction the game uses (M0.2), so the expected count is 0 and there is no fill pass; this is the check.

Instructions that are no-ops by design are not counted: conditional traps, branches (they print code or nothing on
purpose: calls to the save/restore helpers are dropped with registers as locals), nop, sync/lwsync/eieio/isync, cache
hints (dcb*, icbi), db16cyc, cctp*, attn and undecodable words.

Usage: python tools/passes/check_empty_ops.py <output dir> [--check]
Prints the count by mnemonic (and up to 20 examples); --check exits 1 if any is found.
"""
import collections
import pathlib
import re
import sys

TRAPS = {"twllei", "twlgei", "tdllei", "tdlgei", "twi", "tdi", "tw", "td", "twlgt", "twllt", "tweqi", "twnei"}
NOOP_PREFIX = ("b", "nop", "sync", "lwsync", "eieio", "isync", "dcb", "icbi", "db16", "cctp", "attn", ".long", "?")


def main():
    out = pathlib.Path(sys.argv[1])
    check = "--check" in sys.argv
    counts, examples = collections.Counter(), []
    for path in sorted(out.glob("ppc_recomp.*.cpp")):
        lines = path.read_text(encoding="utf-8", errors="surrogateescape").split("\n")
        func = None
        for i in range(len(lines) - 1):
            m = re.match(r"PPC_FUNC_IMPL\(__imp__(\w+)\)", lines[i])
            if m:
                func = m.group(1)
                continue
            c = re.fullmatch(r"\t// (\S+)(?: +(.*))?", lines[i])
            if not c:
                continue
            nxt = lines[i + 1]
            if not (nxt.startswith("\t// ") or nxt.startswith("loc_") or nxt == "}"):
                continue
            op = c.group(1)
            if op.rstrip(".") in TRAPS or op.startswith(NOOP_PREFIX) or op.startswith("ERROR"):
                continue
            counts[op] += 1
            if len(examples) < 20:
                examples.append(f"{path.name} {func}: {op} {c.group(2) or ''}")
    total = sum(counts.values())
    print(f"{total} empty operations" + (": " + ", ".join(f"{k} x{v}" for k, v in counts.most_common()) if total else ""))
    for e in examples:
        print("  " + e)
    return 1 if check and total else 0


if __name__ == "__main__":
    sys.exit(main())
