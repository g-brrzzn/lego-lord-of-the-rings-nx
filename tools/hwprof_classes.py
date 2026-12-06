#!/usr/bin/env python3
"""One thread's hwprof samples by class: blocked, runtime, guest code; guest code by instruction kind and place in the function.

usage: python tools/hwprof_classes.py <run folder> --elf <elf> [--sched 0] [--state NAME] [--band 2] [--top 25]

Reads hwprof.txt (leaf pc = the first address of each sample) and the ELF's first LOAD segment (file offset 0x10000 = address 0,
as the LOTR NRO's ELF is linked), names the leaf with nm, and decodes the leaf instruction with capstone. A guest function's
samples are split into: the first 20 instructions (entry), the last 12 before its end (exit), and the body; and by mnemonic
class: a load from guest memory (an ldr* whose address uses a register extended by uxtw, or base + register), other loads,
stores, byte reverses (rev*), branches and calls, FP/SIMD, the rest. Samples are counted with their weights. The leaf
instruction is where the sample landed, which on an in-order-retire view usually means the instruction waiting for its input
(a load's consumer may get the blame for the load's latency).
"""
import argparse, bisect, collections, re, subprocess
from pathlib import Path

import capstone

NM = "C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe"
ap = argparse.ArgumentParser()
ap.add_argument("run", type=Path)
ap.add_argument("--elf", type=Path, required=True)
ap.add_argument("--sched", default="0")
ap.add_argument("--state")
ap.add_argument("--band", type=int, default=2)
ap.add_argument("--top", type=int, default=25)
a = ap.parse_args()

out = subprocess.run([NM, "-n", "--defined-only", "-S", str(a.elf)], capture_output=True, text=True, check=True).stdout
addrs, names, sizes = [], [], []
for l in out.splitlines():
    p = l.split()
    if len(p) >= 4 and p[2] in "tTwW":
        addrs.append(int(p[0], 16)); sizes.append(int(p[1], 16)); names.append(p[3])
    elif len(p) == 3 and p[1] in "tTwW":
        addrs.append(int(p[0], 16)); sizes.append(0); names.append(p[2])
# A guest function has two names at one address: __imp__sub_X and the weak alias sub_X(PPCContext&, unsigned char*); keep the
# __imp__ one wherever both exist, so only real overrides (a strong mangled sub_X at its own address) read as runtime.
imp_at = {ad: nm for ad, nm in zip(addrs, names) if nm.startswith("__imp__sub_")}
names = [imp_at.get(ad, nm) for ad, nm in zip(addrs, names)]
elf = open(a.elf, "rb")

tags = None
if a.state:
    txt = (a.run / "stdout.log").read_text(errors="replace")
    tags = {int(m[2]) for m in re.finditer(r"\[ABCYCLE\] state (\S+) from replay \d+, profile tag (\d+)", txt) if m[1] == a.state}

tid = None
rows = []
for l in open(a.run / "hwprof.txt", errors="replace"):
    p = l.split()
    if not p:
        continue
    if p[0] == "thread" and len(p) > 4 and p[4] == a.sched and tid is None:
        tid = int(p[1])
    elif p[0] == "s" and tid is not None and int(p[1]) == tid:
        band = int(p[2])
        if band & 15 != a.band or (tags is not None and band >> 4 not in tags):
            continue
        rows.append((int(p[4]), int(p[5], 16)))

md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
md.detail = False


def insn_at(pc):
    elf.seek(0x10000 + pc)
    b = elf.read(4)
    for i in md.disasm(b, pc):
        return i.mnemonic, i.op_str
    return "?", ""


def kind(mn, ops):
    if mn.startswith("ld") and "[" in ops:
        if "uxtw" in ops or re.search(r"\[x\d+, x\d+\]", ops):
            return "guest load (reg+reg/uxtw)"
        return "other load"
    if mn.startswith("st") and "[" in ops:
        return "store"
    if mn.startswith("rev"):
        return "byte reverse"
    if mn in ("b", "bl", "br", "blr", "ret", "cbz", "cbnz", "tbz", "tbnz") or mn.startswith("b."):
        return "branch/call"
    if mn.startswith("f") or ops.startswith(("v", "s", "d", "q")):
        return "fp/simd"
    if mn in ("msr", "mrs"):
        return "msr/mrs"
    return "alu/other"


total = sum(w for w, _ in rows)
cls = collections.Counter()
place = collections.Counter()
kinds = collections.Counter()
mnem = collections.Counter()
fn_runtime = collections.Counter()
for w, pc in rows:
    i = bisect.bisect_right(addrs, pc) - 1
    nm = names[i] if i >= 0 else hex(pc)
    if nm.startswith("svc") or "Wait" in nm and nm.startswith("_"):
        cls["blocked (svc)"] += w
        continue
    g = re.match(r"(__imp__)?sub_[0-9A-F]+$", nm)
    if not g and re.match(r"_Z\d+(__imp__)?sub_[0-9A-F]+R10PPCContextPh$", nm):
        cls["guest wrapper (mangled sub_)"] += w
        fn_runtime[nm] += w
        continue
    if not g:
        cls["runtime/native"] += w
        fn_runtime[nm] += w
        continue
    cls["guest code"] += w
    off = (pc - addrs[i]) // 4
    n = sizes[i] // 4 if sizes[i] else 10 ** 9
    place["entry (first 20)" if off < 20 else "exit (last 12)" if n - off <= 12 else "body"] += w
    mn, ops = insn_at(pc)
    kinds[kind(mn, ops)] += w
    mnem[mn] += w

print(f"sched {a.sched} (hwprof thread {tid}), band {a.band}, state {a.state or 'all'}: {total} samples")
for k, v in cls.most_common():
    print(f"  {k:28s} {100 * v / total:5.1f} %")
g = cls["guest code"] or 1
print("guest code by place:")
for k, v in place.most_common():
    print(f"  {k:28s} {100 * v / g:5.1f} %")
print("guest code by instruction kind (the leaf instruction):")
for k, v in kinds.most_common():
    print(f"  {k:28s} {100 * v / g:5.1f} %")
print("top mnemonics:", ", ".join(f"{k} {100 * v / g:.1f}" for k, v in mnem.most_common(12)))
print(f"runtime/native functions (share of all samples), top {a.top}:")
for k, v in fn_runtime.most_common(a.top):
    print(f"  {100 * v / total:5.2f} %  {k[:110]}")

# Base registers of the guest code's loads and stores with an immediate offset (x0/x19-x28 often hold ctx; sp the host stack).
base = collections.Counter()
for w, pc in rows:
    i = bisect.bisect_right(addrs, pc) - 1
    if i < 0 or not re.match(r"(__imp__)?sub_[0-9A-F]+$", names[i]):
        continue
    mn, ops = insn_at(pc)
    m = re.search(r"\[(\w+)(, #(-?0x[0-9a-f]+|-?\d+))?\]", ops)
    if (mn.startswith("ld") or mn.startswith("st")) and m and "uxtw" not in ops:
        imm = int(m.group(3), 0) if m.group(3) else 0
        base[(mn[:2], m.group(1), "imm<1024" if 0 <= imm < 1024 else "imm>=1024 or <0")] += w
print("guest-code loads/stores with an immediate offset, by base register (share of guest code):")
for k, v in base.most_common(14):
    print(f"  {k[0]} [{k[1]:4s}] {k[2]:18s} {100 * v / g:5.1f} %")
