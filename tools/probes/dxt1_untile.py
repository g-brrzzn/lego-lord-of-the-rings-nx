"""Decode a raw guest-memory dump of a tiled Xbox 360 DXT1 texture (1024x1024, level 0) to a PNG, for the three endian settings.
Usage: python -I dxt1_untile.py dump.bin out.png [8in16|8in32|none]
Tiling = Xenia texture_address.h Tiled2D (kMacroTile 32x32 blocks). Written for the LOTR legal-screen texture (run 93)."""
import struct
import sys
import zlib

src, out, endian = sys.argv[1], sys.argv[2], sys.argv[3]
d = open(src, 'rb').read()
W = H = 1024
bw = bh = 256


def tiled_combine(o, bank, pipe, y):
    return ((y << 4) | (pipe << 6) | (bank << 11)) | (o & 15) | (((o >> 4) & 1) << 5) | (((o >> 5) & 7) << 8) | ((o >> 8) << 12)


def tiled2d(x, y, pitch):
    outer = ((y >> 5) * (pitch >> 5) + (x >> 5)) << 6
    inner = (((y >> 1) & 7) << 3) | (x & 7)
    o = (outer | inner) << 3
    return tiled_combine(o, (y >> 4) & 1, ((x >> 3) & 3) ^ (((y >> 3) & 1) << 1), y & 1)


def swap(b):
    if endian == '8in16':
        return bytes(v for i in range(0, 8, 2) for v in (b[i + 1], b[i]))
    if endian == '8in32':
        return bytes(v for i in range(0, 8, 4) for v in (b[i + 3], b[i + 2], b[i + 1], b[i]))
    return b


def c565(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


buf = [[(0, 0, 0)] * W for _ in range(H)]
for by in range(bh):
    for bx in range(bw):
        o = tiled2d(bx, by, bw)
        if o + 8 > len(d):
            continue
        c0, c1, idx = struct.unpack('<HHI', swap(d[o:o + 8]))
        a, b = c565(c0), c565(c1)
        if c0 > c1:
            pal = [a, b, tuple((2 * a[i] + b[i]) // 3 for i in range(3)), tuple((a[i] + 2 * b[i]) // 3 for i in range(3))]
        else:
            pal = [a, b, tuple((a[i] + b[i]) // 2 for i in range(3)), (0, 0, 0)]
        for j in range(16):
            buf[by * 4 + j // 4][bx * 4 + j % 4] = pal[(idx >> (2 * j)) & 3]


def chunk(t, dd):
    c = struct.pack('>I', len(dd)) + t + dd
    return c + struct.pack('>I', zlib.crc32(t + dd) & 0xffffffff)


raw = b''.join(b'\x00' + bytes(v for p in r for v in p) for r in buf)
open(out, 'wb').write(bytes([137]) + b'PNG\r\n' + bytes([26, 10]) + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) +
                      chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
