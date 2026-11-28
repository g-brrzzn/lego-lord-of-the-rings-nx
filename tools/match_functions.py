"""Find the TCS runtime's named guest functions in LOTR's image by evidence other than an exact signature (M1).

TCS's tools/find_functions.py matches a masked signature of each function: 7 of the runtime's 254 named functions are
found that way in LOTR (27 November 2026), because LOTR was built with a newer compiler (VS2010) and XDK (21119). This
matches whole programs instead, in rounds, each pair recorded with the evidence that made it:

  exact   the whole function's masked words are equal and unique on both sides (branch targets and 16-bit immediates
          hidden, as find_functions.py);
  string  the function is the only one on each side that references a given C string (lis/addi or lis/lwz pairs
          resolving into .rdata), e.g. an assert or a file name;
  import  the function is the only one on each side with a given sequence of kernel/XAM import calls (length >= 2);
  callee  two matched functions call the same number of functions in the same order; their i-th callees are paired
          when sizes and opcode mix agree (cosine >= 0.80, size within 35 %), repeated until nothing new;
  caller  the same along callers: two unmatched functions whose matched callers (most of them) correspond one to one.
A pair is accepted only if neither side is already taken. For the runtime's named TCS functions that stay unmatched,
the best candidates by opcode mix among LOTR functions with the same import set are listed as "weak" (not a match).

Inputs (all local, read only): TCS's clean loader image and generated output, LOTR's image and generated output.
    python tools/match_functions.py [--csv private/match_functions.csv]
Paths: TCS_ROOT from private/paths.env; LOTR: private/image.bin, private/gen/m03.
"""
import argparse, bisect, collections, csv, math, pathlib, re, struct, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
BASE = 0x82000000


def paths_env():
    env = {}
    p = ROOT / "private/paths.env"
    for line in p.read_text().splitlines() if p.exists() else []:
        if "=" in line:
            k, v = line.split("=", 1)
            v = v.strip()
            env[k.strip()] = "C:/" + v[3:] if v.startswith("/c/") else v
    return env


class Program:
    def __init__(self, name, image, gen):
        self.name = name
        self.img = pathlib.Path(image).read_bytes()
        self.words = struct.unpack(f">{len(self.img) // 4}I", self.img[: len(self.img) // 4 * 4])
        self.text = self.section(".text")
        self.rdata = self.section(".rdata")
        # function starts: .pdata entries (with their lengths) and bl targets in code sections. Not the generated
        # mapping: TCS's raw output splits code far more finely (809,266 entries).
        self.code = [r for n, r in self.sections() if n in (".text", ".embsec_")]
        pb, pe = self.section(".pdata")
        self.plen = {}
        for i in range((pe - pb) // 8):
            begin, data = struct.unpack_from(">II", self.img, pb - BASE + 8 * i)
            if begin:
                self.plen[begin] = ((data >> 8) & 0x3FFFFF) * 4
        starts = set(self.plen)
        for lo, hi in self.code:
            for a in range(lo, hi, 4):
                w = self.word(a)
                if w >> 26 == 18 and w & 3 == 1:
                    t = (a + ((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000) & 0xFFFFFFFF
                    if any(l <= t < h for l, h in self.code):
                        starts.add(t)
        self.starts = sorted(starts)
        self.startset = starts
        # import thunk address -> name, from the generated code (bl <thunk> followed by a call to __imp__Name)
        self.imports = {}
        pat = re.compile(r"\t// bl 0x([0-9a-f]+)\n(?:\tctx\.lr = 0x[0-9A-F]+;\n)?\t__imp__(\w+)\(ctx, base\);")
        for p in pathlib.Path(gen).glob("ppc_recomp.*.cpp"):
            for a, n in pat.findall(p.read_text(errors="replace")):
                self.imports[int(a, 16)] = n
        self.analyse()

    def sections(self):
        img = self.img
        pe = struct.unpack_from("<I", img, 0x3C)[0]
        o = pe + 24 + struct.unpack_from("<H", img, pe + 20)[0]
        out = []
        for _ in range(struct.unpack_from("<H", img, pe + 6)[0]):
            vs, va = struct.unpack_from("<II", img, o + 8)
            out.append((img[o:o + 8].rstrip(b"\0").decode(), (BASE + va, BASE + va + vs)))
            o += 40
        return out

    def section(self, want):
        return next((r for n, r in self.sections() if n == want), (0, 0))

    def word(self, a):
        return self.words[(a - BASE) >> 2]

    def cstring(self, a):
        if not (self.rdata[0] <= a < self.rdata[1]):
            return None
        off = a - BASE
        end = self.img.find(b"\0", off, off + 200)
        if end < 0 or end - off < 4:
            return None
        s = self.img[off:end]
        if all(32 <= c < 127 for c in s):
            return s.decode()
        return None

    def analyse(self):
        n = len(self.starts)
        self.size, self.calls, self.imps, self.strs, self.hist, self.masked = {}, {}, {}, {}, {}, {}
        for i, f in enumerate(self.starts):
            end = f + self.plen[f] if f in self.plen else (self.starts[i + 1] if i + 1 < n else f + 4)
            end = min(end, f + 0x8000, BASE + len(self.words) * 4)
            ws = [self.word(a) for a in range(f, end, 4)]
            self.size[f] = len(ws)
            calls, imps, strs = [], [], set()
            hist = collections.Counter()
            masked = []
            hi = {}
            for k, w in enumerate(ws):
                op = w >> 26
                a = f + 4 * k
                key = op if op not in (31, 19, 63, 59, 4, 30) else (op, (w >> 1) & 0x3FF)
                hist[key] += 1
                if op == 18:
                    masked.append(w & 0xFC000003)
                    if w & 1:
                        t = (a + ((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000) & 0xFFFFFFFF if not w & 2 else w & 0x3FFFFFC
                        if t in self.imports:
                            imps.append(self.imports[t])
                        else:
                            calls.append(t)
                elif op == 16:
                    masked.append(w & 0xFFFF0003)
                elif op in (14, 15, 24, 25) or 32 <= op < 56:
                    masked.append(w & 0xFFFF0000)
                else:
                    masked.append(w)
                rt, ra, imm = (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
                simm = imm - 0x10000 if imm & 0x8000 else imm
                if op == 15 and ra == 0:                 # lis rt,imm
                    hi[rt] = (imm << 16) & 0xFFFFFFFF
                elif op in (14, 32) and ra in hi:         # addi / lwz from a lis base
                    s = self.cstring((hi[ra] + simm) & 0xFFFFFFFF)
                    if s:
                        strs.add(s)
                    if op == 14 and rt == ra:
                        hi.pop(ra, None)
                elif rt in hi and op not in (36, 37, 38, 44, 45, 52, 53, 54, 55):   # stores do not write rt
                    hi.pop(rt, None)
            self.calls[f], self.imps[f], self.strs[f], self.hist[f] = calls, tuple(imps), strs, hist
            self.masked[f] = tuple(masked)
        self.callers = collections.defaultdict(set)
        for f, cs in self.calls.items():
            for c in cs:
                self.callers[c].add(f)


def cosine(a, b):
    dot = sum(v * b.get(k, 0) for k, v in a.items())
    na = math.sqrt(sum(v * v for v in a.values()))
    nb = math.sqrt(sum(v * v for v in b.values()))
    return dot / (na * nb) if na and nb else 0.0


def similar(A, B, a, b):
    sa, sb = A.size[a], B.size[b]
    if max(sa, sb) > 1.35 * min(sa, sb) + 2:
        return 0.0
    return cosine(A.hist[a], B.hist[b])


def unique_index(prog, key):
    idx = collections.defaultdict(list)
    for f in prog.starts:
        for k in key(f):
            idx[k].append(f)
    return {k: v[0] for k, v in idx.items() if len(v) == 1}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--csv", default=str(ROOT / "private/match_functions.csv"))
    a = ap.parse_args()
    env = paths_env()
    tcs_root = pathlib.Path(env["TCS_ROOT"])
    T = Program("TCS", tcs_root / "private/sdcard/lswtcs/pristine.bin", tcs_root / "source/Convert 360/LSWTCS/output_locals_raw")
    L = Program("LOTR", ROOT / "private/image.bin", ROOT / "private/gen/m03")
    print(f"TCS: {len(T.starts)} functions, {len(T.imports)} import thunks; LOTR: {len(L.starts)} functions, {len(L.imports)} import thunks")
    match, how = {}, {}       # TCS -> LOTR
    taken = set()

    def accept(t, l, why):
        if t in match or l in taken:
            return False
        match[t] = l
        taken.add(l)
        how[t] = why
        return True

    # exact masked bodies, unique on both sides (8+ words)
    ut = unique_index(T, lambda f: [T.masked[f]] if T.size[f] >= 8 else [])
    ul = unique_index(L, lambda f: [L.masked[f]] if L.size[f] >= 8 else [])
    n = sum(accept(f, ul[k], "exact") for k, f in ut.items() if k in ul)
    print(f"exact: {n}")
    # unique strings
    ut = unique_index(T, lambda f: T.strs[f])
    ul = unique_index(L, lambda f: L.strs[f])
    n = 0
    for s, f in ut.items():
        if s in ul and similar(T, L, f, ul[s]) >= 0.5:
            n += accept(f, ul[s], "string:" + s[:40])
    print(f"string: {n}")
    # unique import sequences
    ut = unique_index(T, lambda f: [T.imps[f]] if len(T.imps[f]) >= 2 else [])
    ul = unique_index(L, lambda f: [L.imps[f]] if len(L.imps[f]) >= 2 else [])
    n = sum(accept(f, ul[k], "import:" + ",".join(k)[:40]) for k, f in ut.items() if k in ul)
    print(f"import: {n}")
    # propagate along callees and callers
    for rnd in range(1, 30):
        new = 0
        for t, l in list(match.items()):
            ct, cl = T.calls[t], L.calls[l]
            if len(ct) == len(cl):
                for x, y in zip(ct, cl):
                    if x in T.startset and y in L.startset and similar(T, L, x, y) >= 0.80:
                        new += accept(x, y, f"callee of {t:08X}")
        # callers: an unmatched TCS function whose matched callers all map to callers of one unmatched LOTR function
        for t in T.starts:
            if t in match:
                continue
            mc = [match[c] for c in T.callers.get(t, ()) if c in match]
            if len(mc) < 2:
                continue
            cand = None
            for c in mc:
                s = {y for y in L.calls[c] if y not in taken}
                cand = s if cand is None else cand & s
                if not cand:
                    break
            if cand and len(cand) == 1:
                y = next(iter(cand))
                if similar(T, L, t, y) >= 0.80:
                    new += accept(t, y, "caller")
        print(f"round {rnd}: +{new}")
        if not new:
            break
    print(f"matched {len(match)} of {len(T.starts)} TCS functions")

    # the runtime's named TCS addresses (scan this repo's copied runtime, as TCS's port_inventory.py does)
    sys.path.insert(0, str(tcs_root / "tools"))
    import port_inventory
    port_inventory.ROOT = ROOT
    port_inventory.SOURCES = [ROOT / "source/LSWTCSRuntime/source", ROOT / "source/LSWTCSRuntime/include",
                              ROOT / "source/switch/source", ROOT / "source/switch/include"]
    uses = port_inventory.scan()
    named = sorted(x for x in uses if x in T.startset)
    by_region = collections.defaultdict(lambda: [0, 0])
    rows = []
    lsets = collections.defaultdict(list)
    for f in L.starts:
        lsets[frozenset(L.imps[f])].append(f)
    for t in named:
        r = port_inventory.region(t)[0]
        by_region[r][1] += 1
        if t in match:
            by_region[r][0] += 1
            rows.append((f"{t:08X}", r, f"{match[t]:08X}", how[t], ""))
        else:
            cands = sorted(((similar(T, L, t, y), y) for y in lsets.get(frozenset(T.imps[t]), []) if y not in taken), reverse=True)[:3]
            rows.append((f"{t:08X}", r, "", "", " ".join(f"{y:08X}:{s:.2f}" for s, y in cands if s > 0.6)))
    print(f"\nruntime-named TCS functions: {len(named)} ({len(uses)} addresses in the sources, the rest are data or mid-function)")
    for r, (m, tot) in sorted(by_region.items(), key=lambda x: -x[1][1]):
        print(f"  {r:24} {m:4} of {tot:4} matched")
    print(f"  {'total':24} {sum(v[0] for v in by_region.values()):4} of {len(named):4}")
    with open(a.csv, "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["tcs", "region", "lotr", "evidence", "weak candidates (lotr:cosine)"])
        w.writerows(rows)
    print(f"-> {a.csv}")


if __name__ == "__main__":
    main()
