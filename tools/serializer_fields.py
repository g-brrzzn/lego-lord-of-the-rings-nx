"""List the fields a TT serializer function visits: for each (field name string, object offset, stream method) triple.

Usage: python tools/serializer_fields.py sub_82461DE8 [sub_...]
TT's serializers take r3 = the object and r4 = the stream, and for each field load the name into r5 (lis + addi), the field's
address into r4 (addi r4,rOBJ,OFFSET) and call a stream method through the vtable (lwz rX,METHOD(vtable); bctrl). Method 124 is a
byte, 196 a float, 180 an int (seen in build 242's shadow serializer). Reads private/gen/output_nv and private/image.bin.
"""
import glob
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
img = (ROOT / "private/image.bin").read_bytes()


def s_at(a):
    o = a - 0x82000000
    if not 0 <= o < len(img):
        return None
    e = img.find(b"\0", o)
    s = img[o:e]
    return s.decode(errors="replace") if 0 < len(s) < 80 and all(32 <= c < 127 for c in s) else None


def body(fn):
    for f in glob.glob(str(ROOT / "private/gen/output_nv/ppc_recomp.*.cpp")):
        t = open(f, encoding="utf-8", errors="replace").read()
        i = t.find("PPC_FUNC_IMPL(__imp__%s)" % fn)
        if i < 0:
            continue
        j = t.find("PPC_FUNC_IMPL(", i + 10)
        return [l.strip()[3:] for l in t[i:j].splitlines() if l.strip().startswith("// ")]
    return []


for fn in sys.argv[1:]:
    L = body(fn)
    print("== %s (%d instructions)" % (fn, len(L)))
    lis, regoff = {}, {}
    name = off = meth = None
    for l in L:
        m = re.match(r"lis (r\d+),(-?\d+)", l)
        if m:
            lis[m.group(1)] = int(m.group(2)); continue
        m = re.match(r"addi (r\d+),(r\d+),(-?\d+)", l)
        if m:
            dst, src, imm = m.group(1), m.group(2), int(m.group(3))
            if src in lis:
                s = s_at(((lis[src] << 16) + imm) & 0xFFFFFFFF)
                if dst == "r5" and s:
                    name = s
            elif src in ("r29", "r30", "r31", "r28", "r27"):
                regoff[dst] = (src, imm)
                if dst == "r4":
                    off = (src, imm)
            continue
        m = re.match(r"mr r4,(r\d+)", l)
        if m and m.group(1) in regoff:
            off = regoff[m.group(1)]; continue
        m = re.match(r"lwz r\d+,(\d+)\(r\d+\)", l)
        if m:
            meth = int(m.group(1)); continue
        if l.startswith("bctrl") or l.startswith("bl "):
            if name and off:
                print("  %-48s %s+%-5d method %s" % (name, off[0], off[1], meth if l.startswith("bctrl") else l))
            name = off = None
