// LOTR (1 December 2026): A/B state x: the loaders' bit-stream decoder, guest sub_8244AAE0 (the inflate of the streamed data), runs
// off the guest turn, beside whichever guest thread holds it. Modelled on audio_offturn.cpp (copied from the TCS port).
//
// Why this function: gameplay 9's hwprof (console, build 197) put the level-entry and streaming stutters on the loader threads
// (sched 5) holding the turn in this function. It is a leaf in the recompiled code: no guest calls, no kernel calls, no quantum
// checks inside, so a long call holds every other guest thread (main, render worker, GPU thread) until it returns.
// Its state is one stream struct at r3 (next_in at 0, end at 4, bit count at 8, bit buffer at 12, output from 28) and read-only
// tables at 0x82046850 / 0x82E32C58; on the 360 it ran on its own hardware thread beside the game.
// State j (the whole job workers off the turn, runs 274, 282, 283) failed in the runtime's wait objects; this leaves the workers on
// the turn and frees only this call, which touches no kernel object.
// The handoff (leave the turn, move to core 2, come back with an urgent rejoin) costs about 0.5 ms, so short calls lose; the
// [INFLATE] report gives the per-call durations on the turn to judge that.
#include "ppc_context.h"
#include <atomic>
#include <chrono>
#include <cstdio>

extern "C" PPC_FUNC(__imp__sub_8244AAE0);
extern "C" bool lswtcs_gil_offturn(void (*fn)(void*), void* arg);   // kernel_stubs.cpp: false if it came back to the turn on the way
extern thread_local bool g_guest_off_turn;  // kernel_stubs.cpp
extern thread_local bool g_guest_free;      // kernel_stubs.cpp: states m/y/z, the thread holds no turn

namespace {
std::atomic<bool> g_on{false};
// Totals across threads (relaxed atomics: several loader threads call it).
std::atomic<uint64_t> g_calls{0}, g_off{0}, g_stayed{0}, g_on_ns{0}, g_on_calls{0}, g_off_ns{0}, g_off_total_ns{0};
std::atomic<uint64_t> g_on_max_ns{0}, g_on_1ms{0}, g_on_5ms{0}, g_on_20ms{0}, g_on_long_ns{0};
std::atomic<uint64_t> g_last_ns{0}, g_last_calls{0};
inline uint64_t now_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
void note_on(uint64_t d) {
    g_on_ns.fetch_add(d, std::memory_order_relaxed);
    g_on_calls.fetch_add(1, std::memory_order_relaxed);
    if (d >= 1000000) { g_on_1ms.fetch_add(1, std::memory_order_relaxed); g_on_long_ns.fetch_add(d, std::memory_order_relaxed); }
    if (d >= 5000000) g_on_5ms.fetch_add(1, std::memory_order_relaxed);
    if (d >= 20000000) g_on_20ms.fetch_add(1, std::memory_order_relaxed);
    uint64_t m = g_on_max_ns.load(std::memory_order_relaxed);
    while (d > m && !g_on_max_ns.compare_exchange_weak(m, d, std::memory_order_relaxed)) {}
}
void report(uint64_t now) {
    uint64_t last = g_last_ns.load(std::memory_order_relaxed);
    if (now - last < 5000000000ull) return;
    if (!g_last_ns.compare_exchange_strong(last, now)) return;   // one thread prints
    const uint64_t calls = g_calls.load(), oc = g_on_calls.load(), off = g_off.load();
    const double secs = last ? (now - last) / 1e9 : 1.0;
    printf("[INFLATE] state %s: %llu calls, %.0f a second | on the turn %llu, %.3f ms per call, max %.2f ms, 1 ms+ %llu (%.1f ms in them), "
           "5 ms+ %llu, 20 ms+ %llu | off the turn %llu (%llu stayed off), %.3f ms of work, %.3f ms with the handoffs\n",
           g_on.load() ? "x" : "-", (unsigned long long)calls, (calls - g_last_calls.load()) / secs, (unsigned long long)oc,
           oc ? g_on_ns.load() / 1e6 / oc : 0.0, g_on_max_ns.load() / 1e6, (unsigned long long)g_on_1ms.load(), g_on_long_ns.load() / 1e6,
           (unsigned long long)g_on_5ms.load(), (unsigned long long)g_on_20ms.load(), (unsigned long long)off, (unsigned long long)g_stayed.load(),
           off ? g_off_ns.load() / 1e6 / off : 0.0, off ? g_off_total_ns.load() / 1e6 / off : 0.0);
    fflush(stdout);
    g_last_calls.store(calls);
}
struct Job { PPCContext* ctx; uint8_t* base; uint64_t work_ns; };
}  // namespace

extern "C" void lsw_inflate_offturn_set(int on) { g_on.store(on != 0, std::memory_order_relaxed); }

// Strong definition: replaces the recompiled sub_8244AAE0 (a weak alias) for every caller and the call table.
PPC_FUNC(sub_8244AAE0) {
    if (g_guest_off_turn || g_guest_free) { __imp__sub_8244AAE0(ctx, base); return; }
    g_calls.fetch_add(1, std::memory_order_relaxed);
    const uint64_t t0 = now_ns();
    if (!g_on.load(std::memory_order_relaxed)) {
        __imp__sub_8244AAE0(ctx, base);
        const uint64_t t1 = now_ns();
        note_on(t1 - t0);
        report(t1);
        return;
    }
    Job job{&ctx, base, 0};
    const bool stayed = lswtcs_gil_offturn([](void* p) {
        Job& j = *static_cast<Job*>(p);
        const uint64_t a = now_ns();
        __imp__sub_8244AAE0(*j.ctx, j.base);
        j.work_ns = now_ns() - a;
    }, &job);
    const uint64_t t1 = now_ns();
    g_off.fetch_add(1, std::memory_order_relaxed);
    if (stayed) g_stayed.fetch_add(1, std::memory_order_relaxed);
    g_off_ns.fetch_add(job.work_ns, std::memory_order_relaxed);
    g_off_total_ns.fetch_add(t1 - t0, std::memory_order_relaxed);
    report(t1);
}
