// LOTR build 237 (6 December 2026): detail and draw distance per A/B state (docs/08 section D, step D2). Included at the end of
// kernel_stubs.cpp after lotr_game_hooks.inc, LOTR builds only. Found in the generated code (progress log "Build 237"):
// - The crowd characters' LOD distances (GAME*.DAT text `KrawlieLODDistHigh 4 / Med 16 / Low 32 / VLow 64 / ExLow 250`) are parsed by
//   sub_827EBD68 (a text-key handler: r4 the parser, [r4+2320] the key), which stores the float at obj + 184 + 4 * level (level 0
//   High .. 4 ExLow), obj = sub_822FB250([r4+2564]) (the crowd set's component). Parsed at level load only, so the A/B keeps a list
//   of the stored floats and rescales them in place.
// - The level's draw distances live in the struct at [0x83123774]: farclip (u16, clamped 10..40000) at +8, written by the key
//   handler sub_82912AA0 (`farclip`, `farclip_360`), and special_draw_distance (u8, 0..255) at +92, written by sub_829847C0.
// Letters: '-' crowd LOD distances x0.5, '/' farclip x0.5, ':' special_draw_distance x0.5 (all letters, digits and most punctuation
// are taken). Applied once a frame on the game thread from the hook of sub_8277D1D8 (lotr_game_hooks.inc). Every write checks that
// the value is still the one last written there; anything else (the game rewrote it, the memory was reused) re-reads it as the
// new original or drops the entry, so a stale address is never written. LSWTCS_DETAIL=crowd%,far%,special% forces the scales for
// every state (e.g. 50,100,100).
#include <mutex>
#include <vector>

namespace {
std::atomic<int> g_detail_ab_crowd{100}, g_detail_ab_far{100}, g_detail_ab_special{100};
int g_detail_env_crowd = -1, g_detail_env_far = -1, g_detail_env_special = -1;
bool g_detail_env_read = false;

struct CrowdLod { uint32_t addr; float orig; uint32_t last_bits; };
std::mutex g_crowd_mu;
std::vector<CrowdLod> g_crowd;   // guarded by g_crowd_mu (parse and tick are both on guest threads)
bool g_crowd_dirty = false;
int g_crowd_applied = 100;
thread_local bool t_in_crowd_parse = false;
thread_local uint32_t t_crowd_obj = 0;
unsigned g_crowd_logged = 0;
const char* const kCrowdLevels[5] = {"High", "Med", "Low", "VLow", "ExLow"};

struct LevelDist { uint32_t lvl = 0; uint16_t orig_far = 0, last_far = 0; uint8_t orig_sp = 0, last_sp = 0; bool valid = false; };
LevelDist g_lvl;
int g_far_applied = 100, g_sp_applied = 100;

uint32_t f2u(float f) { uint32_t u; __builtin_memcpy(&u, &f, 4); return u; }
float u2f(uint32_t u) { float f; __builtin_memcpy(&f, &u, 4); return f; }
bool guest_ptr_ok(uint32_t a) { return a >= 0x40000000u && a < 0xA0000000u; }

void detail_env() {
    if (g_detail_env_read) return;
    g_detail_env_read = true;
    if (const char* e = getenv("LSWTCS_DETAIL")) {
        if (sscanf(e, "%d,%d,%d", &g_detail_env_crowd, &g_detail_env_far, &g_detail_env_special) != 3)
            g_detail_env_crowd = g_detail_env_far = g_detail_env_special = -1;
        printf("[DETAIL] LSWTCS_DETAIL=%s: crowd %d %%, farclip %d %%, special %d %% for every state\n", e, g_detail_env_crowd,
               g_detail_env_far, g_detail_env_special);
    }
}
int detail_pct(const std::atomic<int>& ab, int env) { return env > 0 ? env : ab.load(std::memory_order_relaxed); }
}  // namespace

// Build 241: grass patches. NuGrassPatch's serializer sub_8250A238 (r3 the patch, r4 the stream; field names from the image:
// m_instanceCount at +172, m_farClipDistance at +292, a float) runs when a level's patches load. The A/B scales each patch's far clip
// distance in place, with the same last-written check as the crowd floats. '{' x0.5, '}' x0.25; LSWTCS_GRASSFAR=percent forces it.
namespace {
std::atomic<int> g_grass_ab{100};
int g_grass_applied = 100;
bool g_grass_dirty = false;
std::vector<CrowdLod> g_grass;   // same record as the crowd floats; guarded by g_crowd_mu
unsigned g_grass_logged = 0;
}  // namespace
extern "C" void lsw_grass_ab_set(int far_pct) {
    static const int env = [] { const char* e = getenv("LSWTCS_GRASSFAR"); return e ? atoi(e) : -1; }();
    g_grass_ab.store(env > 0 ? env : far_pct, std::memory_order_relaxed);
}
extern "C" PPC_FUNC(__imp__sub_8250A238);
PPC_FUNC(sub_8250A238) {
    const uint32_t patch = ctx.r3.u32;
    __imp__sub_8250A238(ctx, base);
    if (!guest_ptr_ok(patch)) return;
    const uint32_t addr = patch + 292u;
    const uint32_t bits = PPC_LOAD_U32(addr);
    const float far = u2f(bits);
    if (!(far > 0.0f && far < 1.0e6f)) return;
    std::lock_guard<std::mutex> lk(g_crowd_mu);
    bool found = false;
    for (CrowdLod& c : g_grass)
        if (c.addr == addr) { found = true; if (bits != c.last_bits) { c.orig = far; c.last_bits = bits; } }
    if (!found) g_grass.push_back({addr, far, bits});
    g_grass_dirty = true;
    if (g_grass_logged < 40) {
        ++g_grass_logged;
        printf("[DETAIL] grass patch %08X: far clip %g, %u instances (entry %zu)\n", patch, (double)far,
               PPC_LOAD_U32(patch + 172u), g_grass.size());
        fflush(stdout);
    }
}

// Build 242 (7 December 2026, docs/08 E2 and the combined test): shadows and god rays through the game's own settings, found with
// tools/serializer_fields.py (progress log "Build 242"). Two serializers run when a level's lights load (r3 the object, r4 the
// stream):
// - sub_82460A48, every light: m_Enabled u8 +12, m_GodRays u32 +44, m_LensFlare u8 +48, m_GodRayIntensity float +268;
// - sub_82461DE8, the shadow settings: m_ShadowMapRangeInGame[0..4] floats +752..+768, m_DynamicCascadesCount u32 +896,
//   m_SoftShadowsEnabled u8 +904, m_SoftShadowsSampleCount u32 +920, m_NumRayTracedShadowRays u32 +296.
// Letters: '(' soft shadows off, ')' soft shadow samples halved, '|' in-game shadow ranges x0.5 (builds 242-248; it cut nothing,
// and from build 249 '|' is the early-render skip in kernel_stubs.cpp, the ranges only through LSWTCS_LIGHTAB=4), '#' god rays off.
// Same last-written check as the crowd floats: a value the game changed is taken as the new original, freed memory is never
// written. LSWTCS_LIGHTAB=mask forces the letters for every state (1 '(', 2 ')', 4 '|', 8 '#').
namespace {
enum PatchKind : uint8_t { PK_SOFT_OFF, PK_SAMPLES_HALF, PK_RANGE_HALF, PK_GODRAYS_OFF };
struct LightPatch { uint32_t addr; uint8_t size; PatchKind kind; uint32_t orig, last; };
std::vector<LightPatch> g_lpatch;   // guarded by g_crowd_mu
std::atomic<int> g_light_ab{0};
int g_light_applied = 0;
bool g_light_dirty = false;
unsigned g_light_logged = 0, g_shadow_logged = 0;
uint32_t lp_load(uint32_t a, uint8_t size, uint8_t* base) {
    return size == 1 ? PPC_LOAD_U8(a) : PPC_LOAD_U32(a);
}
void lp_record(uint32_t addr, uint8_t size, PatchKind kind, uint8_t* base) {
    const uint32_t v = lp_load(addr, size, base);
    for (LightPatch& p : g_lpatch)
        if (p.addr == addr) { if (v != p.last) { p.orig = v; p.last = v; } g_light_dirty = true; return; }
    g_lpatch.push_back({addr, size, kind, v, v});
    g_light_dirty = true;
}
uint32_t lp_target(const LightPatch& p, int mask) {
    switch (p.kind) {
    case PK_SOFT_OFF: return (mask & 1) ? 0u : p.orig;
    case PK_SAMPLES_HALF: return (mask & 2) && p.orig > 1 ? p.orig / 2 : p.orig;
    case PK_RANGE_HALF: return (mask & 4) ? f2u(u2f(p.orig) * 0.5f) : p.orig;
    case PK_GODRAYS_OFF: return (mask & 8) ? 0u : p.orig;
    }
    return p.orig;
}
}  // namespace
extern "C" void lsw_light_ab_set(int mask) {
    static const int env = [] { const char* e = getenv("LSWTCS_LIGHTAB"); return e ? atoi(e) : -1; }();
    g_light_ab.store(env >= 0 ? env : mask, std::memory_order_relaxed);
}
extern "C" PPC_FUNC(__imp__sub_82460A48);
PPC_FUNC(sub_82460A48) {
    const uint32_t light = ctx.r3.u32;
    __imp__sub_82460A48(ctx, base);
    if (!guest_ptr_ok(light)) return;
    std::lock_guard<std::mutex> lk(g_crowd_mu);
    lp_record(light + 44u, 4, PK_GODRAYS_OFF, base);
    // The first 20 lights, then up to 200 more with god rays or a lens flare (the Prologue's ~100 lights have neither).
    if (g_light_logged < 20 || ((PPC_LOAD_U32(light + 44u) || PPC_LOAD_U8(light + 48u)) && g_light_logged < 220)) {
        ++g_light_logged;
        printf("[LIGHTS] light %08X: enabled %u, god rays %u (intensity %g), lens flare %u\n", light, PPC_LOAD_U8(light + 12u),
               PPC_LOAD_U32(light + 44u), (double)u2f(PPC_LOAD_U32(light + 268u)), PPC_LOAD_U8(light + 48u));
        fflush(stdout);
    }
}
extern "C" PPC_FUNC(__imp__sub_82461DE8);
PPC_FUNC(sub_82461DE8) {
    const uint32_t s = ctx.r3.u32;
    __imp__sub_82461DE8(ctx, base);
    if (!guest_ptr_ok(s)) return;
    std::lock_guard<std::mutex> lk(g_crowd_mu);
    lp_record(s + 904u, 1, PK_SOFT_OFF, base);
    const uint32_t samples = PPC_LOAD_U32(s + 920u);
    if (samples >= 1 && samples <= 256) lp_record(s + 920u, 4, PK_SAMPLES_HALF, base);
    for (uint32_t i = 0; i < 5; ++i) {
        const float r = u2f(PPC_LOAD_U32(s + 752u + 4u * i));
        if (r > 0.0f && r < 1.0e6f) lp_record(s + 752u + 4u * i, 4, PK_RANGE_HALF, base);
    }
    // The first 20, then up to 200 more with soft shadows on.
    if (g_shadow_logged < 20 || (PPC_LOAD_U8(s + 904u) && g_shadow_logged < 220)) {
        ++g_shadow_logged;
        printf("[LIGHTS] shadow settings %08X: soft %u, samples %u, ranges %g %g %g %g %g, cascades %u, ray-traced rays %u\n", s,
               PPC_LOAD_U8(s + 904u), samples, (double)u2f(PPC_LOAD_U32(s + 752u)), (double)u2f(PPC_LOAD_U32(s + 756u)),
               (double)u2f(PPC_LOAD_U32(s + 760u)), (double)u2f(PPC_LOAD_U32(s + 764u)), (double)u2f(PPC_LOAD_U32(s + 768u)),
               PPC_LOAD_U32(s + 896u), PPC_LOAD_U32(s + 296u));
        fflush(stdout);
    }
}

extern "C" void lsw_detail_ab_set(int crowd_pct, int far_pct, int special_pct) {
    g_detail_ab_crowd.store(crowd_pct, std::memory_order_relaxed);
    g_detail_ab_far.store(far_pct, std::memory_order_relaxed);
    g_detail_ab_special.store(special_pct, std::memory_order_relaxed);
}

// The crowd set's component lookup: remember its result while sub_827EBD68 runs on this thread.
extern "C" PPC_FUNC(__imp__sub_822FB250);
PPC_FUNC(sub_822FB250) {
    __imp__sub_822FB250(ctx, base);
    if (t_in_crowd_parse) t_crowd_obj = ctx.r3.u32;
}

extern "C" PPC_FUNC(__imp__sub_827EBD68);
PPC_FUNC(sub_827EBD68) {
    const uint32_t parser = ctx.r4.u32;
    t_in_crowd_parse = true; t_crowd_obj = 0;
    __imp__sub_827EBD68(ctx, base);
    t_in_crowd_parse = false;
    if (ctx.r3.u32 != 1 || !guest_ptr_ok(t_crowd_obj) || !guest_ptr_ok(parser)) return;
    const uint32_t key = PPC_LOAD_U32(parser + 2320);
    // Which of the five keys: compare the key text's 15th character on (High/Med/Low/VLow/ExLow after "KrawlieLODDist").
    int level = -1;
    if (guest_ptr_ok(key)) {
        char tail[8] = {};
        for (int i = 0; i < 7; ++i) { tail[i] = (char)PPC_LOAD_U8(key + 14 + i); if (!tail[i]) break; }
        for (int i = 0; i < 5; ++i) if (!strcmp(tail, kCrowdLevels[i])) level = i;
    }
    if (level < 0) return;
    const uint32_t addr = t_crowd_obj + 184u + 4u * (uint32_t)level;
    const uint32_t bits = PPC_LOAD_U32(addr);
    std::lock_guard<std::mutex> lk(g_crowd_mu);
    bool found = false;
    for (CrowdLod& c : g_crowd) if (c.addr == addr) { c.orig = u2f(bits); c.last_bits = bits; found = true; }
    if (!found) g_crowd.push_back({addr, u2f(bits), bits});
    g_crowd_dirty = true;
    if (g_crowd_logged < 40) {
        ++g_crowd_logged;
        printf("[DETAIL] crowd LOD %d (%s) of set %08X = %g (entry %zu)\n", level, kCrowdLevels[level],
               t_crowd_obj, (double)u2f(bits), g_crowd.size());
        fflush(stdout);
    }
}

// Once a frame on the game thread (sub_8277D1D8's hook).
static void lotr_detail_tick(uint8_t* base) {
    detail_env();
    const int crowd = detail_pct(g_detail_ab_crowd, g_detail_env_crowd);
    const int far = detail_pct(g_detail_ab_far, g_detail_env_far);
    const int sp = detail_pct(g_detail_ab_special, g_detail_env_special);
    {
        std::lock_guard<std::mutex> lk(g_crowd_mu);
        if (crowd != g_crowd_applied || g_crowd_dirty) {
            size_t written = 0, dropped = 0;
            for (size_t i = 0; i < g_crowd.size();) {
                CrowdLod& c = g_crowd[i];
                if (PPC_LOAD_U32(c.addr) != c.last_bits) { g_crowd[i] = g_crowd.back(); g_crowd.pop_back(); ++dropped; continue; }
                const uint32_t nb = f2u(c.orig * (float)crowd / 100.0f);
                if (nb != c.last_bits) { PPC_STORE_U32(c.addr, nb); c.last_bits = nb; ++written; }
                ++i;
            }
            if (crowd != g_crowd_applied)
                printf("[DETAIL] crowd LOD distances at %d %% (was %d): %zu written, %zu dropped (changed under us), %zu kept\n", crowd,
                       g_crowd_applied, written, dropped, g_crowd.size());
            g_crowd_applied = crowd; g_crowd_dirty = false;
        }
        const int grass = g_grass_ab.load(std::memory_order_relaxed);
        if (grass != g_grass_applied || g_grass_dirty) {
            size_t written = 0, dropped = 0;
            for (size_t i = 0; i < g_grass.size();) {
                CrowdLod& c = g_grass[i];
                if (PPC_LOAD_U32(c.addr) != c.last_bits) { g_grass[i] = g_grass.back(); g_grass.pop_back(); ++dropped; continue; }
                const uint32_t nb = f2u(c.orig * (float)grass / 100.0f);
                if (nb != c.last_bits) { PPC_STORE_U32(c.addr, nb); c.last_bits = nb; ++written; }
                ++i;
            }
            if (grass != g_grass_applied)
                printf("[DETAIL] grass far clip at %d %% (was %d): %zu written, %zu dropped (changed under us), %zu kept\n", grass,
                       g_grass_applied, written, dropped, g_grass.size());
            g_grass_applied = grass; g_grass_dirty = false;
        }
        const int lmask = g_light_ab.load(std::memory_order_relaxed);
        if (lmask != g_light_applied || g_light_dirty) {
            size_t written = 0, dropped = 0;
            for (size_t i = 0; i < g_lpatch.size();) {
                LightPatch& p = g_lpatch[i];
                if (lp_load(p.addr, p.size, base) != p.last) { g_lpatch[i] = g_lpatch.back(); g_lpatch.pop_back(); ++dropped; continue; }
                const uint32_t nv = lp_target(p, lmask);
                if (nv != p.last) {
                    if (p.size == 1) PPC_STORE_U8(p.addr, (uint8_t)nv); else PPC_STORE_U32(p.addr, nv);
                    p.last = nv; ++written;
                }
                ++i;
            }
            if (lmask != g_light_applied)
                printf("[LIGHTS] letters mask %d (was %d): %zu written, %zu dropped (changed under us), %zu kept\n", lmask,
                       g_light_applied, written, dropped, g_lpatch.size());
            g_light_applied = lmask; g_light_dirty = false;
        }
    }
    const uint32_t lvl = PPC_LOAD_U32(0x83123774u);
    if (!guest_ptr_ok(lvl)) { g_lvl.valid = false; return; }
    const uint16_t cur_far = PPC_LOAD_U16(lvl + 8);
    const uint8_t cur_sp = PPC_LOAD_U8(lvl + 92);
    bool fresh = false;
    if (!g_lvl.valid || g_lvl.lvl != lvl || cur_far != g_lvl.last_far || cur_sp != g_lvl.last_sp) {
        // A new level struct, or the game wrote the fields: what is there now is the original.
        if (g_lvl.valid && g_lvl.lvl == lvl && cur_far == g_lvl.last_far) g_lvl.orig_sp = cur_sp;
        else if (g_lvl.valid && g_lvl.lvl == lvl && cur_sp == g_lvl.last_sp) g_lvl.orig_far = cur_far;
        else { g_lvl.orig_far = cur_far; g_lvl.orig_sp = cur_sp; }
        g_lvl.lvl = lvl; g_lvl.last_far = cur_far; g_lvl.last_sp = cur_sp; g_lvl.valid = true; fresh = true;
    }
    if (!fresh && far == g_far_applied && sp == g_sp_applied) return;
    // Build 240: far < 0 = a fixed cap of -far units ('.' 800, '?' 400; the Prologue's 40000 is no clip at all, so x0.5 did nothing).
    int nf = far < 0 ? std::min<int>(g_lvl.orig_far, -far) : g_lvl.orig_far * far / 100; if (nf < 10) nf = 10; if (nf > 40000) nf = 40000;
    const int ns = g_lvl.orig_sp * sp / 100;
    if ((uint16_t)nf != cur_far) PPC_STORE_U16(lvl + 8, (uint16_t)nf);
    if ((uint8_t)ns != cur_sp) PPC_STORE_U8(lvl + 92, (uint8_t)ns);
    g_lvl.last_far = (uint16_t)nf; g_lvl.last_sp = (uint8_t)ns;
    static unsigned logged = 0;
    if (logged < 60 && (fresh || far != g_far_applied || sp != g_sp_applied)) {
        ++logged;
        printf("[DETAIL] level %08X: farclip %u -> %d (%d %%), special_draw_distance %u -> %d (%d %%)\n", lvl, g_lvl.orig_far, nf, far,
               g_lvl.orig_sp, ns, sp);
        fflush(stdout);
    }
    g_far_applied = far; g_sp_applied = sp;
}
