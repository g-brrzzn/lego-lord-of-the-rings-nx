"""Write `functions` entries into recomp/lotr_locals.toml for two kinds of wrong function bounds in XenonRecomp's output.

1. Switch owners. This compiler places a jump table right after its `bctr`, and the case blocks after the table. For
   functions without a `.pdata` entry (leaf functions), XenonRecomp's analysis stops at the `bctr`; its linear sweep then
   turns the table and each case block into separate "functions", and the log says
   "Switch case at X is trying to jump outside function". Found 27 November 2026: 28 functions.
2. Tail-branch targets. Hand-written CRT routines (0x82C8xxxx, 0x82D0xxxx) branch (`b`, `bcc`) into the middle of
   another function, a shared tail. XenonRecomp has no function there and emits `// ERROR <target>`: at run time the
   branch would do nothing and return. An entry starting at the target makes it a function (its code is then emitted
   twice, which is correct for a tail branch). These tails read registers set before the branch (r30, r31, cr6), so
   the targets and the functions branching to them go into `ctx_functions` (this repo's XenonRecomp option): every
   register stays in ctx there instead of in C++ locals. A tail that branches back before its own start makes that
   address a tail target too (repeated until nothing new).

For each start, the tool walks the control flow: both arms of conditional branches and every label of the function's
switch tables, until blr / bctr without a table / a tail branch to another known function. The size is the highest
address reached + 4 (for a switch owner, its .pdata length if larger). Known function starts are .pdata entries, `bl`
targets, the save/restore helpers and the switch owners; a tail target may fall through into another tail target.
Reaching a known start by fall-through, a switch owner branching back before its start, or a known start inside the
new range is reported as a conflict, and that entry is not written.

Existing entries in the block are kept and re-measured, so the tool can be rerun after each regeneration until
neither message is left:

    python tools/fix_switch_bounds.py <regen log> <generated output dir> [--write]
Without --write it prints the entries; with it, it replaces the block between the markers in recomp/lotr_locals.toml.
"""
import bisect, pathlib, re, struct, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
IMAGE_BASE = 0x82000000
BEGIN = "# ---- begin fix_switch_bounds.py ----"
END = "# ---- end fix_switch_bounds.py ----"
CFG = ROOT / "recomp/lotr_locals.toml"


def main():
    log, gen = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    write = "--write" in sys.argv
    img = (ROOT / "private/image.bin").read_bytes()

    def word(a):
        return struct.unpack_from(">I", img, a - IMAGE_BASE)[0]

    def sext(v, bits):
        return v - (1 << bits) if v >> (bits - 1) & 1 else v

    pe = struct.unpack_from("<I", img, 0x3C)[0]
    o = pe + 24 + struct.unpack_from("<H", img, pe + 20)[0]
    secs = {}
    for _ in range(struct.unpack_from("<H", img, pe + 6)[0]):
        vs, va = struct.unpack_from("<II", img, o + 8)
        secs[img[o:o + 8].rstrip(b"\0").decode()] = (IMAGE_BASE + va, vs)
        o += 40
    tbase, tsize = secs[".text"]
    pbase, psize = secs[".pdata"]
    pdata = {}
    for i in range(psize // 8):
        begin, data = struct.unpack_from(">II", img, pbase - IMAGE_BASE + 8 * i)
        if begin:
            pdata[begin] = ((data >> 8) & 0x3FFFFF) * 4
    known = set(pdata)
    for a in range(tbase, tbase + tsize, 4):
        w = word(a)
        if w >> 26 == 18 and w & 3 == 1:   # bl (relative)
            known.add((a + sext(w & 0x3FFFFFC, 26)) & 0xFFFFFFFF)

    # switch tables: an entry applies to the first bctr at or after its base
    sw = {}
    for b, labels in re.findall(r"base = 0x([0-9A-F]+)\nr = \d+\ndefault = 0x[0-9A-F]+\nlabels = \[\n(.*?)\]",
                                (ROOT / "recomp/switches.toml").read_text(), re.S):
        a = int(b, 16)
        while word(a) != 0x4E800420:
            a += 4
        sw[a] = [int(x, 16) for x in re.findall(r"0x([0-9A-F]+)", labels)]

    # starts: existing entries, owners of failing switches, ERROR targets
    cfg = CFG.read_text()
    kinds = {}
    m = re.search(re.escape(BEGIN) + r"(.*?)" + re.escape(END), cfg, re.S)
    if m:
        for a, k in re.findall(r"address = 0x([0-9A-F]+), size = 0x[0-9A-F]+ \}, # (\w+)", m.group(1)):
            kinds[int(a, 16)] = k
    starts = sorted(int(x, 16) for x in re.findall(r"\{ 0x([0-9A-F]+),", (gen / "ppc_func_mapping.cpp").read_text()))
    failing = {int(x, 16) for x in re.findall(r"Switch case at ([0-9A-F]+) is trying", log.read_text())}
    for b in failing:
        kinds.setdefault(starts[bisect.bisect_right(starts, b) - 1], "switch")
    targets = set()
    for p in gen.glob("ppc_recomp.*.cpp"):
        targets |= {int(x, 16) for x in re.findall(r"// ERROR ([0-9A-F]+)$", p.read_text(), re.M)}
    for t in targets:
        kinds.setdefault(t, "tail")
    # save/restore helper entry points, as XenonRecomp's Analyse makes them
    for key, step, first, count in (("restgprlr_14", 4, 14, 18), ("savegprlr_14", 4, 14, 18), ("restfpr_14", 4, 14, 18),
                                    ("savefpr_14", 4, 14, 18), ("restvmx_14", 8, 14, 18), ("savevmx_14", 8, 14, 18),
                                    ("restvmx_64", 8, 64, 64), ("savevmx_64", 8, 64, 64)):
        mm = re.search(rf"^{key}_address\s*=\s*0x([0-9A-Fa-f]+)", cfg, re.M)
        if mm:
            known |= {int(mm.group(1), 16) + step * i for i in range(count)}
    ctx = set()
    if m:
        mc = re.search(r"ctx_functions = \[(.*?)\]", m.group(1), re.S)
        if mc:
            ctx = {int(x, 16) for x in re.findall(r"0x([0-9A-F]+)", mc.group(1))}
    known |= {f for f, k in kinds.items() if k == "switch"}
    tails = lambda: {f for f, k in kinds.items() if k == "tail"}

    def walk(f):
        tail = kinds[f] == "tail"
        seen, work, problems, back = set(), [f], [], set()
        while work:
            a = work.pop()
            while True:
                if a in seen or not (tbase <= a < tbase + tsize):
                    break
                if a < f:
                    if tail:
                        back.add(a)       # becomes a tail target of its own
                    else:
                        problems.append(f"branch back to 0x{a:X}, before the start")
                    break
                if a != f and a in known:
                    problems.append(f"falls into known function 0x{a:X}")
                    break
                seen.add(a)
                w = word(a)
                op = w >> 26
                if w == 0:
                    problems.append(f"zero word at 0x{a:X}")
                    break
                if op == 18:                                           # b / bl
                    t = (a + sext(w & 0x3FFFFFC, 26)) & 0xFFFFFFFF if not w & 2 else sext(w & 0x3FFFFFC, 26) & 0xFFFFFFFF
                    if w & 1:
                        a += 4
                        continue
                    if t in known and t != f or not (tbase <= t < tbase + tsize):
                        break                                           # tail call
                    a = t
                    continue
                if op == 16:                                           # bc
                    t = (a + sext(w & 0xFFFC, 16)) & 0xFFFFFFFF if not w & 2 else sext(w & 0xFFFC, 16) & 0xFFFFFFFF
                    if not w & 1 and not (t in known and t != f):
                        work.append(t)
                    if (w >> 21) & 0x14 == 0x14:                       # branch always
                        break
                    a += 4
                    continue
                if op == 19 and (w >> 1) & 0x3FF in (16, 528):         # bclr / bcctr
                    always = (w >> 21) & 0x14 == 0x14
                    if (w >> 1) & 0x3FF == 528 and always and a in sw:
                        work.extend(sw[a])
                        break
                    if always and not w & 1:
                        break
                    a += 4
                    continue
                a += 4
        return seen, problems, back

    while True:
        new = set()
        for f in sorted(tails()):
            new |= walk(f)[2] - set(kinds)
        if not new:
            break
        for a in new:
            kinds[a] = "tail"

    # ctx functions: the tail targets, and every function whose code branches (not bl) to one, or still has an ERROR
    tail_set = tails()
    ctx |= tail_set
    for p in gen.glob("ppc_recomp.*.cpp"):
        for name, body in re.findall(r"PPC_FUNC_IMPL\(__imp__sub_([0-9A-F]+)\) \{(.*?)\n\}", p.read_text(), re.S):
            if "// ERROR " in body or any(int(c, 16) in tail_set for c in re.findall(r"\tsub_([0-9A-F]+)\(ctx, base\);", body)):
                ctx.add(int(name, 16))

    entries, conflicts = [], []
    for f in sorted(kinds):
        seen, problems, _ = walk(f)
        size = max(seen) + 4 - f if seen else 0
        if kinds[f] == "switch":
            size = max(size, pdata.get(f, 0))
        inside = sorted(k for k in known - tail_set if f < k < f + size)
        if inside:
            problems.append("known functions inside: " + ", ".join(f"0x{k:X}" for k in inside))
        (conflicts if problems else entries).append((f, size, kinds[f], problems))

    n = {k: sum(1 for e in entries if e[2] == k) for k in ("switch", "tail")}
    print(f"{len(failing)} failing switches, {len(targets)} ERROR targets in this output; "
          f"{len(entries)} entries ({n['switch']} switch owners, {n['tail']} tail targets), {len(conflicts)} conflicts")
    for f, size, k, probs in conflicts:
        print(f"  CONFLICT {k} 0x{f:X} (size 0x{size:X}): " + "; ".join(probs))
    block = [BEGIN,
             "# Function bounds XenonRecomp gets wrong: switch owners whose cases follow an inline jump table, and targets",
             "# of tail branches into the middle of a function. Written by tools/fix_switch_bounds.py (see its header).",
             "functions = ["]
    block += [f"    {{ address = 0x{f:X}, size = 0x{s:X} }}, # {k}" for f, s, k, _ in entries]
    block += ["]", "# Functions that keep every register in ctx (tail targets and the functions branching to them).",
              "ctx_functions = ["]
    block += [f"    0x{f:X}," for f in sorted(ctx)]
    block += ["]", END]
    print(f"{len(ctx)} ctx functions")
    if not write:
        print("\n".join(block))
        return 0 if not conflicts else 1
    if m:
        cfg = cfg[:m.start()] + "\n".join(block) + cfg[m.end():]
    else:
        i = cfg.index("# Words in .text that are not code")   # `functions` belongs to [main]
        cfg = cfg[:i] + "\n".join(block) + "\n" + cfg[i:]
    CFG.write_bytes(cfg.encode())
    print(f"wrote {len(entries)} entries to {CFG}")
    return 0 if not conflicts else 1


if __name__ == "__main__":
    sys.exit(main())
