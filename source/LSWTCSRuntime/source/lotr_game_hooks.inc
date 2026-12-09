// LOTR (28 November 2026): diagnostic hooks on LEGO The Lord of the Rings guest functions. Included at the end of
// kernel_stubs.cpp (after lotr_kernel_imports.inc), LOTR builds only. Each wraps the guest function and calls it
// unchanged; they only print. Addresses are LOTR's (generated code, private/gen/output_nv).

extern "C" PPC_FUNC(__imp__sub_82432C90);
extern "C" PPC_FUNC(__imp__sub_82CFB8B0);
extern "C" PPC_FUNC(__imp__sub_8242CE98);   // heap largest free fragment (r3 heap), as the OOM report calls it
extern "C" PPC_FUNC(__imp__sub_8242CF40);   // heap free bytes
static bool g_lotr_oom_heap = false;   // the sound heap has run out once: [LOTRHEAP] queries it from then on
#include "lotr_tick_prof.inc"   // build 223: main-thread frame timers (LSWTCS_TICKPROF): LOTR_TIMED in sub_8277D1D8's hook and the generated wrappers

// sub_82432C90: the game allocator's out-of-memory report (r3 heap, r4 requested bytes, r5 "From" name). It formats
// "** Out of memory **\nRequested = %s\nLargest Fragment = %s\nFree Bytes = %s\nFrom: %s" (0x82043068) into a local
// buffer that the retail build never prints. Run 6/7: suspected cause of null buffers (UNVERIFIED).
PPC_FUNC(sub_82432C90) {
    static int n = 0;
    if (n++ < 20) {
        const uint32_t name = ctx.r5.u32;
        char nm[64] = "?";
        if (lotr_gp(name)) { int i = 0; for (; i < 63; ++i) { const char c = (char)PPC_LOAD_U8(name + i); if (!c) break; nm[i] = c; } nm[i] = 0; }
        printf("[GAMEOOM] heap 0x%08X requested %u bytes from \"%s\" lr 0x%08X\n", ctx.r3.u32, ctx.r4.u32, nm, (uint32_t)ctx.lr);
        {   // 30 Nov 2026: the heap's state as the game's own report computes it (largest fragment, free bytes), and the XMA contexts held.
            PPCContext c1 = ctx; __imp__sub_8242CE98(c1, base); PPCContext c2 = ctx; __imp__sub_8242CF40(c2, base);
            printf("[GAMEOOM]   largest fragment %u bytes, free %u bytes; XMA contexts created %llu released %llu%c", c1.r3.u32, c2.r3.u32,
                   (unsigned long long)lotr_xma_creates(), (unsigned long long)lotr_xma_releases(), 10);
            if (ctx.r3.u32 == 0x97BEA684u) g_lotr_oom_heap = true;
            uint32_t fr = ctx.r1.u32;   // guest return chain (saved LR at [back chain - 8], as [XGTILEBAD])
            printf("[GAMEOOM]   chain:");
            for (int i = 0; i < 8 && fr > 0x10000; ++i) { const uint32_t nx = PPC_LOAD_U32(fr); if (nx <= fr || nx - fr > 0x100000) break; printf(" %08X", PPC_LOAD_U32(nx - 8)); fr = nx; }
            printf("%c", 10);
        }
        fflush(stdout);
    }
    __imp__sub_82432C90(ctx, base);
}

// sub_82CFB8B0: XDK texture tiling routine called by the texture loader sub_82544FB0 (name UNVERIFIED; 10 arguments,
// r3-r10 and two on the stack). Run 7 faulted in the memcpy below it writing near guest 0x00100000.
PPC_FUNC(sub_82CFB8B0) {
    static int n = 0;
    if (n++ >= 0) {   // run 131: print every call (the 55 s crash is in a call whose arguments the filter hid)   // run 131: also every call with a low pointer (the 69 s / 55 s crash reads guest 0x00100000)
        printf("[XGTILE] #%d r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X r8=%08X r9=%08X r10=%08X sp+84=%08X sp+92=%08X lr=%08X\n",
               n, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32,
               PPC_LOAD_U32(ctx.r1.u32 + 84), PPC_LOAD_U32(ctx.r1.u32 + 92), (uint32_t)ctx.lr);
        fflush(stdout);
    }
    // Run 133 (diagnostic; the skip is OFF by default, LSWTCS_LOTR_XGGUARD=1 turns it on): runs 121 and 131 died reading guest 0x00100000 (unmapped) inside this
    // routine's copy. A call whose destination/source pointer is below 0x10000000 is logged with its arguments, a few return addresses from the guest stack
    // (r12 saved at -8 of the caller's frame, XDK convention, UNVERIFIED) and the latest low allocator result, to trace the pointer to its origin.
    static const bool xgskip = [] { const char* e = getenv("LSWTCS_LOTR_XGGUARD"); return e && e[0] == '1'; }();
    if ((ctx.r8.u32 && ctx.r8.u32 < 0x10000000u) || (ctx.r10.u32 && ctx.r10.u32 < 0x10000000u) || (ctx.r9.u32 && ctx.r9.u32 < 0x10000000u)) {
        uint32_t fr = ctx.r1.u32, rets[5] = {0, 0, 0, 0, 0};
        for (int i = 0; i < 5 && fr > 0x10000; ++i) { const uint32_t nx = PPC_LOAD_U32(fr); if (nx <= fr || nx - fr > 0x100000) break; rets[i] = PPC_LOAD_U32(nx - 8); fr = nx; }
        printf("[XGTILEBAD] r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X r8=%08X r9=%08X r10=%08X lr=%08X chain %08X %08X %08X %08X %08X sid=%d skip=%d\n", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32, (uint32_t)ctx.lr,
               rets[0], rets[1], rets[2], rets[3], rets[4], g_sched_id, (int)xgskip);
        fflush(stdout);
        if (xgskip) return;
    }
    const bool big = ctx.r3.u32 == 0x400 && ctx.r4.u32 == 0x400 && ctx.r6.u32 == 0x12;   // Run 85: the legal-screen texture (1024x1024 DXT1): is it all there before/after tiling?
    uint32_t nz0[4] = {0, 0, 0, 0}; const uint32_t dst = ctx.r8.u32, words = 0x400 * 0x400 / 2 / 4;
    auto count = [&](uint32_t* nz) { for (uint32_t i = 0; i < words; ++i) if (PPC_LOAD_U32(dst + i * 4)) ++nz[i * 4 / words]; };
    if (big) count(nz0);
    __imp__sub_82CFB8B0(ctx, base);
    if (big) { uint32_t nz1[4] = {0, 0, 0, 0}; count(nz1); static int nb = 0; if (nb++ < 6) { printf("[XGTILE] 1024x1024 DXT1 at %08X: nonzero words per quarter before %u %u %u %u after %u %u %u %u (of %u each)" "%c", dst, nz0[0], nz0[1], nz0[2], nz0[3], nz1[0], nz1[1], nz1[2], nz1[3], words / 4, 10); fflush(stdout); } }
}

// sub_82C865A0: the XDK memset (r3 destination, r4 byte, r5 count; returns r3 unchanged). Run 20 (evidence: the inflate's
// code-length table had 0 where the stream's "repeat previous length" code 16 had to write 8 three times, so every
// later Huffman code was wrong and the decoded texture header read "FFl " instead of "DDS "): the generated function
// ends at the `bdzlr-` that finishes the 1-3 trailing bytes, and the next two instructions (`stb r4,1(r6); bdzlr-` and
// `stb r4,2(r6); blr` = sub_82C86630 / sub_82C86638, generated as separate functions) are never reached, so a count with
// a remainder of 2 or 3 bytes wrote only the first of them. XenonRecomp emits no fall-through into the next function
// after a conditional return. A native memset has the same result for every count.
PPC_FUNC(sub_82C865A0) {
    const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
    if (n) lsw_guest::fill(lsw_host(dst), (int)ctx.r4.u8, n);
}

// Run 32: D3D's kicks, the functions that store CP_RB_WPTR (MMIO 0x7FC80714): sub_82D0E5D8 (r3 device, r4 new write pointer in
// dwords) and sub_82D0EE50. Count them; the ring's write pointer stayed at 31 in runs 28-29.
extern "C" PPC_FUNC(__imp__sub_82D0E5D8);
extern "C" PPC_FUNC(__imp__sub_82D0EE50);
// 30 Nov 2026 (runs 189-190, [VFBOUNDS]): index buffers read by the walker were valid at the start and then held vertex-like data
// (half floats) from some point on: the ring is walked only at hooked waits, so a segment kicked long before could be read after the
// game had reused its dynamic buffers. The 360's GPU starts on a segment when it is kicked; walk right after the kick (as the TCS
// state k does at its own kick, sub_822AE048, which is not LOTR's). LSWTCS_LOTR_KICKWALK=0 off.
static void lotr_kick_walk(PPCContext& ctx) {
    static const bool on = [] { const char* e = getenv("LSWTCS_LOTR_KICKWALK"); return !(e && e[0] == '0'); }();
    if (!on || !g_rb_base || !g_rb_size) return;
    uint8_t* base = g_base;
    if (g_rb_rptr_dwords % (g_rb_size >> 2) == PPC_LOAD_U32(0x7FC80714u) % (g_rb_size >> 2)) return;
    static std::atomic<uint64_t> n{0};
    if (++n == 1 || (n % 20000) == 0) { printf("[LOTRKICK] kick walk #%llu (sid %d)\n", (unsigned long long)n.load(), g_sched_id); fflush(stdout); }
    // 30 Nov 2026 (console gameplay 6, hwprof): this walk ran on the kicking guest thread while it held the turn, ~37 ms of a ~150 ms
    // frame between the D3D thread (sched 1) and the render worker (sched 7), mostly page hashes and draw records. TCS's states I + k
    // (in LOTR's default state) hand the ring to a walker thread at each kick, which leaves the turn for each large IB, but they hook
    // TCS's kick (sub_822AE048), so in LOTR they never ran ([ASYNCWALK] "handed to the walker 0"). With I + k the LOTR kick now hands
    // the ring over the same way; the waits (fence, phase, ring, query) join that walker before they walk what is left
    // (pm4_walk_site -> async_walk_join).
    // Emulator run 232 (in-run A/B, build 185): it works (9,383 hand-offs, 8.8 s of IB work off the turn), but the game waits for the walk
    // anyway at its phase wait (9.3 s) and ring wait (5.8 s); the main thread went from 18 to 26-29 ms per replay, and frames/s fell
    // (1900+ draws 11.8 against 12.5, 1300+ 16.8 against 20.4), as TCS's W did. Off by default: LSWTCS_LOTR_ASYNCKICK=1 on.
    static const bool async_kick = [] { const char* e = getenv("LSWTCS_LOTR_ASYNCKICK"); return e && e[0] == '1'; }();
    if (async_kick && g_async_walk_on.load(std::memory_order_relaxed) && g_kick_walk_on.load(std::memory_order_relaxed) && g_fence_dev) {
        async_walk_kick();
        return;
    }
    pm4_walk_site(&ctx, 1);
}
PPC_FUNC(sub_82D0E5D8) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 10 || (k % 500) == 0) { printf("[LOTRKICK] sub_82D0E5D8 #%d r3=%08X wptr=%u lr=%08X sid=%d\n", k, ctx.r3.u32, ctx.r4.u32, (uint32_t)ctx.lr, g_sched_id); fflush(stdout); }
    __imp__sub_82D0E5D8(ctx, base);
    lotr_kick_walk(ctx);
}
PPC_FUNC(sub_82D0EE50) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 40 || (k % 2000) == 0) { printf("[LOTRKICK] record0=%08X %08X rec1=%08X %08X mode[dev+11069]=%02X [dev+11152]=%u\n", PPC_LOAD_U32(ctx.r4.u32), PPC_LOAD_U32(ctx.r4.u32 + 4), PPC_LOAD_U32(ctx.r4.u32 + 8), PPC_LOAD_U32(ctx.r4.u32 + 12), (unsigned)PPC_LOAD_U8(ctx.r3.u32 + 11069), PPC_LOAD_U32(ctx.r3.u32 + 11152)); }
    if (k < 10 || (k % 500) == 0) { printf("[LOTRKICK] sub_82D0EE50 #%d r3=%08X r4=%08X r5=%08X lr=%08X sid=%d | CP_RB_WPTR %u\n", k, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, (uint32_t)ctx.lr, g_sched_id, PPC_LOAD_U32(0x7FC80714u)); fflush(stdout); }
    __imp__sub_82D0EE50(ctx, base);
    lotr_kick_walk(ctx);
}

// Run 33: does every DEFLATE job end well? sub_8244B850(r3 state, r4 destination, r5 destination size) returns r3 (1 = ok
// as read from sub_8244B640). Print the first calls: source/end before, return value, destination progress after.
extern "C" PPC_FUNC(__imp__sub_8244B850);
PPC_FUNC(sub_8244B850) {
    static std::atomic<int> n{0}; const int k = n++;
    const uint32_t st = ctx.r3.u32, dst = ctx.r4.u32, dsz = ctx.r5.u32;
    const uint32_t src0 = PPC_LOAD_U32(st), end0 = PPC_LOAD_U32(st + 4);
    __imp__sub_8244B850(ctx, base);
    if (k < 80 || ctx.r3.u32 != 1) {
        static std::atomic<int> m{0};
        if (m++ < 200) { printf("[LOTRINF] #%d state=%08X src %08X..%08X dst %08X size %X -> ret %u, src now %08X, dst now %08X sid=%d\n", k, st, src0, end0, dst, dsz, ctx.r3.u32, PPC_LOAD_U32(st), PPC_LOAD_U32(st + 16), g_sched_id); fflush(stdout); }
    }
}

// Run 42: the per-frame update sub_824662C8 (called from sub_8277D1D8). It tests the global at r31+5240 (r31 = 0x82F50210) and
// sub_8277D1D8 tests the game state word at 0x83114BE4 (values 11/12 seen in its code). Print them over time.
extern "C" void lsw_text_scan(uint8_t* base, int frame);   // hw_profiler.cpp (build 268)
extern "C" PPC_FUNC(__imp__sub_8277D1D8);
extern "C" PPC_FUNC(__imp__sub_8242CE98);   // heap largest free fragment (r3 heap), as the OOM report calls it
extern "C" PPC_FUNC(__imp__sub_8242CF40);   // heap free bytes
PPC_FUNC(sub_8277D1D8) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 6 || (k % 120) == 0) {
        const uint32_t r31 = 0x82F50000u + 528u;   // lis r11,-32011 ; addi r31,r11,528
        printf("[LOTRSTATE] frame #%d state[83114BE4]=%d flag[r31+5240=%08X]=%u [r31+5188]=%08X [r31+5220]=%u [r31+4984]=%d screenflag[83115EC2]=%u obj[0]=%08X sid=%d\n", k,
               (int32_t)PPC_LOAD_U32(0x83114BE4u), r31 + 5240, PPC_LOAD_U32(r31 + 5240), PPC_LOAD_U32(r31 + 5188), PPC_LOAD_U32(r31 + 5220), (int32_t)PPC_LOAD_U32(r31 + 4984), (unsigned)PPC_LOAD_U8(0x83115EC2u), PPC_LOAD_U32(ctx.r3.u32), g_sched_id);
        { auto fl = [&](uint32_t off) { uint32_t v = PPC_LOAD_U32(r31 + off); float f; __builtin_memcpy(&f, &v, 4); return (double)f; };
          printf("[LOTRSTATE] floats: dt[5020]=%g [5016]=%g [5048]=%g [5028 frames]=%u [5032]=%u [4992 time]=%08X %08X" "%c", fl(5020), fl(5016), fl(5048), PPC_LOAD_U32(r31 + 5028), PPC_LOAD_U32(r31 + 5032), PPC_LOAD_U32(r31 + 4992), PPC_LOAD_U32(r31 + 4996), 10); }
        { const uint32_t q = 0x9898CED4u, ob = PPC_LOAD_U32(0x82F30000u + 3632u);   // run 138: the ProcessResources push (lr 8277D528) needs [q+120]==0 and [[82F30E30]+8] > 0 (sub_8243ECF8, sub_82781BF8)
          printf("[LOTRPROC] frame #%d queue %08X [q+104]=%d [q+120]=%u [q+140]=%u | resobj=%08X [+8]=%d\n", k, q, (int32_t)PPC_LOAD_U32(q + 104), PPC_LOAD_U32(q + 120), PPC_LOAD_U32(q + 140), ob, ob ? (int32_t)PPC_LOAD_U32(ob + 8) : -1);
          if ((k % 600) == 0 && PPC_LOAD_U32(q + 120) > 0x10000000u) { uint32_t nd = PPC_LOAD_U32(q + 120); for (int c = 0; c < 4 && nd > 0x10000000u; ++c) { printf("[LOTRPROC]   node %08X:", nd); for (int w = 0; w < 24; ++w) printf(" %08X", PPC_LOAD_U32(nd + w * 4)); printf("%c", 10); nd = PPC_LOAD_U32(nd); } fflush(stdout); } }
        { PPCContext c1 = ctx; c1.r3.u32 = 0x82F31740u; __imp__sub_8242CE98(c1, base); const uint32_t largest = c1.r3.u32;
          PPCContext c2 = ctx; c2.r3.u32 = 0x82F31740u; __imp__sub_8242CF40(c2, base); const uint32_t freeb = c2.r3.u32;
          printf("[LOTRHEAP] frame #%d game heap 82F31740: largest fragment %u KB, free %u KB%c", k, largest >> 10, freeb >> 10, 10); }
        // 30 Nov 2026: the sound heap 0x97BEA684 that runs out in every run ([GAMEOOM] before console gameplay 5's crash), asked the same way.
        if (g_lotr_oom_heap) { PPCContext c1 = ctx; c1.r3.u32 = 0x97BEA684u; __imp__sub_8242CE98(c1, base); const uint32_t largest = c1.r3.u32;
          PPCContext c2 = ctx; c2.r3.u32 = 0x97BEA684u; __imp__sub_8242CF40(c2, base); const uint32_t freeb = c2.r3.u32;
          printf("[LOTRHEAP] frame #%d sound heap 97BEA684: largest fragment %u KB, free %u KB | XMA contexts created %llu released %llu%c", k, largest >> 10, freeb >> 10,
                 (unsigned long long)lotr_xma_creates(), (unsigned long long)lotr_xma_releases(), 10); }
        fflush(stdout);
    }
    // Build 268 (DIAG, LSWTCS_TEXTSCAN=N frames): every N frames, the mapped guest memory searched for "box 360" (hw_profiler.cpp).
    {
        static const int every = [] { const char* e = getenv("LSWTCS_TEXTSCAN"); return e ? atoi(e) : 0; }();
        if (every > 0 && k > 0 && (k % every) == 0) lsw_text_scan(base, k);
    }
    lotr_detail_tick(base);   // build 237: crowd LOD and draw distances per A/B state (lotr_detail.inc)
    LOTR_TIMED(0, __imp__sub_8277D1D8(ctx, base))   // build 223: the root of LSWTCS_TICKPROF (id 0 in tools/tick_prof_fns.txt)
}

// Run 43: the game state word 0x83114BE4 stays 0. Its writers (found by searching the generated code for stores at offset 19428 of
// 0x83110000): sub_8274AEC0, sub_8274EEA0, sub_827586B8, sub_82772F98, sub_827735C0, sub_82777680 (the big init). Log their calls and the state before/after.
#define LOTR_STATE_HOOK(A) \
    extern "C" PPC_FUNC(__imp__sub_##A); \
    PPC_FUNC(sub_##A) { \
        static std::atomic<int> n{0}; const int k = n++; const int32_t before = (int32_t)PPC_LOAD_U32(0x83114BE4u); \
        const uint32_t lr0 = (uint32_t)ctx.lr, r3 = ctx.r3.u32, r4 = ctx.r4.u32; \
        __imp__sub_##A(ctx, base); \
        if (k < 6 || (k % 600) == 0) { printf("[LOTRSTATE] sub_" #A " call #%d r3=%08X r4=%08X lr=%08X state %d -> %d sid=%d\n", k, r3, r4, lr0, before, (int32_t)PPC_LOAD_U32(0x83114BE4u), g_sched_id); fflush(stdout); } \
    }
LOTR_STATE_HOOK(8274AEC0)
LOTR_STATE_HOOK(8274EEA0)
LOTR_STATE_HOOK(827586B8)
LOTR_STATE_HOOK(82772F98)
LOTR_STATE_HOOK(82777680)

// Run 44: the pre-game frame path of sub_824662C8 (global flag 0x82F51688 == 0) calls sub_82507158(-1, [0x82F4A124], [0x82F4A128]): a per-frame
// callback and its argument (r4, r5). Print them and the loading-pending word read by sub_82505A30 (0x830A06F0).
extern "C" PPC_FUNC(__imp__sub_82507158);
PPC_FUNC(sub_82507158) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 4 || (k % 600) == 0) { printf("[LOTRSTATE] sub_82507158 #%d r3=%08X callback=%08X arg=%08X (r4=%08X r5=%08X) [830A06F0]=%08X lr=%08X\n", k, ctx.r3.u32, PPC_LOAD_U32(0x82F4A124u), PPC_LOAD_U32(0x82F4A128u), ctx.r4.u32, ctx.r5.u32, PPC_LOAD_U32(0x830A06F0u), (uint32_t)ctx.lr); fflush(stdout); }
    __imp__sub_82507158(ctx, base);
}

// Run 45: sub_824658A8 = job-queue push (r3 queue object, r4 name, r5 function, r6-r8 arguments, r9 delay, r10 priority queue index). The
// game's main flow is job sub_827735C0, pushed at the end of the init sub_82777680. Log pushes and what the queue looks like.
extern "C" PPC_FUNC(__imp__sub_824658A8);
PPC_FUNC(sub_824658A8) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 40) {
        const uint32_t q = ctx.r3.u32; char nm[48] = "?"; const uint32_t np = ctx.r4.u32;
        if (lotr_gp(np)) { int i = 0; for (; i < 47; ++i) { const char c = (char)PPC_LOAD_U8(np + i); if (!c) break; nm[i] = c; } nm[i] = 0; }
        printf("[LOTRJOBQ] push #%d queue=%08X name=\"%s\" func=%08X args=%08X %08X %08X prio=%u lr=%08X | q+136(direct)=%u q+156=%u q+60(sema)=%08X q+140(count)=%u q+64=%u sid=%d\n", k, q, nm, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r10.u32,
               (uint32_t)ctx.lr, PPC_LOAD_U8(q + 136), PPC_LOAD_U32(q + 156), PPC_LOAD_U32(q + 60), PPC_LOAD_U32(q + 140), PPC_LOAD_U32(q + 64), g_sched_id);
        fflush(stdout);
    }
    __imp__sub_824658A8(ctx, base);
}

// Run 47: sub_8247DC70(r3 = pool object) is a job/IO pump loop (run on the thread that took the "LoadData" job): it moves nodes between lists
// and leaves when obj[808] == 16 and obj[0x5F154] == 18. Poll those words to see what it waits for.
extern "C" PPC_FUNC(__imp__sub_8247DC70);
PPC_FUNC(sub_8247DC70) {
    const uint32_t obj = ctx.r3.u32;
    printf("[LOTRPUMP] sub_8247DC70 entered obj=%08X sid=%d lr=%08X\n", obj, g_sched_id, (uint32_t)ctx.lr); fflush(stdout);
    static std::atomic<bool> once{false};
    if (!once.exchange(true)) {
        std::thread([obj] {
            for (int i = 0; i < 12; ++i) {
                std::this_thread::sleep_for(std::chrono::seconds(3));
                auto rd = [&](uint32_t off) { return __builtin_bswap32(*(volatile uint32_t*)(g_base + obj + off)); };
                printf("[LOTRPUMP] obj=%08X [808]=%u [0x5F154]=%u [0x5F17C]=%08X | list words @1016+0x5ED58..: %u %u %u %u | [848+...]\n", obj, rd(808), rd(0x5F154), rd(0x5F17C),
                       rd(1016 + 0x5ED58), rd(1016 + 0x5ED5C), rd(1016 + 0x5ED60), rd(1016 + 0x5ED64)); fflush(stdout);
            }
        }).detach();
    }
    __imp__sub_8247DC70(ctx, base);
}

// Run 48: entry of the stage hooks (the LOTR_STATE_HOOK above prints on return only): sub_824A1A50, sub_824A1098, sub_82485CD8, sub_824831E0, sub_82482D20.
#define LOTR_ENTRY_HOOK(A) \
    extern "C" PPC_FUNC(__imp__sub_##A); \
    PPC_FUNC(sub_##A) { \
        static std::atomic<int> n{0}; const int k = n++; \
        if (k < 40) { printf("[LOTRFLOW] enter sub_" #A " #%d r3=%08X r4=%08X lr=%08X sid=%d\n", k, ctx.r3.u32, ctx.r4.u32, (uint32_t)ctx.lr, g_sched_id); fflush(stdout); } \
        __imp__sub_##A(ctx, base); \
        if (k < 40) { printf("[LOTRFLOW] leave sub_" #A " #%d r3=%08X sid=%d\n", k, ctx.r3.u32, g_sched_id); fflush(stdout); } \
    }
LOTR_ENTRY_HOOK(824A1A50)
LOTR_ENTRY_HOOK(824A1098)
LOTR_ENTRY_HOOK(82485CD8)
LOTR_ENTRY_HOOK(824831E0)
LOTR_ENTRY_HOOK(82482D20)
LOTR_ENTRY_HOOK(827735C0)

// Run 49: sub_82448E08(r3 = pointer to text, r4): the LoadData thread runs it for what looks like a script line. Print the text.
extern "C" PPC_FUNC(__imp__sub_82448E08);
PPC_FUNC(sub_82448E08) {
    static std::atomic<int> n{0}; const int k = n++;
    char tx[200] = "?"; const uint32_t p = ctx.r3.u32;
    if (lotr_gp(p)) { int i = 0; for (; i < 199; ++i) { const char c = (char)PPC_LOAD_U8(p + i); if (!c) break; tx[i] = (c >= 32 && c < 127) ? c : '.'; } tx[i] = 0; }
    if (k < 60) { printf("[LOTRSCRIPT] enter sub_82448E08 #%d r3=%08X \"%s\" r4=%08X lr=%08X sid=%d" "%c", k, p, tx, ctx.r4.u32, (uint32_t)ctx.lr, g_sched_id, 10); fflush(stdout); }
    __imp__sub_82448E08(ctx, base);
    if (k < 60) { printf("[LOTRSCRIPT] leave #%d r3=%08X sid=%d" "%c", k, ctx.r3.u32, g_sched_id, 10); fflush(stdout); }
}

// Run 52: the job functions pushed after LoadData: enter/leave (what finishes, what hangs).
LOTR_ENTRY_HOOK(8277BFF8)
LOTR_ENTRY_HOOK(8275CE38)
LOTR_ENTRY_HOOK(82B24580)
LOTR_ENTRY_HOOK(82761CC8)

// Run 57: count calls of possible D3D packet emitters (functions that build a type-3 PM4 header 0xC000xx00 with opcode 0x34/0x22/0x36): are any draws issued?
#define LOTR_COUNT_HOOK(A) \
    extern "C" PPC_FUNC(__imp__sub_##A); \
    PPC_FUNC(sub_##A) { \
        static std::atomic<int> n{0}; const int k = n++; \
        if (k < 3 || (k % 1000) == 0) { printf("[LOTRCALLS] sub_" #A " #%d r3=%08X r4=%08X lr=%08X sid=%d\n", k, ctx.r3.u32, ctx.r4.u32, (uint32_t)ctx.lr, g_sched_id); fflush(stdout); } \
        __imp__sub_##A(ctx, base); \
    }
LOTR_COUNT_HOOK(82D0DD58)
LOTR_COUNT_HOOK(82D11A60)
LOTR_COUNT_HOOK(82D11BB8)
LOTR_COUNT_HOOK(82D16220)
LOTR_COUNT_HOOK(82D17B98)

// Run 63: sub_82D0F880 = D3D segment submit (r3 device, r4 command buffer write ptr, r5 segment address, r6 size/flags, r7 pad, r8, r9 flag). It builds the
// one-record list that sub_82D0EE50 writes into the ring as INDIRECT_BUFFER packets; size 0 writes nothing. Print what it is called with.
extern "C" PPC_FUNC(__imp__sub_82D0F880);
PPC_FUNC(sub_82D0F880) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 12 || (k % 2000) == 0) { printf("[LOTRSUBMIT] sub_82D0F880 #%d dev=%08X r4=%08X addr=%08X size/flags=%08X r7=%08X r8=%08X r9=%08X lr=%08X sid=%d\n", k, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, (uint32_t)ctx.lr, g_sched_id); fflush(stdout); }
    if (k < 12 || (k % 2000) == 0) { const uint32_t d = ctx.r3.u32; printf("[LOTRSUBMIT] path: dev+13600=%08X dev+24392=%08X dev+21940=%08X dev+23768=%08X dev+11069=%02X dev+11152=%u dev+11088=%u\n", PPC_LOAD_U32(d + 13600), PPC_LOAD_U32(d + 24392), PPC_LOAD_U32(d + 21940), PPC_LOAD_U32(d + 23768), (unsigned)PPC_LOAD_U8(d + 11069), PPC_LOAD_U32(d + 11152), PPC_LOAD_U32(d + 11088)); fflush(stdout); }
    // Run 73: the 11152 != 0 path appends a {header, address, NOP} stub to the command buffer and links it (sub_82D0EB58) instead of kicking the ring.
    const bool chain = PPC_LOAD_U32(ctx.r3.u32 + 11152) != 0 && PPC_LOAD_U32(ctx.r3.u32 + 13600) == 0;
    const uint32_t a4 = ctx.r4.u32, a8 = ctx.r8.u32;
    if ((ctx.r6.u32 & 0xFFFFFu) && ctx.r5.u32) {   // [SLOTPATCH]: the segment's range, D3D's put and the time (size in dwords)
        SubmitRec& s = g_submits[g_submit_n++ % 1024];
        s.lo = ctx.r5.u32 & 0x1FFFFFFFu; s.hi = s.lo + (ctx.r6.u32 & 0xFFFFFu) * 4u; s.put = PPC_LOAD_U32(ctx.r3.u32 + 11036); s.t = slot_now(); s.chained = chain;
        if (slotpatch_on()) lotr_snap_segment(s.lo, ctx.r6.u32 & 0xFFFFFu, chain ? 1u : 0u, s.put, 0);   // [SLOTRACE]
    }
    static std::atomic<int> nc{0}; const int kc = chain ? nc++ : 1000000;
    const bool dumpc = kc < 8 || (kc % 3000) == 0;
    if (dumpc) { printf("[LOTRCHAIN] #%d pre  r8[0..5]=%08X %08X %08X %08X %08X %08X | r4-16..r4+16:", kc, PPC_LOAD_U32(a8), PPC_LOAD_U32(a8 + 4), PPC_LOAD_U32(a8 + 8), PPC_LOAD_U32(a8 + 12), PPC_LOAD_U32(a8 + 16), PPC_LOAD_U32(a8 + 20)); for (int i = -4; i < 5; ++i) printf(" %08X", PPC_LOAD_U32(a4 + i * 4)); printf("\n"); }
    __imp__sub_82D0F880(ctx, base);
    if (kc == 1) { printf("[LOTRCHAIN] first segment 9F0124A0:"); for (int i = 0; i < 48; ++i) printf(" %08X", PPC_LOAD_U32(0x9F0124A0u + i * 4)); printf("\n[LOTRCHAIN] 9F012700:"); for (int i = 0; i < 40; ++i) printf(" %08X", PPC_LOAD_U32(0x9F012700u + i * 4)); printf("\n[LOTRCHAIN] 9F012480:"); for (int i = 0; i < 12; ++i) printf(" %08X", PPC_LOAD_U32(0x9F012480u + i * 4)); printf("\n"); }
    if (dumpc) { printf("[LOTRCHAIN] #%d post r8[0..5]=%08X %08X %08X %08X %08X %08X | r4-16..r4+16:", kc, PPC_LOAD_U32(a8), PPC_LOAD_U32(a8 + 4), PPC_LOAD_U32(a8 + 8), PPC_LOAD_U32(a8 + 12), PPC_LOAD_U32(a8 + 16), PPC_LOAD_U32(a8 + 20)); for (int i = -4; i < 5; ++i) printf(" %08X", PPC_LOAD_U32(a4 + i * 4)); printf("\n"); fflush(stdout); }
}

// Run 65-66 (evidence: with the HSIO answer fixed the ring gets packets, CP_RB_WPTR moves, then the render thread sits in D3D's BlockOnFence
// sub_82D0E980 -> sub_82D0A540 -> sub_82D1E1C8 -> the GPU-hang dump sub_82D1D908, sleeping in sub_82CFC408): nothing ever completes the fence, because the
// TCS runtime walks the ring and advances the GET mirror from hooks at TCS's BlockOnFence (822AE698), ring wait (822AD778), phase wait (822AD6A0) and kick
// (822AE048) that LOTR's generated code does not have. LOTR's BlockOnFence is sub_82D0E980(dev r3, fence r4): it loops while (put - fence) < (put - get),
// get = *[dev+11024] (TCS +10896), put = [dev+11036] (TCS +10908). Same model as ppc_ringbuf_advance_get: execute what was submitted (walk the ring), then
// let the awaited fence read as completed. LSWTCS_LOTR_GPUWALK=0 turns it off.
// 4 Dec 2026 (the stretched triangles; LSWTCS_LOTR_HONESTGET=1, off by default): this hook let D3D see the segment it is still
// recording as retired. D3D's vertex-shader slot check (sub_82D20D20, 416-byte slots) patches a slot's vfetch strides in place
// (sub_82D20218) once (put - slot fence) >= (put - GET); with GET = put, every slot of the open segment qualifies, so D3D re-patched
// one slot for draw after draw of that segment, and when the segment was kicked and walked all its IM_LOADs read the last patch:
// draws with another stream's stride, the wedges. Run 362 ([SLOTPATCH]): the early patches had slot fence = put = GET, GET written
// by this hook, the walk's own last GET one segment behind. Two paths stored GET = put:
//  - fence 0: the function returns at once for it (`cmplwi r4,0; beq` to its epilogue), so on the 360 GET never moves there; this hook
//    turned it into put (run 362: 5,052 of 14,001 calls);
//  - fence = put (the open segment): the function kicks it (sub_82D0FDC0, when (r7 & 0xFF) == 0 and [dev+13600] == 0) and then waits;
//    this hook stored GET = put before the kick, the original then saw the fence done and returned without kicking (3 calls).
// With the switch: fence 0 leaves GET alone; an open fence is kicked here first, as the function would, so the walk below reads it and
// D3D's own end-of-segment fence write moves GET. GET is still stored as before if the walk did not reach the fence (counted:
// "fallback"); in a 360-like model that should stay 0. Run 361 tried the fence-0 half alone (LSWTCS_LOTR_FENCE0, same idea): the
// over-reads stayed. TCS hit the same with its old GET model (kernel_stubs.cpp, LSWTCS_GETMODE 0, "wrong vfetch strides in the
// shadow pass"). [LOTRFENCE] counts calls, fence 0, open fences, kicks done here, and GET stores (of them GET = put).
extern "C" PPC_FUNC(__imp__sub_82D0E980);
PPC_FUNC(sub_82D0FDC0);   // D3D's kick of the open segment (dev r3)
PPC_FUNC(sub_82D0E980) {
    static const bool on = [] { const char* e = getenv("LSWTCS_LOTR_GPUWALK"); return !(e && e[0] == '0'); }();
    static const bool honest = [] { const char* e = getenv("LSWTCS_LOTR_HONESTGET"); return e && e[0] == '1'; }();
    static uint64_t n_calls = 0, n_zero = 0, n_open = 0, n_kicked = 0, n_get_put = 0, n_get_set = 0;
    if (on) {
        const uint32_t dev = ctx.r3.u32, fence = ctx.r4.u32;
        g_fence_dev = dev;
        const uint32_t mirror0 = PPC_LOAD_U32(dev + 11024), put0 = PPC_LOAD_U32(dev + 11036);
        const bool open = fence && fence == put0;
        // [dev+13600] != 0: the function returns at once even for the open fence (its `bne` to the epilogue), so GET must not move.
        const bool returns_at_once = open && PPC_LOAD_U32(dev + 13600) != 0;
        if (honest && open && !returns_at_once && mirror0 >= 0x80000000u && (ctx.r7.u32 & 0xFFu) == 0) {
            PPCContext saved = ctx;   // the call clobbers volatile registers; the original then runs with its own arguments
            sub_82D0FDC0(ctx, base);
            ctx = saved;
            ++n_kicked;
        }
        pm4_walk_site(&ctx, WALK_FENCE);
        const uint32_t mirror = PPC_LOAD_U32(dev + 11024);
        if (mirror >= 0x80000000u) {
            const uint32_t put = PPC_LOAD_U32(dev + 11036), get = PPC_LOAD_U32(mirror);
            g_getw_phys = mirror & 0x1FFFFFFFu;   // [SLOTPATCH]: who writes GET
            ++n_calls;
            if (!fence) ++n_zero;
            else if (open) ++n_open;
            uint32_t f = fence;
            if (!f && !honest) f = put;
            if (honest && returns_at_once) f = 0;
            if (f && f != get && (uint32_t)(put - f) <= (uint32_t)(put - get)) {   // not completed yet
                if ((uint32_t)(f - put) < 0x80000000u && f != put) f = put;
                PPC_STORE_U32(mirror, f);
                g_getw_kind = !fence ? 0u : open ? 1u : 2u;
                getw_note(mirror & 0x1FFFFFFFu, f, 3);
                ++n_get_set; n_get_put += f == put;
            }
            static std::atomic<int> n{0}; const int k = n++;
            if (k < 8 || (k % 2000) == 0) {
                printf("[LOTRFENCE] BlockOnFence #%d dev=%08X fence=%08X put=%08X get(before)=%08X rptr=%u wptr=%u | calls %llu: fence 0 %llu, open (fence = put) %llu, "
                       "kicked here %llu; GET stores %llu, of them GET = put %llu (%s)" "%c", k, dev, fence, put, get, g_rb_rptr_dwords, PPC_LOAD_U32(0x7FC80714u),
                       (unsigned long long)n_calls, (unsigned long long)n_zero, (unsigned long long)n_open, (unsigned long long)n_kicked,
                       (unsigned long long)n_get_set, (unsigned long long)n_get_put, honest ? "LSWTCS_LOTR_HONESTGET=1: stores are fallbacks" : "old model", 10);
                fflush(stdout);
            }
        }
    }
    __imp__sub_82D0E980(ctx, base);
}

// Run 68 (the render thread then waited in sub_82D0E378): the other two waits of the TCS family. sub_82D0E378(dev r3, r4, phase r5) = TCS 822AD6A0: waits until
// ((phase - [mirror+4]) & 3) == 0, mirror = [dev+11024]. sub_82D0E410(dev r3, start r4, len r5) = TCS 822AD778: ring-window wait on [mirror+60]. Model "the GPU has
// caught up": walk the ring, then write the awaited value (as lswtcs_ad6a0_phase / lswtcs_ad778_get do for TCS).
extern "C" PPC_FUNC(__imp__sub_82D0E378);
extern "C" PPC_FUNC(__imp__sub_82D0E410);
static bool lotr_gpuwalk_on() { static const bool on = [] { const char* e = getenv("LSWTCS_LOTR_GPUWALK"); return !(e && e[0] == '0'); }(); return on; }
PPC_FUNC(sub_82D0E378) {
    if (lotr_gpuwalk_on()) {
        const uint32_t dev = ctx.r3.u32, phase = ctx.r5.u32;
        pm4_walk_site(&ctx, WALK_PHASE);
        const uint32_t mirror = PPC_LOAD_U32(dev + 11024);
        if (mirror >= 0x80000000u) PPC_STORE_U32(mirror + 4, phase);
        static std::atomic<int> n{0}; const int k = n++;
        if (k < 6 || (k % 2000) == 0) { printf("[LOTRFENCE] phase wait #%d dev=%08X phase=%08X" "%c", k, dev, phase, 10); fflush(stdout); }
    }
    __imp__sub_82D0E378(ctx, base);
}
PPC_FUNC(sub_82D0E410) {
    if (lotr_gpuwalk_on()) {
        const uint32_t dev = ctx.r3.u32, start = ctx.r4.u32;
        pm4_walk_site(&ctx, WALK_RING);
        const uint32_t mirror = PPC_LOAD_U32(dev + 11024);
        if (mirror >= 0x80000000u) PPC_STORE_U32(mirror + 60, start);
        static std::atomic<int> n{0}; const int k = n++;
        if (k < 6 || (k % 2000) == 0) { printf("[LOTRFENCE] ring window wait #%d dev=%08X start=%08X len=%08X" "%c", k, dev, start, ctx.r5.u32, 10); fflush(stdout); }
    }
    __imp__sub_82D0E410(ctx, base);
}
// 4 Dec 2026 [SLOTPATCH] (LSWTCS_SLOTPATCH=1, diagnostic, off by default): sub_82D20D20(dev r3, shader r4, stream state r5, slot r6) is
// D3D's vertex-shader slot binding. Slot = r4 + r6 * 416: key at +40, stream state at +48/+56, fence at +64 (the put of the segment
// that last drew with it). Same key and stream state: nothing to do. Else, if the slot's fence is retired ((put - fence) >= (put -
// GET), GET = *[dev+11024]), it patches the slot's microcode in place (sub_82D20218: the vfetch strides for the new stream) and
// returns 1; else 0 (busy). The stretched triangles: draws whose VS slot carries another stream's stride (run 360: the slot at
// 840433A0 seen with 4 microcodes). A patch is EARLY when the walk has not yet read the segment of the slot's old fence: that
// segment's IM_LOADs will then read the new strides. "Read" = the walk itself has written a GET value at or past that fence (D3D ends
// each segment with a write of its fence to GET; getw_note keeps the walk's last one apart from the hook's). TCS's seg_read cannot
// say it here: its kick marks come from TCS's kick (sub_822AE048), which LOTR does not call. Counts patches and early ones; the first
// 60 early ones print the fence, GET, put, the walk's last GET, who wrote GET last (1/2 the walk, 3 the BlockOnFence hook) and the
// slot's microcode address.
extern "C" PPC_FUNC(__imp__sub_82D20D20);
PPC_FUNC(sub_82D20D20) {
    static const bool on = [] { const char* e = getenv("LSWTCS_SLOTPATCH"); return e && e[0] == '1'; }();
    if (!on) { __imp__sub_82D20D20(ctx, base); return; }
    const uint32_t dev = ctx.r3.u32, obj = ctx.r4.u32, slot = ctx.r6.u32, sp = obj + slot * 416u;
    const uint32_t key0 = PPC_LOAD_U32(sp + 40), fence = PPC_LOAD_U32(sp + 64);
    const uint64_t st0 = PPC_LOAD_U64(sp + 48), st1 = PPC_LOAD_U64(sp + 56);
    const uint32_t mirror = PPC_LOAD_U32(dev + 11024), put = PPC_LOAD_U32(dev + 11036);
    const uint32_t get = mirror >= 0x80000000u ? PPC_LOAD_U32(mirror) : 0u;
    const uint32_t getw_val = g_getw_val, getw_src = g_getw_src, getw_pos = g_getw_rptr, walked = g_getw_walk, getw_kind = g_getw_kind;
    const bool walk_seen = g_getw_n[1] + g_getw_n[2] > 0;
    __imp__sub_82D20D20(ctx, base);
    static uint64_t n_calls = 0, n_patch = 0, n_early = 0, n_busy = 0, n_fence_put = 0;
    static uint64_t n_early_by[5];   // last GET writer: 0 the walk, 1 hook fence 0, 2 hook open fence, 3 hook other fence, 4 nobody seen
    ++n_calls;
    if (ctx.r3.u32 == 0) ++n_busy;
    const bool patched = ctx.r3.u32 == 1 && (PPC_LOAD_U32(sp + 40) != key0 || PPC_LOAD_U64(sp + 48) != st0 || PPC_LOAD_U64(sp + 56) != st1);
    if (patched) {
        ++n_patch;
        {   // the slot's last patch, for [VFBOUNDS]
            const uint32_t uc = PPC_LOAD_U32(obj + PPC_LOAD_U32(obj + (slot + 112u) * 8u) + 872u) + PPC_LOAD_U32(obj + 32);
            SlotPatchRec& r = g_slotp[(uc >> 5) & 255];
            if (r.ucode != uc) r = SlotPatchRec{};
            r.ucode = uc; r.fence = fence; r.put = put; r.get = get; r.walk_get = walked; ++r.n; r.t = slot_now();
        }
        // A fence equal to put is the segment D3D is still recording: never kicked, so never walked.
        const bool read = fence == 0 || !walk_seen || int32_t(fence - walked) <= 0;
        n_fence_put += fence != 0 && fence == put;
        if (!read) {
            ++n_early;
            ++n_early_by[getw_src == 1 || getw_src == 2 ? 0 : getw_src == 3 ? 1 + std::min<uint32_t>(getw_kind, 2) : 4];
            static int shown = 0;
            if (shown < 60) {
                ++shown;
                const uint32_t ucode = PPC_LOAD_U32(obj + PPC_LOAD_U32(obj + (slot + 112u) * 8u) + 872u) + PPC_LOAD_U32(obj + 32);
                printf("[SLOTPATCH] EARLY patch #%llu: shader %08X slot %u (microcode %08X) | slot fence %08X, GET %08X, put %08X, walk's last GET %08X | "
                       "GET last written by %s (value %08X, walk at %u), walk now %u, wptr %u, sid %d\n",
                       (unsigned long long)n_patch, obj, slot, ucode, fence, get, put, walked,
                       getw_src == 1 ? "the walk (IB)" : getw_src == 2 ? "the walk (ring)" : getw_src != 3 ? "nobody seen" :
                       getw_kind == 0 ? "the BlockOnFence hook (fence 0)" : getw_kind == 1 ? "the BlockOnFence hook (open fence)" : "the BlockOnFence hook (other fence)",
                       getw_val, getw_pos, g_walk_pos.load(std::memory_order_relaxed), PPC_LOAD_U32(0x7FC80714u), g_sched_id);
                fflush(stdout);
            }
        }
    }
    static uint64_t next_report = 1000;
    if (n_calls >= next_report) {   // every 1,000 calls up to 10,000, then every 10,000
        next_report = n_calls < 10000 ? n_calls + 1000 : n_calls + 10000;
        printf("[SLOTPATCH] %llu calls: %llu patches in place, %llu of them EARLY (old fence's segment not read yet; fence = put %llu), %llu busy | "
               "EARLY by last GET writer: walk %llu, hook fence 0 %llu, hook open fence %llu, hook other %llu, none %llu | "
               "GET writes: walk IB %llu, walk ring %llu, BlockOnFence hook %llu\n", (unsigned long long)n_calls, (unsigned long long)n_patch,
               (unsigned long long)n_early, (unsigned long long)n_fence_put, (unsigned long long)n_busy, (unsigned long long)n_early_by[0],
               (unsigned long long)n_early_by[1], (unsigned long long)n_early_by[2], (unsigned long long)n_early_by[3], (unsigned long long)n_early_by[4],
               (unsigned long long)g_getw_n[1], (unsigned long long)g_getw_n[2], (unsigned long long)g_getw_n[3]);
        fflush(stdout);
    }
}
#include "lotr_cutscene_hooks.inc"   // 7 Dec 2026: [CUTLOG] cutscene and FMV logs (LSWTCS_CUTLOG=1)
#include "lotr_fn_counts.inc"   // generated by tools/gen_fn_counts.py: D3D region call counters ([FNCOUNT])

// Run 122's print-only memcpy hook ([LOTRMEMCPY], copies to or from 0x3Fxxxxxx) moved into the native memcpy (native_crt.cpp, build 230).

// Run 123 (print only; evidence: console 2 crashed in sub_82485138 at `lbz r8,3(r11)` with r11 = [r31+48] = 0x00100000, the result of this allocator,
// called there with size = count*16 = 0x100000): allocations of 512 KB or more, their arguments and result.
extern "C" PPC_FUNC(__imp__sub_824334A0);
PPC_FUNC(sub_824334A0) {
    const uint32_t a3 = ctx.r3.u32, a4 = ctx.r4.u32, a5 = ctx.r5.u32, a6 = ctx.r6.u32, a7 = ctx.r7.u32, lr = (uint32_t)ctx.lr;
    __imp__sub_824334A0(ctx, base);
    if (ctx.r3.u32 < 0x10000000u) { static std::atomic<int> nb{0}; if (nb++ < 40) { printf("[LOTRALLOCBAD] heap=%08X size=%08X align=%08X r6=%08X lr=%08X -> %08X sid=%d\n", a3, a4, a5, a6, lr, ctx.r3.u32, g_sched_id); fflush(stdout); } }
    if (a4 >= 0x80000u) {
        static std::atomic<int> n{0}; const int k = n++;
        if (k < 40) { printf("[LOTRALLOC] #%d r3=%08X size=%08X align=%08X r6=%08X r7=%08X lr=%08X -> %08X sid=%d\n", k, a3, a4, a5, a6, a7, lr, ctx.r3.u32, g_sched_id); fflush(stdout); }
    }
}

// Run 131 (print only; evidence: run 130 GDB samples, thread of job StreamingLevel::Unload (sub_8277ADB8) sleeps in sub_82B41588 -> sub_82CFC498(10) at lr 82B416A4
// while the game stays in state 12): sub_82B41588(r3 = queue) takes the head item [q+136] and, unless [item+100] == 2 and frame - [item+108] >= 2, sleeps 10 ms and retries.
// Print the queue and the head item's words while it sleeps.
// Run 137: a copy of the generated sub_82B41588 with one print in its sleep branch (r31 = the dequeued item it waits on, r27 = the queue).
// Generated text from private/gen/output_nv/ppc_recomp.167.cpp; LSWTCS builds only.
PPC_FUNC(sub_82AEE760);
PPC_FUNC(sub_82433FD8);
PPC_FUNC(sub_82431948);
PPC_FUNC(sub_82CFC498);
PPC_FUNC(sub_82B41588) {
	PPC_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6{};
	PPCRegister r11{};
	PPCRegister r12{};
	PPCRegister r26{};
	PPCRegister r27{};
	PPCRegister r28{};
	PPCRegister r29{};
	PPCRegister r30{};
	PPCRegister r31{};
	PPCRegister temp{};
	uint32_t ea{};
	// mflr r12
	r12.u64 = ctx.lr;
	// bl 0x82c85820
	ctx.lr = 0x82B41590;
	// stwu r1,-144(r1)
	ea = -144 + ctx.r1.u32;
	PPC_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// li r28,0
	r28.s64 = 0;
	// lis r11,-32011
	r11.s64 = -2097872896;
	// mr r27,r3
	r27.u64 = ctx.r3.u64;
	// mr r26,r28
	r26.u64 = r28.u64;
	// addi r29,r11,528
	r29.s64 = r11.s64 + 528;
loc_82B415A8:
	LSW_GUEST_BARRIER();
	// mr r31,r28
	r31.u64 = r28.u64;
loc_82B415AC:
	LSW_GUEST_BARRIER();
	// cmplwi cr6,r31,0
	cr6.compare<uint32_t>(r31.u32, 0, xer);
	// bne cr6,0x82b4163c
	if (!cr6.eq) goto loc_82B4163C;
	// addi r30,r27,160
	r30.s64 = r27.s64 + 160;
	// mr r3,r30
	ctx.r3.u64 = r30.u64;
	// bl 0x82d76cb0
	ctx.lr = 0x82B415C0;
	__imp__RtlEnterCriticalSection(ctx, base);
	// addi r11,r27,136
	r11.s64 = r27.s64 + 136;
	// lwz r31,136(r27)
	r31.u64 = PPC_LOAD_U32(r27.u32 + 136);
	// cmplwi cr6,r31,0
	cr6.compare<uint32_t>(r31.u32, 0, xer);
	// beq cr6,0x82b416a8
	if (cr6.eq) goto loc_82B416A8;
	// lwz r9,4(r31)
	ctx.r9.u64 = PPC_LOAD_U32(r31.u32 + 4);
	// lwz r10,0(r31)
	ctx.r10.u64 = PPC_LOAD_U32(r31.u32 + 0);
	// cmplwi cr6,r9,0
	cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
	// bne cr6,0x82b41614
	if (!cr6.eq) goto loc_82B41614;
	// cmplwi cr6,r10,0
	cr6.compare<uint32_t>(ctx.r10.u32, 0, xer);
	// bne cr6,0x82b41600
	if (!cr6.eq) goto loc_82B41600;
	// lwz r8,4(r11)
	ctx.r8.u64 = PPC_LOAD_U32(r11.u32 + 4);
	// cmplw cr6,r31,r8
	cr6.compare<uint32_t>(r31.u32, ctx.r8.u32, xer);
	// beq cr6,0x82b41600
	if (cr6.eq) goto loc_82B41600;
	// lwz r8,0(r11)
	ctx.r8.u64 = PPC_LOAD_U32(r11.u32 + 0);
	// cmplw cr6,r31,r8
	cr6.compare<uint32_t>(r31.u32, ctx.r8.u32, xer);
	// bne cr6,0x82b41634
	if (!cr6.eq) goto loc_82B41634;
loc_82B41600:
	// stw r10,4(r11)
	PPC_STORE_U32(r11.u32 + 4, ctx.r10.u32);
loc_82B41604:
	LSW_GUEST_BARRIER();
	// cmplwi cr6,r10,0
	cr6.compare<uint32_t>(ctx.r10.u32, 0, xer);
	// beq cr6,0x82b4161c
	if (cr6.eq) goto loc_82B4161C;
	// stw r9,4(r10)
	PPC_STORE_U32(ctx.r10.u32 + 4, ctx.r9.u32);
	// b 0x82b41620
	goto loc_82B41620;
loc_82B41614:
	// stw r10,0(r9)
	PPC_STORE_U32(ctx.r9.u32 + 0, ctx.r10.u32);
	// b 0x82b41604
	goto loc_82B41604;
loc_82B4161C:
	// stw r9,0(r11)
	PPC_STORE_U32(r11.u32 + 0, ctx.r9.u32);
loc_82B41620:
	// stw r28,4(r31)
	PPC_STORE_U32(r31.u32 + 4, r28.u32);
	// stw r28,0(r31)
	PPC_STORE_U32(r31.u32 + 0, r28.u32);
	// lwz r10,8(r11)
	ctx.r10.u64 = PPC_LOAD_U32(r11.u32 + 8);
	// addi r10,r10,-1
	ctx.r10.s64 = ctx.r10.s64 + -1;
	// stw r10,8(r11)
	PPC_STORE_U32(r11.u32 + 8, ctx.r10.u32);
loc_82B41634:
	// mr r3,r30
	ctx.r3.u64 = r30.u64;
	// bl 0x82d76cc0
	ctx.lr = 0x82B4163C;
	__imp__RtlLeaveCriticalSection(ctx, base);
loc_82B4163C:
	// lwz r9,108(r31)
	ctx.r9.u64 = PPC_LOAD_U32(r31.u32 + 108);
	// li r11,2
	r11.s64 = 2;
	// lwz r8,5028(r29)
	ctx.r8.u64 = PPC_LOAD_U32(r29.u32 + 5028);
	// lwz r10,100(r31)
	ctx.r10.u64 = PPC_LOAD_U32(r31.u32 + 100);
	// rlwinm r7,r11,1,31,31
	ctx.r7.u64 = __builtin_rotateleft64(r11.u32 | (r11.u64 << 32), 1) & 0x1;
	// subf r6,r9,r8
	ctx.r6.s64 = ctx.r8.s64 - ctx.r9.s64;
	// addi r5,r10,-2
	ctx.r5.s64 = ctx.r10.s64 + -2;
	// srawi r4,r6,31
	xer.ca = (ctx.r6.s32 < 0) & ((ctx.r6.u32 & 0x7FFFFFFF) != 0);
	ctx.r4.s64 = ctx.r6.s32 >> 31;
	// subfc r3,r11,r6
	xer.ca = ctx.r6.u32 >= r11.u32;
	ctx.r3.s64 = ctx.r6.s64 - r11.s64;
	// cntlzw r10,r5
	ctx.r10.u64 = ctx.r5.u32 == 0 ? 32 : __builtin_clz(ctx.r5.u32);
	// adde r11,r7,r4
	temp.u8 = (ctx.r7.u32 + ctx.r4.u32 < ctx.r7.u32) | (ctx.r7.u32 + ctx.r4.u32 + xer.ca < xer.ca);
	r11.u64 = ctx.r7.u64 + ctx.r4.u64 + xer.ca;
	xer.ca = temp.u8;
	// rlwinm r9,r10,27,31,31
	ctx.r9.u64 = __builtin_rotateleft64(ctx.r10.u32 | (ctx.r10.u64 << 32), 27) & 0x1;
	// clrlwi r8,r11,24
	ctx.r8.u64 = r11.u32 & 0xFF;
	// and r7,r9,r8
	ctx.r7.u64 = ctx.r9.u64 & ctx.r8.u64;
	// cmplwi cr6,r7,0
	cr6.compare<uint32_t>(ctx.r7.u32, 0, xer);
	// beq cr6,0x82b4169c
	if (cr6.eq) goto loc_82B4169C;
	// mr r3,r31
	ctx.r3.u64 = r31.u64;
	// bl 0x82aee760
	ctx.lr = 0x82B41684;
	sub_82AEE760(ctx, base);
	// bl 0x82433fd8
	ctx.lr = 0x82B41688;
	sub_82433FD8(ctx, base);
	// mr r4,r31
	ctx.r4.u64 = r31.u64;
	// li r5,0
	ctx.r5.s64 = 0;
	// bl 0x82431948
	ctx.lr = 0x82B41694;
	sub_82431948(ctx, base);
	// li r26,1
	r26.s64 = 1;
	// b 0x82b415a8
	goto loc_82B415A8;
loc_82B4169C:
	{ static std::atomic<int> nq{0}; const int kq = nq++;
	  if (kq < 6 || (kq % 500) == 0) {
	    const uint32_t it = r31.u32;
	    printf("[LOTRQWAIT2] #%d q=%08X item=%08X frame=%u | [100]=%u [108]=%u [96]=%08X [104]=%08X [112]=%08X | words:", kq, r27.u32, it, PPC_LOAD_U32(0x82F50210u + 5028u),
	           PPC_LOAD_U32(it + 100), PPC_LOAD_U32(it + 108), PPC_LOAD_U32(it + 96), PPC_LOAD_U32(it + 104), PPC_LOAD_U32(it + 112));
	    for (int i = 0; i < 32; ++i) printf(" %08X", PPC_LOAD_U32(it + i * 4));
	    printf(" sid=%d\n", g_sched_id); fflush(stdout); } }
	// li r3,10
	ctx.r3.s64 = 10;
	// bl 0x82cfc498
	ctx.lr = 0x82B416A4;
	sub_82CFC498(ctx, base);
	// b 0x82b415ac
	goto loc_82B415AC;
loc_82B416A8:
	// mr r3,r30
	ctx.r3.u64 = r30.u64;
	// bl 0x82d76cc0
	ctx.lr = 0x82B416B0;
	__imp__RtlLeaveCriticalSection(ctx, base);
	// mr r3,r26
	ctx.r3.u64 = r26.u64;
	// addi r1,r1,144
	ctx.r1.s64 = ctx.r1.s64 + 144;
	// b 0x82c85870
	return;
}


// Run 138 (print only): the level-unload routine sub_8277CA90 (pushes the "StreamingLevel::Unload" job the console never pushes in this phase): who calls it.
extern "C" PPC_FUNC(__imp__sub_8277CA90);
PPC_FUNC(sub_8277CA90) {
    static std::atomic<int> n{0}; const int k = n++;
    if (k < 8) {
        uint32_t fr = ctx.r1.u32, rets[6] = {0, 0, 0, 0, 0, 0};
        for (int i = 0; i < 6 && fr > 0x10000; ++i) { const uint32_t nx = PPC_LOAD_U32(fr); if (nx <= fr || nx - fr > 0x100000) break; rets[i] = PPC_LOAD_U32(nx - 8); fr = nx; }
        printf("[LOTRUNLOAD] sub_8277CA90 #%d r3=%08X lr=%08X chain %08X %08X %08X %08X %08X %08X frame=%u sid=%d\n", k, ctx.r3.u32, (uint32_t)ctx.lr, rets[0], rets[1], rets[2], rets[3], rets[4], rets[5], PPC_LOAD_U32(0x82F50210u + 5028u), g_sched_id);
        fflush(stdout);
    }
    __imp__sub_8277CA90(ctx, base);
}

// Run 141 (print only; evidence: the triage session's static read, and runs 138-140: the item sub_82B41588 polls has [item+100]==0 and byte [item+104]==0x80, i.e.
// it was posted as a job (non-owner path of sub_82B42478) and sub_82AEE908 (the only writer of [item+100]==2) has not run on it; the queue's pending list holds
// 82B24580 (DoLoad) nodes behind the running Unload job 8277ADB8). Who runs jobs: sub_8246CCF0 is the executor loop seen in GDB.
extern "C" PPC_FUNC(__imp__sub_82AEE908);
PPC_FUNC(sub_82AEE908) {
    static std::atomic<int> n{0}; const int k = n++; const uint32_t it = ctx.r3.u32;
    if (k < 60) { printf("[LOTRLOADRES] enter #%d item=%08X [100]=%u [104]=%08X [112]=%u frame=%u sid=%d%c", k, it, PPC_LOAD_U32(it + 100), PPC_LOAD_U32(it + 104), PPC_LOAD_U32(it + 112), PPC_LOAD_U32(0x82F50210u + 5028u), g_sched_id, 10); fflush(stdout); }
    __imp__sub_82AEE908(ctx, base);
    if (k < 60) { printf("[LOTRLOADRES] leave #%d item=%08X [100]=%u sid=%d%c", k, it, PPC_LOAD_U32(it + 100), g_sched_id, 10); fflush(stdout); }
}
extern "C" PPC_FUNC(__imp__sub_82B42478);
PPC_FUNC(sub_82B42478) {
    static std::atomic<int> n{0}; const int k = n++; const uint32_t it = ctx.r3.u32, lr = (uint32_t)ctx.lr;
    const uint32_t b104 = PPC_LOAD_U32(it + 104), r112 = PPC_LOAD_U32(it + 112);
    __imp__sub_82B42478(ctx, base);
    if (k < 80) { printf("[LOTRADDREF] #%d item=%08X lr=%08X [112] %u -> %u [104] %08X -> %08X [100]=%u frame=%u sid=%d%c", k, it, lr, r112, PPC_LOAD_U32(it + 112), b104, PPC_LOAD_U32(it + 104), PPC_LOAD_U32(it + 100), PPC_LOAD_U32(0x82F50210u + 5028u), g_sched_id, 10); fflush(stdout); }
}
extern "C" PPC_FUNC(__imp__sub_8246CCF0);
PPC_FUNC(sub_8246CCF0) {
    static std::atomic<int> n{0}; const int k = n++;
    printf("[LOTRJOBRUN] executor loop sub_8246CCF0 #%d entered r3=%08X sid=%d%c", k, ctx.r3.u32, g_sched_id, 10); fflush(stdout);
    __imp__sub_8246CCF0(ctx, base);
    printf("[LOTRJOBRUN] executor loop #%d returned sid=%d%c", k, g_sched_id, 10); fflush(stdout);
}

// Run 141 (print only): the owner-thread test sub_8245D688 (r3 = [[r13]+4] descriptor compare); shows whether each thread now sees its own static TLS block.
extern "C" PPC_FUNC(__imp__sub_8245D688);
PPC_FUNC(sub_8245D688) {
    static std::atomic<int> n{0}; const int k = n++; const uint32_t r13 = ctx.r13.u32, blk = PPC_LOAD_U32(r13 + 0), r3 = ctx.r3.u32;
    __imp__sub_8245D688(ctx, base);
    if (k < 40) { printf("[LOTROWNER] #%d r13=%08X [r13+0]=%08X [[r13]+4]=%08X r3(arg)=%08X -> %u sid=%d%c", k, r13, blk, PPC_LOAD_U32(blk + 4), r3, ctx.r3.u32, g_sched_id, 10); fflush(stdout); }
}

// Run 162: sub_82CAB9D0 reads the XMA ContextArrayAddress register (0x7FEA1800) once and caches it; the game derives every context's hardware
// index from it. The decoder (and the register) did not exist yet, so the game cached 0 and kicked contexts 0xD040-ish (XMA other-store addr
// 7FEA3348, kicks=0). TCS calls lswtcs_xma_boot() right before this read. LSWTCS_LOTR_XMAMMIO=0 skips it.
extern "C" void lswtcs_xma_boot();
extern "C" PPC_FUNC(__imp__sub_82CAB9D0);
PPC_FUNC(sub_82CAB9D0) {
    static const bool on = [] { const char* e = getenv("LSWTCS_LOTR_XMAMMIO"); return !(e && e[0] == '0'); }();
    if (on) lswtcs_xma_boot();
    __imp__sub_82CAB9D0(ctx, base);
}

// Run 166 (LOTR diagnostic, LSWTCS_LOTRTRACE=0 off): the voice-update functions that stop being called ~30 s into the run (runs 164-165): the first call and the
// last 6 calls of each (time, scheduler id, lr, r3, r4, 16 words at r3), and a report once a function has not been called for 4 s, with the wait state of
// the thread that made the last call and the time of the last NtReadFile.
struct LotrTraceEnt { uint64_t ms = 0; int sid = -1; uint32_t lr = 0, r3 = 0, r4 = 0, w[16] = {}; };
struct LotrTrace { uint32_t addr; uint64_t n = 0, reported_n = ~0ull; LotrTraceEnt first, ring[6]; std::mutex mu; };
static LotrTrace g_lotr_tr[4] = {{0x82CD6B28u}, {0x82CC33D8u}, {0x82CA8450u}, {0x82CABC80u}};
static void lotr_trace_call(int idx, PPCContext& ctx, uint8_t* base) {
    LotrTraceEnt e; e.ms = lotr_wait_now_ms(); e.sid = g_sched_id; e.lr = (uint32_t)ctx.lr; e.r3 = ctx.r3.u32; e.r4 = ctx.r4.u32;
    if (e.r3 >= 0x10000u && e.r3 < 0xA0000000u) for (int i = 0; i < 16; ++i) e.w[i] = PPC_LOAD_U32(e.r3 + i * 4);
    LotrTrace& t = g_lotr_tr[idx];
    std::lock_guard<std::mutex> lk(t.mu);
    if (t.n == 0) {
        t.first = e;
        printf("[LOTRTRACE] %08X first call t=%llus sid=%d lr=%08X r3=%08X r4=%08X%c", t.addr, (unsigned long long)((e.ms - g_lotr_t0) / 1000), e.sid, e.lr, e.r3, e.r4, 10); fflush(stdout);
    }
    t.ring[t.n % 6] = e; ++t.n;
}
static void lotr_trace_report_thread() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        const uint64_t now = lotr_wait_now_ms();
        for (int i = 0; i < 4; ++i) {
            LotrTrace& t = g_lotr_tr[i]; std::lock_guard<std::mutex> lk(t.mu);
            if (!t.n || t.reported_n == t.n) continue;
            const LotrTraceEnt& last = t.ring[(t.n - 1) % 6];
            if (now - last.ms < 4000) continue;
            t.reported_n = t.n;
            printf("[LOTRTRACE] %08X STOPPED: %llu calls, last at t=%llus (now t=%llus), last NtReadFile t=%llus, last call sid=%d%c", t.addr, (unsigned long long)t.n,
                   (unsigned long long)((last.ms - g_lotr_t0) / 1000), (unsigned long long)((now - g_lotr_t0) / 1000), (unsigned long long)((g_lotr_last_read_ms.load() - g_lotr_t0) / 1000), last.sid, 10);
            for (uint64_t k = t.n > 6 ? t.n - 6 : 0; k < t.n; ++k) {
                const LotrTraceEnt& e = t.ring[k % 6];
                printf("[LOTRTRACE]   call #%llu t=%.2fs sid=%d lr=%08X r3=%08X r4=%08X w:", (unsigned long long)k, double(e.ms - g_lotr_t0) / 1000.0, e.sid, e.lr, e.r3, e.r4);
                for (int w = 0; w < 16; ++w) printf(" %08X", e.w[w]);
                printf("%c", 10);
            }
            if (last.sid >= 0 && last.sid < LSW_SCHED_MAX) {
                LotrWaitSlot& ws = g_lotr_wait[last.sid];
                printf("[LOTRTRACE]   thread sid %d (entry %08X) now: kind=%u obj=%08X lr=%08X waiting %llu ms, %llu waits so far%c", last.sid, g_sp_entry[last.sid], ws.kind.load(), ws.obj.load(), ws.lr.load(),
                       ws.kind.load() ? (unsigned long long)(now - ws.since_ms.load()) : 0ull, (unsigned long long)ws.n.load(), 10);
            }
            fflush(stdout);
        }
    }
}
static const int g_lotr_trace_started = [] { const char* e = getenv("LSWTCS_LOTRTRACE"); if (!(e && e[0] == '0')) std::thread(lotr_trace_report_thread).detach(); return 1; }();
#define LOTR_TRACE_HOOK(A, IDX) extern "C" PPC_FUNC(__imp__sub_##A); PPC_FUNC(sub_##A) { lotr_trace_call(IDX, ctx, base); __imp__sub_##A(ctx, base); }
LOTR_TRACE_HOOK(82CD6B28, 0)
LOTR_TRACE_HOOK(82CC33D8, 1)
LOTR_TRACE_HOOK(82CA8450, 2)
LOTR_TRACE_HOOK(82CABC80, 3)

// Run 172 (LOTR diagnostic, LSWTCS_LOTRLOADER=0 off): run 170 ended with the main thread calling the loader update sub_825BDBA0 ~270,000 times
// per second without a kernel wait (no frames after t=117 s). Every 200,000 calls: the caller, the loader state (+68), the job object at +80 and
// its status word (+16, the state waits for 3..6), 16 words of each, and the guest stack's return addresses (back chain: saved LR at [prev sp - 8]).
extern "C" PPC_FUNC(__imp__sub_825BDBA0);
PPC_FUNC(sub_825BDBA0) {
    static const bool on = [] { const char* e = getenv("LSWTCS_LOTRLOADER"); return !(e && e[0] == '0'); }();
    if (on) {
        static std::atomic<uint64_t> n{0}; static std::atomic<int> shown{0};
        const uint64_t k = ++n;
        if (k % 200000 == 0 && shown.load() < 40) {
            ++shown;
            const uint32_t o = ctx.r3.u32;
            auto ok = [](uint32_t a) { return a >= 0x10000u && a < 0xA0000000u; };
            char b[1400]; int q = snprintf(b, sizeof b, "[LOTRLOADER] call #%llu t=%llus sid=%d lr=%08X obj=%08X state=%u",
                                           (unsigned long long)k, (unsigned long long)((lotr_wait_now_ms() - g_lotr_t0) / 1000), g_sched_id, (uint32_t)ctx.lr, o, ok(o) ? PPC_LOAD_U32(o + 68) : 0);
            if (ok(o)) {
                q += snprintf(b + q, sizeof b - q, " w:"); for (int i = 0; i < 28; ++i) q += snprintf(b + q, sizeof b - q, " %08X", PPC_LOAD_U32(o + i * 4));
                const uint32_t j = PPC_LOAD_U32(o + 80);
                if (ok(j)) { q += snprintf(b + q, sizeof b - q, " | job %08X:", j); for (int i = 0; i < 18; ++i) q += snprintf(b + q, sizeof b - q, " %08X", PPC_LOAD_U32(j + i * 4)); }
            }
            q += snprintf(b + q, sizeof b - q, " | stack:");
            uint32_t sp = ctx.r1.u32;
            for (int d = 0; d < 14 && ok(sp); ++d) { const uint32_t prev = PPC_LOAD_U32(sp); if (!ok(prev) || prev <= sp) break; q += snprintf(b + q, sizeof b - q, " %08X", PPC_LOAD_U32(prev - 8)); sp = prev; }
            printf("%s%c", b, 10); fflush(stdout);
        }
    }
    __imp__sub_825BDBA0(ctx, base);
}

// Run 174 (LOTR diagnostic, LSWTCS_LOTRQUERY=0 off): run 173 ended with sid 7 (the thread that kicks the ring) looping in sub_8254DA88 on
// sub_82D089E8 = the query GetData (r5 = 4 bytes, type word +4 = 9) returning 1 (not ready). Ready needs the device's completed fence
// (*[dev+11024]) to reach the query's fence (+24); when the query fence is the current one ([dev+11036]) it flushes (sub_82D0FDC0), which is
// skipped while [dev+13600] != 0 or byte [dev+11068] bit 0x80. Every 20,000 calls (and the first 3): these words and the result.
extern "C" PPC_FUNC(__imp__sub_82D089E8);
PPC_FUNC(sub_82D089E8) {
    static const bool on = [] { const char* e = getenv("LSWTCS_LOTRQUERY"); return !(e && e[0] == '0'); }();
    const uint32_t q = ctx.r3.u32, lr = (uint32_t)ctx.lr, r5 = ctx.r5.u32, r6 = ctx.r6.u32, r4 = ctx.r4.u32;
    __imp__sub_82D089E8(ctx, base);
    // Run 176 fix (LSWTCS_LOTR_QUERYWALK=0 off): the ring is only walked when the CPU enters a hooked D3D wait (fence, ring space, phase, swap).
    // GetData polls the fence memory itself, so with kicked but unwalked dwords (run 176: rptr 15815, CP_RB_WPTR 15818) the query never became
    // ready and sid 7 spun forever. On the console the GPU runs on its own; here: when the answer is "not ready" and the ring has unwalked
    // work, walk it (as a fence wait does) and ask again.
    static const bool qwalk = [] { const char* e = getenv("LSWTCS_LOTR_QUERYWALK"); return !(e && e[0] == '0'); }();
    if (qwalk && ctx.r3.u32 == 1 && g_rb_base && g_rb_size && g_rb_rptr_dwords % (g_rb_size >> 2) != PPC_LOAD_U32(0x7FC80714u) % (g_rb_size >> 2)) {
        static std::atomic<uint64_t> nw{0}; if (++nw <= 4 || (nw % 10000) == 0) { printf("[LOTRQUERY] walk #%llu: rptr=%u CP_RB_WPTR=%u%c", (unsigned long long)nw.load(), g_rb_rptr_dwords, PPC_LOAD_U32(0x7FC80714u), 10); fflush(stdout); }
        pm4_walk_site(&ctx, 0);
        ctx.r3.u32 = q; ctx.r4.u32 = r4; ctx.r5.u32 = r5; ctx.r6.u32 = r6; ctx.lr = lr;
        __imp__sub_82D089E8(ctx, base);
    }
    if (on) {
        static std::atomic<uint64_t> n{0}; static std::atomic<int> shown{0};
        const uint64_t k = ++n;
        if ((k <= 3 || k % 20000 == 0) && shown.load() < 60) {
            ++shown;
            auto ok = [](uint32_t a) { return a >= 0x10000u && a < 0xA0000000u; };
            char b[900]; int p = snprintf(b, sizeof b, "[LOTRQUERY] GetData #%llu t=%llus sid=%d lr=%08X q=%08X size=%u flags=%u -> r3=%08X",
                                          (unsigned long long)k, (unsigned long long)((lotr_wait_now_ms() - g_lotr_t0) / 1000), g_sched_id, lr, q, r5, r6, ctx.r3.u32);
            if (ok(q)) {
                p += snprintf(b + p, sizeof b - p, " q:"); for (int i = 0; i < 12; ++i) p += snprintf(b + p, sizeof b - p, " %08X", PPC_LOAD_U32(q + i * 4));
                const uint32_t dev = PPC_LOAD_U32(q);
                if (ok(dev)) {
                    const uint32_t fp = PPC_LOAD_U32(dev + 11024);
                    p += snprintf(b + p, sizeof b - p, " | dev=%08X fenceptr=%08X completed=%08X current=%08X [13600]=%08X [11068]=%02X", dev, fp, ok(fp) ? PPC_LOAD_U32(fp) : 0,
                                  PPC_LOAD_U32(dev + 11036), PPC_LOAD_U32(dev + 13600), PPC_LOAD_U8(dev + 11068));
                    p += snprintf(b + p, sizeof b - p, " | ring rptr=%u CP_RB_WPTR=%u kicks=%llu", g_rb_rptr_dwords, PPC_LOAD_U32(0x7FC80714u), (unsigned long long)g_kicks);   // run 176
                }
            }
            printf("%s%c", b, 10); fflush(stdout);
        }
    }
}

// 30 Nov 2026 (console gameplay 5 crash after the sound heap 0x97BEA684 filled: 136 XMA contexts created, 0 released). The XDK XMA
// playback library's create (sub_82CAA378) and destroy (sub_82CA9C90) are reached through pointers, and the generated code keeps no LR
// on the guest stack, so who calls them is read from the native frame chain (offsets from __start__, for addr2line on the kept ELF).
extern "C" char __start__;
static void lotr_native_chain(const char* tag, uint32_t n, uint32_t r3) {
    const uint64_t b = (uint64_t)&__start__;
    uint64_t fp = (uint64_t)__builtin_frame_address(0);
    char line[400]; int k = snprintf(line, sizeof line, "[LOTRXMAPB] %s #%u r3=%08X native chain:", tag, n, r3);
    for (int d = 0; d < 14 && fp && !(fp & 7) && k < 360; ++d) {
        const uint64_t next = ((uint64_t*)fp)[0], ret = ((uint64_t*)fp)[1];
        k += snprintf(line + k, sizeof line - k, " +0x%llX", (unsigned long long)(ret - b));
        if (next <= fp || next - fp > 0x100000) break;
        fp = next;
    }
    puts(line); fflush(stdout);
}
extern "C" PPC_FUNC(__imp__sub_82CAA378);
PPC_FUNC(sub_82CAA378) {
    static std::atomic<uint32_t> n{0}; const uint32_t k = ++n;
    if (k <= 12 || (k % 32) == 0) printf("[LOTRXMAPB] playback create #%u r3=%08X guest lr=%08X%c", k, ctx.r3.u32, (uint32_t)ctx.lr, 10);
    __imp__sub_82CAA378(ctx, base);
}
extern "C" PPC_FUNC(__imp__sub_82CA9C90);
PPC_FUNC(sub_82CA9C90) {
    static std::atomic<uint32_t> n{0}; const uint32_t k = ++n;
    if (k <= 12 || (k % 32) == 0) {
        printf("[LOTRXMAPB] destroy #%u obj=%08X playback[+512]=%08X%c", k, ctx.r3.u32, PPC_LOAD_U32(ctx.r3.u32 + 512), 10);
        printf("[LOTRXMAPB] destroy #%u guest lr=%08X%c", k, (uint32_t)ctx.lr, 10);
    }
    __imp__sub_82CA9C90(ctx, base);
}
// 30 Nov 2026: XAudio's source-voice creation (sub_82C9EC60, reached through a pointer): its guest caller (NuSound) and arguments.
extern "C" PPC_FUNC(__imp__sub_82C9EC60);
PPC_FUNC(sub_82C9EC60) {
    static std::atomic<uint32_t> n{0}; const uint32_t k = ++n;
    if (k <= 16 || (k % 32) == 0) { printf("[LOTRVOICE] create #%u r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X guest lr=%08X%c", k, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, (uint32_t)ctx.lr, 10); fflush(stdout); }
    if (k <= 4) {   // the callback interface NuSound passes (r8 = sound object + 352): its vtable's first 10 methods
        const uint32_t cb = ctx.r8.u32, vt = cb ? PPC_LOAD_U32(cb) : 0;
        printf("[LOTRVOICE]   callback %08X vtable %08X:", cb, vt);
        for (int m = 0; m < 10 && vt; ++m) printf(" %08X", PPC_LOAD_U32(vt + m * 4));
        printf("%c", 10); fflush(stdout);
    }
    __imp__sub_82C9EC60(ctx, base);
}
// 30 Nov 2026: NuSound's per-sound query of the voice's SamplesPlayed (sub_8254F988: voice->GetState, returns the 64-bit SamplesPlayed).
// One sound object (the first seen after LSWTCS_VOICETRACE calls) is followed: its value each call, and the caller (to read the comparison).
extern "C" PPC_FUNC(__imp__sub_8254F988);
PPC_FUNC(sub_8254F988) {
    static const uint32_t skip = [] { const char* e = getenv("LSWTCS_VOICETRACE"); return e ? uint32_t(atoi(e)) : 0u; }();
    static std::atomic<uint32_t> n{0}; static uint32_t obj = 0; static int shown = 0;
    const uint32_t k = ++n, me = ctx.r3.u32, lr = (uint32_t)ctx.lr;
    __imp__sub_8254F988(ctx, base);
    if (skip && k >= skip && !obj) obj = me;
    if (obj && me == obj && shown < 300) { ++shown; printf("[VOICETRACE] obj %08X samples played %llu (call %u, lr %08X)%c", me, (unsigned long long)ctx.r3.u64, k, lr, 10); fflush(stdout); }
}

// 30 Nov 2026 [XMEMCENSUS] (LSWTCS_XMEMCENSUS=0 off): the sound heap 0x97BEA684 fills in every run. XMemAlloc (sub_82572680: r3 size,
// r4 attributes, allocator id in bits 16-23) and XMemFree (sub_82572AB0: r3 pointer, r4 attributes): the blocks still allocated, by
// allocator id and guest caller, every 15 s (the 12 largest by live bytes).
#include <map>
#include <mutex>
#include <unordered_map>
struct LotrXmemRec { uint32_t size, key; };
static std::mutex g_xmem_mx;
static std::unordered_map<uint32_t, LotrXmemRec> g_xmem_live;
static std::map<uint32_t, std::pair<uint64_t, uint64_t>> g_xmem_bykey;   // key = id << 24 ^ caller: live blocks, live bytes
static uint64_t g_xmem_allocs = 0, g_xmem_frees = 0, g_xmem_unknown_frees = 0;
// Off by default since build 186: the question it answered is closed (gameplay 6: no [GAMEOOM] in 687 s), and every XMemAlloc / XMemFree
// took a mutex and a map update on the guest turn. LSWTCS_XMEMCENSUS=1 on. [GAMEOOM] still reports a full heap.
static bool xmem_census_on() { static const bool on = [] { const char* e = getenv("LSWTCS_XMEMCENSUS"); return e && e[0] == '1'; }(); return on; }
static void xmem_census_report() {
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(15)) return;
    last = now;
    std::vector<std::pair<uint64_t, uint32_t>> v;
    uint64_t tot = 0;
    for (auto& kv : g_xmem_bykey) { v.push_back({kv.second.second, kv.first}); tot += kv.second.second; }
    std::sort(v.rbegin(), v.rend());
    printf("[XMEMCENSUS] live %zu blocks, %llu KB (allocs %llu, frees %llu, frees of unseen blocks %llu); largest by id/caller:",
           g_xmem_live.size(), (unsigned long long)(tot >> 10), (unsigned long long)g_xmem_allocs, (unsigned long long)g_xmem_frees, (unsigned long long)g_xmem_unknown_frees);
    for (size_t i = 0; i < v.size() && i < 12; ++i) {
        const auto& e = g_xmem_bykey[v[i].second];
        printf(" id%u@%08X:%llux/%lluKB", v[i].second >> 24, 0x82000000u | (v[i].second & 0xFFFFFFu), (unsigned long long)e.first, (unsigned long long)(e.second >> 10));
    }
    printf("%c", 10); fflush(stdout);
}
extern "C" PPC_FUNC(__imp__sub_82572680);
PPC_FUNC(sub_82572680) {
    const uint32_t size = ctx.r3.u32, attr = ctx.r4.u32, lr = (uint32_t)ctx.lr;
    __imp__sub_82572680(ctx, base);
    if (!xmem_census_on() || !ctx.r3.u32) return;
    const uint32_t key = (((attr >> 16) & 0xFF) << 24) | (lr & 0xFFFFFFu);
    std::lock_guard<std::mutex> lk(g_xmem_mx);
    ++g_xmem_allocs;
    g_xmem_live[ctx.r3.u32] = {size, key};
    auto& e = g_xmem_bykey[key]; ++e.first; e.second += size;
    xmem_census_report();
}
extern "C" PPC_FUNC(__imp__sub_82572AB0);
PPC_FUNC(sub_82572AB0) {
    const uint32_t ptr = ctx.r3.u32;
    __imp__sub_82572AB0(ctx, base);
    if (!xmem_census_on() || !ptr) return;
    std::lock_guard<std::mutex> lk(g_xmem_mx);
    ++g_xmem_frees;
    auto it = g_xmem_live.find(ptr);
    if (it == g_xmem_live.end()) { ++g_xmem_unknown_frees; return; }
    auto& e = g_xmem_bykey[it->second.key]; --e.first; e.second -= it->second.size;
    g_xmem_live.erase(it);
}

// 30 Nov 2026 [XATHREAD] (run 224): XAudio's "is this one of my processing threads?" test (sub_82C9D810: GetCurrentThreadId in the engine's id list
// at engine+172, count +176). DestroyVoice (sub_82CC5DF8) does nothing when it answers 1. The first 12 calls and a count every 500, by answer.
extern "C" PPC_FUNC(__imp__sub_82C9D810);
PPC_FUNC(sub_82C9D810) {
    const uint32_t eng = ctx.r3.u32, lr = (uint32_t)ctx.lr;
    const uint32_t kt = PPC_LOAD_U32(ctx.r13.u32 + 256), tid = kt ? PPC_LOAD_U32(kt + 0x14C) : 0xFFFFFFFFu;
    __imp__sub_82C9D810(ctx, base);
    static std::atomic<uint32_t> n{0}, yes{0};
    const uint32_t k = ++n; if (ctx.r3.u32) ++yes;
    if (k <= 12) {
        const uint32_t cnt = PPC_LOAD_U32(eng + 176), lst = PPC_LOAD_U32(eng + 172);
        printf("[XATHREAD] #%u lr=%08X tid=%u engine=%08X list(%u):", k, lr, tid, eng, cnt);
        for (uint32_t i = 0; i < cnt && i < 8 && lst; ++i) printf(" %u", PPC_LOAD_U32(lst + i * 4));
        printf(" -> %u%c", ctx.r3.u32, 10); fflush(stdout);
    } else if (k % 500 == 0) { printf("[XATHREAD] %u calls, %u answered 'XAudio thread'%c", k, yes.load(), 10); fflush(stdout); }
}

// Build 266 (8 December 2026) [SHADERCREATE]: where the game's shaders come from, to decide on a cache of the game's own shader
// compiles. Most of the 453 guest shaders seen in run 479 are not in the executable (built at run time by the game's compiler).
// The three XDK functions that check a shader container's magic (0x102A1100/0x102A1101, rlwinm 0,0,23) are hooked:
//   sub_82D2B638 (r3 device?, r4 container, r5 out): looks like D3DDevice_Create{Vertex,Pixel}Shader (UNVERIFIED);
//   sub_82D26A28 (r3 container, r5/r6 outs) and sub_82D26678 (r3 container, r4 out): container queries (UNVERIFIED).
// Each call adds to a count per (function, three guest return addresses); the first 40 calls print in full with the container's
// first words, whether it sits in the executable image (0x82xxxxxx) or the heap, the guest thread and the ms since the previous
// hooked call on any thread; every 200th call prints the table of call paths. Print only, off by default (LSWTCS_SHADERCREATE=1 turns it on; runs 485-486).
namespace shadercreate {
struct Path { uint32_t fn, r[3]; uint64_t calls, image; };
std::mutex g_mtx;
std::vector<Path> g_paths;
uint64_t g_n = 0, g_last_tick = 0;
bool on() { static const bool v = [] { const char* e = getenv("LSWTCS_SHADERCREATE"); return e && e[0] == '1'; }(); return v; }
void note(uint32_t fn, PPCContext& ctx, uint8_t* base, uint32_t container) {
    if (!on()) return;
    uint32_t r[3] = {(uint32_t)ctx.lr, 0, 0};
    uint32_t fr = ctx.r1.u32;
    for (int i = 1; i < 3 && fr > 0x10000; ++i) {   // back chain at 0(r1), the caller's LR saved at -8 of its frame (XDK convention, as [XGTILEBAD])
        const uint32_t nx = PPC_LOAD_U32(fr);
        if (nx <= fr || nx - fr > 0x100000) break;
        r[i] = PPC_LOAD_U32(nx - 8);
        fr = nx;
    }
    const bool image = (container >> 24) == 0x82;
    const uint64_t now = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::lock_guard<std::mutex> lk(g_mtx);
    const uint64_t k = ++g_n;
    const double since_ms = g_last_tick ? double(now - g_last_tick) / 1e6 : 0.0;
    g_last_tick = now;
    Path* p = nullptr;
    for (auto& q : g_paths) if (q.fn == fn && q.r[0] == r[0] && q.r[1] == r[1] && q.r[2] == r[2]) { p = &q; break; }
    if (!p && g_paths.size() < 64) { g_paths.push_back({fn, {r[0], r[1], r[2]}, 0, 0}); p = &g_paths.back(); }
    if (p) { ++p->calls; p->image += image; }
    if (k <= 40) {
        const uint32_t w0 = container ? PPC_LOAD_U32(container) : 0, w1 = container ? PPC_LOAD_U32(container + 4) : 0;
        const uint32_t w2 = container ? PPC_LOAD_U32(container + 8) : 0, w3 = container ? PPC_LOAD_U32(container + 12) : 0;
        printf("[SHADERCREATE] #%llu sub_%08X container %08X (%s) words %08X %08X %08X %08X | path %08X %08X %08X | sid %d | %.1f ms since the last%c",
               (unsigned long long)k, fn, container, image ? "image" : "heap", w0, w1, w2, w3, r[0], r[1], r[2], g_sched_id, since_ms, 10);
        fflush(stdout);
    }
    if (k % 200 == 0) {
        printf("[SHADERCREATE] %llu calls; paths (function, return addresses, calls, of them in the image):%c", (unsigned long long)k, 10);
        for (const auto& q : g_paths)
            printf("[SHADERCREATE]   sub_%08X %08X %08X %08X: %llu (%llu image)%c", q.fn, q.r[0], q.r[1], q.r[2],
                   (unsigned long long)q.calls, (unsigned long long)q.image, 10);
        fflush(stdout);
    }
}
}  // namespace shadercreate
extern "C" PPC_FUNC(__imp__sub_82D2B638);
extern "C" PPC_FUNC(__imp__sub_82D26A28);
extern "C" PPC_FUNC(__imp__sub_82D26678);
PPC_FUNC(sub_82D2B638) { shadercreate::note(0x82D2B638, ctx, base, ctx.r4.u32); __imp__sub_82D2B638(ctx, base); }
PPC_FUNC(sub_82D26A28) { shadercreate::note(0x82D26A28, ctx, base, ctx.r3.u32); __imp__sub_82D26A28(ctx, base); }
PPC_FUNC(sub_82D26678) { shadercreate::note(0x82D26678, ctx, base, ctx.r3.u32); __imp__sub_82D26678(ctx, base); }

// Build 266, run 485: every created pair came from sub_824D4EB8 (r3 manager, r4 -> a 32-bit key, r5-r10 options), which calls
// sub_82544348 (with the key and options; UNVERIFIED: the compile itself) and then sub_824D4458 (the creates). [SHADERCOMPILE]:
// both timed (wall ms, any thread), the first 30 pairs in full with key and options, every 100th pair a summary: pairs, distinct
// (key, options) seen this session, total and max ms of each. Print only, off by default (LSWTCS_SHADERCREATE=1 turns it on; runs 485-486).
namespace shadercompile {
std::mutex g_mtx;
uint64_t g_pairs = 0, g_pair_ns = 0, g_pair_max = 0, g_comp = 0, g_comp_ns = 0, g_comp_max = 0;
std::unordered_map<uint64_t, uint32_t> g_seen;   // FNV of (key, options) -> times
inline uint64_t now_ns() { return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace shadercompile
extern "C" PPC_FUNC(__imp__sub_824D4EB8);
extern "C" PPC_FUNC(__imp__sub_82544348);
PPC_FUNC(sub_82544348) {
    if (!shadercreate::on()) { __imp__sub_82544348(ctx, base); return; }
    const uint64_t t0 = shadercompile::now_ns();
    __imp__sub_82544348(ctx, base);
    const uint64_t dt = shadercompile::now_ns() - t0;
    std::lock_guard<std::mutex> lk(shadercompile::g_mtx);
    ++shadercompile::g_comp; shadercompile::g_comp_ns += dt;
    if (dt > shadercompile::g_comp_max) shadercompile::g_comp_max = dt;
}
PPC_FUNC(sub_824D4EB8) {
    if (!shadercreate::on()) { __imp__sub_824D4EB8(ctx, base); return; }
    const uint32_t key = ctx.r4.u32 ? PPC_LOAD_U32(ctx.r4.u32) : 0;
    const uint32_t o[6] = {ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint32_t v) { for (int i = 0; i < 4; ++i) { h ^= (v >> (8 * i)) & 0xFF; h *= 1099511628211ull; } };
    mix(key);
    for (uint32_t v : o) mix(v);   // UNVERIFIED: some options may be pointers that differ per call
    const int sid = g_sched_id;
    uint64_t comp_before;
    { std::lock_guard<std::mutex> lk(shadercompile::g_mtx); comp_before = shadercompile::g_comp_ns; }
    const uint64_t t0 = shadercompile::now_ns();
    __imp__sub_824D4EB8(ctx, base);
    const uint64_t dt = shadercompile::now_ns() - t0;
    std::lock_guard<std::mutex> lk(shadercompile::g_mtx);
    using namespace shadercompile;
    const uint64_t k = ++g_pairs;
    g_pair_ns += dt;
    if (dt > g_pair_max) g_pair_max = dt;
    const uint32_t times = ++g_seen[h];
    if (k <= 30) {
        printf("[SHADERCOMPILE] #%llu key %08X options %08X %08X %08X %08X %08X %08X | %.2f ms (inner sub_82544348 %.2f ms) | sid %d | seen %u%c",
               (unsigned long long)k, key, o[0], o[1], o[2], o[3], o[4], o[5], dt / 1e6, (g_comp_ns - comp_before) / 1e6, sid, times, 10);
        fflush(stdout);
    }
    if (k % 100 == 0) {
        printf("[SHADERCOMPILE] %llu pairs, %zu distinct (key, options); pairs %.0f ms (max %.1f), sub_82544348 %llu calls %.0f ms (max %.1f)%c",
               (unsigned long long)k, g_seen.size(), g_pair_ns / 1e6, g_pair_max / 1e6, (unsigned long long)g_comp, g_comp_ns / 1e6,
               g_comp_max / 1e6, 10);
        fflush(stdout);
    }
}

// Hunt for the intermittent corrupted-game-data crash (run 493: sub_8242D760 read a garbage name pointer from a resource hash
// table entry; sub_8249A1D8(r3 resource, r4 out, r5 name) is the lookup). LSWTCS_LOTR_NAMECHECK=1 (off by default): before the
// lookup, walk the same 64-bucket chain and validate each entry's name pointer (entry+116, entries 160 bytes from [[r3+564]+80],
// chains 16-bit [[r3+564]+84]); on the first bad one print the owner, the entry and its neighbours' words, the frame and the
// calling thread. Mode 2 also prints the first 40 good lookups (what a good pointer looks like).
extern "C" PPC_FUNC(__imp__sub_8249A1D8);
static bool lotr_name_ptr_ok(uint32_t p) { return p >= 0x82000000u && p < 0xA0000000u; }
PPC_FUNC(sub_8249A1D8) {
    static const int mode = [] { const char* e = getenv("LSWTCS_LOTR_NAMECHECK"); return e ? atoi(e) : 0; }();
    if (mode) {
        const uint32_t owner = ctx.r3.u32, lr = (uint32_t)ctx.lr, name = ctx.r5.u32;
        static std::atomic<int> nbad{0}, ngood{0};
        if (owner && lotr_name_ptr_ok(owner) && nbad.load() < 6) {
            const uint32_t tab = PPC_LOAD_U32(owner + 564);
            if (lotr_name_ptr_ok(tab)) {
                const uint32_t chain = PPC_LOAD_U32(tab + 84), ents = PPC_LOAD_U32(tab + 80), count = PPC_LOAD_U32(tab + 76);
                if (chain && lotr_name_ptr_ok(ents) && lotr_name_ptr_ok(chain)) {
                    uint32_t h = 0x811C9DC5u;
                    for (uint32_t q = name; lotr_name_ptr_ok(q); ++q) { const uint32_t c = PPC_LOAD_U8(q); if (!c) break; h = (h ^ (c | 0x20 * (c >= 'A' && c <= 'Z'))) * 0x01000193u; if (q - name > 255) break; }
                    int idx = (int16_t)PPC_LOAD_U16(tab + 2 * (44 + (h & 63))); int steps = 0;
                    while (idx != -1 && steps < 4096) {
                        const uint32_t e = ents + (uint32_t)idx * 160u, np = PPC_LOAD_U32(e + 116);
                        bool bad = !lotr_name_ptr_ok(np);
                        if (!bad) { const uint8_t c0 = PPC_LOAD_U8(np); bad = c0 < 0x20 || c0 > 0x7E; }
                        if (bad) {
                            if (nbad++ < 6) {
                                printf("[NAMECHK] BAD name ptr %08X: owner %08X tab %08X ents %08X chain %08X count %u idx %d step %d entry %08X lr %08X sid %d frame %u lookup '%.40s'\n", np, owner, tab, ents, chain, count, idx, steps, e, lr, g_sched_id, PPC_LOAD_U32(0x82F50210u + 5028u), lotr_name_ptr_ok(name) ? (const char*)(base + name) : "?");
                                for (int d = -1; d <= 1; ++d) { const uint32_t ee = e + d * 160; printf("[NAMECHK]   entry%+d %08X:", d, ee); for (int w = 0; w < 40; ++w) printf(" %08X", PPC_LOAD_U32(ee + w * 4)); printf("\n"); }
                                int badn = 0; for (uint32_t i = 0; i < count && i < 100000; ++i) { const uint32_t p2 = PPC_LOAD_U32(ents + i * 160u + 116); if (!lotr_name_ptr_ok(p2)) ++badn; }
                                printf("[NAMECHK]   %d of %u entries have bad name pointers\n", badn, count); fflush(stdout);
                            }
                            break;
                        }
                        idx = (int16_t)PPC_LOAD_U16(chain + 2 * idx); ++steps;
                    }
                    if (mode == 2 && ngood++ < 40) { printf("[NAMECHK] ok owner %08X tab %08X ents %08X count %u lookup '%.40s' lr %08X\n", owner, tab, ents, count, lotr_name_ptr_ok(name) ? (const char*)(base + name) : "?", lr); fflush(stdout); }
                }
            }
        }
    }
    __imp__sub_8249A1D8(ctx, base);
}
