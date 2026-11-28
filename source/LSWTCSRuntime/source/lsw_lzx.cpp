// LOTR (27 November 2026): see lsw_lzx.h.
#include "lsw_lzx.h"

#include <cstring>

namespace lsw_lzx {
namespace {

constexpr unsigned kFrame = 32768;
constexpr unsigned kChars = 256;
constexpr unsigned kMaxSlots = 50;                    // window 2^21
constexpr unsigned kMainMax = kChars + kMaxSlots * 8;
constexpr unsigned kLengthSyms = 249;
constexpr unsigned kPreSyms = 20;
constexpr unsigned kAlignedSyms = 8;
constexpr unsigned kMaxBits = 16;
constexpr unsigned kFastBits = 10;

// Bits are read from 16-bit little-endian words, most significant bit first.
struct BitReader {
    const uint8_t* in;
    size_t size;
    size_t pos = 0;        // next byte to load
    uint32_t buf = 0;      // pending bits, left-aligned
    unsigned count = 0;    // number of pending bits
    bool overrun = false;

    void fill(unsigned n) {
        while (count < n) {
            uint32_t w = 0;
            if (pos + 1 < size) w = in[pos] | (uint32_t(in[pos + 1]) << 8);
            else if (pos < size) w = in[pos];
            else if (pos >= size + 4) overrun = true;   // zeros past the end are fine for the last 2 words' lookahead
            pos += 2;
            buf |= w << (16 - count);
            count += 16;
        }
    }
    uint32_t peek(unsigned n) { fill(n); return n ? buf >> (32 - n) : 0; }
    void drop(unsigned n) { buf <<= n; count -= n; }
    uint32_t read(unsigned n) { uint32_t v = peek(n); drop(n); return v; }
    // Drops what is left of the current 16-bit word (nothing when on a word boundary).
    void align() { drop(count & 15); }
};

// Canonical Huffman code: a table for codes up to kFastBits, then a walk by code length for longer ones.
struct Huffman {
    uint16_t fast[1 << kFastBits];      // symbol << 5 | length, 0 = not in the table
    uint16_t counts[kMaxBits + 1];
    uint16_t sorted[kMainMax];
    unsigned syms = 0;
    bool empty = true;

    bool build(const uint8_t* lens, unsigned n) {
        syms = n;
        std::memset(counts, 0, sizeof counts);
        for (unsigned i = 0; i < n; ++i) counts[lens[i]]++;
        counts[0] = 0;
        empty = true;
        int left = 1;
        for (unsigned l = 1; l <= kMaxBits; ++l) {
            left = (left << 1) - counts[l];
            if (left < 0) return false;           // over-subscribed
            if (counts[l]) empty = false;
        }
        uint16_t offs[kMaxBits + 2];
        offs[1] = 0;
        for (unsigned l = 1; l <= kMaxBits; ++l) offs[l + 1] = offs[l] + counts[l];
        for (unsigned i = 0; i < n; ++i)
            if (lens[i]) sorted[offs[lens[i]]++] = uint16_t(i);
        std::memset(fast, 0, sizeof fast);
        unsigned code = 0, k = 0;
        for (unsigned l = 1; l <= kMaxBits; ++l) {
            for (unsigned c = 0; c < counts[l]; ++c, ++code, ++k) {
                if (l <= kFastBits) {
                    const unsigned first = code << (kFastBits - l), span = 1u << (kFastBits - l);
                    for (unsigned j = 0; j < span; ++j) fast[first + j] = uint16_t(sorted[k] << 5 | l);
                }
            }
            code <<= 1;
        }
        return true;
    }

    // Returns the symbol, or -1 for a code not in the tree.
    int decode(BitReader& br) const {
        if (empty) return -1;
        const uint32_t bits = br.peek(kMaxBits);
        const uint16_t e = fast[bits >> (kMaxBits - kFastBits)];
        if (e) { br.drop(e & 31); return e >> 5; }
        unsigned code = 0, first = 0, index = 0;
        for (unsigned l = 1; l <= kMaxBits; ++l) {
            code |= (bits >> (kMaxBits - l)) & 1;
            const unsigned c = counts[l];
            if (code - first < c) { br.drop(l); return sorted[index + (code - first)]; }
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }
};

struct State {
    uint8_t main_lens[kMainMax] = {};
    uint8_t length_lens[kLengthSyms] = {};
    Huffman main, length, aligned, pre;
};

// Reads lens[first, last) as deltas through a pretree (20 lengths of 4 bits).
const char* read_lengths(BitReader& br, Huffman& pre, uint8_t* lens, unsigned first, unsigned last, unsigned capacity) {
    uint8_t pl[kPreSyms];
    for (unsigned i = 0; i < kPreSyms; ++i) pl[i] = uint8_t(br.read(4));
    if (!pre.build(pl, kPreSyms)) return "bad pretree";
    for (unsigned x = first; x < last;) {
        int z = pre.decode(br);
        if (z < 0) return "bad pretree code";
        unsigned run = 0, value = 0;
        if (z == 17) { run = br.read(4) + 4; value = 0; }
        else if (z == 18) { run = br.read(5) + 20; value = 0; }
        else if (z == 19) {
            run = br.read(1) + 4;
            const int y = pre.decode(br);
            if (y < 0 || y > 16) return "bad pretree code";
            value = (lens[x] + 17 - y) % 17;
        } else { lens[x] = uint8_t((lens[x] + 17 - z) % 17); ++x; continue; }
        if (x + run > capacity) return "length run past the tree";
        while (run--) lens[x++] = uint8_t(value);
    }
    return nullptr;
}

}  // namespace

const char* decompress(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, uint32_t window_size) {
    unsigned window_bits = 0;
    while (window_bits < 32 && (1u << window_bits) != window_size) ++window_bits;
    if (window_bits < 15 || window_bits > 21) return "LZX window size not a power of two in 2^15..2^21";
    const unsigned slots = window_bits == 21 ? 50 : window_bits == 20 ? 42 : window_bits * 2;
    const unsigned main_syms = kChars + slots * 8;
    unsigned extra[kMaxSlots];
    uint32_t base[kMaxSlots];
    for (unsigned i = 0, b = 0; i < kMaxSlots; ++i) {
        extra[i] = i < 4 ? 0 : i < 36 ? (i - 2) / 2 : 17;
        base[i] = b;
        b += 1u << extra[i];
    }

    static State st;                        // ~10 KB of trees; one decompression at a time
    std::memset(st.main_lens, 0, sizeof st.main_lens);
    std::memset(st.length_lens, 0, sizeof st.length_lens);
    BitReader br{in, in_size};
    if (br.read(1)) return "LZX stream asks for Intel E8 translation (not used by XEX; not supported)";
    uint32_t r0 = 1, r1 = 1, r2 = 1;
    unsigned type = 0;
    size_t block_left = 0, pos = 0;
    bool odd_pad = false;

    while (pos < out_size) {
        const size_t frame_end = pos + kFrame < out_size ? pos + kFrame : out_size;
        while (pos < frame_end) {
            if (block_left == 0) {
                if (type == 3) {                               // after an uncompressed block: pad byte, back to bits
                    if (odd_pad) br.pos++;
                    br.buf = 0; br.count = 0;
                }
                type = br.read(3);
                block_left = br.read(16) << 8;
                block_left |= br.read(8);
                if (block_left == 0) return "empty LZX block";
                if (type == 2) {
                    uint8_t al[kAlignedSyms];
                    for (unsigned i = 0; i < kAlignedSyms; ++i) al[i] = uint8_t(br.read(3));
                    if (!st.aligned.build(al, kAlignedSyms)) return "bad aligned tree";
                }
                if (type == 1 || type == 2) {
                    const char* e = read_lengths(br, st.pre, st.main_lens, 0, kChars, main_syms);
                    if (!e) e = read_lengths(br, st.pre, st.main_lens, kChars, main_syms, main_syms);
                    if (e) return e;
                    if (!st.main.build(st.main_lens, main_syms)) return "bad main tree";
                    if ((e = read_lengths(br, st.pre, st.length_lens, 0, kLengthSyms, kLengthSyms))) return e;
                    if (!st.length.build(st.length_lens, kLengthSyms)) return "bad length tree";
                } else if (type == 3) {
                    // 1-16 bits of padding to the next 16-bit word, then R0-R2, then the raw bytes
                    if (br.count & 15) br.drop(br.count & 15);
                    else { br.fill(16); br.drop(16); }
                    br.pos -= br.count / 8;
                    br.buf = 0; br.count = 0;
                    if (br.pos + 12 > in_size) return "LZX input ends in an uncompressed block header";
                    auto le32 = [&](size_t p) { return uint32_t(in[p]) | uint32_t(in[p + 1]) << 8 | uint32_t(in[p + 2]) << 16 | uint32_t(in[p + 3]) << 24; };
                    r0 = le32(br.pos); r1 = le32(br.pos + 4); r2 = le32(br.pos + 8);
                    br.pos += 12;
                    odd_pad = block_left & 1;
                } else {
                    return "bad LZX block type";
                }
            }
            const size_t run_end = pos + (block_left < frame_end - pos ? block_left : frame_end - pos);
            const size_t run = run_end - pos;
            if (type == 3) {
                if (br.pos + run > in_size) return "LZX input ends in an uncompressed block";
                std::memcpy(out + pos, in + br.pos, run);
                br.pos += run;
                pos = run_end;
            } else {
                while (pos < run_end) {
                    int sym = st.main.decode(br);
                    if (sym < 0) return "bad main code";
                    if (sym < int(kChars)) { out[pos++] = uint8_t(sym); continue; }
                    sym -= kChars;
                    unsigned len = sym & 7;
                    if (len == 7) {
                        const int l = st.length.decode(br);
                        if (l < 0) return "bad length code";
                        len += l;
                    }
                    len += 2;
                    const unsigned slot = unsigned(sym) >> 3;
                    uint32_t offset;
                    if (slot == 0) offset = r0;
                    else if (slot == 1) { offset = r1; r1 = r0; r0 = offset; }
                    else if (slot == 2) { offset = r2; r2 = r0; r0 = offset; }
                    else {
                        const unsigned e = extra[slot];
                        offset = base[slot] - 2;
                        if (type == 2 && e >= 3) {
                            if (e > 3) offset += br.read(e - 3) << 3;
                            const int a = st.aligned.decode(br);
                            if (a < 0) return "bad aligned code";
                            offset += a;
                        } else if (e > 0) {
                            offset += br.read(e);
                        } else {
                            offset = 1;
                        }
                        r2 = r1; r1 = r0; r0 = offset;
                    }
                    if (offset == 0 || offset > pos) return "LZX match before the start of the output";
                    if (len > run_end - pos) return "LZX match past the end of its block or frame";
                    uint8_t* d = out + pos;
                    const uint8_t* s = d - offset;
                    for (unsigned i = 0; i < len; ++i) d[i] = s[i];   // may overlap forwards
                    pos += len;
                }
            }
            block_left -= run;
        }
        if (type != 3) br.align();                         // frames end on a 16-bit word boundary
        if (br.overrun) return "LZX input ended early";
    }
    return nullptr;
}

}  // namespace lsw_lzx
