"""Find jump tables (switch statements) in a decompressed Xbox 360 image and write XenonRecomp's switches.toml.

XenonAnalyse matches one fixed instruction order (lis, addi, rlwinm, lwzx, mtctr, bctr). LEGO The Lord of the Rings'
compiler emits lis, rlwinm, addi, lwzx, mtctr, bctr, so XenonAnalyse finds nothing (27 November 2026). This finds the
table from each `mtctr rX; bctr` backwards in any order of those instructions, then the bound (cmplwi) and default
(bgt / ble / bgtlr) the same way XenonAnalyse's ScanTable does.

Table kinds (counts on LOTR, 27 November 2026 second session):
- absolute: `lwzx rX,<table>,<index*4>`, the table holds code addresses (145);
- offset: `lbzx`/`lhzx r0,<table>,<index>`, optionally shifted, then `add rX,<code base>,r0`; the CRT's printf/scanf
  state machines (10). Written with the absolute labels they resolve to, which is all XenonRecomp needs.
Not switches, left alone: `lwzx` from a function-pointer table with no bound (indirect tail calls, 4), and `lwz` from an
object (virtual calls).

    python tools/find_switches.py <image.bin> [<text base hex> <text size hex>] <out switches.toml>
image.bin: the raw decompressed image (private/image.bin, made by the XEX probe), loaded at 0x82000000. Without the
text range it is read from the image's PE section table.
Entry `base` is the `lis` of the table address for absolute tables (as XenonAnalyse), the `bctr` for offset tables;
XenonRecomp applies an entry to the first bctr at or after its base.
"""
import struct
import sys

IMAGE_BASE = 0x82000000


def text_range(img):
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    nsec = struct.unpack_from("<H", img, pe + 6)[0]
    o = pe + 24 + struct.unpack_from("<H", img, pe + 20)[0]
    for _ in range(nsec):
        if img[o:o + 8].rstrip(b"\0") == b".text":
            vs, va = struct.unpack_from("<II", img, o + 8)
            return IMAGE_BASE + va, vs
        o += 40
    raise SystemExit("no .text section")


def main():
    args = sys.argv[1:]
    path, out = args[0], args[-1]
    img = open(path, "rb").read()
    if len(args) == 4:
        tbase, tsize = int(args[1], 16), int(args[2], 16)
    else:
        tbase, tsize = text_range(img)

    def word(addr):
        return struct.unpack_from(">I", img, addr - IMAGE_BASE)[0]

    def simm(w):
        v = w & 0xFFFF
        return v - 0x10000 if v & 0x8000 else v

    def xo(w):
        return (w >> 1) & 0x3FF

    def rt(w):
        return (w >> 21) & 31

    def ra(w):
        return (w >> 16) & 31

    def rb(w):
        return (w >> 11) & 31

    def reg_value(start, reg, limit):
        """lis/addi pair that sets `reg`, searching back from `start`. Returns (value, address of the lis) or None."""
        addi_imm = None
        for k in range(1, limit):
            a = start - 4 * k
            w = word(a)
            op = w >> 26
            if addi_imm is None and op == 14 and rt(w) == reg and ra(w) == reg:
                addi_imm = simm(w)
            elif op == 15 and rt(w) == reg:
                return (((simm(w) << 16) + (addi_imm or 0)) & 0xFFFFFFFF, a)
        return None

    def bound(start):
        """Back from `start`: the first bgt/ble/bgtlr names the cr and the default; then cmplwi on that cr the bound."""
        cr, default = None, 0
        for k in range(0, 32):
            a = start - 4 * k
            w = word(a)
            op = w >> 26
            if cr is None and op == 16:   # bc
                bo, bi = (w >> 21) & 31, (w >> 16) & 31
                if (bo & 0x14) == 0x04 and bi % 4 == 1:   # BO 0b0z1zz: on the CR bit only; gt bit: bgt or ble
                    cr = bi // 4
                    default = (a + simm(w & 0xFFFC)) & 0xFFFFFFFF
            elif cr is None and op == 19 and xo(w) == 16:          # bclr
                bo, bi = (w >> 21) & 31, (w >> 16) & 31
                if (bo & 0x1C) == 0x0C and bi % 4 == 1:             # BO 0b011zz: bgtlr, the default returns
                    cr, default = bi // 4, 0
            elif cr is not None and op == 10 and (w >> 23) & 7 == cr:   # cmplwi crN,rA,UIMM
                return ra(w), (w & 0xFFFF) + 1, default
        return None

    tables, skipped, notswitch, kinds = [], [], 0, {"absolute": 0, "offset": 0}
    for addr in range(tbase, tbase + tsize, 4):
        if word(addr) != 0x4E800420:   # bctr
            continue
        w1 = word(addr - 4)
        if not (w1 >> 26 == 31 and xo(w1) == 467 and ((w1 >> 11) & 0x3FF) == 0x120):   # mtctr rX
            continue
        rctr = rt(w1)
        # the instruction that produced rX
        prod, prod_at = None, None
        for k in range(2, 10):
            a = addr - 4 * k
            w = word(a)
            if rt(w) == rctr and w >> 26 in (31, 32, 21, 14, 15, 24):
                prod, prod_at = w, a
                break
        if prod is None:
            continue
        if prod >> 26 == 31 and xo(prod) == 23:                    # lwzx rX: absolute table
            regs = (ra(prod), rb(prod))
            found = None
            for r in regs:
                v = reg_value(prod_at, r, 8)
                if v and tbase - 0x2C0000 <= v[0] < tbase + tsize + 0x400000:
                    found = (r, v)
                    break
            if not found:
                continue
            table_addr, lis_at = found[1]
            b = bound(min(lis_at, prod_at))
            if b is None:
                notswitch += 1     # function-pointer table without a bound: an indirect tail call
                continue
            reg, count, default = b
            if count > 4096:
                skipped.append((addr, "bound > 4096"))
                continue
            labels = [word(table_addr + 4 * i) for i in range(count)]
            entry_base = lis_at
            kind = "absolute"
        elif prod >> 26 == 31 and xo(prod) == 266:                 # add rX,rA,rB: offset table
            # one operand is a code base (lis/addi), the other the loaded offset (lbzx/lhzx [+ rlwinm])
            code = None
            for r in (ra(prod), rb(prod)):
                v = reg_value(prod_at, r, 6)
                if v and tbase <= v[0] < tbase + tsize:
                    code, code_reg = v, r
            if not code:
                skipped.append((addr, "offset table: no code base"))
                continue
            off_reg = rb(prod) if code_reg == ra(prod) else ra(prod)
            shift, load, load_at = 0, None, None
            for k in range(1, 10):
                a = prod_at - 4 * k
                w = word(a)
                if w >> 26 == 21 and ra(w) == off_reg and rt(w) == off_reg and load is None:   # rlwinm r0,r0,s,...
                    shift = (w >> 11) & 31
                elif w >> 26 == 31 and xo(w) in (87, 279) and rt(w) == off_reg:   # lbzx / lhzx
                    load, load_at = w, a
                    break
            if load is None:
                skipped.append((addr, "offset table: no lbzx/lhzx"))
                continue
            size = 1 if xo(load) == 87 else 2
            tab = None
            for r in (ra(load), rb(load)):
                v = reg_value(load_at, r, 6)
                if v and not (tbase <= v[0] < tbase + tsize):
                    tab = v
            if not tab:
                skipped.append((addr, "offset table: no table base"))
                continue
            b = bound(min(tab[1], load_at))
            if b is None:
                skipped.append((addr, "offset table: no bound"))
                continue
            reg, count, default = b
            labels = []
            for i in range(count):
                o = tab[0] + size * i
                val = img[o - IMAGE_BASE] if size == 1 else struct.unpack_from(">H", img, o - IMAGE_BASE)[0]
                labels.append((code[0] + (val << shift)) & 0xFFFFFFFF)
            entry_base = addr
            kind = "offset"
        else:
            continue
        if not all(tbase <= l < tbase + tsize for l in labels):
            skipped.append((addr, "labels outside .text"))
            continue
        kinds[kind] += 1
        tables.append((entry_base, reg, default, labels))

    tables.sort()
    with open(out, "w", newline="\n") as f:
        f.write("# Generated by tools/find_switches.py (XenonAnalyse's format; offset tables written as absolute labels)\n")
        f.write("# ---- ABSOLUTE JUMPTABLE ----\n")
        for base, reg, default, labels in tables:
            f.write(f"[[switch]]\nbase = 0x{base:X}\nr = {reg}\ndefault = 0x{default:X}\nlabels = [\n")
            f.writelines(f"    0x{l:X},\n" for l in labels)
            f.write("]\n\n")
    print(f"{len(tables)} tables written ({kinds['absolute']} absolute, {kinds['offset']} offset); "
          f"{notswitch} function-pointer tables without a bound (not switches); {len(skipped)} skipped")
    for a, why in skipped:
        print(f"  skipped bctr at 0x{a:X}: {why}")


if __name__ == "__main__":
    main()
