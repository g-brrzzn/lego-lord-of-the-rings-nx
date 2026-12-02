// LOTR (1 December 2026): A/B state x: the loaders' decompression runs off the guest turn, beside whichever guest thread holds it.
// Modelled on audio_offturn.cpp (copied from the TCS port).
//
// Why: gameplay 9's hwprof (console, build 197) put the level-entry and streaming stutters on the loader threads (sched 5) holding
// the turn in the bit-stream decoder sub_8244AAE0. State j (the whole job workers off the turn, runs 274, 282, 283) failed in the
// runtime's wait objects; this leaves the workers on the turn and frees only the decompression, which touches no kernel object.
//
// What is freed (build 204): sub_8244B640, the inflate call (a zlib-style inflate: its subtree is sub_8244A818 / sub_8244AF38 the
// Huffman tables, sub_8244AAE0 the decoder, sub_8244B4A0 the stored-block copy, sub_82C865A0 / sub_82C858A0 fill and copy; no
// indirect calls, no kernel calls, checked in the generated code). Its state is the stream struct at r3; the tables at
// 0x82046850 / 0x82E32C58 are read-only. On the 360 it ran on its own hardware thread beside the game.
// Build 201-203 freed each sub_8244AAE0 call instead: ~10,600 calls of ~0.6 ms a session, and each handoff cost ~0.5 ms coming
// back (runs 284-292); one handoff per inflate call is the cheaper unit.
// The handoff: leave the turn; LSWTCS_INFLATEMOVE=1 also moves the thread to core 2 (two or three svc calls each way, ~0.4 ms in the
// emulator, run 292); 0, the default, leaves it on its own mask (cores 0-2); back with an urgent rejoin.
#include "ppc_context.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>

extern "C" PPC_FUNC(__imp__sub_8244AAE0);
extern "C" PPC_FUNC(__imp__sub_8244B640);
// kernel_stubs.cpp: false if it came back to the turn on the way; out[0] leaving, out[1] coming back (ns)
extern "C" bool lswtcs_gil_offturn_timed(void (*fn)(void*), void* arg, int move, uint64_t* out);
extern "C" bool lswtcs_gil_offturn_lazy();   // kernel_stubs.cpp: leave the turn until the next kernel stub
extern thread_local bool g_guest_off_turn;  // kernel_stubs.cpp
extern thread_local bool g_guest_free;      // kernel_stubs.cpp: states m/y/z, the thread holds no turn

namespace {
std::atomic<bool> g_on{false};
int move_on() { static const int m = [] { const char* e = getenv("LSWTCS_INFLATEMOVE"); return e && e[0] == '1' ? 1 : 0; }(); return m; }
// Build 205: LSWTCS_INFLATELAZY=1 (default) leaves the turn before the inflate call and does not come back after it: the loader goes on
// off the turn until its next kernel stub (lswtcs_gil_offturn_lazy); 0 comes back after each call (builds 201-204).
int lazy_on() { static const int m = [] { const char* e = getenv("LSWTCS_INFLATELAZY"); return e && e[0] == '0' ? 0 : 1; }(); return m; }
std::atomic<uint64_t> g_lazy{0};
extern "C" uint64_t lsw_offturn_rejoins();   // kernel_stubs.cpp: returns to the turn at a kernel stub (all off-turn work)
inline uint64_t now_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
// Totals across threads (relaxed atomics: several loader threads call these).
struct Stats {
    std::atomic<uint64_t> calls{0}, off{0}, stayed{0}, on_ns{0}, on_calls{0}, off_ns{0}, off_total_ns{0}, leave_ns{0}, back_ns{0};
    std::atomic<uint64_t> on_max_ns{0}, on_1ms{0}, on_5ms{0}, on_20ms{0}, on_long_ns{0}, last_calls{0};
    void note_on(uint64_t d) {
        on_ns.fetch_add(d, std::memory_order_relaxed);
        on_calls.fetch_add(1, std::memory_order_relaxed);
        if (d >= 1000000) { on_1ms.fetch_add(1, std::memory_order_relaxed); on_long_ns.fetch_add(d, std::memory_order_relaxed); }
        if (d >= 5000000) on_5ms.fetch_add(1, std::memory_order_relaxed);
        if (d >= 20000000) on_20ms.fetch_add(1, std::memory_order_relaxed);
        uint64_t m = on_max_ns.load(std::memory_order_relaxed);
        while (d > m && !on_max_ns.compare_exchange_weak(m, d, std::memory_order_relaxed)) {}
    }
    void print(const char* name, double secs) {
        const uint64_t c = calls.load(), oc = on_calls.load(), of = off.load();
        printf("[INFLATE] %s (state %s): %llu calls, %.0f a second | on the turn %llu, %.3f ms per call, max %.2f ms, 1 ms+ %llu (%.1f ms in them), "
               "5 ms+ %llu, 20 ms+ %llu | off the turn %llu (%llu stayed off), %.3f ms of work, %.3f ms with the handoffs (leaving %.3f, back %.3f, move %d)\n",
               name, g_on.load() ? "x" : "-", (unsigned long long)c, (c - last_calls.load()) / secs, (unsigned long long)oc,
               oc ? on_ns.load() / 1e6 / oc : 0.0, on_max_ns.load() / 1e6, (unsigned long long)on_1ms.load(), on_long_ns.load() / 1e6,
               (unsigned long long)on_5ms.load(), (unsigned long long)on_20ms.load(), (unsigned long long)of, (unsigned long long)stayed.load(),
               of ? off_ns.load() / 1e6 / of : 0.0, of ? off_total_ns.load() / 1e6 / of : 0.0,
               of ? leave_ns.load() / 1e6 / of : 0.0, of ? back_ns.load() / 1e6 / of : 0.0, move_on());
        last_calls.store(c);
    }
};
Stats g_dec, g_inf;   // sub_8244AAE0 on the turn; sub_8244B640 (on or off)
std::atomic<uint64_t> g_last_ns{0};
void report(uint64_t now) {
    uint64_t last = g_last_ns.load(std::memory_order_relaxed);
    if (now - last < 5000000000ull) return;
    if (!g_last_ns.compare_exchange_strong(last, now)) return;   // one thread prints
    const double secs = last ? (now - last) / 1e9 : 1.0;
    g_inf.print("inflate 8244B640", secs);
    g_dec.print("decoder 8244AAE0", secs);
    printf("[INFLATE] lazy %d: %llu calls left the turn until a stub; returns at a stub (all off-turn work) %llu\n", lazy_on(),
           (unsigned long long)g_lazy.load(), (unsigned long long)lsw_offturn_rejoins());
    fflush(stdout);
}
struct Job { PPCContext* ctx; uint8_t* base; void (*fn)(PPCContext&, uint8_t*); uint64_t work_ns; };
// One call of fn: on the turn (timed), or off it with state x.
void run(Stats& s, bool may_free, void (*fn)(PPCContext&, uint8_t*), PPCContext& ctx, uint8_t* base) {
    s.calls.fetch_add(1, std::memory_order_relaxed);
    const uint64_t t0 = now_ns();
    if (!may_free || !g_on.load(std::memory_order_relaxed)) {
        fn(ctx, base);
        const uint64_t t1 = now_ns();
        s.note_on(t1 - t0);
        report(t1);
        return;
    }
    if (lazy_on() && lswtcs_gil_offturn_lazy()) {   // build 205: no rejoin here; the next kernel stub takes the turn back
        fn(ctx, base);
        const uint64_t t1 = now_ns();
        s.off.fetch_add(1, std::memory_order_relaxed);
        s.off_ns.fetch_add(t1 - t0, std::memory_order_relaxed);
        s.off_total_ns.fetch_add(t1 - t0, std::memory_order_relaxed);
        g_lazy.fetch_add(1, std::memory_order_relaxed);
        report(t1);
        return;
    }
    Job job{&ctx, base, fn, 0};
    uint64_t parts[2];
    const bool stayed = lswtcs_gil_offturn_timed([](void* p) {
        Job& j = *static_cast<Job*>(p);
        const uint64_t a = now_ns();
        j.fn(*j.ctx, j.base);
        j.work_ns = now_ns() - a;
    }, &job, move_on(), parts);
    const uint64_t t1 = now_ns();
    s.off.fetch_add(1, std::memory_order_relaxed);
    if (stayed) s.stayed.fetch_add(1, std::memory_order_relaxed);
    s.off_ns.fetch_add(job.work_ns, std::memory_order_relaxed);
    s.leave_ns.fetch_add(parts[0], std::memory_order_relaxed);
    s.back_ns.fetch_add(parts[1], std::memory_order_relaxed);
    s.off_total_ns.fetch_add(t1 - t0, std::memory_order_relaxed);
    report(t1);
}
}  // namespace

extern "C" void lsw_inflate_offturn_set(int on) { g_on.store(on != 0, std::memory_order_relaxed); }

// Strong definitions: replace the recompiled functions (weak aliases) for every caller and the call table.
PPC_FUNC(sub_8244B640) {
    if (g_guest_off_turn || g_guest_free) { __imp__sub_8244B640(ctx, base); return; }
    run(g_inf, true, __imp__sub_8244B640, ctx, base);
}
PPC_FUNC(sub_8244AAE0) {
    if (g_guest_off_turn || g_guest_free) { __imp__sub_8244AAE0(ctx, base); return; }   // inside a freed inflate call, or a free thread
    run(g_dec, false, __imp__sub_8244AAE0, ctx, base);   // only reached on the turn (x off): timed
}
