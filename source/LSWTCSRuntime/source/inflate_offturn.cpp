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
#include <cstring>
#include <vector>
#include "tt_inflate.h"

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

// ---- Build 260: the inflate call done natively (LSWTCS_NATIVEINFLATE) -----------------------------------------------------------
// sub_8244B640 is a one-shot raw DEFLATE decoder (no zlib header): its struct at r3 holds the input [0] .. [4], a bit count [8]
// and bit buffer [12] (zeroed at entry), and the output [16] .. [24]; Huffman tables follow from 28. It
// decodes block after block until the final one and returns 1, or 0 on an error. Its callers: sub_8244B850 (sets [16], [20] and
// [24], then calls it) and the one-shot wrapper after it (the struct on its stack). No state outlives a call. Not zlib's format:
// block types 0 and 2 are swapped (tt_inflate.h; zlib refused every call, run 468), so a native decoder adapted from stb_image's
// does it. Fields: [16] output current, [20] output start (back-references stop there), [24] output end. Console 251p: 22,090 calls, 0.97 ms each on the guest turn (state x off),
// ~21.5 s of a 477 s session; the game's own hitches (39-50 % of the time lost) are mostly these streaming loads.
// 1 (default): the native decoder into the guest's output; if it stops early, the guest's code runs (and writes it again).
// 2: verify: the guest's code runs (its result is used), the native decoder writes a host buffer, and the two are compared.
// 0: the guest's code only.
int native_mode() {
    static const int m = [] { const char* e = getenv("LSWTCS_NATIVEINFLATE"); return e ? atoi(e) : 1; }();
    return m;
}
struct NativeStats {
    std::atomic<uint64_t> calls{0}, ok{0}, fell_back{0}, ns{0}, bytes_out{0}, same{0}, differ{0}, guest_ns{0}, in_differ{0};
} g_nat;
// The struct's first seven fields (input [0] current, [4] end; [8] bits, [12] bit buffer; output [16] current, [20] start, [24] end),
// or false when they do not make sense (then the guest's code runs).
bool read_fields(uint32_t st, uint8_t* base, uint32_t f[7]) {
    for (int k = 0; k < 7; ++k) f[k] = PPC_LOAD_U32(st + 4 * k);
    return f[0] <= f[1] && f[5] <= f[4] && f[4] <= f[6] && f[1] - f[0] < (64u << 20) && f[6] - f[5] < (256u << 20);
}
bool native_inflate(PPCContext& ctx, uint8_t* base) {
    const uint32_t st = ctx.r3.u32;
    uint32_t f[7];
    if (!read_fields(st, base, f)) return false;
    const uint64_t t0 = now_ns();
    uint8_t* out_now = nullptr;
    const uint8_t* in_now = nullptr;
    const bool ok = tt_inflate::decode_tt(base + f[0], base + f[1], base + f[5], base + f[4], base + f[6], &out_now, &in_now);
    g_nat.calls.fetch_add(1, std::memory_order_relaxed);
    if (!ok) {
        g_nat.fell_back.fetch_add(1, std::memory_order_relaxed);
        static std::atomic<int> shown{0};
        if (shown.fetch_add(1) < 10) {
            printf("[INFLATE] native: stopped after %u of %u input bytes, %u of %u output bytes; the guest's code runs instead\n",
                   uint32_t(in_now - (base + f[0])), f[1] - f[0], uint32_t(out_now - (base + f[4])), f[6] - f[4]);
            fflush(stdout);
        }
        return false;   // nothing in the struct changed; the guest's code writes the same output again
    }
    const uint32_t made = uint32_t(out_now - (base + f[4]));
    PPC_STORE_U32(st + 0, uint32_t(in_now - base));
    PPC_STORE_U32(st + 8, 0);
    PPC_STORE_U32(st + 12, 0);
    PPC_STORE_U32(st + 16, f[4] + made);
    ctx.r3.u64 = 1;
    g_nat.ok.fetch_add(1, std::memory_order_relaxed);
    g_nat.bytes_out.fetch_add(made, std::memory_order_relaxed);
    g_nat.ns.fetch_add(now_ns() - t0, std::memory_order_relaxed);
    return true;
}
// Verify mode, after the guest's code ran: f holds the fields before it, ret its result.
void verify_inflate(uint8_t* base, uint32_t st, const uint32_t f[7], uint32_t ret, uint64_t guest_ns) {
    const uint32_t g_cur = PPC_LOAD_U32(st + 16);
    const uint32_t before = f[4] - f[5];
    std::vector<uint8_t> out(f[6] - f[5]);
    if (before) memcpy(out.data(), base + f[5], before);   // already written: back-references may reach it
    uint8_t* out_now = nullptr;
    const uint8_t* in_now = nullptr;
    const uint64_t t0 = now_ns();
    const bool ok = tt_inflate::decode_tt(base + f[0], base + f[1], out.data(), out.data() + before, out.data() + out.size(), &out_now,
                                          &in_now);
    g_nat.ns.fetch_add(now_ns() - t0, std::memory_order_relaxed);
    g_nat.guest_ns.fetch_add(guest_ns, std::memory_order_relaxed);
    g_nat.calls.fetch_add(1, std::memory_order_relaxed);
    const uint32_t made = uint32_t(out_now - (out.data() + before));
    const uint32_t g_made = g_cur >= f[4] ? g_cur - f[4] : 0;
    const bool same = (ret == 1) == ok && (ret != 1 || (g_made == made && !memcmp(out.data() + before, base + f[4], made)));
    if (same) g_nat.same.fetch_add(1, std::memory_order_relaxed);
    else {
        const uint64_t n = g_nat.differ.fetch_add(1, std::memory_order_relaxed);
        if (n < 10) {
            uint32_t first = 0;
            while (first < made && first < g_made && out[before + first] == base[f[4] + first]) ++first;
            printf("[INFLATE] verify: differ #%llu: guest returned %u with %u bytes, native %d with %u bytes, first different byte %u "
                   "(input %u bytes, output room %u, %u before)\n", (unsigned long long)n + 1, ret, g_made, int(ok), made, first,
                   f[1] - f[0], f[6] - f[4], before);
            fflush(stdout);
        }
    }
    // build 260b: the native reader runs ahead further than the guest's; counted, not a failure
    if (ret == 1 && ok && PPC_LOAD_U32(st + 0) != uint32_t(in_now - base)) g_nat.in_differ.fetch_add(1, std::memory_order_relaxed);
}
void report_native() {
    const uint64_t c = g_nat.calls.load();
    if (!c) return;
    if (native_mode() == 2)
        printf("[INFLATE] verify: %llu calls, %llu the same, %llu differ (input position differs in %llu, read-ahead), native %.3f ms per call "
               "against the guest's %.3f\n", (unsigned long long)c, (unsigned long long)g_nat.same.load(), (unsigned long long)g_nat.differ.load(),
               (unsigned long long)g_nat.in_differ.load(), g_nat.ns.load() / 1e6 / c, g_nat.guest_ns.load() / 1e6 / c);
    else
        printf("[INFLATE] native: %llu calls, %llu by the native decoder (%.3f ms per call, %.1f MB out), %llu fell back to the guest's code\n",
               (unsigned long long)c, (unsigned long long)g_nat.ok.load(), g_nat.ok.load() ? g_nat.ns.load() / 1e6 / g_nat.ok.load() : 0.0,
               g_nat.bytes_out.load() / 1048576.0, (unsigned long long)g_nat.fell_back.load());
}
std::atomic<uint64_t> g_last_ns{0};
void report(uint64_t now) {
    uint64_t last = g_last_ns.load(std::memory_order_relaxed);
    if (now - last < 5000000000ull) return;
    if (!g_last_ns.compare_exchange_strong(last, now)) return;   // one thread prints
    const double secs = last ? (now - last) / 1e9 : 1.0;
    g_inf.print("inflate 8244B640", secs);
    report_native();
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
    const int nm = native_mode();
    if (nm == 1 && native_inflate(ctx, base)) { report(now_ns()); return; }   // build 260: native, on whichever thread calls it
    uint32_t f[7];
    const uint32_t st = ctx.r3.u32;
    const bool verify = nm == 2 && read_fields(st, base, f);
    const uint64_t t0 = verify ? now_ns() : 0;
    if (g_guest_off_turn || g_guest_free) __imp__sub_8244B640(ctx, base);
    else run(g_inf, true, __imp__sub_8244B640, ctx, base);
    if (verify) verify_inflate(base, st, f, ctx.r3.u32, now_ns() - t0);
}
PPC_FUNC(sub_8244AAE0) {
    if (g_guest_off_turn || g_guest_free) { __imp__sub_8244AAE0(ctx, base); return; }   // inside a freed inflate call, or a free thread
    run(g_dec, false, __imp__sub_8244AAE0, ctx, base);   // only reached on the turn (x off): timed
}
