#!/usr/bin/env python3
"""Semantic tests for the instructions this repo added to XenonRecomp (M0.2, 27 November 2026).

No PowerPC assembler is needed. For each test this script
  1. encodes the instructions by hand (PowerPC / VMX128 field layouts);
  2. computes the expected registers and memory with a Python reference written from the PowerPC ISA;
  3. writes a big-endian PPC ELF (one PT_LOAD), the `.dis` symbol list and the annotated `.s` file that
     XenonRecomp's upstream test mode reads (XenonRecomp/XenonRecomp/test_recompiler.cpp);
  4. runs XenonRecomp in test mode, checks that every instruction disassembled to the intended mnemonic,
  5. compiles the generated C++ for the PC with clang-cl (via tools/insn_test_build.cmd) and runs it.
The generated main prints one line per mismatch; no output means every check passed.

Conventions under test are the generator's: carry (CA) from the low 32 bits, as upstream's ADDE/SUBFE and Xenia;
lvehx loads the whole aligned quadword (the other elements are undefined in the ISA).

Usage: python tests/insn_semantics.py   (writes build/insn_test/, exit 0 when all checks pass)
"""
import math, os, pathlib, re, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "insn_test"
EXE = ROOT / "XenonRecomp/build/XenonRecomp/XenonRecomp.exe"
M64 = (1 << 64) - 1
M32 = (1 << 32) - 1

# ---------------------------------------------------------------- encoders
def D(op, rt, ra, d): return (op << 26) | (rt << 21) | (ra << 16) | (d & 0xFFFF)
def X(xo, rt, ra, rb, rc=0): return (31 << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (xo << 1) | rc
def XO(xo, rt, ra, rb, rc=0): return (31 << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (xo << 1) | rc
def li(rt, imm): return D(14, rt, 0, imm)
def addic(rt, ra, imm): return D(12, rt, ra, imm)
def cmpwi(crf, ra, imm): return (11 << 26) | (crf << 23) | (ra << 16) | (imm & 0xFFFF)
def mtctr(rs): return 0x7C0903A6 | (rs << 21)
def adde(rt, ra, rb): return XO(138, rt, ra, rb)
BLR = 0x4E800020
def bc(bo, bi, disp): return (16 << 26) | (bo << 21) | (bi << 16) | (disp & 0xFFFC)
def VX(xo, vd, va, vb): return (4 << 26) | (vd << 21) | (va << 16) | (vb << 11) | xo
def VX128(xop, vd, va, vb): return (5 << 26) | (vd << 21) | (va << 16) | (vb << 11) | (xop & 0x3D0)  # regs < 32
def VX128_3(xop, vd, uimm, vb): return (6 << 26) | (vd << 21) | (uimm << 16) | (vb << 11) | (xop & 0x7F0)

ENC = {
    "eqv": lambda a, s, b: X(284, s, a, b),     # eqv rA,rS,rB: rS in the rt field
    "addc": lambda d, a, b: XO(10, d, a, b),
    "addme": lambda d, a: XO(234, d, a, 0),
    "subfze": lambda d, a: XO(200, d, a, 0),
    "subfze.": lambda d, a: XO(200, d, a, 0, 1),
    "mulhdu": lambda d, a, b: XO(9, d, a, b),
    "mulhd": lambda d, a, b: XO(73, d, a, b),
    "lhbrx": lambda d, a, b: X(790, d, a, b),
    "lhzu": lambda d, off, a: D(41, d, a, off),
    "lhau": lambda d, off, a: D(43, d, a, off),
    "sthu": lambda s, off, a: D(45, s, a, off),
    "lfsu": lambda d, off, a: D(49, d, a, off),
    "lfdu": lambda d, off, a: D(51, d, a, off),
    "stfsu": lambda s, off, a: D(53, s, a, off),
    "stfdu": lambda s, off, a: D(55, s, a, off),
    "lhzux": lambda d, a, b: X(311, d, a, b),
    "lwzux": lambda d, a, b: X(55, d, a, b),
    "sthux": lambda s, a, b: X(439, s, a, b),
    "lfsux": lambda d, a, b: X(567, d, a, b),
    "stfsux": lambda s, a, b: X(695, s, a, b),
    "lvehx": lambda d, a, b: X(39, d, a, b),
    "vaddsws": lambda d, a, b: VX(896, d, a, b),
    "vsubuws": lambda d, a, b: VX(1664, d, a, b),
    "vsel128": lambda d, a, b: VX128(848, d, a, b),
    "vpkswss128": lambda d, a, b: VX128(640, d, a, b),
    "vpkswus128": lambda d, a, b: VX128(704, d, a, b),
    "vpkuhus128": lambda d, a, b: VX128(832, d, a, b),
    "vcfpuxws128": lambda d, b, u: VX128_3(624, d, u, b),
}

# ---------------------------------------------------------------- reference helpers
def s64(x): x &= M64; return x - (1 << 64) if x >> 63 else x
def s32(x): x &= M32; return x - (1 << 32) if x >> 31 else x
def f32bits(f): return struct.unpack(">I", struct.pack(">f", f))[0]
def f64bits(f): return struct.unpack(">Q", struct.pack(">d", f))[0]
def be(n, v): return list(v.to_bytes(n, "big"))
def sat(v, lo, hi): return max(lo, min(hi, v))

TESTS = []  # (name, words, mnemonics, reg_in, mem_in, reg_out, mem_out)

def test(name, prog, reg_in=None, mem_in=None, reg_out=None, mem_out=None):
    """prog: list of (mnemonic, word); mnemonic None for helper instructions not checked."""
    words = [w for _, w in prog] + [BLR]
    mn = [m for m, _ in prog] + ["blr"]
    TESTS.append((name, words, mn, reg_in or {}, mem_in or {}, reg_out or {}, mem_out or {}))

def I(m, *ops): return (m, ENC[m](*ops))

# set CA with addic r9,r8,imm (CA = r8.u32 + imm carries out of 32 bits); read it back with adde r6,r10,r10 (r10=0)
def set_ca(ca): return [("li", li(8, -1 if ca else 0)), ("addic", addic(9, 8, 1 if ca else 0))]
READ_CA = [("li", li(10, 0)), ("adde", adde(6, 10, 10))]

# eqv
for a, b in [(0x123456789ABCDEF0, 0x0F0F0F0F0F0F0F0F), (0, 0), (M64, 0)]:
    test(f"t_eqv_{len(TESTS)}", [I("eqv", 3, 4, 5)], {"r4": a, "r5": b}, reg_out={"r3": ~(a ^ b) & M64})

# addc: rD = rA + rB (64-bit), CA from 32 bits
for a, b in [(0xFFFFFFFF, 1), (5, 7), (0x80000000, 0x80000000), (0x1FFFFFFFF, 0)]:
    ca = 1 if (a & M32) + (b & M32) > M32 else 0
    test(f"t_addc_{len(TESTS)}", [I("addc", 3, 4, 5)] + READ_CA, {"r4": a, "r5": b},
         reg_out={"r3": (a + b) & M64, "r6": ca})

# addme: rD = rA + CA - 1; CA out = carry of rA.u32 + CA + 0xFFFFFFFF
for a, ca in [(0, 0), (0, 1), (5, 0), (5, 1), (0xFFFFFFFF, 0)]:
    ca_out = 1 if (a & M32) + ca + M32 > M32 else 0
    test(f"t_addme_{len(TESTS)}", set_ca(ca) + [I("addme", 3, 4)] + READ_CA, {"r4": a},
         reg_out={"r3": (a + ca - 1) & M64, "r6": ca_out})

# subfze: rD = ~rA + CA; CA out = carry of ~rA.u32 + CA
for a, ca in [(0, 0), (0, 1), (5, 0), (5, 1), (0xFFFFFFFF, 1)]:
    ca_out = 1 if ((~a) & M32) + ca > M32 else 0
    test(f"t_subfze_{len(TESTS)}", set_ca(ca) + [I("subfze", 3, 4)] + READ_CA, {"r4": a},
         reg_out={"r3": (~a + ca) & M64, "r6": ca_out})
test(f"t_subfzedot_{len(TESTS)}", set_ca(1) + [I("subfze.", 3, 4)] + READ_CA, {"r4": 0}, reg_out={"r3": 0, "r6": 1})

# mulhdu / mulhd
for a, b in [(M64, 2), (0xCCCCCCCCCCCCCCCD, 123456789), (1 << 63, 1 << 63), (7, 9)]:
    test(f"t_mulhdu_{len(TESTS)}", [I("mulhdu", 3, 4, 5)], {"r4": a, "r5": b}, reg_out={"r3": (a * b) >> 64})
for a, b in [(-3 & M64, 0x7FFFFFFFFFFFFFFF), (1 << 63, 1 << 63), (-1 & M64, -1 & M64), (-1 & M64, 1), (12345, 678)]:
    test(f"t_mulhd_{len(TESTS)}", [I("mulhd", 3, 4, 5)], {"r4": a, "r5": b},
         reg_out={"r3": ((s64(a) * s64(b)) >> 64) & M64})

MEM = 0x20000
# lhbrx (RA=0 and RA!=0)
test(f"t_lhbrx_{len(TESTS)}", [I("lhbrx", 3, 0, 4)], {"r4": MEM}, {MEM: [0x12, 0x34]}, {"r3": 0x3412})
test(f"t_lhbrx_{len(TESTS)}", [I("lhbrx", 3, 5, 4)], {"r4": 6, "r5": MEM}, {MEM + 6: [0xFE, 0x80]}, {"r3": 0x80FE})
# integer loads with update
test(f"t_lhzu_{len(TESTS)}", [I("lhzu", 3, 2, 4)], {"r4": MEM}, {MEM + 2: [0xBE, 0xEF]}, {"r3": 0xBEEF, "r4": MEM + 2})
test(f"t_lhzu_{len(TESTS)}", [I("lhzu", 3, -2, 4)], {"r4": MEM + 8}, {MEM + 6: [0x80, 0x01]}, {"r3": 0x8001, "r4": MEM + 6})
test(f"t_lhau_{len(TESTS)}", [I("lhau", 3, 2, 4)], {"r4": MEM}, {MEM + 2: [0x80, 0x01]},
     {"r3": 0xFFFFFFFFFFFF8001, "r4": MEM + 2})
test(f"t_lhau_{len(TESTS)}", [I("lhau", 3, 4, 4)], {"r4": MEM}, {MEM + 4: [0x7F, 0xFE]}, {"r3": 0x7FFE, "r4": MEM + 4})
test(f"t_lhzux_{len(TESTS)}", [I("lhzux", 3, 4, 5)], {"r4": MEM, "r5": 4}, {MEM + 4: [0xCA, 0xFE]},
     {"r3": 0xCAFE, "r4": MEM + 4})
test(f"t_lwzux_{len(TESTS)}", [I("lwzux", 3, 4, 5)], {"r4": MEM, "r5": 8}, {MEM + 8: [0xDE, 0xAD, 0xBE, 0xEF]},
     {"r3": 0xDEADBEEF, "r4": MEM + 8})
# integer stores with update
test(f"t_sthu_{len(TESTS)}", [I("sthu", 3, -2, 4)], {"r3": 0x1234A1B2, "r4": MEM + 0x10}, None, {"r4": MEM + 0xE},
     {MEM + 0xE: [0xA1, 0xB2]})
test(f"t_sthux_{len(TESTS)}", [I("sthux", 3, 4, 5)], {"r3": 0xC3D4, "r4": MEM, "r5": 0x20}, None, {"r4": MEM + 0x20},
     {MEM + 0x20: [0xC3, 0xD4]})
# float loads / stores with update
test(f"t_lfsu_{len(TESTS)}", [I("lfsu", 1, 4, 4)], {"r4": MEM}, {MEM + 4: be(4, f32bits(1.5))}, {"f1": 1.5, "r4": MEM + 4})
test(f"t_lfsu_{len(TESTS)}", [I("lfsu", 1, -16, 4)], {"r4": MEM + 0x40}, {MEM + 0x30: be(4, f32bits(-0.1))},
     {"f1": struct.unpack(">f", struct.pack(">f", -0.1))[0], "r4": MEM + 0x30})
test(f"t_lfsux_{len(TESTS)}", [I("lfsux", 1, 4, 5)], {"r4": MEM, "r5": 12}, {MEM + 12: be(4, f32bits(-2.25))},
     {"f1": -2.25, "r4": MEM + 12})
test(f"t_lfdu_{len(TESTS)}", [I("lfdu", 1, 8, 4)], {"r4": MEM}, {MEM + 8: be(8, f64bits(math.pi))},
     {"f1": math.pi, "r4": MEM + 8})
test(f"t_stfsu_{len(TESTS)}", [I("stfsu", 1, 4, 4)], {"f1": 2.5, "r4": MEM}, None, {"r4": MEM + 4},
     {MEM + 4: be(4, f32bits(2.5))})
test(f"t_stfsux_{len(TESTS)}", [I("stfsux", 1, 4, 5)], {"f1": -1.75, "r4": MEM, "r5": 0x18}, None, {"r4": MEM + 0x18},
     {MEM + 0x18: be(4, f32bits(-1.75))})
test(f"t_stfdu_{len(TESTS)}", [I("stfdu", 1, 8, 4)], {"f1": math.e, "r4": MEM}, None, {"r4": MEM + 8},
     {MEM + 8: be(8, f64bits(math.e))})

# CTR branches: r3 = 1 if taken, 2 if not. cmpwi cr<crf>,r5,0 sets the CR bit tested.
# BO: bdnzf 0, bdzf 2, bdnzt 8. BI = 4*crf + (lt 0, gt 1, eq 2, so 3).
def ctr_branch(name, mn, bo, crf, bit, ctr, r5):
    prog = [("li", li(3, 1)), ("mtctr", mtctr(4)), ("cmpwi", cmpwi(crf, 5, 0)), (mn, bc(bo, 4 * crf + bit, 8)),
            ("li", li(3, 2))]
    ctr_after = (ctr - 1) & M64
    crbit = [s32(r5) < 0, s32(r5) > 0, s32(r5) == 0, False][bit]
    ctr_ok = (ctr_after & M32) == 0 if bo == 2 else (ctr_after & M32) != 0
    cond_ok = crbit if bo == 8 else not crbit
    test(f"t_{name}_{len(TESTS)}", prog, {"r4": ctr, "r5": r5}, reg_out={"r3": 1 if ctr_ok and cond_ok else 2})

for ctr in (1, 2):
    for r5 in (0, 7):
        ctr_branch("bdzf", "bdzf", 2, 6, 2, ctr, r5)     # bdzf 4*cr6+eq (all 1,385 uses in LOTR)
        ctr_branch("bdnzt", "bdnzt", 8, 0, 2, ctr, r5)   # bdnzt eq (cr0)
        ctr_branch("bdnzf", "bdnzf", 0, 6, 2, ctr, r5)   # upstream form, eq bit
    for r5 in (-1 & M64, 3):
        ctr_branch("bdnzflt", "bdnzf", 0, 1, 0, ctr, r5)  # generalized: lt bit of cr1
        ctr_branch("bdzfgt", "bdzf", 2, 7, 1, ctr, r5)    # gt bit of cr7

# vectors: lists are big-endian element order [e0, e1, e2, e3] (words)
def vw(*w): return [x & M32 for x in w]
def halves(words): return [(w >> 16) & 0xFFFF for w in words for _ in (0,)] and [h for w in words for h in ((w >> 16) & 0xFFFF, w & 0xFFFF)]
def words_from_halves(h): return [(h[i] << 16) | h[i + 1] for i in range(0, 8, 2)]
def bytes_from_words(w): return [b for x in w for b in x.to_bytes(4, "big")]
def words_from_bytes(b): return [int.from_bytes(bytes(b[i:i + 4]), "big") for i in range(0, 16, 4)]

a, b = vw(0x7FFFFFF0, 0x80000005, 5, -1), vw(0x20, -16, 7, 1)
test(f"t_vaddsws_{len(TESTS)}", [I("vaddsws", 3, 1, 2)], {"v1": a, "v2": b},
     reg_out={"v3": [sat(s32(x) + s32(y), -2**31, 2**31 - 1) & M32 for x, y in zip(a, b)]})
a, b = vw(5, -1, 0, 10), vw(7, 1, 0, 3)
test(f"t_vsubuws_{len(TESTS)}", [I("vsubuws", 3, 1, 2)], {"v1": a, "v2": b},
     reg_out={"v3": [max(x - y, 0) for x, y in zip(a, b)]})
a, b, m = vw(0x11111111, 0x22222222, 0x33333333, 0x44444444), vw(-1, 0, -1, 0x0F0F0F0F), vw(0, -1, 0xFFFF0000, 0x00FF00FF)
test(f"t_vsel128_{len(TESTS)}", [I("vsel128", 3, 1, 2)], {"v1": a, "v2": b, "v3": m},
     reg_out={"v3": [(x & ~k | y & k) & M32 for x, y, k in zip(a, b, m)]})

def vctuxs(f, u):
    if f != f: return 0
    x = f * (1 << u)
    if not x > 0: return 0
    if x >= 2**32: return M32
    return int(x)
for fl, u in [([1.5, -2.0, float("nan"), 3e9], 8), ([4294967040.0, 0.99, 7.9, 1e10], 0), ([-0.0, 65535.5, 1e-3, float("inf")], 1)]:
    test(f"t_vcfpuxws128_{len(TESTS)}", [I("vcfpuxws128", 3, 1, u)], {"v1": [f32bits(x) for x in fl]},
         reg_out={"v3": [vctuxs(struct.unpack('>f', struct.pack('>f', x))[0], u) for x in fl]})

def pack(a, b, conv): return words_from_halves([conv(s32(x)) for x in a + b])
a, b = vw(-1, 0x10000, 0x8000, 5), vw(0x7FFFFFFF, 0, 65535, -100)
test(f"t_vpkswus128_{len(TESTS)}", [I("vpkswus128", 3, 1, 2)], {"v1": a, "v2": b},
     reg_out={"v3": pack(a, b, lambda x: sat(x, 0, 0xFFFF))})
a, b = vw(-1, 0x10000, -40000, 5), vw(0x7FFF, -0x8000, 32768, -32769)
test(f"t_vpkswss128_{len(TESTS)}", [I("vpkswss128", 3, 1, 2)], {"v1": a, "v2": b},
     reg_out={"v3": pack(a, b, lambda x: sat(x, -0x8000, 0x7FFF) & 0xFFFF)})
ha = [0x0001, 0x00FF, 0x0100, 0xFFFF, 0x8000, 0x7FFF, 0x0000, 0x0080]
hb = [0x00FE, 0x0101, 0x0042, 0x7F00, 0x00FF, 0x0000, 0xFFFE, 0x0007]
test(f"t_vpkuhus128_{len(TESTS)}", [I("vpkuhus128", 3, 1, 2)], {"v1": words_from_halves(ha), "v2": words_from_halves(hb)},
     reg_out={"v3": words_from_bytes([min(h, 255) for h in ha + hb])})
test(f"t_vpkuhus128same_{len(TESTS)}", [I("vpkuhus128", 3, 1, 1)], {"v1": words_from_halves(ha)},
     reg_out={"v3": words_from_bytes([min(h, 255) for h in ha + ha])})
qw = list(range(16))
test(f"t_lvehx_{len(TESTS)}", [I("lvehx", 3, 0, 4)], {"r4": MEM + 0x46}, {MEM + 0x40: qw}, {"v3": words_from_bytes(qw)})
test(f"t_lvehx_{len(TESTS)}", [I("lvehx", 3, 5, 4)], {"r4": 0x4E, "r5": MEM}, {MEM + 0x40: qw}, {"v3": words_from_bytes(qw)})

# ---------------------------------------------------------------- files
BASE = 0x10000   # test_recompiler.cpp masks .dis addresses with 0xFFFFF

def build():
    OUT.mkdir(parents=True, exist_ok=True)
    obj = OUT / "obj"
    obj.mkdir(exist_ok=True)
    gen = OUT / "gen"
    gen.mkdir(exist_ok=True)
    code, starts = [], []
    for t in TESTS:
        starts.append(BASE + 4 * len(code))
        code += t[1] + [0]                 # a zero word ends each function for the test analyser
    text = b"".join(struct.pack(">I", w) for w in code)
    shstr = b"\0.text\0.shstrtab\0"
    ehsize, phsize, shsize = 52, 32, 40
    text_off = ehsize + phsize
    shstr_off = text_off + len(text)
    sh_off = (shstr_off + len(shstr) + 3) & ~3
    eh = b"\x7fELF" + bytes([1, 2, 1]) + bytes(9)
    eh += struct.pack(">HHIIIIIHHHHHH", 2, 20, 1, BASE, ehsize, sh_off, 0, ehsize, phsize, 1, shsize, 3, 2)
    ph = struct.pack(">IIIIIIII", 1, text_off, BASE, BASE, len(text), len(text), 5, 4)
    sh = bytes(shsize)
    sh += struct.pack(">IIIIIIIIII", 1, 1, 6, BASE, text_off, len(text), 0, 0, 4, 0)       # .text AX
    sh += struct.pack(">IIIIIIIIII", 7, 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0)        # .shstrtab
    data = eh + ph + text + shstr
    data += bytes(sh_off - len(data)) + sh
    (obj / "lotr_insn.o").write_bytes(data)
    (obj / "lotr_insn.dis").write_text("".join(f"{s:08x} <{t[0]}>:\n" for s, t in zip(starts, TESTS)))
    lines = []
    for t in TESTS:
        name, words, mn, rin, min_, rout, mout = t
        lines.append(f"{name}:")
        for r, v in rin.items():
            lines.append(f"#_ REGISTER_IN {r} {fmt_val(r, v)}")
        for addr, bs in min_.items():
            lines.append(f"#_ MEMORY_IN {addr:X} " + " ".join(f"{x:02X}" for x in bs))
        lines += [f"    {m}" for m in mn]
        for r, v in rout.items():
            lines.append(f"#_ REGISTER_OUT {r} {fmt_val(r, v)}")
        for addr, bs in mout.items():
            lines.append(f"#_ MEMORY_OUT {addr:X} " + " ".join(f"{x:02X}" for x in bs))
        lines.append("")
    (OUT / "lotr_insn.s").write_text("\n".join(lines) + "\n")
    return starts


def fmt_val(r, v):
    if r[0] == "v":
        return "[" + ", ".join(f"{x:08X}" for x in v) + "]"
    if r[0] == "f":
        return repr(float(v)) if v == v else "NAN"
    return f"0x{v:X}ull"


def main():
    starts = build()
    r = subprocess.run([str(EXE), str(OUT / "obj"), str(OUT / "gen")], capture_output=True, text=True)
    noise = [l for l in r.stdout.splitlines() if l.strip()]
    if r.returncode != 0 or noise:
        print("XenonRecomp test mode:", r.returncode, *noise[:20], sep="\n  ")
        return 1
    # every instruction must disassemble to the intended mnemonic
    src = (OUT / "gen" / "lotr_insn.cpp").read_text()
    bad = 0
    for s, t in zip(starts, TESTS):
        m = re.search(rf"PPC_FUNC_IMPL\(__imp__lotr_insn_{s:X}\) \{{(.*?)\n\}}", src, re.S)
        got = re.findall(r"^\t// (\S+)", m.group(1), re.M) if m else []
        want = [x.rstrip("+-") for x in t[2]]
        if [g.rstrip("+-") for g in got] != want:
            print(f"{t[0]}: disassembled as {got}, wanted {want}")
            bad += 1
    if bad:
        return 1
    b = subprocess.run(["cmd", "/c", str(ROOT / "tools" / "insn_test_build.cmd")], capture_output=True, text=True)
    if b.returncode != 0:
        print(b.stdout[-4000:], b.stderr[-4000:])
        return 1
    run = subprocess.run([str(OUT / "insn_test.exe")], capture_output=True, text=True)
    fails = [l for l in (run.stdout + run.stderr).splitlines() if l.strip()]
    ninsn = sum(1 for t in TESTS for m in t[2] if m in ENC)
    print(f"{len(TESTS)} tests, {ninsn} instructions under test, {len(fails)} mismatches, exit {run.returncode}")
    for l in fails[:40]:
        print("  " + l)
    return 0 if not fails and run.returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
