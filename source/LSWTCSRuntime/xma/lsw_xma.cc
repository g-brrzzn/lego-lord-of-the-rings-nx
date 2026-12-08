// Copied from the TCS port (lswtcs-nx), source/LSWTCSRuntime/xma/lsw_xma.cc, on 27 November 2026.
#include "lsw_guest_host_lock.h"
#include "lsw_guest_memory_access.h"
// ── XMA decoder hardware (replaces Xenia's XmaDecoder; the per-context decode is Xenia's
// XmaContextNew, compiled unchanged against xma/shim) ─────────────────────────────────────────
// The 360 decodes XMA in hardware: 320 64-byte contexts in physical memory, whose physical base
// the game reads from MMIO 0x7FEA1800 (ContextArrayAddress). The game's XMA library writes
// bitmasks to Kick (0x7FEA1940+), Lock (0x7FEA1A40+) and Clear (0x7FEA1A80+) registers; those
// stwbrx sites in ppc_recomp.493.cpp call lswtcs_xma_mmio_store (our guest memory has no MMIO
// traps). Kicks decode synchronously (Xenia use_dedicated_xma_thread=false behaviour) and a host
// worker thread keeps decoding enabled contexts afterwards, like Xenia's WorkerThreadMain.
#include <windows.h>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>

#include "xenia/apu/xma_context_new.h"
#include "xenia/memory.h"

extern "C" void dbg_ram(const char* fmt, ...);
extern "C" void lswtcs_sched_snapshot();   // DIAG (kernel_stubs.cpp)
extern "C" __attribute__((weak)) void lsw_walkoff_report() {}   // kernel_stubs.cpp: [WALKOFF]
extern "C" __attribute__((weak)) void lsw_offcore_begin_prio(int) {}   // Switch: platform_switch.cpp
extern "C" __attribute__((weak)) void lsw_prof_register(const char*, int) {}   // Switch: hw_profiler.cpp
extern "C" __attribute__((weak)) int lsw_core3_begin(const char*) { return 0; }   // Switch: platform_switch.cpp (fourth core)

namespace {
constexpr uint32_t kContextCount = 320;
constexpr uint32_t kMmioBase = 0x7FEA0000u;
constexpr uint32_t kRegContextArrayAddress = 0x600, kRegKick = 0x650, kRegLock = 0x690,
                   kRegClear = 0x6A0;

uint8_t* g_xbase = nullptr;
xe::Memory* g_mem = nullptr;
xe::apu::XmaContext* g_ctx[kContextCount] = {};
uint32_t g_first = 0;                 // guest VA of context 0
bool g_used[kContextCount] = {};
std::mutex g_alloc_mx;
// The worker's wakeup is its own, and a kick takes no lock. Runs 10 and 11: a kick that locked anything the worker also holds spent 20 % of the heavy band's
// turn there, first on the mutex of all wait objects, then on an empty lock of this one (disassembly of run 11's samples). A woken thread probably owns the
// mutex before it gets a core, so the guest turn waited for busy core 2. Notifying without the mutex can lose a wakeup in the moment before the worker
// waits; that costs at most the 4 ms timeout.
std::mutex g_wake_mx;
std::condition_variable g_wake_cv;
std::atomic<bool> g_wake_pending{false}, g_worker_waiting{false};
std::atomic<uint64_t> g_fn[8];   // DIAG call counters (lswtcs_fncount)
std::atomic<uint64_t> g_kicks{0}, g_works{0}, g_locks{0}, g_clears{0}, g_other{0};
// A/B state X: a kick only wakes the worker, as the 360's decoder runs beside the CPU, instead of decoding on the thread that
// holds the guest scheduler's turn (run 8: about 18 % of the audio thread's turn in heavy scenes).
std::atomic<bool> g_kick_async{false};
// Build 214: the worker visits only the contexts kicked since its last pass (g_kicked) and samples only the allocated ones
// (g_alloced), as bitmasks. Gameplay 11 (console, hwprof, state yz): the xma thread used 20 % of a core, 94.6 % of it on the
// atomic loads of is_enabled() and is_allocated() across all 320 contexts (two full scans per pass, each context its own heap
// object), with ~5 contexts allocated; decoding itself did not show. A context is enabled only by a kick (Work() disables it),
// so the kick's bit, set after Enable(), covers every context that has work. LSWTCS_XMASCAN=0: the full scans again.
constexpr uint32_t kMaskWords = (kContextCount + 63) / 64;
std::atomic<uint64_t> g_kicked[kMaskWords], g_alloced[kMaskWords];
bool xma_full_scan() {
    static const bool full = [] { const char* e = getenv("LSWTCS_XMASCAN"); return e && e[0] == '0'; }();
    return full;
}
void mask_set(std::atomic<uint64_t>* m, uint32_t i) { m[i >> 6].fetch_or(uint64_t(1) << (i & 63), std::memory_order_release); }
void mask_clear(std::atomic<uint64_t>* m, uint32_t i) { m[i >> 6].fetch_and(~(uint64_t(1) << (i & 63)), std::memory_order_release); }

void wake_worker() {
    g_wake_pending.store(true);
    if (g_worker_waiting.load()) g_wake_cv.notify_one();
}
// Still wakes every 4 ms without a kick: a context waiting for output space has nothing to wake it.
void worker_wait() {
    g_worker_waiting.store(true);
    if (!g_wake_pending.load()) {
        std::unique_lock<std::mutex> lk(g_wake_mx);
        g_wake_cv.wait_for(lk, std::chrono::milliseconds(4), [] { return g_wake_pending.load(); });
    }
    g_worker_waiting.store(false);
    g_wake_pending.store(false);
}


// Run 163 (LOTR diagnostic): per allocated context, the valid bits (DWORD 0 bit 20/21, DWORD 1 bit 31) sampled every loop (~4 ms), counted by edge,
// and every 5 s printed with the offsets. The decoder clears a valid bit when it has used up the buffer; the game's refill sets it again.
uint64_t g_cw[kContextCount], g_ck[kContextCount];                       // Work() calls that did something
uint32_t g_pv[kContextCount]; uint64_t g_rise[kContextCount][3], g_fall[kContextCount][3];
uint32_t ctx_dword(uint32_t i, uint32_t d) {
    const uint32_t va = g_first + i * 64 + d * 4;
    uint32_t v = *reinterpret_cast<const uint32_t*>(ppc_view_base[va >> 29] + va);
    return __builtin_bswap32(v);
}
// Run 165: Work() with the per-context totals the decoder produced: output blocks written (write offset delta mod block count) and input bits
// consumed (positive read-offset deltas; a buffer swap resets the offset and is not counted).
uint64_t g_ob[kContextCount], g_ib[kContextCount];
bool work_measured(uint32_t i) {
    const uint32_t d0 = ctx_dword(i, 0), d2 = ctx_dword(i, 2);
    const bool r = g_ctx[i]->Work();
    const uint32_t e0 = ctx_dword(i, 0), e2 = ctx_dword(i, 2), bc = (d0 >> 22) & 31;
    if (bc) g_ob[i] += (((e0 >> 27) & 31) + bc - ((d0 >> 27) & 31)) % bc;
    if ((e2 & 0x3FFFFFF) > (d2 & 0x3FFFFFF)) g_ib[i] += (e2 & 0x3FFFFFF) - (d2 & 0x3FFFFFF);
    // Run 168: every Work() that used up an input buffer (valid bit 1 -> 0) or raised an error, with the output total at that moment, to
    // see whether the contexts that share one input buffer lose output at the buffer end (single buffering: in1 never valid).
    {
        const uint32_t v0 = ((d0 >> 20) & 1) | (((d0 >> 21) & 1) << 1), v1 = ((e0 >> 20) & 1) | (((e0 >> 21) & 1) << 1);
        const uint32_t er0 = (d2 >> 26) & 31, er1 = (e2 >> 26) & 31;
        if ((v0 & ~v1) || (er1 && er1 != er0)) {
            static std::atomic<int> n{0};
            if (n.fetch_add(1) < 400)
                printf("[XMASWAP] ctx %u valid %u->%u err %u->%u off %u(pkt %u)->%u(pkt %u) cur %u->%u ob=%llu outw=%u outr=%u kick=%llu%c", i, v0, v1, er0, er1,
                       d2 & 0x3FFFFFF, (d2 & 0x3FFFFFF) / 16384, e2 & 0x3FFFFFF, (e2 & 0x3FFFFFF) / 16384, (ctx_dword(i, 4) >> 31) & 1, (ctx_dword(i, 4) >> 31) & 1,
                       (unsigned long long)g_ob[i], (e0 >> 27) & 31, ctx_dword(i, 9) & 31, (unsigned long long)g_ck[i], 10);
        }
    }
    return r;
}
void census_one(uint32_t i);
void census_sample() {
    if (!xma_full_scan()) {
        for (uint32_t w = 0; w < kMaskWords; ++w)
            for (uint64_t v = g_alloced[w].load(std::memory_order_acquire); v; v &= v - 1) census_one(w * 64 + std::countr_zero(v));
        return;
    }
    for (uint32_t i = 0; i < kContextCount; ++i) census_one(i);
}
void census_one(uint32_t i) {
    {
        if (!g_ctx[i] || !g_ctx[i]->is_allocated()) return;
        const uint32_t d0 = ctx_dword(i, 0), d1 = ctx_dword(i, 1);
        const uint32_t nv = ((d0 >> 20) & 1) | (((d0 >> 21) & 1) << 1) | (((d1 >> 31) & 1) << 2);
        const uint32_t ch = nv ^ g_pv[i];
        for (int b = 0; b < 3; ++b) if (ch >> b & 1) { if (nv >> b & 1) ++g_rise[i][b]; else ++g_fall[i][b]; }
        g_pv[i] = nv;
    }
}
// Run 164: the packet headers of the shared input buffer (XMA2: byte0 bits 7-2 frame count, bits 1-0 + byte1 + byte2 bits 7-3 first-frame offset - 32,
// byte2 bits 2-0 metadata, byte3 skip count), printed once per distinct buffer address, with the skip-chain each context would follow from its read offset.
void census_headers(uint32_t i) {
    static uint64_t shown[24]; static int ns = 0;   // run 169: keyed by address and the first packets' bytes (a refill at the same address is shown again)
    const uint32_t in0 = ctx_dword(i, 5), pk = ctx_dword(i, 0) & 0xFFF;
    if (!in0 || !pk) return;
    const uint8_t* b = ppc_view_base[in0 >> 29] + in0;
    uint32_t sig = 0; for (uint32_t k = 0; k < pk && k < 8; ++k) sig = sig * 31 + *reinterpret_cast<const uint32_t*>(b + k * 2048 + 4);
    const uint64_t key = (uint64_t(in0) << 32) | sig;
    for (int k = 0; k < ns; ++k) if (shown[k] == key) return;
    if (ns >= 24) return;
    shown[ns++] = key;
    char line[1400]; int q = snprintf(line, sizeof line, "[XMAPKT] buffer %08X packets=%u first 24 headers (cnt/off/meta/skip):", in0, pk);
    for (uint32_t k = 0; k < pk && k < 24; ++k) {
        const uint8_t* h = b + k * 2048;
        q += snprintf(line + q, sizeof line - q, " %u:%u/%u/%u/%u", k, h[0] >> 2, (((h[0] & 3) << 13) | (h[1] << 5) | (h[2] >> 3)) + 32, h[2] & 7, h[3]);
    }
    printf("%s%c", line, 10);
    // Run 169: every header of the buffer (in lines of 32), to read the skip counts around the 64-packet block boundary.
    for (uint32_t k0 = 0; k0 < pk; k0 += 32) {
        q = snprintf(line, sizeof line, "[XMAPKT] buffer %08X headers %u-%u (cnt/off/skip):", in0, k0, std::min(pk, k0 + 32) - 1);
        for (uint32_t k = k0; k < pk && k < k0 + 32; ++k) {
            const uint8_t* h = b + k * 2048;
            q += snprintf(line + q, sizeof line - q, " %u:%u/%u/%u", k, h[0] >> 2, (((h[0] & 3) << 13) | (h[1] << 5) | (h[2] >> 3)) + 32, h[3]);
        }
        printf("%s%c", line, 10);
    }
    uint32_t hist_skip[256] = {}, hist_meta[8] = {};
    for (uint32_t k = 0; k < pk; ++k) { const uint8_t* h = b + k * 2048; ++hist_skip[h[3]]; ++hist_meta[h[2] & 7]; }
    q = snprintf(line, sizeof line, "[XMAPKT] skip-count histogram (value:packets):");
    for (int v = 0; v < 256; ++v) if (hist_skip[v]) q += snprintf(line + q, sizeof line - q, " %d:%u", v, hist_skip[v]);
    q += snprintf(line + q, sizeof line - q, " | metadata:");
    for (int v = 0; v < 8; ++v) if (hist_meta[v]) q += snprintf(line + q, sizeof line - q, " %d:%u", v, hist_meta[v]);
    printf("%s%c", line, 10);
    for (uint32_t c = 0; c < kContextCount; ++c) {   // the chain each allocated context would walk from its current packet (this buffer)
        if (!g_ctx[c] || !g_ctx[c]->is_allocated() || ctx_dword(c, 5) != in0) continue;
        uint32_t pi = (ctx_dword(c, 2) & 0x3FFFFFF) / 16384; q = snprintf(line, sizeof line, "[XMAPKT] ctx %u chain from packet %u:", c, pi);
        for (int n = 0; n < 16 && pi < pk; ++n) { q += snprintf(line + q, sizeof line - q, " %u", pi); const uint8_t* h = b + pi * 2048; pi += h[3] == 0xFF ? 1 : h[3] + 1; }
        printf("%s%c", line, 10);
    }
}
void census_print() {
    for (uint32_t i = 0; i < kContextCount; ++i) {
        if (!g_ctx[i] || !g_ctx[i]->is_allocated()) continue;
        census_headers(i);
        const uint32_t d0 = ctx_dword(i, 0), d1 = ctx_dword(i, 1), d2 = ctx_dword(i, 2), d4 = ctx_dword(i, 4), d9 = ctx_dword(i, 9);
        printf("[XMACTX] ctx %u en=%d kicks=%llu works=%llu in0v=%u in1v=%u outv=%u | pk0=%u pk1=%u outblk=%u outw=%u outr=%u inoff=%u(pkt %u) cur=%u err=%u/%u stereo=%u rate=%u "
               "sdc=%u pad=%u loop=%u ob=%llu blocks ib=%llu kbit (%.2f blocks/packet) in0=%08X in1=%08X out=%08X | rise in0/in1/out=%llu/%llu/%llu fall=%llu/%llu/%llu%c",
               i, (int)g_ctx[i]->is_enabled(), (unsigned long long)g_ck[i], (unsigned long long)g_cw[i], (d0 >> 20) & 1, (d0 >> 21) & 1, (d1 >> 31) & 1,
               d0 & 0xFFF, d1 & 0xFFF, (d0 >> 22) & 31, (d0 >> 27) & 31, d9 & 31, d2 & 0x3FFFFFF, (d2 & 0x3FFFFFF) / 16384, (d4 >> 31) & 1, (d2 >> 26) & 31, (d2 >> 31) & 1,
               (d1 >> 29) & 1, (d1 >> 27) & 3, (d1 >> 20) & 15, (d1 >> 24) & 7, (d0 >> 12) & 255, (unsigned long long)g_ob[i], (unsigned long long)(g_ib[i] / 1000), g_ib[i] ? double(g_ob[i]) * 16384.0 / double(g_ib[i]) : 0.0, ctx_dword(i, 5), ctx_dword(i, 6), ctx_dword(i, 7),
               (unsigned long long)g_rise[i][0], (unsigned long long)g_rise[i][1], (unsigned long long)g_rise[i][2],
               (unsigned long long)g_fall[i][0], (unsigned long long)g_fall[i][1], (unsigned long long)g_fall[i][2], 10);
    }
    fflush(stdout);
}
void worker_main() {
    // On core 2 beside the audio output thread: a frame decodes in well under a millisecond, and on core 0 this thread
    // would compete with whichever guest thread holds the turn.
    lsw_offcore_begin_prio(0x2B);
    lsw_core3_begin("xma");   // only with the fourth core
    lsw_prof_register("xma", -1);
    for (;;) {
        bool did = false;
        if (xma_full_scan()) {
            for (uint32_t i = 0; i < kContextCount; ++i)
                if (g_ctx[i] && g_ctx[i]->is_enabled() && work_measured(i)) { did = true; ++g_works; ++g_cw[i]; }
        } else {
            for (uint32_t w = 0; w < kMaskWords; ++w)
                for (uint64_t v = g_kicked[w].exchange(0, std::memory_order_acq_rel); v; v &= v - 1) {
                    const uint32_t i = w * 64 + std::countr_zero(v);
                    if (g_ctx[i] && g_ctx[i]->is_enabled() && work_measured(i)) { did = true; ++g_works; ++g_cw[i]; }
                }
        }
        census_sample();
        if (!did) worker_wait();
        static DWORD last = GetTickCount();
        if (GetTickCount() - last >= 5000) {   // periodic activity report
            last = GetTickCount();
            uint32_t en = 0, al = 0;
            for (uint32_t i = 0; i < kContextCount; ++i) if (g_ctx[i]) { en += g_ctx[i]->is_enabled(); al += g_ctx[i]->is_allocated(); }
            dbg_ram("[XMA] stat: kicks=%llu locks=%llu clears=%llu other=%llu works=%llu allocated=%u enabled=%u\n",
                    (unsigned long long)g_kicks.load(), (unsigned long long)g_locks.load(), (unsigned long long)g_clears.load(),
                    (unsigned long long)g_other.load(), (unsigned long long)g_works.load(), al, en);
            printf("[XMA] stat: kicks=%llu locks=%llu clears=%llu other=%llu works=%llu allocated=%u enabled=%u%c",   // run 159: also on stdout (dbg_ram needs LSWTCS_TRACE)
                   (unsigned long long)g_kicks.load(), (unsigned long long)g_locks.load(), (unsigned long long)g_clears.load(),
                   (unsigned long long)g_other.load(), (unsigned long long)g_works.load(), al, en, 10); fflush(stdout);
            census_print();
            lswtcs_sched_snapshot();
            lsw_walkoff_report();
            dbg_ram("[XMA] chain: DAA20=%llu DAB90=%llu F1258=%llu EF820=%llu EF920=%llu F0D30=%llu\n",
                    (unsigned long long)g_fn[0].load(), (unsigned long long)g_fn[1].load(), (unsigned long long)g_fn[2].load(),
                    (unsigned long long)g_fn[3].load(), (unsigned long long)g_fn[4].load(), (unsigned long long)g_fn[5].load());
        }
    }
}
}  // namespace

extern "C" void lsw_xma_async_set(int on) { g_kick_async.store(on != 0, std::memory_order_relaxed); }
extern "C" void lswtcs_fncount(int id) { if (id >= 0 && id < 8) ++g_fn[id]; }

// base = g_base; ctx_va = guest VA of a 320*64-byte, 256-aligned block in physical memory.
static uint32_t g_made = 0;
// Builds context i (its ffmpeg decoder) and publishes it; false if Setup failed.
static bool make_context(uint32_t i) {
    auto* c = new xe::apu::XmaContextNew();
    if (c->Setup(i, g_mem, g_first + i * 64)) { dbg_ram("[XMA] context %u setup FAILED\n", i); delete c; return false; }
    __atomic_store_n(&g_ctx[i], static_cast<xe::apu::XmaContext*>(c), __ATOMIC_RELEASE);
    ++g_made;
    return true;
}

extern "C" int lswtcs_xma_init(uint8_t* base, uint32_t ctx_va) {
    if (g_mem) return 1;
    g_xbase = base;
    g_mem = new xe::Memory(base);
    g_first = ctx_va;
    lsw_guest::fill(ppc_view_base[ctx_va >> 29] + ctx_va, 0, kContextCount * 64);  // folded (single-view)
    // Build 253: contexts are made when the game first allocates them (lswtcs_xma_alloc), not all 320 here. Each one's ffmpeg
    // decoder holds ~0.6 MB; the emulator's play run had 286 of them alive for 182 MB ([BIGSITES]) while the game keeps about 25
    // allocated at a time (lowest free index first). LSWTCS_XMALAZY=0: all at boot, as before.
    static const bool lazy = [] { const char* e = getenv("LSWTCS_XMALAZY"); return !(e && e[0] == '0'); }();
    for (uint32_t i = 0; i < kContextCount && !lazy; ++i) make_context(i);
    // Registers the game READS: ContextArrayAddress (lwbrx -> stored little-endian).
    uint32_t phys = ctx_va & 0x1FFFFFFFu;
    lsw_guest::store<uint32_t>(base + kMmioBase + kRegContextArrayAddress * 4, phys);
    std::thread(worker_main).detach();
    dbg_ram("[XMA] decoder up: %u contexts at VA 0x%08X (phys 0x%08X)\n", kContextCount, ctx_va, phys);
    printf("[XMA] decoder up: %u contexts at VA 0x%08X\n", kContextCount, ctx_va); fflush(stdout);
    return 1;
}

extern "C" uint32_t lswtcs_xma_alloc() {
    if (!g_mem) return 0;
    std::unique_lock<std::mutex> lk(g_alloc_mx, std::defer_lock);
    lsw_guest::lock_host(lk);
    for (uint32_t i = 0; i < kContextCount; ++i)
        if (!g_used[i] && (g_ctx[i] || make_context(i))) {
            g_used[i] = true; g_ctx[i]->set_is_allocated(true); mask_set(g_alloced, i);
            static uint32_t logged = 0;
            if (g_made > logged && (g_made <= 8 || g_made % 8 == 0)) {
                logged = g_made; printf("[XMA] %u contexts made so far (highest index in use %u)\n", g_made, i); fflush(stdout);
            }
            return g_first + i * 64;
        }
    return 0;
}

extern "C" void lswtcs_xma_release(uint32_t ptr) {
    if (!g_mem || ptr < g_first || ptr >= g_first + kContextCount * 64) return;
    uint32_t i = (ptr - g_first) >> 6;
    std::unique_lock<std::mutex> lk(g_alloc_mx, std::defer_lock);
    lsw_guest::lock_host(lk);
    if (g_ctx[i]) g_ctx[i]->Release();
    g_used[i] = false;
    mask_clear(g_alloced, i);
}

// A guest stwbrx to addr; value = the source register (the logical register value). The raw
// store keeps stwbrx semantics (host-native bytes, read back by the game's lwbrx).
extern "C" void lswtcs_xma_mmio_store(uint8_t* base, uint32_t addr, uint32_t value) {
    lsw_guest::store<uint32_t>(base + addr, value);
    static const bool off = [] { const char* e = getenv("LSWTCS_LOTR_XMAMMIO"); return e && e[0] == '0'; }();   // run 160: LOTR's sites reach here via tools/passes/xma_mmio.py; =0 makes them plain stores again
    if (off || (addr & 0xFFFF0000u) != kMmioBase || !g_mem) return;
    uint32_t r = (addr & 0xFFFF) / 4;
    if (r >= kRegKick && r < kRegKick + 10) {
        uint32_t id0 = (r - kRegKick) * 32, v = value;
        // Build 214: the worker is woken only for a context still enabled after the kick (async kicks, or a Work() that returned
        // before disabling it). With the default synchronous kick the decode has already run here, and each of ~2,100 kicks a
        // second (gameplay 11) woke the worker on core 2, beside the audio thread that kicks, to find nothing. LSWTCS_XMASCAN=0:
        // every kick wakes it again.
        bool wake = xma_full_scan();
        while (v) {
            uint32_t id = id0 + std::countr_zero(v); v &= v - 1;
            if (id < kContextCount && g_ctx[id]) {
                g_ctx[id]->Enable();
                ++g_ck[id]; if (!g_kick_async.load(std::memory_order_relaxed) && work_measured(id)) { ++g_works; ++g_cw[id]; }
                if (wake || g_ctx[id]->is_enabled()) { mask_set(g_kicked, id); wake = true; }   // the worker's pass that clears the bit then sees it enabled
                ++g_kicks;
            }
        }
        if (wake) wake_worker();
        static uint64_t last = 0;
        if (g_kicks - last >= 2000 || last == 0) { last = g_kicks; dbg_ram("[XMA] kicks=%llu works=%llu\n", (unsigned long long)g_kicks.load(), (unsigned long long)g_works.load()); }
    } else if (r >= kRegLock && r < kRegLock + 10) {
        ++g_locks;
        uint32_t id0 = (r - kRegLock) * 32, v = value;
        while (v) {
            uint32_t id = id0 + std::countr_zero(v); v &= v - 1;
            if (id < kContextCount && g_ctx[id]) { g_ctx[id]->Disable(); g_ctx[id]->Block(false); }
        }
    } else if (r >= kRegClear && r < kRegClear + 10) {
        ++g_clears;
        uint32_t id0 = (r - kRegClear) * 32, v = value;
        while (v) {
            uint32_t id = id0 + std::countr_zero(v); v &= v - 1;
            if (id < kContextCount && g_ctx[id]) g_ctx[id]->Clear();
        }
    } else {
        ++g_other;
        static std::atomic<int> nd{0}; static std::atomic<uint32_t> last_addr{0};
        if (addr != last_addr.load() && nd < 60) { ++nd; last_addr = addr; printf("[XMA] other store addr=%08X reg=%X value=%08X%c", addr, r, value, 10); fflush(stdout); }   // run 161 diagnostic
    }
}
