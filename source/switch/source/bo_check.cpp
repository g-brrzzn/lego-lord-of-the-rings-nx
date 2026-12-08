// Copied from the TCS port (lswtcs-nx), source/switch/source/bo_check.cpp, on 27 November 2026.
// One-run observation of the native libdrm_nouveau BO allocation/ref/free boundary.
// Diagnostic only: no driver call is executed while holding g_mutex.
#include "lsw_bo_check.h"
#include <switch.h>
extern "C" {
#include <nouveau.h>
void _start();
void lsw_log_path(char* out, size_t capacity, const char* name);
int lsw_bo_check_allocator_observed() __attribute__((weak));
int __real_nouveau_bo_new(nouveau_device*, uint32_t, uint32_t, uint64_t, nouveau_bo_config*, nouveau_bo**);
int __real_nouveau_bo_name_ref(nouveau_device*, uint32_t, nouveau_bo**);
void __real_nouveau_bo_ref(nouveau_bo*, nouveau_bo**);
int __real_nouveau_bo_map(nouveau_bo*, uint32_t, nouveau_client*);
int __real_nouveau_bo_wait(nouveau_bo*, uint32_t, nouveau_client*);
}
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <mutex>
#include <atomic>
#include <unordered_map>
#include <vector>
#include <algorithm>

namespace {
using namespace lsw_bo_check;
Ledger g_ledger;
std::mutex g_mutex;
thread_local bool g_inside = false;
std::atomic<bool> g_armed{false};
uint64_t g_run = 0; // set before publishing g_armed / starting graphics workers
// Exact installed v1.0.1 ABI: public BO 80 bytes, private atomic refcnt at +80.
// Qualified against the actual linked nouveau_bo_ref instructions, not just a header.
static_assert(sizeof(nouveau_bo) == 80 && offsetof(nouveau_bo, offset) == 32);
View Read(uintptr_t p) {
    const auto* b = reinterpret_cast<const nouveau_bo*>(p);
    return {reinterpret_cast<uintptr_t>(b->device), b->size, b->offset, b->handle,
            __atomic_load_n(reinterpret_cast<const int32_t*>(p + sizeof(nouveau_bo)), __ATOMIC_ACQUIRE)};
}
Context Here(uintptr_t caller, uintptr_t peer = 0) { return {caller, peer, threadGetCurHandle()}; }
struct Inside { Inside() { g_inside = true; } ~Inside() { g_inside = false; } };
bool Incomplete(Error e) { return e == Error::Unknown || e == Error::Capacity; }
const char* ErrorName(Error e) {
    static const char* names[] = {"none", "unknown-BO-coverage", "table-capacity", "retired-or-reused-storage",
        "immutable-fields-changed", "invalid-reference-count", "free-with-live-references", "live-storage-reallocated",
        "double-free", "BO-storage-realloc"};
    return names[unsigned(e)];
}
void Print(FILE* f, const uintptr_t* candidates = nullptr, size_t count = 0) { // caller owns g_mutex
    const Problem& p = g_ledger.problem;
    const uintptr_t base = reinterpret_cast<uintptr_t>(&_start);
    std::fprintf(f, "[BOCHECK] run=%016llX\n", (unsigned long long)g_run);
    std::fprintf(f, "[BOCHECK] status=%s reason=%s object=%p generation=%llu used=%zu live=%zu events=%llu metadata=%zu\n",
        p.error == Error::None ? "no-violation-observed" : Incomplete(p.error) ? "incomplete" : "violation",
        ErrorName(p.error), reinterpret_cast<void*>(p.object), (unsigned long long)p.record.generation,
        g_ledger.used, g_ledger.live, (unsigned long long)g_ledger.sequence, sizeof(g_ledger));
    std::fprintf(f, "[BOCHECK] expected device=%p handle=%X size=%llu offset=%llX create=+%llX thread=%llX free=+%llX thread=%llX\n",
        reinterpret_cast<void*>(p.record.original.device), p.record.original.handle,
        (unsigned long long)p.record.original.size, (unsigned long long)p.record.original.offset,
        (unsigned long long)(p.record.created.caller ? p.record.created.caller - base : 0),
        (unsigned long long)p.record.created.thread,
        (unsigned long long)(p.record.freed.caller ? p.record.freed.caller - base : 0), (unsigned long long)p.record.freed.thread);
    // A raw driver exception may precede our next hook. Match all saved GPRs to
    // known identities without dereferencing any fault-time pointer or guessing
    // which register contains a BO in this particular build.
    for (size_t i = 0; i < count; ++i) {
        const size_t at = g_ledger.Find(candidates[i]);
        if (at == Ledger::kSlots) continue;
        const Record& r = g_ledger.records[at];
        std::fprintf(f, "[BOCHECK] register=%zu bo=%p gen=%llu state=%u expected_device=%p handle=%X size=%llu offset=%llX create=+%llX thread=%llX free=+%llX thread=%llX\n",
            i, reinterpret_cast<void*>(candidates[i]), (unsigned long long)r.generation, unsigned(r.state),
            reinterpret_cast<void*>(r.original.device), r.original.handle, (unsigned long long)r.original.size,
            (unsigned long long)r.original.offset, (unsigned long long)(r.created.caller ? r.created.caller-base : 0),
            (unsigned long long)r.created.thread, (unsigned long long)(r.freed.caller ? r.freed.caller-base : 0),
            (unsigned long long)r.freed.thread);
    }
    const uint64_t first = g_ledger.sequence > Ledger::kHistory ? g_ledger.sequence - Ledger::kHistory + 1 : 1;
    for (uint64_t n = first; n <= g_ledger.sequence; ++n) {
        const lsw_bo_check::Event& e = g_ledger.history[(n - 1) % Ledger::kHistory];
        std::fprintf(f, "[BOCHECK] event=%llu op=%u bo=%p gen=%llu thread=%llX caller=+%llX peer=%p dev=%p refs=%d handle=%X size=%llu offset=%llX\n",
            (unsigned long long)e.sequence, unsigned(e.op), reinterpret_cast<void*>(e.object), (unsigned long long)e.generation,
            (unsigned long long)e.context.thread, (unsigned long long)(e.context.caller ? e.context.caller - base : 0),
            reinterpret_cast<void*>(e.context.peer), reinterpret_cast<void*>(e.seen.device), e.seen.refs, e.seen.handle,
            (unsigned long long)e.seen.size, (unsigned long long)e.seen.offset);
    }
    std::fprintf(f, "[BOCHECK] limits: boundary observations; internal submission increments not journaled; reused pointer alone does not identify its owner's generation; no pixel/performance validity claim\n");
}
FILE* OpenReport() {
    char path[96];
    lsw_log_path(path, sizeof path, "bocheck.log");
    return std::fopen(path, "w");
}
template<class F> void Observe(F fn) {
    if (g_inside || !g_ledger.enabled.load(std::memory_order_acquire)) return;
    Inside inside;
    Error error;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_ledger.enabled.load(std::memory_order_relaxed)) return;
        fn();
        error = g_ledger.problem.error;
    }
    if (error == Error::None) return;
    // enabled is now false. No driver continuation for a known violation; missing
    // coverage disables observation explicitly and leaves baseline behavior intact.
    std::printf("[BOCHECK] %s: %s; details in bocheck.log\n", Incomplete(error) ? "INCOMPLETE" : "STOP", ErrorName(error));
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (FILE* f = OpenReport()) { Print(f); std::fclose(f); }
        else std::printf("[BOCHECK] report file could not be opened\n");
    }
    std::fflush(stdout);
    if (!Incomplete(error)) std::abort();
}
void Access(nouveau_bo* bo, Op op, uintptr_t caller, uintptr_t peer = 0) {
    Observe([&] { g_ledger.Access(reinterpret_cast<uintptr_t>(bo), op, Here(caller, peer), Read); });
}
} // namespace

extern "C" void lsw_bo_check_init(uint64_t run) {
    FILE* f = std::fopen("bocheck_once", "rb");
    if (!f) return;
    std::fclose(f);
    if (std::remove("bocheck_once") != 0) { std::printf("[BOCHECK] INCOMPLETE: marker could not be consumed; off\n"); return; }
    if (!lsw_bo_check_allocator_observed || lsw_bo_check_allocator_observed() != 1) {
        std::printf("[BOCHECK] INCOMPLETE: allocator hooks unavailable; off\n"); return;
    }
    g_run = run;
    g_armed.store(true, std::memory_order_release);
    g_ledger.enabled.store(true, std::memory_order_release);
    std::printf("[BOCHECK] run=%016llX one-run native BO observation armed: %zu addresses/%zu events/%zu bytes; not a performance run\n",
        (unsigned long long)g_run, Ledger::kSlots, Ledger::kHistory, sizeof(g_ledger));
    // Persist identity before graphics starts. A HOME/process close need not
    // reach main's finish hook; an absent final report is not checker coverage.
    Inside inside;
    if (FILE* report = OpenReport()) {
        std::fprintf(report, "[BOCHECK] phase=armed; graphics coverage not yet observed; periodic coverage is in stdout.log; final shutdown not certified\n");
        Print(report);
        std::fclose(report);
    } else std::printf("[BOCHECK] initial report file could not be opened; periodic coverage will use stdout.log\n");
}
extern "C" void lsw_bo_check_progress(uint64_t swaps) {
    if (!g_armed.load(std::memory_order_acquire) || g_inside) return;
    Inside inside;
    if (!g_mutex.try_lock()) {
        std::printf("[BOCHECK] run=%016llX phase=running swaps=%llu coverage=busy; no sample\n",
            (unsigned long long)g_run, (unsigned long long)swaps);
        return;
    }
    const auto used = g_ledger.used, live = g_ledger.live;
    const auto events = g_ledger.sequence;
    const auto error = g_ledger.problem.error;
    const bool enabled = g_ledger.enabled.load(std::memory_order_relaxed);
    g_mutex.unlock();
    // Reuse the existing flushed render log; never do file I/O under the
    // observation mutex or dump the full event ring at a periodic boundary.
    std::printf("[BOCHECK] run=%016llX phase=running swaps=%llu enabled=%u used=%zu live=%zu events=%llu reason=%s; final shutdown not certified\n",
        (unsigned long long)g_run, (unsigned long long)swaps, unsigned(enabled),
        used, live, (unsigned long long)events, ErrorName(error));
}
extern "C" void lsw_bo_check_allocated(void* p, uintptr_t caller) {
    if (g_inside || !g_ledger.enabled.load(std::memory_order_acquire) || !g_ledger.MayContain(reinterpret_cast<uintptr_t>(p))) return;
    Observe([&] { g_ledger.Allocated(reinterpret_cast<uintptr_t>(p), Here(caller)); });
}
extern "C" void lsw_bo_check_before_free(void* p, uintptr_t caller) {
    if (g_inside || !g_ledger.enabled.load(std::memory_order_acquire) || !g_ledger.MayContain(reinterpret_cast<uintptr_t>(p))) return;
    Observe([&] { g_ledger.Free(reinterpret_cast<uintptr_t>(p), Here(caller), Read); });
}
extern "C" void lsw_bo_check_before_realloc(void* p, uintptr_t caller) {
    if (g_inside || !g_ledger.enabled.load(std::memory_order_acquire) || !g_ledger.MayContain(reinterpret_cast<uintptr_t>(p))) return;
    Observe([&] { g_ledger.Reallocating(reinterpret_cast<uintptr_t>(p), Here(caller)); });
}
extern "C" void lsw_bo_check_dump(FILE* f, const uintptr_t* candidates, size_t count) {
    if (!g_armed.load(std::memory_order_acquire) || !f || g_inside) return;
    Inside inside;
    if (!g_mutex.try_lock()) { std::fprintf(f, "[BOCHECK] history unavailable: observation in progress\n"); return; }
    Print(f, candidates, count);
    g_mutex.unlock();
}
extern "C" void lsw_bo_check_finish() {
    if (!g_armed.load(std::memory_order_acquire)) return;
    if (FILE* f = OpenReport()) { lsw_bo_check_dump(f, nullptr, 0); std::fclose(f); }
}
extern "C" volatile int lsw_nvc0_rt_compress;   // mesa_compress_edits.py
extern "C" uint32_t lsw_heap_free_mb();          // platform_switch.cpp
extern "C" int lsw_glthread_call(void (*fn)(void*), void* arg);   // mesa_glthread_edits.py: fn on Mesa's GL thread, in order
extern "C" void lsw_bo_defer_poll();   // build 264, below: releases held buffers after a submit

// ---- LOTR 4 December 2026: stale buffer references (open problem 3, the rare nouveau_bo_del crash with a NULL device) ----
// LSWTCS_BOSTALE=1 (off by default): remembers every BO's creation and deletion (call chain, thread) and every bufctx entry
// Mesa adds (nouveau_bufctx_refn: bin, BO generation, call chain). Before libdrm acquires a bufctx's entries (pushbuf
// validate, kick, space) it checks them: an entry whose BO was deleted after the entry was made prints [BOSTALE] with who made
// the entry and who deleted the BO; a deletion while an entry still lists the BO prints [BOLISTED]; the second deletion of one
// BO (the crash itself) prints [BOSTALE] second delete. Each Mesa code-segment resize (nvc0_screen_resize_text_area) prints
// [BOTEXT]. =2 also kicks the pushbuf right after a resize drops the old code segment, so the old segment is deleted at once
// (a forced repro of the suspected window). Also in bostale.log. Diagnostic only: it reads, never changes ownership.
// LSWTCS_TEXTKEEP=1 (off by default; candidate fix): holds one extra reference to each code segment a resize replaces, released
// 120 replays later, so a 3D bufctx TEXT entry made before the resize can never reach a deleted buffer.
// Off, every hook is one load and a not-taken branch; the work sits in cold functions out of line.
struct BoStaleState;
#define LSW_STALE_COLD __attribute__((noinline, cold))
LSW_STALE_COLD static void stale_ref_before(nouveau_bo* bo, nouveau_bo** out, uintptr_t fp, BoStaleState& st);
LSW_STALE_COLD static void stale_ref_after(const BoStaleState& st);
LSW_STALE_COLD static void stale_note_created(nouveau_bo* bo, uint32_t align, uint64_t size, uintptr_t fp);
LSW_STALE_COLD static void stale_note_delete(nouveau_bo* bo, uintptr_t fp);
LSW_STALE_COLD static void stale_frame();
LSW_STALE_COLD static int stale_init();
static int g_st_mode = -1;   // set once by stale_init()
static inline int stale_hooks() {   // 0: off; bit 0: diagnostics, bit 1: forced kick, bit 2: TEXTKEEP
    const int m = __atomic_load_n(&g_st_mode, __ATOMIC_RELAXED);
    return __builtin_expect(m >= 0, 1) ? m : stale_init();
}
struct BoStaleState { nouveau_bo* resized_old = nullptr; bool kick = false; };

// ---- log78: a pool of freed texture storage ----
// Run 79: every new texture's storage was a new buffer object, and on the Switch nouveau_bo_new is a memalign, a memset and two
// calls to the GPU service (nvMapCreate, nvAddressSpaceMap); the render thread spent about 0.6 s of the session there
// (nvc0_miptree_create), the biggest share of a small texture's cost. Freed block-linear buffers (textures and render targets: a
// memory kind other than pitch) of up to 4 MB are now kept, up to 32 MB, and handed to the next request with the same size,
// alignment, flags, kind and tile mode. log79: in any domain. libdrm on the Switch reports no VRAM, so Mesa puts textures in GART;
// run 80's VRAM-only filter matched nothing. Not kept while the heap has less than 256 MB free. Release waits for the buffer's fence first, as libdrm's nouveau_bo_del does, so the GPU
// is done with it. The contents are not cleared: GL leaves new texture storage undefined, and every texture is uploaded whole.
// Mirrors libdrm_nouveau 1.0.1's private BO (private.h); the first buffer the pool sees checks the layout, and the pool turns itself
// off if it does not match. LSWTCS_BOPOOL=0 turns it off. Not used while the BO checker above is armed.
namespace {
struct BoPriv { nouveau_bo base; int32_t refcnt; void* map_addr; uint32_t name; uint32_t access; NvMap map; NvFence fence; };
static_assert(offsetof(BoPriv, refcnt) == 80, "libdrm_nouveau 1.0.1 layout");
struct PoolKey {
    uint64_t size; uint32_t flags, align, memtype, tile_mode;
    bool operator==(const PoolKey& o) const {
        return size == o.size && flags == o.flags && align == o.align && memtype == o.memtype && tile_mode == o.tile_mode;
    }
};
struct PoolKeyHash {
    size_t operator()(const PoolKey& k) const {
        return size_t(k.size * 1000003u) ^ (size_t(k.flags) << 1) ^ (size_t(k.align) << 7) ^ (size_t(k.memtype) << 13) ^ (size_t(k.tile_mode) << 21);
    }
};
std::mutex g_pool_mtx;
std::unordered_map<nouveau_bo*, PoolKey> g_pool_owned;   // buffers made through the pool path, live or kept
std::unordered_multimap<PoolKey, nouveau_bo*, PoolKeyHash> g_pool_free;
uint64_t g_pool_bytes = 0, g_pool_hits = 0, g_pool_misses = 0, g_pool_kept = 0, g_pool_dropped = 0;
int g_pool_state = -1;   // -1: not checked yet, 0: off, 1: on
constexpr uint64_t kPoolMaxBo = 4ull << 20, kPoolCap = 48ull << 20;   // log81: 48 MB (was 32)
constexpr uint32_t kPoolMinFreeMb = 256;
// log81: storage made ahead. Run 83 (log80): a new texture's upload was 85-95 % "waiting for Mesa's GL thread", and that wait is
// mostly the GL thread's work run on the render thread by glthread's finish: the texture's storage (nouveau_bo_new), of which 75 %
// is the GPU service calls (nvMapCreate, nvAddressSpaceMap), about 0.8 ms a texture. The pool only had storage once textures were
// evicted (run 83: first keep at Rescue_A, 7 minutes in). Now each storage kind (size, alignment, flags, memory kind, tile mode)
// remembers the most made in one replay (up to 16), over sessions (bopool.bin, gl_backend.cpp), and in light replays the GL thread
// makes one such buffer ahead (lsw_glthread_call), smallest kinds first, until the pool holds that many of each, within its 48 MB
// and while the heap has 384 MB free. log82: off by default (LSWTCS_BOPOOLFILL=1 turns it on). Run 84: 578 made ahead and 609
// reuses, but upload per new texture 2.23 ms (run 83: 1.81), the render thread's samples in nouveau_bo_new rose 356 -> 461, and
// the pool, full of made-ahead buffers, freed 1083 evicted ones it could have kept. The demand is still learned and saved.
struct Demand { uint32_t frame = 0, peak = 0; };
std::unordered_map<PoolKey, Demand, PoolKeyHash> g_pool_demand;   // under g_pool_mtx
nouveau_device* g_pool_dev = nullptr;                              // under g_pool_mtx: the device textures are made on
uint64_t g_pool_made = 0;                                          // made ahead
bool g_refill_busy = false;                                        // a refill job is queued (render thread sets, job clears)
PoolKey g_refill_key{};
constexpr uint32_t kPeakMax = 16, kRefillMinFreeMb = 384;
bool pool_wanted() {
    // LOTR build 202 (1 December 2026): off by default, LSWTCS_BOPOOL=1 turns it on. With guest threads beside the turn during a
    // load (states j and x), runs 282, 284 and 289 crashed in the render thread freeing a buffer's storage twice (nouveau_bo_del
    // <- pushbuf_flush <- arena_fence, a big block whose header was already cleared), each soon after the pool's first keep;
    // 3 of 4 runs with the pool (282, 284, 288, 289), 0 of 3 without (285-287). Console 7 (build 115) had the same signature. The pool
    // reused ~30 % of texture storage in a level (runs 276-280), the render thread's saving TCS measured at ~0.6 s a session.
    // 4 December 2026 (runs 342-348, LSWTCS_BOSTALE below): the double free is located and is not the pool's: the buffer is Mesa's
    // old shader code segment, deleted by a submit inside nvc0_draw_vbo's validation after nvc0_screen_resize_text_area, then taken
    // back from the 3D bufctx's TEXT entry. Whether the pool only changed the timing is not shown.
    static const bool on = [] { const char* e = getenv("LSWTCS_BOPOOL"); return e && e[0] == '1'; }();
    return on && g_pool_state != 0 && !g_ledger.enabled.load(std::memory_order_relaxed);
}
bool pool_eligible(uint32_t flags, uint64_t size, const nouveau_bo_config* config) {
    return config && config->nvc0.memtype != 0 && !(flags & NOUVEAU_BO_CONTIG) && size && size <= kPoolMaxBo &&
           !(lsw_nvc0_rt_compress & 1);
}
// The layout check, on a buffer just made by libdrm: its NvMap handle is the public handle, the fence is unset, the CPU copy exists.
bool pool_layout_ok(nouveau_bo* bo) {
    const BoPriv* p = reinterpret_cast<const BoPriv*>(bo);
    return p->map.handle == bo->handle && p->fence.id == UINT32_MAX && p->map_addr &&
           (reinterpret_cast<uintptr_t>(p->map_addr) & 0xFFF) == 0;
}
void pool_release(nouveau_bo* bo, const PoolKey& k) {
    BoPriv* p = reinterpret_cast<BoPriv*>(bo);
    if (int32_t(p->fence.id) >= 0) {   // as nouveau_bo_fence_wait
        nvFenceWait(&p->fence, -1);
        p->fence.id = UINT32_MAX;
        p->fence.value = 0;
    }
    p->access = 0;
    const bool room = lsw_heap_free_mb() >= kPoolMinFreeMb;
    bool keep;
    {
        std::lock_guard<std::mutex> lk(g_pool_mtx);
        keep = room && g_pool_bytes + k.size <= kPoolCap;
        if (keep) { g_pool_free.emplace(k, bo); g_pool_bytes += k.size; ++g_pool_kept; }
        else { g_pool_owned.erase(bo); ++g_pool_dropped; }
    }
    // log80: says when the pool starts working, so a later crash log shows whether it had (run 81's crash came before any keep).
    static bool first = true;
    if (keep && first) { first = false; std::printf("[BOPOOL] first freed texture storage kept (%llu KB)\n", (unsigned long long)(k.size >> 10)); }
    if (!keep) {   // the last reference: libdrm deletes it
        if (stale_hooks()) stale_note_delete(bo, reinterpret_cast<uintptr_t>(__builtin_frame_address(0)));
        nouveau_bo* q = bo; __real_nouveau_bo_ref(nullptr, &q);
    }
}
} // namespace

// [HEAPGL] (gl_backend.cpp): buffers handed out from the pool, made new, kept, too many to keep, MB kept now, made ahead.
extern "C" void lsw_bo_pool_stats(uint64_t* hits, uint64_t* misses, uint64_t* kept, uint64_t* dropped, uint64_t* bytes, int* state,
                                  uint64_t* made) {
    std::lock_guard<std::mutex> lk(g_pool_mtx);
    *hits = g_pool_hits; *misses = g_pool_misses; *kept = g_pool_kept; *dropped = g_pool_dropped; *bytes = g_pool_bytes; *state = g_pool_state;
    *made = g_pool_made;
}

// log81: the demand, saved and read by gl_backend.cpp (bopool.bin).
struct LswBoPoolDemand { uint64_t size; uint32_t flags, align, memtype, tile_mode, peak, pad; };
extern "C" size_t lsw_bo_pool_demand(LswBoPoolDemand* out, size_t max) {
    std::lock_guard<std::mutex> lk(g_pool_mtx);
    size_t n = 0;
    for (const auto& kv : g_pool_demand) {
        if (n >= max) break;
        if (!kv.second.peak) continue;
        const PoolKey& k = kv.first;
        out[n++] = {k.size, k.flags, k.align, k.memtype, k.tile_mode, kv.second.peak, 0};
    }
    return n;
}
extern "C" void lsw_bo_pool_seed(const LswBoPoolDemand* in, size_t n) {
    std::lock_guard<std::mutex> lk(g_pool_mtx);
    for (size_t i = 0; i < n; ++i) {
        if (!in[i].size || in[i].size > kPoolMaxBo || !in[i].memtype) continue;
        Demand& d = g_pool_demand[PoolKey{in[i].size, in[i].flags, in[i].align, in[i].memtype, in[i].tile_mode}];
        d.peak = std::max(d.peak, std::min(in[i].peak, kPeakMax));
    }
}
namespace {
// On Mesa's GL thread (lsw_glthread_call), in order with the GL commands: one buffer of g_refill_key, into the pool.
void refill_job(void*) {
    const PoolKey k = g_refill_key;
    nouveau_device* dev;
    { std::lock_guard<std::mutex> lk(g_pool_mtx); dev = g_pool_dev; }
    nouveau_bo* bo = nullptr;
    int rc = -1;
    if (dev) {
        nouveau_bo_config cfg{};
        cfg.nvc0.memtype = k.memtype;
        cfg.nvc0.tile_mode = k.tile_mode;
        rc = __real_nouveau_bo_new(dev, k.flags, k.align, k.size, &cfg, &bo);
    }
    bool keep = false;
    {
        std::lock_guard<std::mutex> lk(g_pool_mtx);
        if (!rc && bo) {
            keep = g_pool_bytes + k.size <= kPoolCap;
            if (keep) { g_pool_owned[bo] = k; g_pool_free.emplace(k, bo); g_pool_bytes += k.size; ++g_pool_made; }
            else g_pool_owned.erase(bo);
        }
        g_refill_busy = false;
    }
    if (!rc && bo && !keep) { nouveau_bo* q = bo; __real_nouveau_bo_ref(nullptr, &q); }
    static bool first = true;
    if (keep && first) { first = false; std::printf("[BOPOOL] first texture storage made ahead (%llu KB)\n", (unsigned long long)(k.size >> 10)); }
}
} // namespace

// Render thread, once per replay: closes the replay's demand count; in a light replay, may queue one buffer to make ahead.
extern "C" void lsw_bo_pool_frame(int light) {
    if (stale_hooks()) stale_frame();
    static const bool fill = [] { const char* e = getenv("LSWTCS_BOPOOLFILL"); return e && e[0] == '1'; }();
    static uint32_t tick = 0;
    bool queue = false;
    {
        std::lock_guard<std::mutex> lk(g_pool_mtx);
        for (auto& kv : g_pool_demand) {
            kv.second.peak = std::max(kv.second.peak, std::min(kv.second.frame, kPeakMax));
            kv.second.frame = 0;
        }
        if (!fill || !light || g_refill_busy || g_pool_state != 1 || !g_pool_dev || (++tick & 1)) return;
        // The kinds within the budget, smallest first; the first one short of its peak.
        std::vector<std::pair<PoolKey, uint32_t>> order;
        order.reserve(g_pool_demand.size());
        for (const auto& kv : g_pool_demand) if (kv.second.peak) order.emplace_back(kv.first, kv.second.peak);
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first.size < b.first.size; });
        uint64_t budget = 0;
        for (const auto& [k, peak] : order) {
            budget += k.size * peak;
            if (budget > kPoolCap) break;
            if (g_pool_free.count(k) < peak) {
                if (g_pool_bytes + k.size > kPoolCap) break;
                g_refill_key = k;
                queue = true;
                break;
            }
        }
        if (queue) g_refill_busy = true;
    }
    if (!queue) return;
    if (lsw_heap_free_mb() < kRefillMinFreeMb) {
        std::lock_guard<std::mutex> lk(g_pool_mtx);
        g_refill_busy = false;
        return;
    }
    lsw_glthread_call(refill_job, nullptr);
}

// log81: GPU submits. Runs 82-83: freezes of 1.9 and 3.6 s with Mesa's GL thread blocked in nvGpuChannelKickoff (88 % of its samples)
// and the GPU load reading 0 %. Counts every submit and its time; one of 100 ms or more prints [GPUSUBMIT] with the channel's
// error notification and error info, which say whether the GPU faulted (a fault would point at a buffer freed too early).
uint64_t g_kick_n = 0, g_kick_ns = 0, g_kick_slow = 0, g_kick_max = 0;
uint64_t g_kick_long = 0, g_kick_long_ns = 0;   // build 265: submits of 100 ms or more (LSWTCS_CORE3AB phases)   // GL thread (one channel per pushbuf; benign races)
extern "C" Result __real_nvGpuChannelKickoff(NvGpuChannel* c);
// Build 268 (LSWTCS_KICKWATCH, default on; =0 off): console 265p/267p lose 40-78 s a session in submits stuck 0.5-15 s inside the
// ioctl (hwprof: the svc under nvIoctl2), the CPU nearly idle. Is the GPU still busy with earlier work (its ring full), or is the
// service slow? A watchdog thread looks at every kick in progress each 100 ms; one running 400 ms (and again at 2 s) prints
// [KICKWATCH] with, for each of our channels, whether the GPU has passed its last submitted fence (nvFenceWait with 0) and how
// long that query itself took (a slow query = the service itself is slow to answer anyone).
namespace kickwatch {
struct Slot { std::atomic<uint64_t> t0{0}; std::atomic<NvGpuChannel*> ch{nullptr}; std::atomic<uint32_t> reported{0}; };
Slot g_slots[8];
std::atomic<int> g_nslots{0};
struct Chan { NvGpuChannel* ch; NvFence last; uint64_t kicks; };
std::mutex g_mtx;
std::vector<Chan> g_chans;
thread_local int t_slot = -1;
bool on() { static const bool v = [] { const char* e = getenv("LSWTCS_KICKWATCH"); return !(e && e[0] == '0'); }(); return v; }
void report(int si, uint64_t age_ns, uint32_t nth) {
    std::vector<Chan> chans;
    { std::lock_guard<std::mutex> lk(g_mtx); chans = g_chans; }
    char buf[1024]; int k = 0;
    for (const Chan& c : chans) {
        if (k > 900) break;
        NvFence f = c.last;
        const uint64_t q0 = armTicksToNs(armGetSystemTick());
        const Result r = nvFenceWait(&f, 0);
        const uint64_t q = armTicksToNs(armGetSystemTick()) - q0;
        k += snprintf(buf + k, sizeof buf - k, " | ch sp %u val %u %s (query %.1f ms, %llu kicks)", f.id, f.value, R_SUCCEEDED(r) ? "done" : "pending",
                      q / 1e6, (unsigned long long)c.kicks);
    }
    NvGpuChannel* ch = g_slots[si].ch.load();
    std::printf("[KICKWATCH] kick on channel sp %u running %.0f ms (report %u)%s\n", ch ? ch->fence.id : 0u, age_ns / 1e6, nth, buf);
    std::fflush(stdout);
}
void watch_main(void*) {
    static int lines = 0;
    for (;;) {
        svcSleepThread(100000000ll);
        const uint64_t now = armTicksToNs(armGetSystemTick());
        const int n = g_nslots.load();
        for (int i = 0; i < n; ++i) {
            const uint64_t t0 = g_slots[i].t0.load();
            if (!t0 || now < t0) continue;
            const uint64_t age = now - t0;
            const uint32_t rep = g_slots[i].reported.load();
            if ((rep == 0 && age >= 400000000ull) || (rep == 1 && age >= 2000000000ull)) {
                g_slots[i].reported.store(rep + 1);
                if (lines++ < 200) report(i, age, rep + 1);
            }
        }
    }
}
void start_once() {
    static std::once_flag once;
    std::call_once(once, [] {
        static Thread t;
        if (R_SUCCEEDED(threadCreate(&t, watch_main, nullptr, nullptr, 0x10000, 0x2C, 2))) threadStart(&t);
        std::printf("[KICKWATCH] on: stuck submits (400 ms+) report every channel's last fence (LSWTCS_KICKWATCH=0 off)\n");
        std::fflush(stdout);
    });
}
void begin(NvGpuChannel* c) {
    if (t_slot < 0) {
        const int i = g_nslots.fetch_add(1);
        t_slot = i < 8 ? i : 8;
        if (i >= 8) g_nslots.store(8);
    }
    if (t_slot >= 8) return;
    g_slots[t_slot].ch.store(c);
    g_slots[t_slot].reported.store(0);
    g_slots[t_slot].t0.store(armTicksToNs(armGetSystemTick()));
}
void end(NvGpuChannel* c) {
    if (t_slot >= 0 && t_slot < 8) g_slots[t_slot].t0.store(0);
    if (!c) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    for (Chan& x : g_chans) if (x.ch == c) { x.last = c->fence; ++x.kicks; return; }
    if (g_chans.size() < 16) g_chans.push_back({c, c->fence, 1});
}
}  // namespace kickwatch
extern "C" Result __wrap_nvGpuChannelKickoff(NvGpuChannel* c) {
    const uint32_t entries = c ? c->num_entries : 0;
    const bool kw = kickwatch::on();
    if (kw) { kickwatch::start_once(); kickwatch::begin(c); }
    const uint64_t t0 = armTicksToNs(armGetSystemTick());
    const Result rc = __real_nvGpuChannelKickoff(c);
    const uint64_t ns = armTicksToNs(armGetSystemTick()) - t0;
    if (kw) kickwatch::end(c);
    ++g_kick_n;
    g_kick_ns += ns;
    if (ns >= 16000000) ++g_kick_slow;
    if (ns > g_kick_max) g_kick_max = ns;
    if (ns >= 100000000) {
        ++g_kick_long;
        g_kick_long_ns += ns;
        static uint32_t logged = 0;
        if (logged++ < 300) {   // build 268: 50 -> 300 (267p's 26-minute session hit the 50 cap)
            NvNotification note{};
            NvError err{};
            // Run 128 (LOTR, emulator): a slow kickoff reached nvioctlChannel_GetErrorInfo (nvhost-gpu 0x80804816), which Ryubing does not
            // implement: NvIoctlNotImplementedException killed the emulator at 45 s. Hardware-only diagnostic now: LSWTCS_KICKERR=1.
            static const bool kickerr = [] { const char* e = getenv("LSWTCS_KICKERR"); return e && e[0] == '1'; }();
            const Result rn = kickerr ? nvGpuChannelGetErrorNotification(c, &note) : 0;
            const Result re = kickerr ? nvGpuChannelGetErrorInfo(c, &err) : 0;
            std::printf("[GPUSUBMIT] kickoff took %.1f ms (rc 0x%X, %u entries, syncpoint %u value %u+%u) | error notification rc 0x%X "
                        "type %u info16 %u status 0x%X | error info rc 0x%X type %u info %08X %08X %08X %08X\n",
                        ns / 1e6, rc, entries, c->fence.id, c->fence.value, c->fence_incr, rn, note.info32, note.info16, note.status,
                        re, err.type, err.info[0], err.info[1], err.info[2], err.info[3]);
            std::fflush(stdout);
        }
    }
    lsw_bo_defer_poll();   // build 264: release held buffers the GPU is done with
    return rc;
}
extern "C" void lsw_gpu_kick_long_stats(uint64_t* n, uint64_t* ns) { *n = g_kick_long; *ns = g_kick_long_ns; }
extern "C" void lsw_gpu_kick_stats(uint64_t* n, uint64_t* ns, uint64_t* slow, uint64_t* max_ns) {
    *n = g_kick_n; *ns = g_kick_ns; *slow = g_kick_slow; *max_ns = g_kick_max;
}

extern "C" int __wrap_nouveau_bo_new(nouveau_device* d, uint32_t flags, uint32_t align, uint64_t size,
                                      nouveau_bo_config* config, nouveau_bo** out) {
    const bool pooled = out && pool_wanted() && pool_eligible(flags, size, config);
    PoolKey key{};
    if (pooled) {
        key = {(size + 0xFFF) & ~uint64_t(0xFFF), flags, align < 0x1000 ? 0x1000u : align, config->nvc0.memtype, config->nvc0.tile_mode};
        nouveau_bo* got = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_pool_mtx);
            ++g_pool_demand[key].frame;
            if (!g_pool_dev) g_pool_dev = d;
            auto it = g_pool_free.find(key);
            if (it != g_pool_free.end()) { got = it->second; g_pool_free.erase(it); g_pool_bytes -= key.size; ++g_pool_hits; }
            else ++g_pool_misses;
        }
        if (got) {   // still holds the one reference the pool kept
            static bool first = true;
            if (first) { first = false; std::printf("[BOPOOL] first texture storage reused (%llu KB)\n", (unsigned long long)(key.size >> 10)); }
            *out = got;
            return 0;
        }
    }
    // A render target of states Z and J: a big-page mapping, as deko3d gives compressed images. Horizon may otherwise map a compressed kind without compression.
    if ((lsw_nvc0_rt_compress & 1) && config) {
        align = 0x20000;
        size = (size + 0x1FFFF) & ~uint64_t(0x1FFFF);
        printf("[BOKIND] render target kind 0x%02X, %llu KB, aligned 128 KB\n", unsigned(config->nvc0.memtype), (unsigned long long)(size >> 10));
    }
    const int rc = __real_nouveau_bo_new(d, flags, align, size, config, out);
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (!rc && out && *out) {
        // A new buffer at an address the pool knew means libdrm freed the old one without passing here: forget it.
        bool track = false;
        {
            std::lock_guard<std::mutex> lk(g_pool_mtx);
            if (pooled && g_pool_state < 0) {
                g_pool_state = pool_layout_ok(*out) ? 1 : 0;
                std::printf("[BOPOOL] texture storage pool %s (libdrm private layout %s)\n", g_pool_state ? "on" : "OFF",
                            g_pool_state ? "as expected" : "differs");
            }
            track = pooled && g_pool_state == 1;
            if (track) g_pool_owned[*out] = key; else g_pool_owned.erase(*out);
        }
        if (stale_hooks()) stale_note_created(*out, align, size, reinterpret_cast<uintptr_t>(__builtin_frame_address(0)));
        Observe([&] { g_ledger.Created(reinterpret_cast<uintptr_t>(*out), reinterpret_cast<uintptr_t>(d), Read(reinterpret_cast<uintptr_t>(*out)), Here(caller)); });
    }
    return rc;
}
extern "C" int __wrap_nouveau_bo_name_ref(nouveau_device* d, uint32_t name, nouveau_bo** out) {
    const int rc = __real_nouveau_bo_name_ref(d, name, out);
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (!rc && out && *out) { std::lock_guard<std::mutex> lk(g_pool_mtx); g_pool_owned.erase(*out); }   // log78 pool: not a pooled buffer
    if (!rc && out && *out) Observe([&] { g_ledger.Created(reinterpret_cast<uintptr_t>(*out), reinterpret_cast<uintptr_t>(d), Read(reinterpret_cast<uintptr_t>(*out)), Here(caller)); });
    return rc;
}
// ---- LOTR build 264 (8 December 2026): buffer frees that do not wait for the GPU (LSWTCS_BODEFER=0 turns it off) ----
// Console session of 263p: in its first minute the render thread had ~1,600 profile samples (about 14 s) inside
// nouveau_buffer_destroy -> nouveau_bo_ref -> nvFenceWait(-1): libdrm_nouveau on the Switch waits, in the last reference's
// release, until the GPU is done with the buffer (no kernel keeps it alive as on a PC). Mesa frees buffers as soon as their
// fence is flushed, so each free during a level load drained the GPU while the CPU sat idle; the load hitches (MapBufferRange
// waiting 9.2 and 5.2 s for Mesa's GL thread) were mostly that. Now the last reference of a buffer the GPU still uses is kept on a
// list with its fence, and released by a later submit's poll (nvFenceWait with 0, as libdrm's own NOBLOCK wait) once the GPU is
// done: the same release, later, on whichever thread submits. Holding the reference is also safe against a stale bufctx entry
// (it raises the count instead of reaching a freed block). Bounded: past 160 MB held, or with less than 256 MB of heap free, a
// free waits as before. Not used while the BO checker or LSWTCS_BOSTALE diagnostics are on (TEXTKEEP is fine).
namespace {
struct DeferBo { nouveau_bo* bo; uint64_t size; };
std::mutex g_def_mtx;
std::vector<DeferBo> g_def;            // under g_def_mtx, oldest first (fences retire roughly in order)
size_t g_def_head = 0;                 // under g_def_mtx: entries before it are released
uint64_t g_def_bytes = 0, g_def_peak = 0, g_def_n = 0, g_def_released = 0, g_def_waited = 0;
uint64_t g_def_last_poll = 0, g_def_last_log = 0;
constexpr uint64_t kDeferCap = 160ull << 20;
constexpr uint32_t kDeferMinFreeMb = 256;
// 1 (default): only buffers the GPU still uses; 2 (test): every submitted buffer, so the emulator (whose fences have always passed
// by the time Mesa frees) runs the list and the release path; 0: off.
int defer_mode() {
    static const int mode = [] {
        const char* e = getenv("LSWTCS_BODEFER");
        const int v = e && e[0] == '0' ? 0 : e && e[0] == '2' ? 2 : 1;
        std::printf("[BODEFER] buffer frees %s (LSWTCS_BODEFER=%d)\n",
                    v == 0 ? "wait for the GPU (off)" : v == 2 ? "all deferred (test)" : "deferred until the GPU is done", v);
        return v;
    }();
    return mode;
}
bool defer_wanted() {
    // Run 482: TEXTKEEP (bit 2, on in every console and test profile) is compatible: it only acts when the code-segment resize drops
    // the screen's reference, and the pushbuf still holds one then (count 2 or more), so that release is never deferred. The
    // diagnostics (bits 0-1) and the BO checker want every release where it happens.
    return defer_mode() && !(stale_hooks() & 3) && !g_ledger.enabled.load(std::memory_order_relaxed);
}
// true: the GPU is done with it (the fence is cleared so libdrm's release does not ask again).
bool fence_done(BoPriv* p) {
    if (int32_t(p->fence.id) < 0) return true;
    if (R_FAILED(nvFenceWait(&p->fence, 0))) return false;
    p->fence.id = UINT32_MAX;
    p->fence.value = 0;
    return true;
}
// Releases the oldest held buffers the GPU is done with. Called after each submit and from each deferred free; at most one
// poll of a busy fence each 0.5 ms (a busy check is three service calls).
void defer_reap(bool force_check) {
    for (int i = 0; i < 32; ++i) {
        nouveau_bo* bo = nullptr;
        uint64_t size = 0;
        {
            std::lock_guard<std::mutex> lk(g_def_mtx);
            if (g_def_head >= g_def.size()) {
                g_def.clear();
                g_def_head = 0;
                return;
            }
            const uint64_t now = armGetSystemTick();
            if (!force_check && i == 0 && now - g_def_last_poll < armNsToTicks(500000)) return;
            g_def_last_poll = now;
            BoPriv* p = reinterpret_cast<BoPriv*>(g_def[g_def_head].bo);
            if (!fence_done(p)) return;
            bo = g_def[g_def_head].bo;
            size = g_def[g_def_head].size;
            ++g_def_head;
            g_def_bytes -= size;
            ++g_def_released;
            if (g_def_head >= 4096 && g_def_head * 2 >= g_def.size()) {   // a steady stream never empties the list
                g_def.erase(g_def.begin(), g_def.begin() + g_def_head);
                g_def_head = 0;
            }
        }
        nouveau_bo* q = bo;
        __real_nouveau_bo_ref(nullptr, &q);   // the held reference; libdrm deletes it (or a stale entry still counts it)
    }
}
void defer_log() {
    const uint64_t now = armGetSystemTick();
    if (now - g_def_last_log < armNsToTicks(30000000000ull)) return;
    g_def_last_log = now;
    std::printf("[BODEFER] held %llu frees (%llu released after the GPU, %llu waited: cap or low heap), now %zu / %.1f MB, peak %.1f MB\n",
                (unsigned long long)g_def_n, (unsigned long long)g_def_released, (unsigned long long)g_def_waited,
                g_def.size() - g_def_head, g_def_bytes / 1048576.0, g_def_peak / 1048576.0);
}
// true: the last reference of `last` is now held on the list (the caller must not release it).
bool defer_free(nouveau_bo* last) {
    BoPriv* p = reinterpret_cast<BoPriv*>(last);
    if (__atomic_load_n(&p->refcnt, __ATOMIC_ACQUIRE) != 1) return false;
    if (int32_t(p->fence.id) < 0) return false;   // never submitted, or already waited: the release will not wait
    if (defer_mode() != 2 && fence_done(p)) return false;
    const uint64_t size = last->size;
    {
        std::lock_guard<std::mutex> lk(g_def_mtx);
        if (g_def_bytes + size > kDeferCap || lsw_heap_free_mb() < kDeferMinFreeMb) { ++g_def_waited; return false; }
        g_def.push_back({last, size});
        g_def_bytes += size;
        if (g_def_bytes > g_def_peak) g_def_peak = g_def_bytes;
        ++g_def_n;
        defer_log();
    }
    return true;
}
} // namespace
extern "C" void lsw_bo_defer_poll() {   // after each submit
    if (__atomic_load_n(&g_def_n, __ATOMIC_RELAXED)) defer_reap(false);
}

extern "C" void __wrap_nouveau_bo_ref(nouveau_bo* bo, nouveau_bo** out) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (out && *out && *out != bo && defer_wanted() && defer_free(*out)) {   // build 264: held, released after the GPU
        if (bo) { nouveau_bo* taken = nullptr; __real_nouveau_bo_ref(bo, &taken); }   // +1 on the new one, nothing released
        *out = bo;
        defer_reap(false);
        return;
    }
    if (out && *out && *out != bo && g_pool_state == 1 && pool_wanted()) {   // log78 pool: the last reference of a pooled buffer
        nouveau_bo* const last = *out;
        PoolKey key{};
        bool owned;
        {
            std::lock_guard<std::mutex> lk(g_pool_mtx);
            auto it = g_pool_owned.find(last);
            owned = it != g_pool_owned.end();
            if (owned) key = it->second;
        }
        if (owned && __atomic_load_n(&reinterpret_cast<BoPriv*>(last)->refcnt, __ATOMIC_ACQUIRE) == 1) {
            nouveau_bo* taken = nullptr;
            if (bo) __real_nouveau_bo_ref(bo, &taken);   // +1 on the new one, nothing released
            *out = bo;
            pool_release(last, key);
            return;
        }
    }
    nouveau_bo* previous = nullptr;
    if (g_ledger.enabled.load(std::memory_order_acquire)) {
        previous = out ? *out : nullptr;
        Access(bo, Op::Reference, caller, reinterpret_cast<uintptr_t>(out));
        if (previous != bo) Access(previous, Op::Reference, caller, reinterpret_cast<uintptr_t>(out));
    }
    if (stale_hooks()) {
        BoStaleState st;
        stale_ref_before(bo, out, reinterpret_cast<uintptr_t>(__builtin_frame_address(0)), st);
        __real_nouveau_bo_ref(bo, out);
        stale_ref_after(st);
    } else {
        __real_nouveau_bo_ref(bo, out);
    }
    if (bo || previous) Observe([&] { g_ledger.Note(reinterpret_cast<uintptr_t>(bo ? bo : previous), Op::ReferenceDone,
                                                  Here(caller, reinterpret_cast<uintptr_t>(out))); });
}
extern "C" int __wrap_nouveau_bo_map(nouveau_bo* bo, uint32_t access, nouveau_client* client) {
    Access(bo, Op::Map, reinterpret_cast<uintptr_t>(__builtin_return_address(0)), reinterpret_cast<uintptr_t>(client));
    return __real_nouveau_bo_map(bo, access, client);
}
extern "C" int __wrap_nouveau_bo_wait(nouveau_bo* bo, uint32_t access, nouveau_client* client) {
    Access(bo, Op::Wait, reinterpret_cast<uintptr_t>(__builtin_return_address(0)), reinterpret_cast<uintptr_t>(client));
    return __real_nouveau_bo_wait(bo, access, client);
}

// ---- LOTR 4 December 2026: stale buffer references (LSWTCS_BOSTALE, LSWTCS_TEXTKEEP; see the note above BoStaleState) ----
// Mesa's code segment resize (nvc0_screen.c, hidden but linked statically; weak so a build without it still links).
extern "C" int nvc0_screen_resize_text_area(void*, uint64_t) __attribute__((weak));
extern "C" {
nouveau_bufref* __real_nouveau_bufctx_refn(nouveau_bufctx*, int, nouveau_bo*, uint32_t);
void __real_nouveau_bufctx_del(nouveau_bufctx**);
int __real_nouveau_pushbuf_validate(nouveau_pushbuf*);
int __real_nouveau_pushbuf_kick(nouveau_pushbuf*, nouveau_object*);
int __real_nouveau_pushbuf_space(nouveau_pushbuf*, uint32_t, uint32_t, uint32_t);
int __real_nouveau_pushbuf_refn(nouveau_pushbuf*, struct nouveau_pushbuf_refn*, int);
int __wrap_nouveau_pushbuf_kick(nouveau_pushbuf*, nouveau_object*);
}
namespace {
constexpr uint32_t kChain = 8;
struct Chain { uint32_t n = 0; uintptr_t ret[kChain] = {}; };
struct StaleBo {
    uint64_t gen = 0, size = 0, created_seq = 0, deleted_seq = 0, deleted_tick = 0;
    uint32_t align = 0, created_thread = 0, deleted_thread = 0;
    bool live = false, text = false;
    Chain created, deleted;
};
struct StaleIns { uintptr_t bctx = 0, bo = 0; int bin = 0; uint32_t flags = 0, thread = 0; uint64_t gen = 0, seq = 0; Chain who; };
struct Kept { nouveau_bo* bo; uint64_t replay; };
std::mutex g_st_mtx;
std::unordered_map<uintptr_t, StaleBo> g_st_bos;        // BO address -> its latest life
std::unordered_map<uintptr_t, StaleIns> g_st_refs;      // nouveau_bufref Mesa got from nouveau_bufctx_refn -> its latest use
std::unordered_map<uintptr_t, uint64_t> g_st_reported;  // bufref -> the entry seq already reported
std::vector<Kept> g_st_kept;                            // LSWTCS_TEXTKEEP
uint64_t g_st_seq = 0, g_st_gen = 0, g_st_replay = 0;
uint32_t g_st_reports = 0, g_st_listed = 0, g_st_derefs = 0;
nouveau_pushbuf* g_st_resize_push = nullptr;
// The window after a resize: from the old segment's release to the validate of the bufctx whose entry still names it. A
// submit (kick) inside it deletes the old segment while the entry lists it; the validate then takes it back (the crash).
struct Window { bool open = false; uintptr_t bctx = 0, bo = 0; uint32_t* cur = nullptr; uint64_t left = 0, kicks = 0, replay = 0; };
Window g_st_win;
uint64_t g_st_windows = 0, g_st_windows_hit = 0;
thread_local uintptr_t t_stack_lo = 0, t_stack_hi = 0;
constexpr uint32_t kStaleReports = 24, kListedReports = 60;
constexpr uint64_t kKeepReplays = 120;

uintptr_t img_base() { return reinterpret_cast<uintptr_t>(&_start); }
bool in_resize(uintptr_t a) {
    const uintptr_t f = reinterpret_cast<uintptr_t>(&nvc0_screen_resize_text_area);
    return f && a > f && a < f + 0x180;   // 0x174 bytes in build 219
}
// Frame-record walk (x29 chain) from a frame of ours, bounded by this thread's stack mapping.
void capture(Chain& c, uintptr_t fp) {
    if (!t_stack_hi) {
        MemoryInfo mi{};
        u32 pi = 0;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, fp)) && (mi.perm & Perm_R)) { t_stack_lo = mi.addr; t_stack_hi = mi.addr + mi.size; }
        else t_stack_hi = 1;
    }
    c.n = 0;
    while (c.n < kChain && fp >= t_stack_lo && fp + 16 <= t_stack_hi && !(fp & 7)) {
        const uintptr_t* f = reinterpret_cast<const uintptr_t*>(fp);
        c.ret[c.n++] = f[1];
        if (f[0] <= fp) break;
        fp = f[0];
    }
}
int put_chain(char* p, size_t cap, const Chain& c) {
    size_t n = 0;
    for (uint32_t i = 0; i < c.n && n + 1 < cap; ++i) {
        const int w = std::snprintf(p + n, cap - n, " +%llX", (unsigned long long)(c.ret[i] - img_base()));
        if (w < 0) break;
        n += size_t(w);
    }
    return int(std::min(n, cap ? cap - 1 : 0));
}
int32_t refcnt_of(const nouveau_bo* bo) {
    return __atomic_load_n(&reinterpret_cast<const BoPriv*>(bo)->refcnt, __ATOMIC_ACQUIRE);
}
double ms_ago(uint64_t tick) { return tick ? armTicksToNs(armGetSystemTick() - tick) / 1e6 : -1.0; }
void emit(const char* text) {
    if (!text[0]) return;
    std::fputs(text, stdout);
    std::fflush(stdout);
    char path[96];
    lsw_log_path(path, sizeof path, "bostale.log");
    if (FILE* f = std::fopen(path, "a")) { std::fputs(text, f); std::fclose(f); }
}
// Appends to a report buffer; never overruns it.
struct Out {
    char buf[4096];
    size_t n = 0;
    Out() { buf[0] = 0; }
    void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        if (n + 1 >= sizeof buf) return;
        va_list ap;
        va_start(ap, fmt);
        const int w = std::vsnprintf(buf + n, sizeof buf - n, fmt, ap);
        va_end(ap);
        if (w > 0) n = std::min(sizeof buf - 1, n + size_t(w));
    }
    void chain(const Chain& c) { if (n + 1 < sizeof buf) n += size_t(put_chain(buf + n, sizeof buf - n, c)); }
};
// Caller owns g_st_mtx. The BO's deletion: the second one prints; a first one marks it and lists bufctx entries still naming it.
void note_delete_locked(uintptr_t b, const Chain& c, Out& out) {
    const uint32_t me = threadGetCurHandle();
    auto it = g_st_bos.find(b);
    if (it != g_st_bos.end() && !it->second.live && it->second.deleted_seq) {
        const StaleBo& s = it->second;
        out.add("[BOSTALE] second delete of bo %p%s (gen %llu) now, thread %X, in", reinterpret_cast<void*>(b),
                s.text ? " (code segment)" : "", (unsigned long long)s.gen, me);
        out.chain(c);
        out.add(" | first deleted seq %llu, thread %X, %.1f ms ago, in", (unsigned long long)s.deleted_seq, s.deleted_thread,
                ms_ago(s.deleted_tick));
        out.chain(s.deleted);
        out.add(" | created thread %X, size %llu align %X, in", s.created_thread, (unsigned long long)s.size, s.align);
        out.chain(s.created);
        out.add("\n");
        return;
    }
    StaleBo& s = g_st_bos[b];
    s.live = false;
    s.deleted_seq = ++g_st_seq;
    s.deleted_thread = me;
    s.deleted_tick = armGetSystemTick();
    s.deleted = c;
    if (s.text) {
        out.add("[BOTEXT] code segment %p (gen %llu, %llu KB) deleted, thread %X, replay %llu, in", reinterpret_cast<void*>(b),
                (unsigned long long)s.gen, (unsigned long long)(s.size >> 10), me, (unsigned long long)g_st_replay);
        out.chain(c);
        out.add("\n");
    }
    // Entries made for this life of the BO that are still on a bufctx list (a reset entry links to itself).
    for (const auto& kv : g_st_refs) {
        const StaleIns& in = kv.second;
        if (in.bo != b || in.gen != s.gen) continue;
        const nouveau_bufref* r = reinterpret_cast<const nouveau_bufref*>(kv.first);
        if (uintptr_t(r->bo) != b || r->thead.next == &r->thead) continue;
        if (g_st_listed >= kListedReports && !s.text) continue;
        ++g_st_listed;
        out.add("[BOLISTED] bo %p%s deleted while bufctx %p bin %d still lists it (entry %p seq %llu, thread %X, made in",
                reinterpret_cast<void*>(b), s.text ? " (code segment)" : "", reinterpret_cast<void*>(in.bctx), in.bin,
                reinterpret_cast<const void*>(r), (unsigned long long)in.seq, in.thread);
        out.chain(in.who);
        out.add(")\n");
    }
}
// Before libdrm acquires a bufctx's entries: any entry whose BO is deleted, or was deleted and made again since the entry.
void scan(nouveau_pushbuf* push, const char* where, uintptr_t fp) {
    nouveau_bufctx* bctx = push ? push->bufctx : nullptr;
    if (!bctx) return;
    Out out;
    Chain now;
    bool have_now = false;
    {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        const nouveau_list* heads[2] = {&bctx->pending, &bctx->current};
        for (int l = 0; l < 2; ++l) {
            const nouveau_list* head = heads[l];
            int guard = 0;
            for (const nouveau_list* it = head->next; it && it != head && guard < 8192; it = it->next, ++guard) {
                const nouveau_bufref* r = reinterpret_cast<const nouveau_bufref*>(it);
                const uintptr_t b = uintptr_t(r->bo);
                if (!b) continue;
                auto bi = g_st_bos.find(b);
                if (bi == g_st_bos.end()) continue;
                const StaleBo& s = bi->second;
                auto ri = g_st_refs.find(uintptr_t(r));
                const StaleIns* in = (ri != g_st_refs.end() && ri->second.bo == b) ? &ri->second : nullptr;
                const int32_t rc = refcnt_of(r->bo);
                if (s.live && (!in || in->gen == s.gen) && rc > 0) continue;
                uint64_t& done = g_st_reported[uintptr_t(r)];
                const uint64_t key = in ? in->seq : ~0ull;
                if (done == key || g_st_reports >= kStaleReports) continue;
                done = key;
                ++g_st_reports;
                if (!have_now) { capture(now, fp); have_now = true; }
                out.add("[BOSTALE] %s: bufctx %p %s list, entry %p -> bo %p%s refcnt %d device %p | thread %X, replay %llu, in", where,
                        reinterpret_cast<void*>(bctx), l ? "current" : "pending", reinterpret_cast<const void*>(r),
                        reinterpret_cast<void*>(b), s.text ? " (code segment)" : "", rc, reinterpret_cast<void*>(r->bo->device),
                        threadGetCurHandle(), (unsigned long long)g_st_replay);
                out.chain(now);
                if (in) {
                    out.add(" | entry: bin %d flags %X for gen %llu, seq %llu, thread %X, made in", in->bin, in->flags,
                            (unsigned long long)in->gen, (unsigned long long)in->seq, in->thread);
                    out.chain(in->who);
                } else out.add(" | entry: not seen made");
                out.add(" | bo: gen %llu %s", (unsigned long long)s.gen, s.live ? "live (made again)" : "deleted");
                if (s.deleted_seq) {
                    out.add(", last deleted seq %llu, thread %X, %.1f ms ago, in", (unsigned long long)s.deleted_seq, s.deleted_thread,
                            ms_ago(s.deleted_tick));
                    out.chain(s.deleted);
                }
                out.add(" | created seq %llu, thread %X, size %llu align %X, in", (unsigned long long)s.created_seq, s.created_thread,
                        (unsigned long long)s.size, s.align);
                out.chain(s.created);
                out.add("\n");
            }
        }
    }
    emit(out.buf);
}
} // namespace

static int stale_init() {
    static const int mode = [] {
        int m = 0;
        if (const char* e = getenv("LSWTCS_BOSTALE")) { if (e[0] == '1') m |= 1; else if (e[0] == '2') m |= 3; }
        if (const char* e = getenv("LSWTCS_TEXTKEEP")) { if (e[0] == '1') m |= 4; }
        if (m) {
            std::printf("[BOSTALE] armed: mode %d (1 stale-entry diagnostics, 2 forced kick after a code segment resize, 4 TEXTKEEP); "
                        "resize_text_area at +%llX\n", m,
                        (unsigned long long)(reinterpret_cast<uintptr_t>(&nvc0_screen_resize_text_area) - img_base()));
            std::fflush(stdout);
        }
        return m;
    }();
    __atomic_store_n(&g_st_mode, mode, __ATOMIC_RELAXED);
    return mode;
}
static void stale_note_created(nouveau_bo* bo, uint32_t align, uint64_t size, uintptr_t fp) {
    if (!(stale_hooks() & 1)) return;
    const uintptr_t caller = reinterpret_cast<const uintptr_t*>(fp)[1];
    Chain c;
    capture(c, fp);
    Out out;
    {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        StaleBo& s = g_st_bos[uintptr_t(bo)];
        s = StaleBo{};
        s.gen = ++g_st_gen;
        s.live = true;
        s.text = in_resize(caller);
        s.size = size;
        s.align = align;
        s.created_seq = ++g_st_seq;
        s.created_thread = threadGetCurHandle();
        s.created = c;
        if (s.text) {
            out.add("[BOTEXT] new code segment %p (gen %llu, %llu KB), thread %X, replay %llu, in", reinterpret_cast<void*>(bo),
                    (unsigned long long)s.gen, (unsigned long long)(size >> 10), s.created_thread, (unsigned long long)g_st_replay);
            out.chain(c);
            out.add("\n");
        }
    }
    emit(out.buf);
}
static void stale_note_delete(nouveau_bo* bo, uintptr_t fp) {
    if (!(stale_hooks() & 1)) return;
    Chain c;
    capture(c, fp);
    Out out;
    {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        note_delete_locked(uintptr_t(bo), c, out);
    }
    emit(out.buf);
}
static void stale_ref_before(nouveau_bo* bo, nouveau_bo** out, uintptr_t fp, BoStaleState& st) {
    const int mode = stale_hooks();
    const uintptr_t caller = reinterpret_cast<const uintptr_t*>(fp)[1];
    nouveau_bo* const prev = out ? *out : nullptr;
    Out msg;
    if (prev && prev != bo && in_resize(caller)) {   // nvc0_screen_resize_text_area: nouveau_bo_ref(NULL, &screen->text)
        st.resized_old = prev;
        st.kick = (mode & 2) && g_st_resize_push;
        if (mode & 4) {   // TEXTKEEP: one more reference, dropped kKeepReplays replays later (stale_frame)
            nouveau_bo* k = nullptr;
            __real_nouveau_bo_ref(prev, &k);
            std::lock_guard<std::mutex> lk(g_st_mtx);
            g_st_kept.push_back({prev, g_st_replay});
        }
        if (mode & 1) {
            nouveau_pushbuf* push = g_st_resize_push;
            std::lock_guard<std::mutex> lk(g_st_mtx);
            // The bufctx entries that still name the old segment (made before the resize, no reference of their own).
            const auto si = g_st_bos.find(uintptr_t(prev));
            const uint64_t gen = si != g_st_bos.end() ? si->second.gen : 0;
            uintptr_t listed_bctx = 0;
            int listed_bin = -1, listed = 0;
            for (const auto& kv : g_st_refs) {
                const StaleIns& in = kv.second;
                const nouveau_bufref* r = reinterpret_cast<const nouveau_bufref*>(kv.first);
                if (in.bo != uintptr_t(prev) || in.gen != gen || uintptr_t(r->bo) != in.bo || r->thead.next == &r->thead) continue;
                ++listed;
                listed_bctx = in.bctx;
                listed_bin = in.bin;
            }
            const uint64_t left = push ? uint64_t(push->end - push->cur) * 4 : 0;
            msg.add("[BOTEXT] resize drops old code segment %p (refcnt %d before; %s%s), listed by %d entr%s (bufctx %p bin %d), "
                    "pushbuf %llu KB left, thread %X, replay %llu\n",
                    reinterpret_cast<void*>(prev), refcnt_of(prev), (mode & 4) ? "kept" : "not kept",
                    st.kick ? ", forced kick next" : "", listed, listed == 1 ? "y" : "ies", reinterpret_cast<void*>(listed_bctx),
                    listed_bin, (unsigned long long)(left >> 10), threadGetCurHandle(), (unsigned long long)g_st_replay);
            if (listed && push) {
                g_st_win = Window{true, listed_bctx, uintptr_t(prev), push->cur, left, g_kick_n, g_st_replay};
                ++g_st_windows;
            }
        }
    }
    if (mode & 1) {
        Chain c;
        bool have = false;
        std::lock_guard<std::mutex> lk(g_st_mtx);
        if (bo) {   // a reference taken on a deleted BO
            auto it = g_st_bos.find(uintptr_t(bo));
            if (it != g_st_bos.end() && !it->second.live && g_st_derefs < kStaleReports) {
                ++g_st_derefs;
                if (!have) { capture(c, fp); have = true; }
                msg.add("[BOSTALE] reference taken on deleted bo %p (refcnt %d), thread %X, in", reinterpret_cast<void*>(bo),
                        refcnt_of(bo), threadGetCurHandle());
                msg.chain(c);
                msg.add(" | deleted seq %llu, thread %X, in", (unsigned long long)it->second.deleted_seq, it->second.deleted_thread);
                msg.chain(it->second.deleted);
                msg.add("\n");
            }
        }
        if (prev && prev != bo && refcnt_of(prev) == 1) {   // this call deletes prev
            if (!have) { capture(c, fp); have = true; }
            note_delete_locked(uintptr_t(prev), c, msg);
        }
    }
    emit(msg.buf);
}
static void stale_ref_after(const BoStaleState& st) {
    if (!st.kick) return;
    nouveau_pushbuf* push = g_st_resize_push;
    emit("[BOTEXT] forced kick after the resize (LSWTCS_BOSTALE=2)\n");
    __wrap_nouveau_pushbuf_kick(push, push->channel);
}
static void stale_frame() {
    std::vector<nouveau_bo*> drop;
    {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        ++g_st_replay;
        for (size_t i = 0; i < g_st_kept.size();) {
            if (g_st_replay >= g_st_kept[i].replay + kKeepReplays) {
                drop.push_back(g_st_kept[i].bo);
                g_st_kept[i] = g_st_kept.back();
                g_st_kept.pop_back();
            } else ++i;
        }
    }
    for (nouveau_bo* b : drop) {
        if (stale_hooks() & 1) {
            char line[160];
            std::snprintf(line, sizeof line, "[BOTEXT] TEXTKEEP releases old code segment %p (refcnt %d before)\n",
                          reinterpret_cast<void*>(b), refcnt_of(b));
            emit(line);
        }
        nouveau_bo* q = b;
        __wrap_nouveau_bo_ref(nullptr, &q);
    }
}

LSW_STALE_COLD static nouveau_bufref* stale_bufctx_refn(nouveau_bufctx* bctx, int bin, nouveau_bo* bo, uint32_t flags) {
    nouveau_bufref* r = __real_nouveau_bufctx_refn(bctx, bin, bo, flags);
    if (!r || !bo) return r;
    Chain c;
    capture(c, reinterpret_cast<uintptr_t>(__builtin_frame_address(0)));
    Out msg;
    {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        StaleIns& in = g_st_refs[uintptr_t(r)];
        in.bctx = uintptr_t(bctx);
        in.bo = uintptr_t(bo);
        in.bin = bin;
        in.flags = flags;
        in.thread = threadGetCurHandle();
        in.seq = ++g_st_seq;
        in.who = c;
        auto it = g_st_bos.find(uintptr_t(bo));
        in.gen = it != g_st_bos.end() ? it->second.gen : 0;
        if (it != g_st_bos.end() && !it->second.live && g_st_derefs < kStaleReports) {
            ++g_st_derefs;
            msg.add("[BOSTALE] bufctx %p bin %d entry made for deleted bo %p, thread %X, in", reinterpret_cast<void*>(bctx), bin,
                    reinterpret_cast<void*>(bo), in.thread);
            msg.chain(c);
            msg.add("\n");
        }
    }
    emit(msg.buf);
    return r;
}
extern "C" nouveau_bufref* __wrap_nouveau_bufctx_refn(nouveau_bufctx* bctx, int bin, nouveau_bo* bo, uint32_t flags) {
    if (__builtin_expect(!(stale_hooks() & 1), 1)) return __real_nouveau_bufctx_refn(bctx, bin, bo, flags);
    return stale_bufctx_refn(bctx, bin, bo, flags);
}
extern "C" void __wrap_nouveau_bufctx_del(nouveau_bufctx** pbctx) {
    if ((stale_hooks() & 1) && pbctx && *pbctx) {
        std::lock_guard<std::mutex> lk(g_st_mtx);
        for (auto it = g_st_refs.begin(); it != g_st_refs.end();) {
            if (it->second.bctx == uintptr_t(*pbctx)) { g_st_reported.erase(it->first); it = g_st_refs.erase(it); }
            else ++it;
        }
    }
    __real_nouveau_bufctx_del(pbctx);
}
LSW_STALE_COLD static void stale_validate(nouveau_pushbuf* push) {
    {
        scan(push, "validate", reinterpret_cast<uintptr_t>(__builtin_frame_address(0)));
        char line[320];
        line[0] = 0;
        {
            std::lock_guard<std::mutex> lk(g_st_mtx);
            if (g_st_win.open && push && uintptr_t(push->bufctx) == g_st_win.bctx) {   // the window closes: this validate takes the entry
                const uint64_t kicks = g_kick_n - g_st_win.kicks;
                if (kicks) ++g_st_windows_hit;
                const long long written = kicks ? -1 : (long long)(push->cur - g_st_win.cur) * 4;
                std::snprintf(line, sizeof line, "[BOTEXT] window closed: %llu submit%s between the resize and this validate%s, %lld bytes "
                              "written (-1: buffer changed), %llu KB were left; windows %llu, with a submit %llu, replay %llu\n",
                              (unsigned long long)kicks, kicks == 1 ? "" : "s", kicks ? " (THE HAZARD: the old segment was submitted away)" : "",
                              written, (unsigned long long)(g_st_win.left >> 10), (unsigned long long)g_st_windows,
                              (unsigned long long)g_st_windows_hit, (unsigned long long)g_st_replay);
                g_st_win.open = false;
            }
        }
        emit(line);
    }
}
LSW_STALE_COLD static void stale_scan(nouveau_pushbuf* push, const char* where) {
    scan(push, where, reinterpret_cast<uintptr_t>(__builtin_frame_address(0)));
}
extern "C" int __wrap_nouveau_pushbuf_validate(nouveau_pushbuf* push) {
    if (__builtin_expect(stale_hooks() & 1, 0)) stale_validate(push);
    return __real_nouveau_pushbuf_validate(push);
}
extern "C" int __wrap_nouveau_pushbuf_kick(nouveau_pushbuf* push, nouveau_object* chan) {
    if (__builtin_expect(stale_hooks() & 1, 0)) stale_scan(push, "kick");
    return __real_nouveau_pushbuf_kick(push, chan);
}
extern "C" int __wrap_nouveau_pushbuf_space(nouveau_pushbuf* push, uint32_t dwords, uint32_t relocs, uint32_t pushes) {
    if (__builtin_expect(stale_hooks() & 1, 0)) stale_scan(push, "space");
    return __real_nouveau_pushbuf_space(push, dwords, relocs, pushes);
}
LSW_STALE_COLD static void stale_pushbuf_refn(nouveau_pushbuf* push, struct nouveau_pushbuf_refn* refs, int nr, uintptr_t caller) {
    {
        const uintptr_t fp = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
        if (in_resize(caller)) g_st_resize_push = push;   // PUSH_REFN of the old code segment
        if (stale_hooks() & 1) {
            Out msg;
            {
                std::lock_guard<std::mutex> lk(g_st_mtx);
                for (int i = 0; i < nr; ++i) {
                    auto it = g_st_bos.find(uintptr_t(refs[i].bo));
                    if (it == g_st_bos.end() || it->second.live || g_st_derefs >= kStaleReports) continue;
                    ++g_st_derefs;
                    Chain c;
                    capture(c, fp);
                    msg.add("[BOSTALE] pushbuf refn of deleted bo %p, thread %X, in", reinterpret_cast<void*>(refs[i].bo),
                            threadGetCurHandle());
                    msg.chain(c);
                    msg.add("\n");
                }
            }
            emit(msg.buf);
        }
    }
}
extern "C" int __wrap_nouveau_pushbuf_refn(nouveau_pushbuf* push, struct nouveau_pushbuf_refn* refs, int nr) {
    if (__builtin_expect(stale_hooks() != 0, 0))
        stale_pushbuf_refn(push, refs, nr, reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    return __real_nouveau_pushbuf_refn(push, refs, nr);
}
