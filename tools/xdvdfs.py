"""Minimal Xbox 360 XDVDFS reader: list the game partition of a Redump ISO, extract chosen files.
  python xdvdfs.py ISO list
  python xdvdfs.py ISO extract OUTDIR [path ...]   (no paths: everything)"""
import os, struct, sys
SECTOR = 2048
OFFSETS = [0, 0xFD90000, 0x2080000, 0x18300000]   # plain XISO, XGD2, XGD3, XGD1


def find_base(f):
    for off in OFFSETS:
        f.seek(off + 32 * SECTOR)
        if f.read(20) == b"MICROSOFT*XBOX*MEDIA":
            return off
    raise SystemExit("no XDVDFS volume found")


def walk(f, base, sector, size, prefix, out):
    f.seek(base + sector * SECTOR)
    data = f.read(size)
    stack = [0]
    seen = set()
    while stack:
        o = stack.pop()
        if o in seen or o + 14 > len(data):
            continue
        seen.add(o)
        left, right, start, length, attr, nlen = struct.unpack_from("<HHIIBB", data, o)
        if left == 0xFFFF:
            continue
        name = data[o + 14:o + 14 + nlen].decode("latin-1")
        if left:
            stack.append(left * 4)
        if right:
            stack.append(right * 4)
        path = prefix + name
        if attr & 0x10:
            if length:
                walk(f, base, start, length, path + "/", out)
        else:
            out.append((path, start, length))


def main():
    iso, cmd = sys.argv[1], sys.argv[2]
    with open(iso, "rb") as f:
        base = find_base(f)
        f.seek(base + 32 * SECTOR + 20)
        root, rsize = struct.unpack("<II", f.read(8))
        files = []
        walk(f, base, root, rsize, "", files)
        files.sort()
        if cmd == "list":
            print(f"partition at 0x{base:X}; {len(files)} files, {sum(l for _, _, l in files) / 2**30:.2f} GiB")
            for p, s, l in files:
                print(f"{l:12d}  {p}")
        elif cmd == "extract":
            outdir, want = sys.argv[3], set(sys.argv[4:])
            for p, s, l in files:
                if want and p not in want and not any(p.startswith(w.rstrip("/") + "/") for w in want):
                    continue
                dst = os.path.join(outdir, *p.split("/"))
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                f.seek(base + s * SECTOR)
                with open(dst, "wb") as o:
                    left = l
                    while left:
                        chunk = f.read(min(left, 1 << 24))
                        o.write(chunk)
                        left -= len(chunk)
                print("extracted", p, l)


if __name__ == "__main__":
    main()
