"""List a XEX2's imports by name (xboxkrnl.exe and xam.xex ordinals, named from XenonRecomp's tables) and, with --runtime,
mark which ones the TCS runtime already implements (an `__imp__<name>` definition in its sources).

    python tools/xex_imports.py <default.xex> <image.bin> [--list] [--tables <XenonRecomp/XenonUtils/xbox>] [--runtime <TCS source dir>]
"""
import argparse
import re
import struct
from pathlib import Path

def _tcs_root():
    """The TCS checkout, from TCS_ROOT in the environment or private/paths.env (MSYS /c/... paths accepted)."""
    import os, re
    v = os.environ.get("TCS_ROOT")
    if not v:
        env = Path(__file__).resolve().parents[1] / "private/paths.env"
        m = re.search(r"^TCS_ROOT=\"?([^\"\n]+)", env.read_text(encoding="utf-8"), re.M) if env.exists() else None
        v = m.group(1) if m else ""
    m = re.match(r"^/([a-zA-Z])/(.*)", v)
    return Path(f"{m.group(1)}:/{m.group(2)}" if m else v)


TCS = _tcs_root()


def table(path):
    names = {}
    for m in re.finditer(r"XE_EXPORT\(\s*\w+\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*(\w+)", path.read_text(errors="replace")):
        names[int(m.group(1), 16)] = m.group(2)
    return names


def imports(xex, img):
    d = xex.read_bytes()
    n = struct.unpack(">I", d[0x14:0x18])[0]
    opts = dict(struct.unpack(">II", d[0x18 + 8 * i:0x20 + 8 * i]) for i in range(n))
    o = opts[0x103FF]
    _size, str_size, count = struct.unpack(">III", d[o:o + 12])
    strs, p = [], o + 12
    end = p + str_size
    while p < end and len(strs) < count:
        s = d[p:end].split(b"\0", 1)[0].decode()
        strs.append(s)
        p += (len(s) + 1 + 3) & ~3
    p = end
    out = {}
    for i in range(count):
        lib_size = struct.unpack(">I", d[p:p + 4])[0]
        # size, digest[20], id, version, min_version, name_index(2), count(2), then count records
        name_index, rec_count = struct.unpack(">HH", d[p + 36:p + 40])
        recs = struct.unpack(">%dI" % rec_count, d[p + 40:p + 40 + 4 * rec_count])
        # each record is the guest address of an import slot; the slot holds (type << 24) | ordinal before binding
        vals = [struct.unpack_from(">I", img, r - 0x82000000)[0] for r in recs if 0 <= r - 0x82000000 < len(img)]
        out[strs[name_index]] = sorted({v & 0xFFFF for v in vals})
        p += lib_size
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("xex", type=Path)
    ap.add_argument("image", type=Path, help="decompressed image loaded at 0x82000000")
    ap.add_argument("--tables", type=Path, default=TCS / "XenonRecomp/XenonUtils/xbox")
    ap.add_argument("--runtime", type=Path, default=TCS / "source")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    names = {"xboxkrnl.exe": table(a.tables / "xboxkrnl_table.inc"), "xam.xex": table(a.tables / "xam_table.inc")}
    have = set()
    for f in list(a.runtime.glob("LSWTCSRuntime/source/*.cpp")) + list(a.runtime.glob("LSWTCSRuntime/source/*.inc")) + \
            list(a.runtime.glob("switch/source/*.cpp")):
        have |= set(re.findall(r"__imp__(\w+)", f.read_text(errors="replace")))
    for lib, ords in imports(a.xex, a.image.read_bytes()).items():
        named = [names.get(lib, {}).get(o, f"{lib}#{o}") for o in ords]
        got = [n for n in named if n in have]
        miss = [n for n in named if n not in have]
        print(f"{lib}: {len(named)} imports, {len(got)} in the TCS runtime, {len(miss)} missing")
        if a.list:
            for n in miss:
                print("   missing:", n)


if __name__ == "__main__":
    main()
