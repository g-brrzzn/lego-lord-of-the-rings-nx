#!/usr/bin/env python3
"""LEGO The Lord of the Rings: the game's archives (GAME*.DAT) read without the game, and every shader container in them
(the method of tools/katamari_files.py: the shaders from the files, not from playing every level).

Archive (TT Games' DAT, info version -5; little endian):
  - bytes 0-7: the info block's offset and size;
  - info: version (-5), file count, then 16 bytes a file: offset >> 8, stored size, size, a word whose low byte is the
    packing (0 stored, 3 DFLT chunks); then the name tree: a count, 12-byte nodes (int16 next, int16 parent, uint32 name
    offset; a node with next <= 0 is file -next), the names' size and bytes, then the files' name hashes;
  - DFLT chunks: 'DFLT', stored size, size (32 KB but the last), then a raw DEFLATE stream whose block types 0 and 2 are
    swapped (0 = dynamic codes, 2 = stored; the game's sub_8244B640). A file's chunks share one window: a chunk's copies
    may reach into the chunks before it; a chunk whose stored size is its size is kept as it is. Decoded by out/tt_inflate.dll (tools/tt_inflate_dll.cpp, the old port's
    tools/tt_inflate.h), else in Python (zlib for a first chunk of one block, tt_inflate_slow for the rest).

  python tools/lotr_files.py --game <game folder> [--list] [--shaders out/lotr_file_shaders] [--known out/renut_shader_dump]
      [--check out/logs/shader_capture] [--only .360_shaders]

Game data: the containers and lists stay on this PC (out/, never committed or distributed).
"""
import argparse
import glob
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from renut_shader_dump import find_shader_headers  # noqa: E402


def read_info(f):
    f.seek(0)
    off, size = struct.unpack('<II', f.read(8))
    f.seek(off)
    info = f.read(size)
    ver, count = struct.unpack_from('<iI', info, 0)
    if ver != -5:
        raise ValueError(f'info version {ver}, not -5')
    files = [struct.unpack_from('<4I', info, 8 + 16 * i) for i in range(count)]
    o = 8 + 16 * count
    nodes_n = struct.unpack_from('<I', info, o)[0]
    o += 4
    nodes = [struct.unpack_from('<hhI', info, o + 12 * i) for i in range(nodes_n)]
    o += 12 * nodes_n
    names_size = struct.unpack_from('<I', info, o)[0]
    blob = info[o + 4:o + 4 + names_size]
    names = {}
    for nxt, _parent, name_off in nodes:
        if nxt <= 0:
            e = blob.find(b'\0', name_off)
            names[-nxt] = blob[name_off:e].decode('latin1')
    return files, names


_LEN_BASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258]
_LEN_EXTRA = [0] * 8 + [1] * 4 + [2] * 4 + [3] * 4 + [4] * 4 + [5] * 4 + [0]
_DIST_BASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
              4097, 6145, 8193, 12289, 16385, 24577]
_DIST_EXTRA = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13]


def _huffman(lengths):
    """{(length, code): symbol}, codes read bit by bit from the most significant."""
    counts = [0] * 16
    for n in lengths:
        counts[n] += 1
    counts[0] = 0
    code, nxt = 0, [0] * 16
    for b in range(1, 16):
        code = (code + counts[b - 1]) << 1
        nxt[b] = code
    table = {}
    for sym, n in enumerate(lengths):
        if n:
            table[(n, nxt[n])] = sym
            nxt[n] += 1
    return table


def tt_inflate_slow(data, size, window=b''):
    """The game's DEFLATE (block types 0 and 2 swapped) in full, for a chunk of more than one block."""
    pos, bitbuf, bitcnt = 0, 0, 0
    out = bytearray(window)
    size += len(window)

    def bits(n):
        nonlocal pos, bitbuf, bitcnt
        while bitcnt < n:
            bitbuf |= (data[pos] if pos < len(data) else 0) << bitcnt
            pos += 1
            bitcnt += 8
        v = bitbuf & ((1 << n) - 1)
        bitbuf >>= n
        bitcnt -= n
        return v

    def decode(table):
        code = length = 0
        while True:
            code = (code << 1) | bits(1)
            length += 1
            s = table.get((length, code))
            if s is not None:
                return s
            if length > 15:
                raise ValueError('bad Huffman code')

    fixed_lit = _huffman([8] * 144 + [9] * 112 + [7] * 24 + [8] * 8)
    fixed_dist = _huffman([5] * 30)
    while len(out) < size:
        final = bits(1)
        btype = {0: 2, 2: 0}.get(bits(2), 1)  # back to zlib's numbering
        if btype == 0:
            bitbuf, bitcnt = 0, 0
            n = data[pos] | data[pos + 1] << 8
            out += data[pos + 4:pos + 4 + n]
            pos += 4 + n
        else:
            if btype == 1:
                lit, dist = fixed_lit, fixed_dist
            elif btype == 2:
                hlit, hdist, hclen = bits(5) + 257, bits(5) + 1, bits(4) + 4
                order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]
                cl = [0] * 19
                for k in range(hclen):
                    cl[order[k]] = bits(3)
                clt = _huffman(cl)
                lens = []
                while len(lens) < hlit + hdist:
                    s = decode(clt)
                    if s < 16:
                        lens.append(s)
                    elif s == 16:
                        lens += [lens[-1]] * (3 + bits(2))
                    elif s == 17:
                        lens += [0] * (3 + bits(3))
                    else:
                        lens += [0] * (11 + bits(7))
                lit, dist = _huffman(lens[:hlit]), _huffman(lens[hlit:])
            else:
                raise ValueError('block type 3')
            while True:
                s = decode(lit)
                if s < 256:
                    out.append(s)
                elif s == 256:
                    break
                else:
                    s -= 257
                    n = _LEN_BASE[s] + bits(_LEN_EXTRA[s])
                    d = decode(dist)
                    back = _DIST_BASE[d] + bits(_DIST_EXTRA[d])
                    for _ in range(n):
                        out.append(out[-back])
        if final:
            break
    if len(out) != size:
        raise ValueError(f'chunk gave {len(out) - len(window)} of {size - len(window)} bytes')
    return bytes(out[len(window):])


_DLL = []


def _native():
    """out/tt_inflate.dll (tools/tt_inflate_dll.cpp, built here with LLVM's clang++ when it is not there): the old port's
    native decoder, 100 times faster than tt_inflate_slow; None without it."""
    if _DLL:
        return _DLL[0]
    import ctypes
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    dll = os.path.join(root, 'out', 'tt_inflate.dll')
    if not os.path.isfile(dll):
        clang = 'C:/Program Files/LLVM/bin/clang++.exe'
        if os.path.isfile(clang):
            import subprocess
            subprocess.run([clang, '-O2', '-shared', '-std=c++17', '-o', dll,
                            os.path.join(root, 'tools', 'tt_inflate_dll.cpp')], capture_output=True)
    lib = None
    if os.path.isfile(dll):
        lib = ctypes.CDLL(dll)
        lib.tt_inflate_buffer.restype = ctypes.c_longlong
        lib.tt_inflate_buffer.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                                          ctypes.c_size_t]
    _DLL.append(lib)
    return lib


def tt_inflate_chunk(data, size, window=b''):
    """One chunk; window = the file's output before it, which its copies may reach into (a file's chunks share one
    window)."""
    lib = _native()
    if lib is not None:
        import ctypes
        buf = ctypes.create_string_buffer(bytes(window), len(window) + size)
        n = lib.tt_inflate_buffer(bytes(data), len(data), buf, len(window), size)
        if n != size:
            raise ValueError(f'chunk gave {n} of {size} bytes')
        return buf.raw[len(window):]
    if not window:
        b = bytearray(data)
        t = (b[0] >> 1) & 3
        b[0] = (b[0] & ~6) | ({0: 2, 2: 0}.get(t, t) << 1)
        try:
            out = zlib.decompressobj(-15).decompress(bytes(b), size)
            if len(out) == size:
                return out
        except zlib.error:
            pass
    return tt_inflate_slow(data, size, window)


def read_file(f, entry):
    off8, stored, size, word = entry
    f.seek(off8 << 8)
    raw = f.read(stored)
    if (word & 0xFF) == 0:
        return raw[:size]
    out, o = [], 0
    while o < len(raw) and sum(map(len, out)) < size:
        if raw[o:o + 4] != b'DFLT':
            raise ValueError(f'no DFLT at {o}')
        zs, s = struct.unpack_from('<II', raw, o + 4)
        chunk = raw[o + 12:o + 12 + zs]
        out.append(chunk if zs == s else tt_inflate_chunk(chunk, s, b''.join(out)[-32768:]))  # zs == s: stored as is
        o += 12 + zs
    data = b''.join(out)
    if len(data) != size:
        raise ValueError(f'{len(data)} of {size} bytes')
    return data


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', required=True)
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--only', nargs='*', default=[], help='name endings to read (default: every file)')
    ap.add_argument('--shaders')
    ap.add_argument('--known')
    ap.add_argument('--check', help='a capture folder whose shaders should all be found')
    a = ap.parse_args()
    import xxhash
    if a.shaders:
        os.makedirs(a.shaders, exist_ok=True)
    found = {}
    dats = {os.path.normcase(p): p for p in glob.glob(os.path.join(a.game, '*.DAT')) + glob.glob(os.path.join(a.game, '*.dat'))}
    for dat in sorted(dats.values()):  # Windows: both patterns give every archive
        with open(dat, 'rb') as f:
            try:
                files, names = read_info(f)
            except Exception as e:  # noqa: BLE001
                print(f'{os.path.basename(dat)}: {e}')
                continue
            read = bad = 0
            for i, entry in enumerate(files):
                name = names.get(i, f'#{i}')
                if a.list:
                    print(f'{os.path.basename(dat)}\t{i}\t{entry[2]}\t{entry[3] & 0xFF}\t{name}')
                if a.only and not name.lower().endswith(tuple(a.only)):
                    continue
                if not a.shaders and not a.check:
                    continue
                try:
                    data = read_file(f, entry)
                except Exception as e:  # noqa: BLE001
                    bad += 1
                    if bad <= 3:
                        print(f'  {os.path.basename(dat)}[{i}] {name}: {e}')
                    continue
                read += 1
                for h in find_shader_headers(data, aligned=False):
                    virt, phys = struct.unpack_from('>II', data, h + 4)
                    # The .360_shaders files put the microcode's size (a 4-byte word) between the header and the
                    # microcode; D3DDevice_Create*Shader receives the two parts joined without it.
                    skip = 4 if data[h + virt:h + virt + 4] == struct.pack('>I', phys) else 0
                    blob = data[h:h + virt] + data[h + virt + skip:h + virt + skip + phys]
                    if len(blob) != virt + phys:
                        continue
                    kind = 'vs' if struct.unpack_from('>I', data, h)[0] & 1 else 'ps'
                    n = f'{kind}_{xxhash.xxh3_64_hexdigest(blob)}'
                    if n not in found:
                        found[n] = name
                        if a.shaders:
                            open(os.path.join(a.shaders, n + '.bin'), 'wb').write(blob)
            print(f'{os.path.basename(dat)}: {len(files)} files, {read} read, {bad} failed; containers so far {len(found)}',
                  flush=True)
    if found:
        vs = sum(n.startswith('vs') for n in found)
        print(f'{len(found)} distinct containers ({vs} vertex, {len(found) - vs} pixel)')
    if a.known and found:
        known = {os.path.splitext(n)[0] for n in os.listdir(a.known)}
        print(f'already in {a.known}: {len(known & set(found))}; new: {len(set(found) - known)}')
    if a.check and found:
        want = {os.path.splitext(n)[0] for n in os.listdir(a.check)}
        miss = sorted(want - set(found))
        print(f'{a.check}: {len(want)} captured, {len(want) - len(miss)} found in the archives, {len(miss)} not')
        for n in miss[:10]:
            print('  not found:', n)


if __name__ == '__main__':
    main()
