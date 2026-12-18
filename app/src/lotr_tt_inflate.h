// LOTR: copied from the earlier Switch build (lotr360-nx main, source/LSWTCSRuntime/source/tt_inflate.h, build 260), unchanged
// apart from this line. Used by lotr_native_inflate.cpp.
// Adapted from stb_image.h v2.19's zlib decoder ("public domain zlib decode v0.2", Sean Barrett), as shipped in devkitPro's
// examples/switch/graphics/opengl/textured_cube/source/stb_image.h; stb is public domain (unlicense) or MIT, at the user's choice.
// 8 December 2026, build 260.
//
// The DEFLATE variant of LOTR's loaders (sub_8244B640, see inflate_offturn.cpp): raw DEFLATE (no zlib header) with block types 0
// and 2 swapped: 0 = dynamic Huffman codes, 1 = fixed codes, 2 = stored (sub_8244B640 calls sub_8244AF38 + sub_8244AAE0 for 0,
// builds the fixed tables for 1, and calls the stored-block copy sub_8244B4A0 for 2). Standard zlib therefore rejects the data
// (run 468: zlib -3 on every call). Changes from stb: the type mapping; a fixed output buffer (no realloc); back-references may
// reach back to out_start (the output already written before this call); the input end is reported. Reads past the input give
// zeros, as in stb and in the guest's own reader.
// Build 260b (after run 469 matched the guest on every call): a 64-bit bit buffer refilled 8 bytes at a time, and matches copied
// with memcpy / memset when they do not overlap or repeat one byte. The input position then runs further ahead than the guest's
// (up to 7 bytes): neither caller reads it (sub_8244B868 returns output current - start; sub_82478C90 ignores the result).
#pragma once
#include <cstdint>
#include <cstring>

namespace tt_inflate {

constexpr int kFastBits = 9;
constexpr int kFastMask = (1 << kFastBits) - 1;

struct Huffman {
    uint16_t fast[1 << kFastBits];
    uint16_t firstcode[16];
    int maxcode[17];
    uint16_t firstsymbol[16];
    uint8_t size[288];
    uint16_t value[288];
};

inline int bitreverse16(int n) {
    n = ((n & 0xAAAA) >> 1) | ((n & 0x5555) << 1);
    n = ((n & 0xCCCC) >> 2) | ((n & 0x3333) << 2);
    n = ((n & 0xF0F0) >> 4) | ((n & 0x0F0F) << 4);
    n = ((n & 0xFF00) >> 8) | ((n & 0x00FF) << 8);
    return n;
}
inline int bit_reverse(int v, int bits) { return bitreverse16(v) >> (16 - bits); }

inline bool build_huffman(Huffman* z, const uint8_t* sizelist, int num) {
    int i, k = 0;
    int code, next_code[16], sizes[17];
    memset(sizes, 0, sizeof(sizes));
    memset(z->fast, 0, sizeof(z->fast));
    for (i = 0; i < num; ++i) ++sizes[sizelist[i]];
    sizes[0] = 0;
    for (i = 1; i < 16; ++i)
        if (sizes[i] > (1 << i)) return false;
    code = 0;
    for (i = 1; i < 16; ++i) {
        next_code[i] = code;
        z->firstcode[i] = uint16_t(code);
        z->firstsymbol[i] = uint16_t(k);
        code = code + sizes[i];
        if (sizes[i] && code - 1 >= (1 << i)) return false;
        z->maxcode[i] = code << (16 - i);
        code <<= 1;
        k += sizes[i];
    }
    z->maxcode[16] = 0x10000;
    for (i = 0; i < num; ++i) {
        const int s = sizelist[i];
        if (s) {
            const int c = next_code[s] - z->firstcode[s] + z->firstsymbol[s];
            const uint16_t fastv = uint16_t((s << 9) | i);
            z->size[c] = uint8_t(s);
            z->value[c] = uint16_t(i);
            if (s <= kFastBits) {
                int j = bit_reverse(next_code[s], s);
                while (j < (1 << kFastBits)) {
                    z->fast[j] = fastv;
                    j += (1 << s);
                }
            }
            ++next_code[s];
        }
    }
    return true;
}

struct State {
    const uint8_t *in, *in_end;
    int num_bits;
    int pad;   // zero bytes put in the bit buffer past the input's end (not taken from in)
    uint64_t code_buffer;
    uint8_t *out, *out_start, *out_end;
    Huffman z_length, z_distance;
};

inline uint8_t get8(State* z) { return z->in >= z->in_end ? 0 : *z->in++; }
inline void fill_bits(State* z) {
    if (z->in_end - z->in >= 8) {   // little-endian host: the next 8 input bytes, as many whole ones as fit
        uint64_t v;
        memcpy(&v, z->in, 8);
        const int take = (63 - z->num_bits) >> 3;
        v &= (uint64_t(1) << (8 * take)) - 1;
        z->code_buffer |= v << z->num_bits;
        z->in += take;
        z->num_bits += 8 * take;
        return;
    }
    do {
        if (z->in >= z->in_end) ++z->pad;
        z->code_buffer |= uint64_t(get8(z)) << z->num_bits;
        z->num_bits += 8;
    } while (z->num_bits <= 56);
}
inline uint32_t receive(State* z, int n) {
    if (z->num_bits < n) fill_bits(z);
    const uint32_t k = uint32_t(z->code_buffer & ((uint64_t(1) << n) - 1));
    z->code_buffer >>= n;
    z->num_bits -= n;
    return k;
}
inline int decode_slowpath(State* a, const Huffman* z) {
    int b, s;
    const int k = bit_reverse(int(a->code_buffer & 0xFFFF), 16);
    for (s = kFastBits + 1;; ++s)
        if (k < z->maxcode[s]) break;
    if (s == 16) return -1;
    b = (k >> (16 - s)) - z->firstcode[s] + z->firstsymbol[s];
    a->code_buffer >>= s;
    a->num_bits -= s;
    return z->value[b];
}
inline int decode(State* a, const Huffman* z) {
    if (a->num_bits < 16) fill_bits(a);
    const int b = z->fast[a->code_buffer & kFastMask];
    if (b) {
        const int s = b >> 9;
        a->code_buffer >>= s;
        a->num_bits -= s;
        return b & 511;
    }
    return decode_slowpath(a, z);
}

constexpr int kLengthBase[31] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0, 0};
constexpr int kLengthExtra[31] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0, 0, 0};
constexpr int kDistBase[32] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                               4097, 6145, 8193, 12289, 16385, 24577, 0, 0};
constexpr int kDistExtra[32] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 0, 0};

inline bool huffman_block(State* a) {
    uint8_t* zout = a->out;
    for (;;) {
        int z = decode(a, &a->z_length);
        if (z < 256) {
            if (z < 0 || zout >= a->out_end) return false;
            *zout++ = uint8_t(z);
        } else {
            if (z == 256) {
                a->out = zout;
                return true;
            }
            z -= 257;
            if (z >= 29) return false;
            int len = kLengthBase[z];
            if (kLengthExtra[z]) len += int(receive(a, kLengthExtra[z]));
            z = decode(a, &a->z_distance);
            if (z < 0 || z >= 30) return false;
            int dist = kDistBase[z];
            if (kDistExtra[z]) dist += int(receive(a, kDistExtra[z]));
            if (zout - a->out_start < dist) return false;
            if (zout + len > a->out_end) return false;
            const uint8_t* p = zout - dist;
            if (dist >= len) {   // no overlap
                memcpy(zout, p, size_t(len));
                zout += len;
            } else if (dist == 1) {
                memset(zout, *p, size_t(len));
                zout += len;
            } else {
                while (len--) *zout++ = *p++;
            }
        }
    }
}

inline bool compute_huffman_codes(State* a) {
    static const uint8_t length_dezigzag[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Huffman z_codelength;
    uint8_t lencodes[286 + 32 + 137];
    uint8_t codelength_sizes[19];
    const int hlit = int(receive(a, 5)) + 257;
    const int hdist = int(receive(a, 5)) + 1;
    const int hclen = int(receive(a, 4)) + 4;
    const int ntot = hlit + hdist;
    memset(codelength_sizes, 0, sizeof(codelength_sizes));
    for (int i = 0; i < hclen; ++i) codelength_sizes[length_dezigzag[i]] = uint8_t(receive(a, 3));
    if (!build_huffman(&z_codelength, codelength_sizes, 19)) return false;
    int n = 0;
    while (n < ntot) {
        int c = decode(a, &z_codelength);
        if (c < 0 || c >= 19) return false;
        if (c < 16) {
            lencodes[n++] = uint8_t(c);
        } else {
            uint8_t fill = 0;
            if (c == 16) {
                c = int(receive(a, 2)) + 3;
                if (n == 0) return false;
                fill = lencodes[n - 1];
            } else if (c == 17) {
                c = int(receive(a, 3)) + 3;
            } else {
                c = int(receive(a, 7)) + 11;
            }
            if (ntot - n < c) return false;
            memset(lencodes + n, fill, size_t(c));
            n += c;
        }
    }
    if (n != ntot) return false;
    return build_huffman(&a->z_length, lencodes, hlit) && build_huffman(&a->z_distance, lencodes + hlit, hdist);
}

inline bool stored_block(State* a) {
    uint8_t header[4];
    if (a->num_bits & 7) receive(a, a->num_bits & 7);
    // Build 260b: the 64-bit buffer may hold up to 7 whole bytes; give back those taken from the input (the newest ones past the
    // end were zeros, not taken), then read the header from the input.
    const int whole = a->num_bits >> 3;
    const int taken = whole > a->pad ? whole - a->pad : 0;
    a->in -= taken;
    a->pad = 0;
    a->num_bits = 0;
    a->code_buffer = 0;
    for (int k = 0; k < 4; ++k) header[k] = get8(a);
    const int len = header[1] * 256 + header[0];
    const int nlen = header[3] * 256 + header[2];
    if (nlen != (len ^ 0xffff)) return false;
    if (a->in + len > a->in_end) return false;
    if (a->out + len > a->out_end) return false;
    memcpy(a->out, a->in, size_t(len));
    a->in += len;
    a->out += len;
    return true;
}

inline const uint8_t* fixed_length() {
    static uint8_t t[288];
    static const bool made = [] {
        int i = 0;
        for (; i <= 143; ++i) t[i] = 8;
        for (; i <= 255; ++i) t[i] = 9;
        for (; i <= 279; ++i) t[i] = 7;
        for (; i <= 287; ++i) t[i] = 8;
        return true;
    }();
    (void)made;
    return t;
}

// Decodes [in, in_end) into [out, out_end); out_start <= out is where back-references may reach. Returns true at the end of the
// final block; *out_now and *in_now are where output and input stand (on false: where it stopped).
inline bool decode_tt(const uint8_t* in, const uint8_t* in_end, uint8_t* out_start, uint8_t* out, uint8_t* out_end, uint8_t** out_now,
                      const uint8_t** in_now) {
    static const uint8_t fixed_dist[32] = {5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5};
    State a;
    a.in = in;
    a.in_end = in_end;
    a.num_bits = 0;
    a.pad = 0;
    a.code_buffer = 0;
    a.out = out;
    a.out_start = out_start;
    a.out_end = out_end;
    bool ok = true;
    int final;
    do {
        final = int(receive(&a, 1));
        int type = int(receive(&a, 2));
#ifdef TT_TEST_STANDARD_TYPES   // host test only: standard DEFLATE (zlib's) mapped onto the TT numbering
        if (type != 1 && type != 3) type = 2 - type;
#endif
        if (type == 2) {   // TT: stored
            ok = stored_block(&a);
        } else if (type == 3) {
            ok = false;
        } else {
            if (type == 1)
                ok = build_huffman(&a.z_length, fixed_length(), 288) && build_huffman(&a.z_distance, fixed_dist, 32);
            else   // TT: 0 = dynamic codes
                ok = compute_huffman_codes(&a);
            ok = ok && huffman_block(&a);
        }
    } while (ok && !final);
    *out_now = a.out;
    *in_now = a.in;
    return ok;
}

}  // namespace tt_inflate
