"""Where does the game keep its shaders? (LOTR build 262, research for a first-boot shader preparation.)

Reads sdmc:/lotr/ucode_dump.bin (written with LSWTCS_UCODEDUMP=1: per new guest shader a little-endian u32 type, 0 vertex
1 pixel, a u32 dword count, then the microcode as in guest memory) and looks for each microcode, byte for byte, in the
files given (the executable's image, extracted disc files). Prints how many are found in each file and how many nowhere.

  python tools/ucode_where.py <ucode_dump.bin> <file> [<file> ...]

Nothing is written; the files are only read.
"""
import struct
import sys


def read_dump(path):
    data = open(path, "rb").read()
    out, at = [], 0
    while at + 8 <= len(data):
        kind, dwords = struct.unpack_from("<II", data, at)
        at += 8
        if dwords == 0 or at + dwords * 4 > len(data):
            break
        out.append((kind, data[at:at + dwords * 4]))
        at += dwords * 4
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    shaders = read_dump(sys.argv[1])
    unique = {}
    for kind, code in shaders:
        unique.setdefault(code, kind)
    print(f"{len(shaders)} shaders in the dump, {len(unique)} different")
    found_any = set()
    for path in sys.argv[2:]:
        blob = open(path, "rb").read()
        hits = [code for code in unique if blob.find(code) >= 0]
        found_any.update(hits)
        vs = sum(1 for c in hits if unique[c] == 0)
        print(f"{path}: {len(hits)} found ({vs} vertex, {len(hits) - vs} pixel)")
    rest = [c for c in unique if c not in found_any]
    print(f"nowhere: {len(rest)} ({sum(1 for c in rest if unique[c] == 0)} vertex); sizes in dwords of the first: "
          f"{[len(c) // 4 for c in rest[:12]]}")


if __name__ == "__main__":
    main()
