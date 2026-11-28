// LOTR (27 November 2026): LZX decompression for XEX images with "normal" compression (type 2).
// Written for this port from the LZX format as Microsoft documents it ([MS-PATCH] LZX DELTA, with the CAB/XEX block
// header: 3-bit type, 24-bit size); no third-party code. tests/lzx_check.cpp checks it byte for byte against the image
// XenonRecomp's loader (libmspack) produces.
//
// Form used by XEX2: one stream, no reset interval, 32 KB frames (the bit stream is re-aligned to 16 bits after each
// frame), no Intel E8 translation (a stream that asks for it is refused).
#pragma once
#include <cstddef>
#include <cstdint>

namespace lsw_lzx {

// Decompresses `in` into out[0, out_size). window_size: a power of two, 2^15 to 2^21. Matches may reach back to the
// start of `out` (the whole output is the window). Returns nullptr, or a short English error.
const char* decompress(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, uint32_t window_size);

}  // namespace lsw_lzx
