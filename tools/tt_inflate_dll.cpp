// lotr-nx (2026-12-17): tools/lotr_files.py's inflate for the game's DEFLATE variant (block types 0 and 2 swapped), from
// tools/tt_inflate.h (stb_image's public-domain zlib decoder with the TT type mapping). Built on demand by lotr_files.py:
//   clang++ -O2 -shared -o out/tt_inflate.dll tools/tt_inflate_dll.cpp
#include "tt_inflate.h"

#if defined(_WIN32)
#define TT_EXPORT extern "C" __declspec(dllexport)
#else
#define TT_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// Decodes in[0, in_len) into out[at, at + out_len), back-references reaching back to out[0] (a file's chunks share one
// window: a chunk's copies may start in the chunks before it); returns the bytes written, or -1 when the stream is not
// valid.
TT_EXPORT long long tt_inflate_buffer(const uint8_t *in, size_t in_len, uint8_t *out, size_t at, size_t out_len) {
  uint8_t *out_now = out + at;
  const uint8_t *in_now = in;
  if (!tt_inflate::decode_tt(in, in + in_len, out, out + at, out + at + out_len, &out_now, &in_now))
    return -1;
  return (long long)(out_now - (out + at));
}
