// LOTR (7 December 2026): cutscene and FMV movie logs, [CUTLOG], for the maintainer's black-cutscene hunt (play sessions 1-2 showed
// some cutscenes black, not located). Off unless LSWTCS_CUTLOG=1 (then each hook prints; at most 400 lines per hook).
// Included by lotr_game_hooks.inc before lotr_fn_counts.inc (tools/gen_fn_counts.py skips functions hooked here).
// Each wraps the guest function and calls it unchanged. The roles come from the strings each function builds or is
// registered under (tools/str_xref.py); argument meanings are UNVERIFIED unless said.
//   sub_82569E90  builds "movies\%s\%dfps\%s.fmv" (r3 = the movie's name, copied first)   -> [CUTLOG] fmvpath
//   sub_8256CAF8  builds "NuFmvStream - %s" (the stream's open, r4 = name?)                 -> [CUTLOG] fmvopen
//   sub_8256A6A0  builds "NuFmvStream - NO FILE"                                            -> [CUTLOG] fmvnofile
//   sub_82B24590  the script function "cutscene_start" (table entry 82EFE238)               -> [CUTLOG] script_start
//   sub_82AEEBD0  the script function "cutscene_end" (82EFE240)                             -> [CUTLOG] script_end
//   sub_82B3EA50  the script function "PlayCutscene" (82F0D3E0)                             -> [CUTLOG] playcutscene
//   sub_82B781A0  builds "!dynamically loading cutscene: %s ..." (a cutscene not preloaded)  -> [CUTLOG] dynload
// sub_82B42478 (CutsceneResourcePacket::DoLoad's string) is already logged as [LOTRADDREF].

static bool lotr_cutlog_on() { static const bool on = [] { const char* e = getenv("LSWTCS_CUTLOG"); return e && e[0] == '1'; }(); return on; }
static uint32_t lotr_cut_frame(uint8_t* base) { return PPC_LOAD_U32(0x82F50210u + 5028u); }   // the game's frame counter, as [LOTRLOADRES]
static void lotr_cut_str(uint8_t* base, uint32_t p, char* out, int cap) {
    out[0] = '-'; out[1] = 0;
    if (!lotr_gp(p)) return;
    int i = 0;
    for (; i < cap - 1; ++i) { const char c = (char)PPC_LOAD_U8(p + i); if (!c) break; out[i] = (c >= 32 && c < 127) ? c : '?'; }
    out[i] = 0;
}
static void lotr_cut_line(const char* what, PPCContext& ctx, uint8_t* base, int k, uint32_t str_reg, uint32_t ret, bool has_ret) {
    char s[96];
    lotr_cut_str(base, str_reg, s, sizeof s);
    if (has_ret)
        printf("[CUTLOG] %s #%d r3=%08X r4=%08X r5=%08X str=\"%s\" -> %08X lr=%08X frame=%u shm=%u sid=%d\n", what, k, ctx.r3.u32, ctx.r4.u32,
               ctx.r5.u32, s, ret, (uint32_t)ctx.lr, lotr_cut_frame(base), g_shm_frame, g_sched_id);
    else
        printf("[CUTLOG] %s #%d r3=%08X r4=%08X r5=%08X str=\"%s\" lr=%08X frame=%u shm=%u sid=%d\n", what, k, ctx.r3.u32, ctx.r4.u32,
               ctx.r5.u32, s, (uint32_t)ctx.lr, lotr_cut_frame(base), g_shm_frame, g_sched_id);
    fflush(stdout);
}
// Emulator run 443 (Prologue, 7 December 2026): the three FMV hooks never fired (no movie at boot, in the intro or the
// Prologue); script_start / script_end ran 490 times each at one load (frame 328, one caller: they are evaluated, not only
// called at a cutscene's start), and dynload ran once a frame from 82769234. So those ("chatty") print their first 12 calls,
// then only a call from a caller not seen before or whose result turns zero / non-zero for that caller, and a count every 900 frames.
struct CutChatty { std::mutex mu; uint32_t lr[24] = {}, ret[24] = {}; int nlr = 0; uint32_t count = 0, count_logged = 0, frame_logged = 0; };
static bool lotr_cut_chatty_pick(CutChatty& c, const char* what, uint32_t lr, uint32_t ret, uint32_t frame, int k) {
    std::lock_guard<std::mutex> lk(c.mu);
    ret = ret != 0;   // pointers differ call to call (run 443): only zero / non-zero counts as a change
    ++c.count;
    if (frame >= c.frame_logged + 900 && c.count != c.count_logged) {
        printf("[CUTLOG] %s: %u calls so far, frame=%u\n", what, c.count, frame); fflush(stdout);
        c.frame_logged = frame; c.count_logged = c.count;
    }
    for (int i = 0; i < c.nlr; ++i)
        if (c.lr[i] == lr) { const bool changed = c.ret[i] != ret; c.ret[i] = ret; return k < 12 || changed; }
    if (c.nlr < 24) { c.lr[c.nlr] = lr; c.ret[c.nlr] = ret; ++c.nlr; return true; }
    return k < 12;
}
// Entry line (arguments), the call, then a return line with r3. The string shown is the given register's at entry.
#define LOTR_CUTHOOK(addr, what, strreg, chatty)                                                                 \
    extern "C" PPC_FUNC(__imp__sub_##addr);                                                                      \
    PPC_FUNC(sub_##addr) {                                                                                       \
        if (!lotr_cutlog_on()) { __imp__sub_##addr(ctx, base); return; }                                         \
        static std::atomic<int> n{0}; const int k = n++;                                                         \
        PPCContext in = ctx;                                                                                     \
        if (!(chatty)) {                                                                                         \
            if (k < 400) lotr_cut_line(what, in, base, k, in.strreg.u32, 0, false);                              \
            __imp__sub_##addr(ctx, base);                                                                        \
            if (k < 400) { printf("[CUTLOG] %s #%d returned r3=%08X frame=%u\n", what, k, ctx.r3.u32, lotr_cut_frame(base)); fflush(stdout); } \
            return;                                                                                              \
        }                                                                                                        \
        static CutChatty cc;                                                                                     \
        __imp__sub_##addr(ctx, base);                                                                            \
        if (lotr_cut_chatty_pick(cc, what, (uint32_t)in.lr, ctx.r3.u32, lotr_cut_frame(base), k))               \
            lotr_cut_line(what, in, base, k, in.strreg.u32, ctx.r3.u32, true);                                   \
    }

LOTR_CUTHOOK(82569E90, "fmvpath", r3, false)
LOTR_CUTHOOK(8256CAF8, "fmvopen", r4, false)
LOTR_CUTHOOK(8256A6A0, "fmvnofile", r3, false)
LOTR_CUTHOOK(82B3EA50, "playcutscene", r3, false)
LOTR_CUTHOOK(82B24590, "script_start", r3, true)
LOTR_CUTHOOK(82AEEBD0, "script_end", r3, true)
LOTR_CUTHOOK(82B781A0, "dynload", r3, true)
#undef LOTR_CUTHOOK
