// LOTR (27 November 2026): the 14 kernel/XAM imports LEGO The Lord of the Rings uses that TCS's runtime did not have
// (docs/03-plan.md, M1). Included at the end of kernel_stubs.cpp, so it shares that file's prologue, logging and
// helpers. Semantics follow Xenia's xboxkrnl/xam modules. UNVERIFIED in the game until the first emulator runs; each
// logs its first calls ([LOTRIMP]) so the runs show which ones matter.

#include <string>
#include <vector>

#define LOTR_IMP_LOG(...) do { static int n_ = 0; if (n_ < 4) { n_++; dbg_ram("[LOTRIMP] " __VA_ARGS__); } } while (0)

static inline bool lotr_gp(uint32_t p) { return p >= 0x80000000u && p < LSW_GUEST_PTR_TOP; }   // was 0x94000000 (run 6)

// ── DPCs ────────────────────────────────────────────────────────────────────────────────────────────────────────────
// KDPC: u16 type (19), u8 selected cpu, u8 desired cpu, LIST_ENTRY (8 bytes), routine, context, arg1, arg2.
PPC_FUNC(__imp__KeInitializeDpc) {
    PPC_FUNC_PROLOGUE();
    const uint32_t dpc = ctx.r3.u32;
    LOTR_IMP_LOG("KeInitializeDpc dpc=0x%08X routine=0x%08X context=0x%08X lr=0x%08X\n", dpc, ctx.r4.u32, ctx.r5.u32, (uint32_t)ctx.lr);
    if (!lotr_gp(dpc)) return;
    PPC_STORE_U16(dpc + 0, 19);
    PPC_STORE_U8(dpc + 2, 0);
    PPC_STORE_U8(dpc + 3, 0);
    PPC_STORE_U32(dpc + 4, 0);
    PPC_STORE_U32(dpc + 8, 0);
    PPC_STORE_U32(dpc + 12, ctx.r4.u32);
    PPC_STORE_U32(dpc + 16, ctx.r5.u32);
    PPC_STORE_U32(dpc + 20, 0);
    PPC_STORE_U32(dpc + 24, 0);
}
// KeInsertQueueDpc(dpc r3, arg1 r4, arg2 r5) -> TRUE if queued. Like Xenia, the DPC is recorded but not dispatched:
// running the routine here, on the caller's thread, could take a spin lock the caller holds. The log shows whether
// LOTR depends on it (then: dispatch from the runtime's interrupt path).
PPC_FUNC(__imp__KeInsertQueueDpc) {
    PPC_FUNC_PROLOGUE();
    const uint32_t dpc = ctx.r3.u32;
    static std::atomic<uint32_t> calls{0};
    const uint32_t c = ++calls;
    if (c <= 8 || c % 1000 == 0)
        dbg_ram("[LOTRIMP] KeInsertQueueDpc #%u dpc=0x%08X routine=0x%08X args=0x%08X,0x%08X lr=0x%08X (not dispatched)\n", c,
                dpc, lotr_gp(dpc) ? PPC_LOAD_U32(dpc + 12) : 0, ctx.r4.u32, ctx.r5.u32, (uint32_t)ctx.lr);
    if (!lotr_gp(dpc)) { ctx.r3.u32 = 0; return; }
    PPC_STORE_U32(dpc + 20, ctx.r4.u32);
    PPC_STORE_U32(dpc + 24, ctx.r5.u32);
    ctx.r3.u32 = 1;
}

// ── Process and memory ──────────────────────────────────────────────────────────────────────────────────────────────
PPC_FUNC(__imp__KeSetCurrentProcessType) {
    PPC_FUNC_PROLOGUE();
    LOTR_IMP_LOG("KeSetCurrentProcessType type=%u lr=0x%08X\n", ctx.r3.u32, (uint32_t)ctx.lr);
}
// MmMapIoSpace(unknown r3, address r4, size r5, flags r6): Xenia returns the address itself.
PPC_FUNC(__imp__MmMapIoSpace) {
    PPC_FUNC_PROLOGUE_FREE();
    LOTR_IMP_LOG("MmMapIoSpace 0x%08X addr=0x%08X size=0x%X flags=0x%X lr=0x%08X\n", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, (uint32_t)ctx.lr);
    ctx.r3.u32 = ctx.r4.u32;
}
// MmQueryStatistics(MM_STATISTICS* r3): u32 size (must be 104), total physical pages, kernel pages, then title and
// system sections (11 u32 each: available, total virtual bytes, reserved virtual bytes, physical, pool, stack, image,
// heap, virtual, page table, cache pages), highest physical page. Values as Xenia's (512 MB of 4 KB pages); the title's
// available pages come from what the runtime's physical allocator has left when it can tell, else Xenia's figure.
// UNVERIFIED: the engine may size its heaps from `available`.
extern "C" uint32_t lsw_phys_available();   // kernel_stubs.cpp: largest block the physical allocator can still give
PPC_FUNC(__imp__MmQueryStatistics) {
    PPC_FUNC_PROLOGUE_FREE();   // lsw_phys_available locks
    const uint32_t s = ctx.r3.u32;
    if (!lotr_gp(s) || PPC_LOAD_U32(s) != 104) {
        LOTR_IMP_LOG("MmQueryStatistics bad buffer 0x%08X lr=0x%08X\n", s, (uint32_t)ctx.lr);
        ctx.r3.u32 = 0xC000000Du;   // STATUS_INVALID_PARAMETER
        return;
    }
    const uint32_t total = 0x00020000, kernel = 0x00000100;
    // A/B (run 35 evidence: the game polls this every frame from its main thread and the figure falls 416 MB -> 160 MB -> 32 MB
    // after its own heaps are allocated; UNVERIFIED that it then holds back loading). LSWTCS_LOTR_MMFIXED=1: after the first 3 calls
    // (heap sizing) report Xenia's constant instead of what the physical allocator has left.
    static std::atomic<int> ncall{0};
    static const bool fixed_after = [] { const char* e = getenv("LSWTCS_LOTR_MMFIXED"); return e && e[0] == '1'; }();
    const int callk = ncall++;
    const uint32_t avail_pages = (fixed_after && callk >= 3) ? 0x19FEFu : (lsw_phys_available() >> 12);
    const uint32_t title[11] = {avail_pages, 0x2FFE0000, 0x00160000, 0x00001000, 0x00000800, 0x00000100,
                                0x00000800, 0x00000800, 0x00000800, 0x00000800, 0x00000800};
    const uint32_t system[11] = {0x00000000, 0x00000000, 0x00000000, 0x00001000, 0x00000800, 0x00000100,
                                 0x00000800, 0x00000800, 0x00000800, 0x00000800, 0x00000800};
    PPC_STORE_U32(s + 4, total);
    PPC_STORE_U32(s + 8, kernel);
    for (int i = 0; i < 11; ++i) PPC_STORE_U32(s + 12 + 4 * i, title[i]);
    for (int i = 0; i < 11; ++i) PPC_STORE_U32(s + 56 + 4 * i, system[i]);
    PPC_STORE_U32(s + 100, total - 1);
    LOTR_IMP_LOG("MmQueryStatistics -> title available pages 0x%X lr=0x%08X\n", title[0], (uint32_t)ctx.lr);
    { static std::atomic<int> nq{0}; const int k = nq++; if (k < 6 || (k % 600) == 0) { printf("[LOTRIMP] MmQueryStatistics #%d: title available pages 0x%X (%u KB) lr=0x%08X sid=%d\n", k, title[0], title[0] * 4, (uint32_t)ctx.lr, g_sched_id); fflush(stdout); } }
    ctx.r3.u32 = 0;
}

// ── Strings ─────────────────────────────────────────────────────────────────────────────────────────────────────────
// ANSI_STRING / UNICODE_STRING: u16 Length (bytes, no NUL), u16 MaximumLength, u32 Buffer. Wide characters big-endian.
PPC_FUNC(__imp__RtlInitUnicodeString) {
    PPC_FUNC_PROLOGUE();
    const uint32_t str = ctx.r3.u32, src = ctx.r4.u32;
    if (!lotr_gp(str)) return;
    uint32_t chars = 0;
    if (lotr_gp(src)) while (chars < 0x7FFE && PPC_LOAD_U16(src + chars * 2)) chars++;
    PPC_STORE_U16(str + 0, uint16_t(chars * 2));
    PPC_STORE_U16(str + 2, uint16_t(src ? chars * 2 + 2 : 0));
    PPC_STORE_U32(str + 4, lotr_gp(src) ? src : 0);
}
// RtlUnicodeStringToAnsiString(ANSI_STRING* dst r3, UNICODE_STRING* src r4, BOOLEAN allocate r5).
PPC_FUNC(__imp__RtlUnicodeStringToAnsiString) {
    PPC_FUNC_PROLOGUE();
    const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32;
    const bool alloc = (ctx.r5.u32 & 0xFF) != 0;
    if (!lotr_gp(dst) || !lotr_gp(src)) { ctx.r3.u32 = 0xC000000Du; return; }
    const uint32_t chars = PPC_LOAD_U16(src) / 2, wbuf = PPC_LOAD_U32(src + 4);
    uint32_t abuf = PPC_LOAD_U32(dst + 4), amax = PPC_LOAD_U16(dst + 2);
    if (alloc) {
        abuf = expool_alloc(chars + 1);
        if (!abuf) { ctx.r3.u32 = 0xC0000017u; return; }   // STATUS_NO_MEMORY
        amax = chars + 1;
        PPC_STORE_U32(dst + 4, abuf);
        PPC_STORE_U16(dst + 2, uint16_t(amax));
    }
    const bool fits = chars + 1 <= amax;
    const uint32_t n = fits ? chars : (amax ? amax - 1 : 0);
    if (lotr_gp(abuf)) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint16_t w = lotr_gp(wbuf) ? PPC_LOAD_U16(wbuf + i * 2) : 0;
            PPC_STORE_U8(abuf + i, uint8_t(w < 0x100 ? w : '?'));
        }
        if (amax) PPC_STORE_U8(abuf + n, 0);
    }
    PPC_STORE_U16(dst, uint16_t(n));
    LOTR_IMP_LOG("RtlUnicodeStringToAnsiString %u chars alloc=%d lr=0x%08X\n", chars, alloc, (uint32_t)ctx.lr);
    ctx.r3.u32 = fits ? 0 : 0x80000005u;   // STATUS_BUFFER_OVERFLOW
}
// RtlFreeAnsiString(ANSI_STRING* r3): frees a buffer RtlUnicodeStringToAnsiString allocated.
PPC_FUNC(__imp__RtlFreeAnsiString) {
    PPC_FUNC_PROLOGUE();
    const uint32_t str = ctx.r3.u32;
    if (!lotr_gp(str)) return;
    const uint32_t buf = PPC_LOAD_U32(str + 4);
    bool mine;
    { std::lock_guard<std::mutex> lk(g_expool_mtx); mine = g_expool_blocks.erase(buf) != 0; }
    if (mine) g_phys_free_block(buf);
    PPC_STORE_U16(str + 0, 0);
    PPC_STORE_U16(str + 2, 0);
    PPC_STORE_U32(str + 4, 0);
}

// _snprintf(char* buf r3, size_t count r4, const char* fmt r5, ...): Microsoft semantics (no NUL and -1 when the text
// does not fit). Variadic arguments are 8-byte slots: r6-r10, then the stack's parameter area at r1 + 0x10 + 8 * slot
// (32-bit values in the low word, doubles as the slot's 64 bits), as Xenia reads them.
namespace {
struct LotrGuestArgs {
    PPCContext& ctx;
    uint8_t* base;
    unsigned slot;
    uint64_t next() {
        const unsigned s = slot++;
        if (s < 8) return reg(s);
        return PPC_LOAD_U64(ctx.r1.u32 + 0x10 + 8 * s);
    }
    uint64_t reg(unsigned s) {
        switch (s) {
        case 0: return ctx.r3.u64; case 1: return ctx.r4.u64; case 2: return ctx.r5.u64; case 3: return ctx.r6.u64;
        case 4: return ctx.r7.u64; case 5: return ctx.r8.u64; case 6: return ctx.r9.u64; default: return ctx.r10.u64;
        }
    }
};
// Formats the guest format string with guest arguments into out. Returns the full length of the text.
size_t lotr_guest_format(uint8_t* base, uint32_t fmt, LotrGuestArgs& args, std::string& out) {
    out.clear();
    if (!lotr_gp(fmt)) return 0;
    for (uint32_t p = fmt;; ++p) {
        char c = char(PPC_LOAD_U8(p));
        if (!c) break;
        if (c != '%') { out += c; continue; }
        std::string spec = "%";
        c = char(PPC_LOAD_U8(++p));
        while (c && strchr("-+ #0", c)) { spec += c; c = char(PPC_LOAD_U8(++p)); }
        if (c == '*') { spec += std::to_string(int32_t(args.next())); c = char(PPC_LOAD_U8(++p)); }
        else while (c >= '0' && c <= '9') { spec += c; c = char(PPC_LOAD_U8(++p)); }
        if (c == '.') {
            spec += c; c = char(PPC_LOAD_U8(++p));
            if (c == '*') { spec += std::to_string(int32_t(args.next())); c = char(PPC_LOAD_U8(++p)); }
            else while (c >= '0' && c <= '9') { spec += c; c = char(PPC_LOAD_U8(++p)); }
        }
        int wide = 0;   // 0 int, 1 short, 2 long long
        bool wchar = false;
        for (;;) {
            if (c == 'h') { wide = 1; c = char(PPC_LOAD_U8(++p)); }
            else if (c == 'l') { if (PPC_LOAD_U8(p + 1) == 'l') { wide = 2; ++p; } else wchar = true; c = char(PPC_LOAD_U8(++p)); }
            else if (c == 'I' && PPC_LOAD_U8(p + 1) == '6' && PPC_LOAD_U8(p + 2) == '4') { wide = 2; p += 3; c = char(PPC_LOAD_U8(p)); }
            else if (c == 'I' && PPC_LOAD_U8(p + 1) == '3' && PPC_LOAD_U8(p + 2) == '2') { p += 3; c = char(PPC_LOAD_U8(p)); }
            else if (c == 'z' || c == 't' || c == 'j') { c = char(PPC_LOAD_U8(++p)); }
            else break;
        }
        if (!c) break;
        char tmp[512];
        switch (c) {
        case '%': out += '%'; break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            const uint64_t v = args.next();
            if (wide == 2) { spec += "ll"; spec += c; snprintf(tmp, sizeof tmp, spec.c_str(), (long long)v); }
            else {
                spec += c;
                const bool sgn = c == 'd' || c == 'i';
                const int64_t sv = wide == 1 ? int64_t(int16_t(v)) : int64_t(int32_t(v));
                const uint64_t uv = wide == 1 ? uint64_t(uint16_t(v)) : uint64_t(uint32_t(v));
                snprintf(tmp, sizeof tmp, spec.c_str(), sgn ? int(sv) : int(uint32_t(uv)));
            }
            out += tmp;
            break;
        }
        case 'p': snprintf(tmp, sizeof tmp, "%08X", uint32_t(args.next())); out += tmp; break;
        case 'c': case 'C': { spec += 'c'; snprintf(tmp, sizeof tmp, spec.c_str(), int(uint8_t(args.next()))); out += tmp; break; }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            uint64_t bits = args.next();
            double d;
            memcpy(&d, &bits, 8);
            spec += c;
            snprintf(tmp, sizeof tmp, spec.c_str(), d);
            out += tmp;
            break;
        }
        case 's': case 'S': {
            const uint32_t sp = uint32_t(args.next());
            std::string s;
            const bool w = (c == 'S') != wchar;   // %S / %ls: wide
            if (!lotr_gp(sp)) s = "(null)";
            else if (w) for (uint32_t i = 0; i < 4096; ++i) { uint16_t ch = PPC_LOAD_U16(sp + 2 * i); if (!ch) break; s += char(ch < 0x100 ? ch : '?'); }
            else for (uint32_t i = 0; i < 65536; ++i) { char ch = char(PPC_LOAD_U8(sp + i)); if (!ch) break; s += ch; }
            spec += 's';
            std::vector<char> big(s.size() + 512);
            snprintf(big.data(), big.size(), spec.c_str(), s.c_str());
            out += big.data();
            break;
        }
        case 'n': args.next(); break;   // not supported: writes nothing
        default: out += spec; out += c; break;
        }
    }
    return out.size();
}
}  // namespace

PPC_FUNC(__imp___snprintf) {
    PPC_FUNC_PROLOGUE();
    const uint32_t buf = ctx.r3.u32, count = ctx.r4.u32;
    LotrGuestArgs args{ctx, base, 3};
    std::string text;
    const size_t len = lotr_guest_format(base, ctx.r5.u32, args, text);
    const uint32_t n = uint32_t(len < count ? len : count);
    if (lotr_gp(buf)) {
        for (uint32_t i = 0; i < n; ++i) PPC_STORE_U8(buf + i, uint8_t(text[i]));
        if (len < count) PPC_STORE_U8(buf + len, 0);
    }
    LOTR_IMP_LOG("_snprintf \"%.80s\" count=%u lr=0x%08X\n", text.c_str(), count, (uint32_t)ctx.lr);
    ctx.r3.s64 = len <= count ? int64_t(len) : -1;
}

// ── Video, audio, XAM ───────────────────────────────────────────────────────────────────────────────────────────────
PPC_FUNC(__imp__VdSetDisplayModeOverride) {
    PPC_FUNC_PROLOGUE();
    LOTR_IMP_LOG("VdSetDisplayModeOverride %08X %08X %08X %08X lr=0x%08X\n", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, (uint32_t)ctx.lr);
    ctx.r3.u32 = 0;
}
// XAudioGetSpeakerConfig(u32* config r3): Xenia writes 0x00010001.
PPC_FUNC(__imp__XAudioGetSpeakerConfig) {
    PPC_FUNC_PROLOGUE();
    LOTR_IMP_LOG("XAudioGetSpeakerConfig out=0x%08X lr=0x%08X\n", ctx.r3.u32, (uint32_t)ctx.lr);
    if (lotr_gp(ctx.r3.u32)) PPC_STORE_U32(ctx.r3.u32, 0x00010001u);
    ctx.r3.u32 = 0;
}
// Launch data: none at start (ERROR_NOT_FOUND, 0x490); what the game sets is kept for a later get.
static std::vector<uint8_t> g_lotr_launch_data;
static bool g_lotr_launch_data_set = false;
PPC_FUNC(__imp__XamLoaderGetLaunchData) {
    PPC_FUNC_PROLOGUE();
    const uint32_t buf = ctx.r3.u32, size = ctx.r4.u32;
    LOTR_IMP_LOG("XamLoaderGetLaunchData buf=0x%08X size=%u present=%d lr=0x%08X\n", buf, size, g_lotr_launch_data_set, (uint32_t)ctx.lr);
    if (!g_lotr_launch_data_set) { ctx.r3.u32 = 0x490; return; }
    const uint32_t n = uint32_t(g_lotr_launch_data.size() < size ? g_lotr_launch_data.size() : size);
    if (lotr_gp(buf)) for (uint32_t i = 0; i < n; ++i) PPC_STORE_U8(buf + i, g_lotr_launch_data[i]);
    ctx.r3.u32 = 0;
}
PPC_FUNC(__imp__XamLoaderSetLaunchData) {
    PPC_FUNC_PROLOGUE();
    const uint32_t buf = ctx.r3.u32, size = ctx.r4.u32;
    LOTR_IMP_LOG("XamLoaderSetLaunchData buf=0x%08X size=%u lr=0x%08X\n", buf, size, (uint32_t)ctx.lr);
    g_lotr_launch_data.assign(size <= 0x10000 ? size : 0, 0);
    if (lotr_gp(buf)) for (uint32_t i = 0; i < g_lotr_launch_data.size(); ++i) g_lotr_launch_data[i] = PPC_LOAD_U8(buf + i);
    g_lotr_launch_data_set = true;
    ctx.r3.u32 = 0;
}
// XamUserGetSigninInfo(user r3, flags r4, X_USER_SIGNIN_INFO* r5): u64 xuid, u32, u32 signin state, u32, u32,
// char name[16] (40 bytes). Only user 0 is signed in, with the identity XamUserGetXUID / XamUserGetName report.
PPC_FUNC(__imp__XamUserGetSigninInfo) {
    PPC_FUNC_PROLOGUE();
    const uint32_t user = ctx.r3.u32, p = ctx.r5.u32;
    LOTR_IMP_LOG("XamUserGetSigninInfo user=%u flags=0x%X out=0x%08X lr=0x%08X\n", user, ctx.r4.u32, p, (uint32_t)ctx.lr);
    if (!lotr_gp(p)) { ctx.r3.u32 = 0x57; return; }
    for (uint32_t i = 0; i < 40; i += 4) PPC_STORE_U32(p + i, 0);
    if (user >= 4) { ctx.r3.u32 = 0x57; return; }        // ERROR_INVALID_PARAMETER
    if (user != 0) { ctx.r3.u32 = 0x525; return; }       // ERROR_NO_SUCH_USER
    PPC_STORE_U64(p + 0, lsw_identity().xuid);
    PPC_STORE_U32(p + 12, lsw_net_on() ? 2u : 1u);
    const char* name = lsw_identity().gamertag;
    for (uint32_t i = 0; i < 15 && name[i]; ++i) PPC_STORE_U8(p + 24 + i, uint8_t(name[i]));
    ctx.r3.u32 = 0;
}
