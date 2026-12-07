"""Find where the game's code or data refers to a string of the decompressed image (recipe 44).

Usage: python tools/str_xref.py "Quality Scalar (PS3)" ["Soft Shadows" ...]
For each string: its guest address, big-endian pointers to it in the image (with the next word, often a handler in TT's
(string, handler) key tables), and generated-code functions that build its address with lis + addi.
Reads private/image.bin (base 0x82000000) and private/gen/output_nv/ppc_recomp.*.cpp.
"""
import glob
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BASE = 0x82000000


def main():
    img = (ROOT / "private/image.bin").read_bytes()
    targets = {}
    for s in sys.argv[1:]:
        pat = b"\x00" + s.encode() + b"\x00"
        offs = [m.start() + 1 for m in re.finditer(re.escape(pat), img)]
        for o in offs:
            targets[BASE + o] = s
        print(f"{s!r}: " + (", ".join(f"{BASE + o:08X}" for o in offs) or "not found"))
    if not targets:
        return
    # Pointers in the image.
    for addr, s in targets.items():
        be = struct.pack(">I", addr)
        for m in re.finditer(re.escape(be), img):
            if m.start() % 4:
                continue
            nxt = struct.unpack(">I", img[m.start() + 4:m.start() + 8])[0]
            print(f"  ptr to {s!r} at {BASE + m.start():08X}, next word {nxt:08X}")
    # lis/addi pairs in the generated code (comments like "// lis r11,-32222" and "// addi r4,r11,1234").
    his = {}
    for addr in targets:
        hi = ((addr + 0x8000) >> 16) & 0xFFFF
        hi = hi - 0x10000 if hi >= 0x8000 else hi
        lo = addr - ((hi & 0xFFFF) << 16)
        lo = lo - 0x100000000 if lo >= 0x80000000 else lo
        his[(hi, lo)] = addr
    re_fn = re.compile(r"PPC_FUNC_IMPL\(__imp__(sub_[0-9A-F]+)\)")
    re_lis = re.compile(r"// lis (r\d+),(-?\d+)")
    re_addi = re.compile(r"// addi (r\d+),(r\d+),(-?\d+)")
    for f in sorted(glob.glob(str(ROOT / "private/gen/output_nv/ppc_recomp.*.cpp"))):
        fn = "?"
        recent = []
        for line in open(f, encoding="utf-8", errors="replace"):
            m = re_fn.search(line)
            if m:
                fn = m.group(1); recent = []
                continue
            m = re_lis.search(line)
            if m:
                recent.append((m.group(1), int(m.group(2))))
                recent = recent[-12:]
                continue
            m = re_addi.search(line)
            if m:
                src, lo = m.group(2), int(m.group(3))
                for reg, hi in reversed(recent):
                    if reg == src:
                        a = his.get((hi, lo))
                        if a:
                            print(f"  code: {fn} builds {a:08X} ({targets[a]!r})")
                        break


if __name__ == "__main__":
    main()
