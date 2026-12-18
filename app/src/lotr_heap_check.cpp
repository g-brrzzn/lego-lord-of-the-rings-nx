// LOTR: a check of the game's own heap at each free (lotr_heap_check, off by default; test builds only).
//
// Why: three stops of the same family, none solved: the earlier Switch build's console session 265p (the main heap's
// free list overwritten: a free from the game's update unlinked a neighbour whose next link was 0x38D5A7F1), its
// emulator run 493 (a garbage name pointer in a resource table) and console test 9 on the base (an object pointer of
// 0x165 in the update loop sub_82769148's list). Each shows the damage long after it was done; this check looks at
// every block the game frees, and its two neighbours, so the first damaged block is logged near the time it is seen.
//
// The game's allocator (NuMemoryManager; BlockFree is sub_82431948(heap r3, pointer r4, r5), read from the
// executable):
//   - a block starts [0x82F361BC] bytes before the pointer; its header word: bits 27-30 (mask 0x78000000) the
//     allocation tag, 0 when free; bits 0-26 the size in words (the size in bytes is (h << 2) & 0x1FFFFFFC);
//   - its last word, the footer, holds the size again (sub_8242C110 writes it; sub_8242EA90 compares it: "Memory
//     corruption detected in %s (end tag mismatch)");
//   - a free block is in a doubly linked bin list: +4 next, +8 previous (sub_8242CA80 unlinks it), 0 at a list's end;
//   - the left neighbour is found by the footer word just before the block, the right one right after it;
//   - the game's own checks report through the heap's handler object (+144) after setting bit 0x80 of the flags word
//     [0x82F361B8] and writing the message into the heap's buffer at +4152 (2048 bytes); the heaps are listed at
//     0x82F361C0.
//
// The check reads, logs and changes nothing: before the game's free, the block's header and footer and, for each free
// neighbour, its footer and its links (4-aligned, readable, pointing back); after it, the game's own message when its
// flags word gained bit 0x80. The first 40 findings are logged, with the caller's link register, the thread, and the
// words around the block. A check costs a few loads; the cvar is read once.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <rex/thread.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <chrono>
#include <thread>

REXCVAR_DEFINE_BOOL(lotr_heap_check, false, "LOTR",
                    "Test builds: check the game's heap blocks at each free (the block, its neighbours, their free-list "
                    "links) and log the first damage seen, and the game's own heap messages. Changes nothing")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

constexpr uint32_t kFlagsWord = 0x82F361B8;   // the allocator's flags: bit 0x80 set when it reported damage
constexpr uint32_t kHeaderBytes = 0x82F361BC; // the bytes between a block's start and the pointer given out
constexpr uint32_t kHeapTable = 0x82F361C0;   // the heaps, by index
constexpr uint32_t kTagMask = 0x78000000;
constexpr int kMaxFindings = 40;
constexpr uint32_t kMainHeap = 0x82F31740;  // the game's main heap object

std::atomic<int> g_findings{0};
std::atomic<uint64_t> g_checked{0};

// Inside a guest heap's range (the memory's LookupHeap, a range test with no lock). No page query: the heaps' own
// QueryProtect takes the memory's global lock, and this check runs inside the game's frees, some of them under the
// game's own locks (a PC run with it never finished loading). A read of an uncommitted guest page goes to the base's
// guest-memory fault handler, as the game's own reads do.
bool Readable(uint32_t a, uint32_t bytes = 4) {
  if (a < 0x40000000 || a > 0xDFFFFFFFu - bytes) return false;
  auto* rt = rex::Runtime::instance();
  if (!rt || !rt->memory()) return false;
  const auto* heap = rt->memory()->LookupHeap(a);
  return heap && heap == rt->memory()->LookupHeap(a + bytes - 1);
}

// Through the memory's own translation: on the PC the 0xE0000000 view sits 0x1000 further in host memory (the
// generated code adds the same offset); on the Switch no view has one.
inline uint32_t Load(uint8_t*, uint32_t a) {
  uint32_t v;
  __builtin_memcpy(&v, rex::Runtime::instance()->memory()->TranslateVirtual(a), 4);
  return __builtin_bswap32(v);
}

inline uint32_t SizeBytes(uint32_t h) { return (h << 2) & 0x1FFFFFFC; }

std::string Words(uint8_t* base, uint32_t a, int before, int after) {
  std::string s;
  char buf[24];
  for (int i = -before; i < after; ++i) {
    const uint32_t w = a + uint32_t(i * 4);
    if (!Readable(w)) {
      s += " ????????";
      continue;
    }
    std::snprintf(buf, sizeof(buf), "%s%08X", i == 0 ? " [" : " ", Load(base, w));
    s += buf;
    if (i == 0) s += "]";
  }
  return s;
}

void Finding(uint8_t* base, const char* what, uint32_t block, uint32_t at, uint32_t lr, uint32_t v1, uint32_t v2) {
  const int n = g_findings.fetch_add(1, std::memory_order_relaxed);
  if (n >= kMaxFindings) return;
  REXLOG_ERROR("[heap-check] #{} {}: block {:08X}, at {:08X}: {:08X} / {:08X}; free called from lr {:08X} on thread "
               "{:X}, after {} frees checked; words at the block{}; at {:08X}{}",
               n + 1, what, block, at, v1, v2, lr, rex::thread::current_thread_id(),
               g_checked.load(std::memory_order_relaxed), Words(base, block, 4, 12), at, Words(base, at, 4, 8));
}

// A free neighbour: its size agrees at both ends and its links point back. false when it reported something.
// A list end inside the game's data (the bins' heads live in the heap object, 0x82F31740 for the main heap).
inline bool InData(uint32_t a) { return a >= 0x82000000 && a < 0x84000000; }

// Another thread can be relinking a neighbour while this reads it (the check runs before the game's lock): a neighbour
// that looks bad is read again after 200 us and reported only if it still does.
std::atomic<uint64_t> g_transient{0};
bool CheckFreeOnce(uint8_t* base, uint32_t block, uint32_t of, const char* side, uint32_t lr, bool report);
bool CheckFree(uint8_t* base, uint32_t block, uint32_t of, const char* side, uint32_t lr) {
  if (CheckFreeOnce(base, block, of, side, lr, false)) return true;
  std::this_thread::sleep_for(std::chrono::microseconds(200));
  if (CheckFreeOnce(base, block, of, side, lr, true)) {
    const uint64_t n = g_transient.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((n & (n - 1)) == 0)
      REXLOG_INFO("[heap-check] {} neighbours looked bad once and not 200 us later (another thread relinking them)", n);
    return true;
  }
  return false;
}

bool CheckFreeOnce(uint8_t* base, uint32_t block, uint32_t of, const char* side, uint32_t lr, bool report) {
  auto Finding = [&](uint8_t* b, const char* what, uint32_t blk, uint32_t at, uint32_t l, uint32_t v1, uint32_t v2) {
    if (report) ::Finding(b, what, blk, at, l, v1, v2);
  };
  if (!Readable(block, 12)) {
    Finding(base, side, of, block, lr, 0, 0);
    return false;
  }
  const uint32_t h = Load(base, block);
  if (h & kTagMask) return true;  // allocated by another thread since its neighbour's footer was read
  const uint32_t size = SizeBytes(h);
  if (size < 12 || !Readable(block + size - 4)) {
    Finding(base, "free neighbour with an impossible size", of, block, lr, h, size);
    return false;
  }
  const uint32_t foot = Load(base, block + size - 4);
  if (SizeBytes(foot) != size) {
    Finding(base, "free neighbour's footer differs from its header", of, block, lr, h, foot);
    return false;
  }
  const uint32_t next = Load(base, block + 4), prev = Load(base, block + 8);
  if (next && !InData(next) && ((next & 3) || !Readable(next, 12) || Load(base, next + 8) != block)) {
    Finding(base, "free neighbour's next link is bad (next, its back link)", of, block, lr, next,
            (next & 3) || !Readable(next, 12) ? 0xFFFFFFFF : Load(base, next + 8));
    return false;
  }
  if (prev && !InData(prev) && ((prev & 3) || !Readable(prev, 12) || Load(base, prev + 4) != block)) {
    Finding(base, "free neighbour's previous link is bad (previous, its forward link)", of, block, lr, prev,
            (prev & 3) || !Readable(prev, 12) ? 0xFFFFFFFF : Load(base, prev + 4));
    return false;
  }
  return true;
}

void CheckBeforeFree(uint8_t* base, uint32_t ptr, uint32_t lr) {
  if (!ptr) return;
  g_checked.fetch_add(1, std::memory_order_relaxed);
  const uint32_t block = ptr - Load(base, kHeaderBytes);
  if (!Readable(block - 4, 16)) {
    Finding(base, "pointer outside readable memory", block, ptr, lr, 0, 0);
    return;
  }
  const uint32_t h = Load(base, block);
  if (!(h & kTagMask)) {
    Finding(base, "block not allocated (freed twice, or its header overwritten)", block, block, lr, h, 0);
    return;
  }
  const uint32_t size = SizeBytes(h);
  if (size < 8 || !Readable(block + size, 4)) {
    Finding(base, "block with an impossible size", block, block, lr, h, size);
    return;
  }
  const uint32_t foot = Load(base, block + size - 4);
  if (SizeBytes(foot) != size) {
    Finding(base, "block's footer differs from its header (overwritten past its end, or its header)", block,
            block + size - 4, lr, h, foot);
    return;
  }
  // The right neighbour.
  const uint32_t right = block + size;
  const uint32_t hr = Load(base, right);
  if (!(hr & kTagMask)) CheckFree(base, right, block, "right neighbour unreadable", lr);
  // The left neighbour, by the footer word just before the block.
  const uint32_t fl = Load(base, block - 4);
  if (!(fl & kTagMask)) {
    const uint32_t lsize = SizeBytes(fl);
    if (lsize >= 12 && lsize <= block) CheckFree(base, block - lsize, block, "left neighbour unreadable", lr);
  }
}

void AfterFree(uint8_t* base, uint32_t flags_before) {
  const uint32_t flags = Load(base, kFlagsWord);
  if (!(flags & 0x80) || (flags_before & 0x80)) return;
  for (uint32_t i = 0; i < 16; ++i) {
    const uint32_t heap = Load(base, kHeapTable + 4 * i);
    if (!heap || !Readable(heap + 4152, 256)) continue;
    char msg[257];
    for (int k = 0; k < 256; ++k) {
      const char c = *rex::Runtime::instance()->memory()->TranslateVirtual<const char*>(heap + 4152 + k);
      msg[k] = (c == '\n' || c == '\r') ? ' ' : c;
      if (!c) break;
    }
    msg[256] = 0;
    if (msg[0]) REXLOG_ERROR("[heap-check] the game's own report (heap {:08X}): {}", heap, msg);
  }
}

}  // namespace

REX_EXTERN(__imp__sub_82431948);
REX_HOOK_RAW(sub_82431948) {
  static const bool on = REXCVAR_GET(lotr_heap_check);
  if (!on) {
    __imp__sub_82431948(ctx, base);
    return;
  }
  const uint32_t ptr = ctx.r4.u32, lr = uint32_t(ctx.lr);
  // Only the main heap's frees (0x82F31740, the heap of 265p's free-list stop): the heap at [0x820E1600] keeps its
  // blocks in the physical view at 0xE0000000, among pages the GPU writes; on the PC a read of such a page brings the
  // GPU's copy back first (a PC run checking those never finished loading).
  if (ctx.r3.u32 != kMainHeap || ptr >= 0xE0000000u) {
    __imp__sub_82431948(ctx, base);
    return;
  }
  const uint32_t flags_before = Load(base, kFlagsWord);
  CheckBeforeFree(base, ptr, lr);
  __imp__sub_82431948(ctx, base);
  AfterFree(base, flags_before);
}
