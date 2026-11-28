"""Find LOTR's kernel-variable import slots and pool thunks from TCS's table, by import ordinal.

TCS's lsw_kernel_variables.h binds 13 variable imports by the address of their import record in TCS's image (e.g.
0x83290A3C = KeTimeStampBundle) and points two object types at TCS's ExAllocatePoolTypeWithTag / ExFreePool thunks.
LOTR's records sit elsewhere. Each record holds (type << 24 | ordinal) in the clean image (type 0 = variable, 1 =
thunk), so the same ordinal of the same library is the same export. This reads both XEX import tables and both clean
images (tools/probes/xex_clean_image.cpp) and prints LOTR's table.

    python tools/kernel_variables.py [--tcs-xex X --tcs-image I] [--lotr-xex X --lotr-image I]
Defaults: TCS's default.xex (TCS_ROOT in private/paths.env) + private/clean_tcs.bin; private/default.xex +
private/clean_lotr.bin.
"""
import argparse, pathlib, re, struct

ROOT = pathlib.Path(__file__).resolve().parent.parent
BASE = 0x82000000
TCS_SLOTS = {   # TCS lsw_kernel_variables.h
    0x83290A3C: "KeTimeStampBundle", 0x83290A6C: "ExEventObjectType", 0x83290A78: "ExSemaphoreObjectType",
    0x83290A88: "ExTimerObjectType", 0x83290AF0: "VdHSIOCalibrationLock", 0x83290B04: "VdGpuClockInMHz",
    0x83290B4C: "XboxKrnlVersion", 0x83290B58: "KeCertMonitorData", 0x83290B90: "VdGlobalDevice",
    0x83290BC8: "XexExecutableModuleHandle", 0x83290BD8: "ExLoadedCommandLine", 0x83290BDC: "KeDebugMonitorData",
    0x83290BF4: "ExThreadObjectType",
}
TCS_THUNKS = {0x8213E3B0: "ExAllocatePoolTypeWithTag", 0x8213DC50: "ExFreePool"}


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def records(xex, image):
    """(library, ordinal, type) for each import record address."""
    out = {}
    count = be32(xex, 0x14)
    at = next(be32(xex, 0x1C + 8 * i) for i in range(count) if be32(xex, 0x18 + 8 * i) == 0x000103FF)
    size, strsize, nlibs = be32(xex, at), be32(xex, at + 4), be32(xex, at + 8)
    names = [n.decode() for n in xex[at + 12:at + 12 + strsize].split(b"\0") if n]
    lib = at + 12 + strsize
    for _ in range(nlibs):
        lsize = be32(xex, lib)
        name_index, n = struct.unpack_from(">HH", xex, lib + 36)
        for i in range(n):
            addr = be32(xex, lib + 40 + 4 * i)
            w = be32(image, addr - BASE)
            out[addr] = (names[name_index], w & 0xFFFF, w >> 24)
        lib += lsize
    return out


def main():
    env = {}
    pe = ROOT / "private/paths.env"
    for line in pe.read_text().splitlines() if pe.exists() else []:
        k, _, v = line.partition("=")
        env[k] = "C:/" + v[3:] if v.startswith("/c/") else v
    ap = argparse.ArgumentParser()
    ap.add_argument("--tcs-xex", default=env.get("TCS_ROOT", "") + "/source/Convert 360/LSWTCS/default.xex")
    ap.add_argument("--tcs-image", default=str(ROOT / "private/clean_tcs.bin"))
    ap.add_argument("--lotr-xex", default=str(ROOT / "private/default.xex"))
    ap.add_argument("--lotr-image", default=str(ROOT / "private/clean_lotr.bin"))
    a = ap.parse_args()
    t = records(pathlib.Path(a.tcs_xex).read_bytes(), pathlib.Path(a.tcs_image).read_bytes())
    l = records(pathlib.Path(a.lotr_xex).read_bytes(), pathlib.Path(a.lotr_image).read_bytes())
    by_ord = {(lib, o, ty): addr for addr, (lib, o, ty) in l.items()}
    print(f"TCS {len(t)} import records, LOTR {len(l)}")
    for table in (TCS_SLOTS, TCS_THUNKS):
        for addr, name in table.items():
            if addr not in t:
                print(f"  {name:28} TCS 0x{addr:08X}: not an import record")
                continue
            key = t[addr]
            hit = by_ord.get(key)
            print(f"  {name:28} {key[0]} ordinal 0x{key[1]:03X} type {key[2]}: TCS 0x{addr:08X} -> LOTR "
                  + (f"0x{hit:08X}" if hit else "not imported"))


if __name__ == "__main__":
    main()
