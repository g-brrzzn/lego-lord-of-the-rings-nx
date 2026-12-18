// LOTR: the loaders' decompression done natively (lotr_native_inflate; from the earlier Switch build, lotr360-nx main's
// inflate_offturn.cpp, build 260, without its scheduler parts, which the base does not have).
//
// sub_8244B640 is a one-shot raw DEFLATE decoder (no zlib header), read from the executable: its struct at r3 holds the
// input [0] current .. [4] end, a bit count [8] and bit buffer [12] (zeroed at entry), and the output [16] current, [20]
// start (back-references stop there), [24] end; Huffman tables follow from 28. It decodes block after block until the
// final one and returns 1, or 0 on an error. Callers: sub_8244B850 (the decompression jobs of sub_82478C90, on the
// worker threads of entry sub_8244C688) and the one-shot wrapper sub_8244B868 (the struct on its stack, returns output
// current - start); neither reads the input position afterwards. Block types 0 and 2 are swapped against zlib's
// (lotr_tt_inflate.h), so a decoder adapted from stb_image's does it.
//
// Earlier Switch build, console: 17,322 calls, all native, 0.300 ms a call against 0.97 ms for the game's code (3.2x);
// the game's own hitches -60 % in a session of similar length (suggestive). Emulator verify runs 469-470: 9,780 calls,
// all the same output.
//
// lotr_native_inflate: 1 (default) the native decoder into the game's output; if it stops early the game's code runs and
// writes the output again. 2: verify (the game's code runs and its result is used; the native decoder writes a host
// buffer and the two are compared, [inflate] lines). 0: the game's code only.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>

#include "lotr_tt_inflate.h"

REXCVAR_DEFINE_INT32(lotr_native_inflate, 1, "LOTR",
                     "The game's DEFLATE decompression (sub_8244B640): 1 native (the game's code if it stops early), 2 "
                     "verify against the game's code (diagnostic), 0 the game's code only")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

uint8_t* Host(uint32_t a) { return rex::Runtime::instance()->memory()->TranslateVirtual<uint8_t*>(a); }

uint32_t Load32(uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Host(a), 4);
  return __builtin_bswap32(v);
}
void Store32(uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(a), &v, 4);
}

// [a, b) inside one guest heap, so one host span.
bool OneSpan(uint32_t a, uint32_t b) {
  if (b <= a) return true;
  auto* mem = rex::Runtime::instance()->memory();
  const auto* h = mem->LookupHeap(a);
  return h && h == mem->LookupHeap(b - 1);
}

uint64_t NowNs() {
  return uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Stats {
  std::atomic<uint64_t> calls{0}, ok{0}, fell_back{0}, ns{0}, bytes_out{0}, same{0}, differ{0}, guest_ns{0};
} g_nat;

// The struct's first seven fields, or false when they do not make sense (then the game's code runs).
bool ReadFields(uint32_t st, uint32_t f[7]) {
  if (!OneSpan(st, st + 28)) return false;
  for (int k = 0; k < 7; ++k) f[k] = Load32(st + 4 * k);
  return f[0] <= f[1] && f[5] <= f[4] && f[4] <= f[6] && f[1] - f[0] < (64u << 20) && f[6] - f[5] < (256u << 20) &&
         OneSpan(f[0], f[1]) && OneSpan(f[5], f[6]);
}

void Report() {
  const uint64_t c = g_nat.calls.load(std::memory_order_relaxed);
  if (c != 1 && c % 2000 != 0) return;
  if (REXCVAR_GET(lotr_native_inflate) == 2) {
    REXLOG_INFO("[inflate] verify: {} calls, {} the same, {} differ; native {:.3f} ms a call against the game's {:.3f}", c,
                g_nat.same.load(), g_nat.differ.load(), g_nat.ns.load() / 1e6 / double(c),
                g_nat.guest_ns.load() / 1e6 / double(c));
  } else {
    const uint64_t ok = g_nat.ok.load();
    REXLOG_INFO("[inflate] native: {} calls, {} native ({:.3f} ms a call, {:.1f} MB out), {} fell back to the game's code",
                c, ok, ok ? g_nat.ns.load() / 1e6 / double(ok) : 0.0, g_nat.bytes_out.load() / 1048576.0,
                g_nat.fell_back.load());
  }
}

bool NativeInflate(PPCContext& ctx) {
  const uint32_t st = ctx.r3.u32;
  uint32_t f[7];
  if (!ReadFields(st, f)) return false;
  const uint64_t t0 = NowNs();
  uint8_t* const out_base = Host(f[5]);  // [f5, f6) is one span
  uint8_t* const in_base = Host(f[0]);
  uint8_t* out_now = nullptr;
  const uint8_t* in_now = nullptr;
  const bool ok = tt_inflate::decode_tt(in_base, in_base + (f[1] - f[0]), out_base, out_base + (f[4] - f[5]),
                                        out_base + (f[6] - f[5]), &out_now, &in_now);
  g_nat.calls.fetch_add(1, std::memory_order_relaxed);
  if (!ok) {
    const uint64_t n = g_nat.fell_back.fetch_add(1, std::memory_order_relaxed);
    if (n < 10)
      REXLOG_WARN("[inflate] native: stopped after {} of {} input bytes; the game's code runs instead",
                  uint32_t(in_now - in_base), f[1] - f[0]);
    return false;  // nothing in the struct changed; the game's code writes the same output again
  }
  const uint32_t made = uint32_t(out_now - (out_base + (f[4] - f[5])));
  Store32(st + 0, f[0] + uint32_t(in_now - in_base));
  Store32(st + 8, 0);
  Store32(st + 12, 0);
  Store32(st + 16, f[4] + made);
  ctx.r3.u64 = 1;
  g_nat.ok.fetch_add(1, std::memory_order_relaxed);
  g_nat.bytes_out.fetch_add(made, std::memory_order_relaxed);
  g_nat.ns.fetch_add(NowNs() - t0, std::memory_order_relaxed);
  return true;
}

// Verify mode, after the game's code ran: f holds the fields before it, ret its result.
void VerifyInflate(uint32_t st, const uint32_t f[7], uint32_t ret, uint64_t guest_ns) {
  const uint32_t g_cur = Load32(st + 16);
  const uint32_t before = f[4] - f[5];
  std::vector<uint8_t> out(f[6] - f[5]);
  if (before) std::memcpy(out.data(), Host(f[5]), before);  // already written: back-references may reach it
  uint8_t* out_now = nullptr;
  const uint8_t* in_now = nullptr;
  uint8_t* const in_base = Host(f[0]);
  const uint64_t t0 = NowNs();
  const bool ok = tt_inflate::decode_tt(in_base, in_base + (f[1] - f[0]), out.data(), out.data() + before,
                                        out.data() + out.size(), &out_now, &in_now);
  g_nat.ns.fetch_add(NowNs() - t0, std::memory_order_relaxed);
  g_nat.guest_ns.fetch_add(guest_ns, std::memory_order_relaxed);
  g_nat.calls.fetch_add(1, std::memory_order_relaxed);
  const uint32_t made = uint32_t(out_now - (out.data() + before));
  const uint32_t g_made = g_cur >= f[4] ? g_cur - f[4] : 0;
  const bool same =
      (ret == 1) == ok && (ret != 1 || (g_made == made && !std::memcmp(out.data() + before, Host(f[4]), made)));
  if (same) {
    g_nat.same.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const uint64_t n = g_nat.differ.fetch_add(1, std::memory_order_relaxed);
  if (n < 10)
    REXLOG_ERROR("[inflate] verify: differ #{}: the game returned {} with {} bytes, native {} with {} bytes (input {} "
                 "bytes, output room {}, {} before)",
                 n + 1, ret, g_made, int(ok), made, f[1] - f[0], f[6] - f[4], before);
}

}  // namespace

REX_EXTERN(__imp__sub_8244B640);
REX_HOOK_RAW(sub_8244B640) {
  static const int mode = REXCVAR_GET(lotr_native_inflate);
  if (mode == 1 && NativeInflate(ctx)) {
    Report();
    return;
  }
  uint32_t f[7];
  const uint32_t st = ctx.r3.u32;
  const bool verify = mode == 2 && ReadFields(st, f);
  const uint64_t t0 = verify ? NowNs() : 0;
  __imp__sub_8244B640(ctx, base);
  if (verify) {
    VerifyInflate(st, f, ctx.r3.u32, NowNs() - t0);
    Report();
  }
}
