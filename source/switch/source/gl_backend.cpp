// Copied from the TCS port (lswtcs-nx), source/switch/source/gl_backend.cpp, on 27 November 2026.
// M3 OpenGL backend (switch-mesa, EGL + GL 4.3 core): replays the frames the PM4 recorder builds
// (include/lsw_gpu_frame.h) with the GLSL shaders from gl_bridge.cc. Stage 2 = the PC's
// LSWTCS_GPURT=0 path: only draws to the 1280-pitch frame target are recorded, and they go straight
// into one 1280x720 scene framebuffer (no EDRAM render targets, no resolves yet).
//
// Threading: a render thread owns the GL context and does all GL calls (as gpu_d3d12.cpp's render
// thread on PC); guest threads only publish frames (kernel_stubs) and signal presents.
//
// Conventions: glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE) gives D3D's clip space, so the bridge's
// viewport/NDC values (same as the PC's) apply unchanged and framebuffer row 0 is the top of the
// image; the final blit to the window flips it.
#include <switch.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <glad/glad.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "lsw_gl_shader.h"
#include "lsw_glsl_fold.h"
#include "lsw_gpu_bridge.h"
#include "lsw_gpu_frame.h"
#include "lsw_png_write.h"
#include "lsw_spirv_glsl.h"
#include <dirent.h>
#include <sys/stat.h>
#define XXH_INLINE_ALL
#include "xxhash.h"

extern uint8_t* g_base;
extern "C" void lsw_bo_check_progress(uint64_t swaps);
void host_audio_hold(bool on);   // audio_switch.cpp: pause the device feed while programs build
extern std::atomic<uint32_t> g_frame_marks;   // win32_switch.cpp: tester marks (ZL+ZR+left stick)
extern std::atomic<uint32_t> g_capture_request;   // win32_switch.cpp: capture combos, 1 light, 2 full
extern std::atomic<uint32_t> g_ab_toggle_request;   // win32_switch.cpp: A/B toggle combo (L + R + left stick)
extern std::atomic<uint32_t> g_resolve_cpu_on;      // win32_switch.cpp: script step resolvecpu (gl_rt.inc do_resolve)
extern std::atomic<bool> g_frame_light;   // win32_switch.cpp: light or frozen frames, or button prompts: a menu
extern std::atomic<bool> g_pad_menu;      // win32_switch.cpp (build 269): the same without button prompts; pad layout "auto" reads it
extern "C" void lsw_sdstress_tick();      // log_async.cpp (build 269): LSWTCS_SDSTRESS, SD writes on purpose in phases
std::atomic<uint32_t> g_last_frame_draws{0};   // 30 Nov 2026 (LOTR): draws of the frame being replayed, for the input script's waitdraws
extern "C" void lsw_load_light_edge(uint32_t replay);   // kernel_stubs.cpp: a light stretch began, the load mode moves on
extern "C" void lsw_boot_mark(const char* what);   // main.cpp: [BOOT] milliseconds since the process started (log67)
extern "C" void lsw_replay_textures_read(uint64_t serial);   // kernel_stubs.cpp (log85): queued GPU interrupts wait for this
extern "C" int lsw_tex_snapshots_active();                   // kernel_stubs.cpp (log88): texture copies taken at GPU interrupts
bool lsw_tex_snapshot_find(const uint32_t* f6, uint64_t serial, std::shared_ptr<const std::vector<uint8_t>>* out, uint32_t* lo);
extern "C" void lsw_ft_ring_dump();   // kernel_stubs.cpp: game frame times of the last 120 swaps ([FTRING])
extern "C" void lsw_sched_ab_set(int audioprio, int walkoff);   // kernel_stubs.cpp: LSWTCS_ABCYCLE
extern "C" void lsw_shm_frame_hash_set(int on);                 // kernel_stubs.cpp: H
extern "C" void lsw_shm_dirty_set(int on);                      // kernel_stubs.cpp: b (pages hashed only once written)
extern "C" void lsw_free_ab_set(int on);                        // kernel_stubs.cpp: m (the XAudio thread beside the turn)
extern "C" void lsw_free_main_ab_set(int on);                   // kernel_stubs.cpp: y (the main thread beside the turn)
extern "C" void lsw_free_job_ab_set(int on);                    // kernel_stubs.cpp: j (the job workers beside the turn, core 1)
extern "C" void lsw_free_main_core1_set(int on);                // kernel_stubs.cpp: z (a free main thread on core 1, not core 2)
extern "C" void lsw_clearquad_misses(unsigned long long out[6]);   // kernel_stubs.cpp (build 216)
extern "C" void lsw_free_xa_mask_set(int mask);                  // kernel_stubs.cpp: @ (build 234)
extern "C" void lsw_free_spread_set(int mask);                  // kernel_stubs.cpp: 1 (build 215: free main thread on cores 0-2; 216: the mask)
extern "C" void lsw_prep_memo_set(int on);                      // gl_bridge.cc: P
extern "C" void lsw_xma_async_set(int on);                      // lsw_xma.cc: X
#ifdef LSW_GAME_LOTR
extern "C" void lsw_fncount_ab_set(int on);                     // lotr_fn_counts.inc (generated): l
extern "C" void lsw_tickprof_ab_set(int on);                    // lotr_tick_prof.inc (build 224): V
extern "C" void lsw_vsimem_ab_set(int on);                      // kernel_stubs.cpp (build 225): 0
extern "C" void lsw_finesleep_ab_set(int on);                   // kernel_stubs.cpp (build 227): +
extern "C" void lsw_flush_ab_set(int on);                       // kernel_stubs.cpp (build 229): !
extern "C" void lsw_reczero_ab_set(int on);                     // kernel_stubs.cpp (build 231): &
extern "C" void lsw_packruns_ab_set(int old);                   // gl_bridge.cc (build 231): =
extern "C" void lsw_lotr_memcpy_ab_set(int guest);              // native_crt.cpp (build 230): %
#endif
extern "C" void lsw_lz2k_off_turn_set(int on);                  // native_lz2k.cpp: X
extern "C" void lsw_tile_relaxed_set(int on);                  // kernel_stubs.cpp: T
extern "C" void lsw_native_mix_set(int on);                    // native_mixer.cpp: N
extern "C" void lsw_audio_offturn_set(int on);                 // audio_offturn.cpp: U (the second audio mixer off the guest turn)
extern "C" void lsw_inflate_offturn_set(int on);               // inflate_offturn.cpp: x (the loaders' decoder sub_8244AAE0 off the guest turn)
extern "C" void lsw_reads_off_set(int on);                     // kernel_stubs.cpp: s (read-ahead refills off the guest turn)
extern "C" void lsw_spin_real_set(int on);                     // kernel_stubs.cpp: L (guest spinlocks really taken)
extern "C" void lsw_walk_sites_report(const char* state);   // kernel_stubs.cpp
extern "C" void lsw_thread_cpu_report(const char* state, unsigned long long replays);   // hw_profiler.cpp: [THREADCPU]
extern "C" void lsw_cswait_report(const char* state, unsigned long long replays);     // kernel_stubs.cpp (build 231): [CSWAIT]
extern "C" int lsw_thread_cpu_interval(char* out, int cap, int print);   // hw_profiler.cpp: per-thread CPU since the last call ([HITCH])
extern std::atomic<uint64_t> g_file_bytes_read;   // kernel_stubs.cpp: bytes the game has read from its files ([HITCH])
extern "C" void lsw_async_walk_set(int on);   // kernel_stubs.cpp
extern "C" void lsw_kick_walk_set(int on);    // kernel_stubs.cpp
extern "C" void lsw_hsio_nowait_set(int on);  // kernel_stubs.cpp
extern "C" void lsw_walk_prio_set(int prio);  // kernel_stubs.cpp
extern "C" void lsw_walk_lean_set(int on);     // kernel_stubs.cpp, state n (log126)
extern "C" void lsw_walk_float_set(int on);   // kernel_stubs.cpp
extern "C" void lsw_ring_early_set(int on);   // kernel_stubs.cpp
extern "C" volatile int lsw_nvc0_cb_dedupe;   // mesa_cbdedupe_edits.py
extern "C" volatile int lsw_nvc0_zcull;       // mesa_zcull_edits.py
extern "C" unsigned long long lsw_nvc0_zcull_binds, lsw_nvc0_zcull_inval, lsw_nvc0_zcull_inval_fp, lsw_nvc0_zcull_forgets,
    lsw_nvc0_zcull_unsupported, lsw_nvc0_zcull_clamped;
// The A/B state's tag in hwprof.txt (hw_profiler.cpp): 0 none, 1-7 the index in LSWTCS_ABSTATES plus one, 9-15 in LSWTCS_ABSTATES2. Printed on each [ABCYCLE] line.
extern "C" { volatile uint32_t lsw_ab_tag = 0; }
extern "C" unsigned long long lsw_nvc0_cb_sets, lsw_nvc0_cb_same, lsw_nvc0_cb_barriers, lsw_nvc0_cb_serializes;
extern "C" void lsw_ab_stat_report(const char* state, unsigned long long replay);   // kernel_stubs.cpp: [ABSTAT]
extern "C" void lsw_shm_age_set(int on);                       // kernel_stubs.cpp: E (settled pages hashed one frame in 4)
extern "C" void lsw_quantum_div_set(int n);                    // kernel_stubs.cpp: Q (a guest thread switch every 4th quantum)
extern "C" void lsw_walk_ab_set(int nowait, int nodrain);           // kernel_stubs.cpp: Y and D (with W)
extern "C" void lsw_walk_core_set(int core);                         // kernel_stubs.cpp: K (with W) walks on core 2; 0 = LSWTCS_WALKOFF_CORE
extern "C" int lsw_ab_phase();                                       // native_crt.cpp: 2 after the first return to the hub
extern "C" void lsw_guest_place_set(int prio, int core0);            // hw_profiler.cpp: G and C
s32 g_render_prio_start = 0x3B;                                      // the render thread's own priority, read when it starts
extern "C" void lsw_audio_stats(uint64_t* played, uint64_t* empty_ns);   // audio_switch.cpp: frames.log columns
extern "C" void lsw_log_async_path(char* out, size_t capacity, const char* name);   // log_async.cpp
extern "C" void lsw_prof_register(const char* name, int sched_id);   // hw_profiler.cpp
extern "C" bool lsw_xlate_async_on();                                // gl_bridge.cc (log114)
extern "C" void lsw_xlate_async_worker();
extern "C" uint64_t lsw_xlate_queued();
extern "C" bool lsw_xlate_done_reached(uint64_t target);
extern "C" bool lsw_xlate_run_one();
extern "C" void lsw_xlate_wait_done(uint64_t target, int ms);
extern "C" int lsw_core3_begin_bursty(const char* name, int prio);   // platform_switch.cpp (log99): fourth core, when there is one
extern "C" int lsw_core3_active();
extern "C" void lsw_prof_note_draws(uint32_t draws);
bool lsw_bg_submit(size_t bytes, std::function<void()> run);   // log_async.cpp: slow file work off this thread
bool lsw_bg_submit_other(size_t bytes, std::function<void()> run);
// Build 270: shader caches packed (sd_pack.cpp, LSWTCS_SDPACK).
void lsw_pack_set_progs_path(const std::string& path);
void lsw_pack_open_all();
bool lsw_pack_files_first();   // build 272: LSWTCS_SDPACK_BOOTAB, odd launches read the old files first
extern "C" void lsw_sdio_tick();   // build 272: LSWTCS_SDIO (sd_io.cpp)
extern "C" void lsw_sdio_name_thread(const char* name);
extern "C" bool lsw_writes_batched();   // build 273 (sd_io.cpp)
extern "C" bool lsw_app_away();
bool lsw_pack_on();
bool lsw_pack_prog_has(uint64_t key);
bool lsw_pack_prog_get(uint64_t key, std::vector<uint8_t>& raw);
bool lsw_pack_prog_put(uint64_t key, const void* data, size_t size);
bool lsw_pack_migrate_on();                                                // build 271: LSWTCS_SDPACK_MIGRATE
void lsw_pack_prog_migrate(uint64_t key, const void* data, size_t size);
std::vector<uint64_t> lsw_pack_prog_keys();
void lsw_pack_note_file_write(uint64_t ns);
extern "C" void lsw_pack_tick();
int lsw_capture_open(const char* path, size_t size_guess);
bool lsw_capture_write(int fd, const uint8_t* data, size_t size);
void lsw_capture_close(int fd, size_t final_size);
size_t lsw_bg_queued_bytes();
extern "C" uint32_t lsw_level_seq();                           // native_crt.cpp: the level the game last built a path for
extern "C" void lsw_level_name(char* out, size_t capacity);
extern "C" void lsw_log_path(char* out, size_t capacity, const char* name);   // platform_switch.cpp: session folder
// Build 252: the texture upload in progress (create_texture), read by the crash handler in platform_switch.cpp.
extern "C" volatile uint32_t lsw_gl_upload_now[10] = {};   // active, w, h, layers, mips, dxgi, dim, level, layer, bytes
extern "C" volatile uint64_t lsw_gl_upload_replay = 0, lsw_gl_upload_count = 0;

namespace {

constexpr uint32_t kSceneW = 1280, kSceneH = 720;
constexpr GLsizeiptr kShmSize = GLsizeiptr(512) << 20;
constexpr GLsizeiptr kShmBinding = GLsizeiptr(128) << 20;   // xe_shared_memory[4], one per 128 MB
#ifndef GL_UPPER_LEFT
#define GL_UPPER_LEFT 0x8CA2
#endif
#ifndef GL_ZERO_TO_ONE
#define GL_ZERO_TO_ONE 0x935F
#endif
#ifndef GL_MIRROR_CLAMP_TO_EDGE
#define GL_MIRROR_CLAMP_TO_EDGE 0x8743
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif

EGLDisplay g_display = EGL_NO_DISPLAY;
EGLContext g_context = EGL_NO_CONTEXT;
EGLSurface g_surface = EGL_NO_SURFACE;
EGLConfig g_config = nullptr;
constexpr int kMaxCompileWorkers = 3;
EGLContext g_worker_ctx[kMaxCompileWorkers] = {};
int g_num_workers = 0;
bool g_gl_ok = false;

std::mutex g_mtx;
std::condition_variable g_cv;
uint64_t g_frames_posted = 0;   // guest swaps
uint32_t g_chain_draws = 0;   // log111: the replayed frame's draws, for [CHAIN] (render thread only)
uint64_t g_frames_done = 0;     // guest swaps the render thread has replayed and presented (under g_mtx)
extern "C" void lswtcs_gil_blocking(void (*fn)(void*), void* arg);   // kernel_stubs.cpp
extern "C" void lsw_malloc_lock_stats(uint64_t* wait_ns, uint64_t* contended, uint64_t* calls);   // platform_switch.cpp
extern "C" void lsw_heap_stats(uint64_t* size, uint64_t* in_use, uint64_t* free_inside, uint64_t* untouched);   // platform_switch.cpp
extern "C" uint32_t lsw_heap_free_mb();                                                                         // platform_switch.cpp
extern "C" void lsw_bridge_counts(uint32_t* shaders, uint32_t* translations, uint32_t* memo, uint32_t* memo_clears);   // gl_bridge.cc
extern "C" void lsw_nvc0_dedup_stats(unsigned* hits, unsigned* misses, unsigned* checks, unsigned* mismatches,
                                     unsigned* kb) __attribute__((weak));   // mesa_dedup_edits.py (log103)
extern "C" void lsw_nvc0_disk_stats(unsigned* loaded, unsigned* reused, unsigned* written, unsigned* checked,
                                    unsigned* differed) __attribute__((weak));   // mesa_nvc0disk_edits.py (log116)
extern "C" void lsw_nvc0_disk_flush() __attribute__((weak));   // mesa_nvc0disk_edits.py (log119)
extern "C" void lsw_nvc0_work_stats(unsigned long long* draws, unsigned long long* vertices, unsigned long long* vp_bytes,
                                    unsigned long long* fp_bytes) __attribute__((weak));   // mesa_work_edits.py (log111)
extern "C" unsigned lswtcs_gil_ctr;   // kernel_stubs.cpp: +1 at every guest function entry
extern "C" void lsw_big_alloc_stats(size_t* bytes, size_t* count) __attribute__((weak));
extern "C" void lsw_big_sites_dump(FILE* out, unsigned top, const char* tag) __attribute__((weak));   // build 253, LSWTCS_BIGSITES   // rpmalloc_switch.c (LSW_RPMALLOC)
extern "C" void lsw_bo_pool_stats(uint64_t* hits, uint64_t* misses, uint64_t* kept, uint64_t* dropped, uint64_t* bytes,
                                  int* state, uint64_t* made) __attribute__((weak));   // bo_check.cpp (log78)
// log81 (bo_check.cpp): the pool's demand by storage kind (saved in bopool.bin), the per-replay refill, GPU submit times.
struct LswBoPoolDemand { uint64_t size; uint32_t flags, align, memtype, tile_mode, peak, pad; };
extern "C" size_t lsw_bo_pool_demand(LswBoPoolDemand* out, size_t max) __attribute__((weak));
extern "C" void lsw_bo_pool_seed(const LswBoPoolDemand* in, size_t n) __attribute__((weak));
extern "C" void lsw_bo_pool_frame(int light) __attribute__((weak));
extern "C" void lsw_gpu_kick_stats(uint64_t* n, uint64_t* ns, uint64_t* slow, uint64_t* max_ns) __attribute__((weak));

bool env_on(const char* name, bool def) {
    const char* e = getenv(name);
    return e ? e[0] == '1' : def;
}

// ---- EGL --------------------------------------------------------------------------------------
typedef void (*PFN_ClipControl)(GLenum, GLenum);
PFN_ClipControl p_glClipControl = nullptr;
typedef void (*PFN_BufferStorage)(GLenum, GLsizeiptr, const void*, GLbitfield);
PFN_BufferStorage p_glBufferStorage = nullptr;   // GL 4.4 / ARB_buffer_storage (from EGL, like glClipControl)
#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040
#define GL_MAP_COHERENT_BIT 0x0080
#define GL_DYNAMIC_STORAGE_BIT 0x0100
#endif

// Build 262: LSWTCS_NEWPLAYER=1 plays as a new player would, without touching the real data: the shader caches, the program
// list (glprogs2) and bopool.bin go to sdmc:/lotr/newplayer, emptied at every boot, and the old caches are not brought over.
// For testing the first session again and again (the console's cold 260p session cost ~630 ms a program).
std::string g_data_prefix;   // "" (the game folder) or "sdmc:/lotr/newplayer/"
std::string g_proglist_dir = "glprogs2";
constexpr const char* kNewPlayerDir = "sdmc:/lotr/newplayer";

// Deletes a folder's files and subfolders (the folder itself stays); returns the files removed.
unsigned empty_tree(const std::string& dir) {
    unsigned n = 0;
    DIR* d = opendir(dir.c_str());
    if (!d) return 0;
    std::vector<std::string> subdirs, files;
    while (dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        const std::string path = dir + "/" + e->d_name;
        struct stat st;
        if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) subdirs.push_back(path);
        else files.push_back(path);
    }
    closedir(d);
    for (const auto& f : files) if (remove(f.c_str()) == 0) ++n;
    for (const auto& sd : subdirs) { n += empty_tree(sd); rmdir(sd.c_str()); }
    return n;
}

bool new_player_setup() {
    // Build 270: LSWTCS_NEWPLAYER=2 keeps the folder (a warm second run over what the first one saved).
    const char* np = getenv("LSWTCS_NEWPLAYER");
    if (!np || (np[0] != '1' && np[0] != '2')) return false;
    const bool keep = np[0] == '2';
    mkdir("sdmc:/lotr", 0777);
    mkdir(kNewPlayerDir, 0777);
    const unsigned removed = keep ? 0 : empty_tree(kNewPlayerDir);
    const std::string cache = std::string(kNewPlayerDir) + "/mesacache";
    mkdir(cache.c_str(), 0777);
    setenv("MESA_GLSL_CACHE_DIR", cache.c_str(), 1);   // over env.txt too
    g_data_prefix = std::string(kNewPlayerDir) + "/";
    g_proglist_dir = g_data_prefix + "glprogs2";
    printf("[NEWPLAYER] on: shader caches, program list and bopool.bin in %s, %s (%u files removed); the real ones are not used\n",
           kNewPlayerDir, keep ? "kept" : "emptied", removed);
    fflush(stdout);
    return true;
}

// Build 261: the shader caches of sdmc:/lswtcs/mesacache (the folder before build 254, shared with the TCS port) brought over
// to sdmc:/lotr/mesacache. Console session of 260p (the first with the new folder): both caches empty, ~630 ms of worker time
// per program against ~33 ms in 252p (3,705 nvc0 translations loaded, 1,111 used), 175 s lost to programs. Nothing is
// deleted in the old folder (TCS still uses it). LSWTCS_CACHEMIGRATE=0 turns it off.
// - nvc0 (lsw_nvc0.bin): the old file's records not already in the new one are added, last ones first (LOTR's were appended
//   after TCS's), until the file holds kMigrateNvc0Bytes, so the in-memory table (16 MB, ~1.14 bytes per file byte) keeps room
//   for the session's new translations. Only when both headers are the same (same Mesa and codegen settings); every record
//   is checked (size, FNV-1a), as Mesa drops a bad record and everything after it. Before Mesa reads the file.
// - Mesa's GLSL cache is NOT copied since build 263. Build 261-262 copied its files (mesa_shader_cache/xx/<38 hex>) in a
//   low-priority thread; on the console (262p, 8 December 2026) both boots with that copy running ended in a black screen and a
//   system that needed the power button held for 20 s (HOME did not answer; our clock monitor's system calls stopped too). The
//   copy, thousands of small files on the SD card, is the only new heavy system work in those boots; the emulator (run 473,
//   1,964 files in 25 s) did not show it. The GLSL cache refills as the game is played.
// A marker file (lsw_migrated_nvc0) stops it once done.
namespace {
constexpr long kMigrateNvc0Bytes = 10L << 20;
constexpr const char* kOldCache = "sdmc:/lswtcs/mesacache";
constexpr const char* kNewCache = "sdmc:/lotr/mesacache";

bool file_exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

void touch_marker(const std::string& p, const char* text) {
    if (FILE* f = fopen(p.c_str(), "wb")) { fputs(text, f); fclose(f); }
}

bool read_whole(const std::string& p, std::vector<unsigned char>& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    unsigned char buf[64 << 10];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

struct Nvc0Rec { size_t off, bytes; };
constexpr size_t kNvc0Head = 32, kNvc0RecHead = 44;   // lsw_disk_head, lsw_disk_rec (mesa_nvc0disk_edits.py)

// The whole, checked records of a lsw_nvc0.bin image (after its header); stops at the first bad one, as Mesa does.
std::vector<Nvc0Rec> nvc0_records(const std::vector<unsigned char>& b) {
    std::vector<Nvc0Rec> recs;
    size_t at = kNvc0Head;
    while (at + kNvc0RecHead <= b.size()) {
        uint32_t bytes, sum;
        memcpy(&bytes, &b[at], 4);
        memcpy(&sum, &b[at + 4], 4);
        if (bytes < kNvc0RecHead || bytes > (16u << 20) || at + bytes > b.size()) break;
        // FNV-1a over the payload only (after the 44-byte record header), as lsw_disk_fnv is called.
        uint32_t h = 2166136261u;
        for (size_t i = at + kNvc0RecHead; i < at + bytes; ++i) { h ^= b[i]; h *= 16777619u; }
        if (h != sum) break;
        recs.push_back({at, bytes});
        at += bytes;
    }
    return recs;
}

std::string nvc0_key(const std::vector<unsigned char>& b, const Nvc0Rec& r) {
    return std::string(reinterpret_cast<const char*>(&b[r.off + 8]), 24);   // sha, type, num_ucps, chipset
}

void migrate_nvc0() {
    const std::string marker = std::string(kNewCache) + "/lsw_migrated_nvc0";
    if (file_exists(marker)) return;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<unsigned char> oldb, newb;
    if (!read_whole(std::string(kOldCache) + "/lsw_nvc0.bin", oldb) || oldb.size() < kNvc0Head) {
        printf("[CACHEMIGRATE] nvc0: no old file in %s\n", kOldCache);
        touch_marker(marker, "no old file\n");
        return;
    }
    const std::string newp = std::string(kNewCache) + "/lsw_nvc0.bin";
    const bool had_new = read_whole(newp, newb) && newb.size() >= kNvc0Head;
    if (had_new && memcmp(oldb.data(), newb.data(), kNvc0Head) != 0) {
        printf("[CACHEMIGRATE] nvc0: the old file is from another Mesa or other codegen settings; not brought over\n");
        touch_marker(marker, "other identity\n");
        return;
    }
    std::vector<Nvc0Rec> new_recs;
    if (had_new) new_recs = nvc0_records(newb);
    const std::vector<Nvc0Rec> old_recs = nvc0_records(oldb);
    std::unordered_set<std::string> have;
    size_t total = kNvc0Head;
    for (const auto& r : new_recs) { have.insert(nvc0_key(newb, r)); total += r.bytes; }
    std::vector<const Nvc0Rec*> add;
    for (auto it = old_recs.rbegin(); it != old_recs.rend(); ++it) {
        if (total + it->bytes > static_cast<size_t>(kMigrateNvc0Bytes)) continue;
        if (!have.insert(nvc0_key(oldb, *it)).second) continue;
        add.push_back(&*it);
        total += it->bytes;
    }
    if (add.empty()) {
        printf("[CACHEMIGRATE] nvc0: nothing to add (%zu old, %zu new records)\n", old_recs.size(), new_recs.size());
        touch_marker(marker, "nothing to add\n");
        return;
    }
    const std::string tmp = newp + ".mig";
    FILE* f = fopen(tmp.c_str(), "wb");
    bool ok = f != nullptr;
    if (ok) ok = fwrite(oldb.data(), 1, kNvc0Head, f) == kNvc0Head;
    for (const auto& r : new_recs) if (ok) ok = fwrite(&newb[r.off], 1, r.bytes, f) == r.bytes;
    for (auto it = add.rbegin(); it != add.rend(); ++it)   // back in the old file's order
        if (ok) ok = fwrite(&oldb[(*it)->off], 1, (*it)->bytes, f) == (*it)->bytes;
    if (f && fclose(f) != 0) ok = false;
    if (ok) { remove(newp.c_str()); ok = rename(tmp.c_str(), newp.c_str()) == 0; }
    if (!ok) remove(tmp.c_str());
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("[CACHEMIGRATE] nvc0: %zu of %zu old translations added to the %zu already there (%zu KB) in %.0f ms%s\n",
           add.size(), old_recs.size(), new_recs.size(), total >> 10, ms, ok ? "" : "; write FAILED, file left as it was");
    if (ok) touch_marker(marker, "done\n");
}

void migrate_old_caches() {
    if (!env_on("LSWTCS_CACHEMIGRATE", true)) return;
    const char* dir = getenv("MESA_GLSL_CACHE_DIR");
    if (!dir || strcmp(dir, kNewCache) != 0) return;   // env.txt chose another folder
    struct stat st;
    if (stat(kOldCache, &st) != 0) return;   // no old folder (the emulator, a new card)
    migrate_nvc0();   // build 263: the GLSL cache copy is gone (see above)
}
}  // namespace

bool egl_init() {
    // Mesa's shader disk cache (switch-mesa rebuilt with it: switch/tools/build_mesa.sh): compiled
    // programs persist on the SD card, so a program is compiled once per console, not once per
    // launch. Must be set before the screen is created. Ignored by the stock switch-mesa.
    // Build 254: LOTR's own folder (sdmc:/lotr/mesacache), made here. It was TCS's sdmc:/lswtcs/mesacache, shared with that port:
    // on the maintainer's card its lsw_nvc0.bin held 3,705 translations (14.4 MB, about half of them used by LOTR), which filled the
    // 16 MB in-memory table at boot ([NVC0DEDUP] 16383 KB kept), so the ~1,150 new translations of each session were never kept
    // nor saved ([NVC0DISK] 0 saved) and were made again every session. In the emulator the folder did not exist at all (nothing
    // made sdmc:/lswtcs), so neither cache wrote. MESA_GLSL_CACHE_DIR in env.txt still wins (the old folder: sdmc:/lswtcs/mesacache).
    if (!new_player_setup()) {   // build 262
        mkdir("sdmc:/lotr", 0777);
        mkdir("sdmc:/lotr/mesacache", 0777);
        setenv("MESA_GLSL_CACHE_DIR", "sdmc:/lotr/mesacache", 0);
        migrate_old_caches();   // build 261
    }
    // The compile benchmark (gl_bench) measures the full pipeline: no cache hits.
    if (env_on("LSWTCS_GLBENCH", false)) setenv("MESA_GLSL_CACHE_DISABLE", "true", 1);
    // Xenos 0 * anything = 0 by Maxwell's FMZ multiply (switch/mesa/mesa_fmz_edits.py) instead of
    // per-product selects in the GLSL; must match the translator setting in gl_bridge.cc.
    if (env_on("LSWTCS_GLFMZ", true)) setenv("NV50_MUL_ZERO_WINS", "1", 1);
    // Constant-cache flush only after a buffer write, not after every UBO bind (switch/mesa/mesa_cbflush_edits.py).
    // Console 2026-10-11 (Negotiations start, 921 MHz): frame p50 34.2 -> 27.9 ms, GPU 33.4 -> ~25.7 ms per frame,
    // picture and audio fine. LSWTCS_GLCBFLUSH=0 (or NVC0_CB_FLUSH_ON_WRITE=0 in env.txt) restores the old flushes.
    if (env_on("LSWTCS_GLCBFLUSH", true)) setenv("NVC0_CB_FLUSH_ON_WRITE", "1", 0);
    // Texture upload staging from Mesa's GART suballocator instead of a new buffer object per mip level
    // (switch/mesa/mesa_texstage_edits.py; run 76: ~8 ms per new texture whatever its size). LSWTCS_GLTEXSTAGE=0 restores it.
    if (env_on("LSWTCS_GLTEXSTAGE", true)) setenv("NVC0_TEX_STAGE_MM", "1", 0);
    printf("[GL] eglGetDisplay...\n"); fflush(stdout);
    g_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_display == EGL_NO_DISPLAY) { printf("[GL] eglGetDisplay failed\n"); return false; }
    printf("[GL] eglInitialize...\n"); fflush(stdout);
    eglInitialize(g_display, nullptr, nullptr);
    printf("[GL] eglInitialize done (0x%X)\n", eglGetError()); fflush(stdout);
    if (eglBindAPI(EGL_OPENGL_API) == EGL_FALSE) { printf("[GL] eglBindAPI 0x%X\n", eglGetError()); return false; }
    static const EGLint fb_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE};
    EGLConfig& config = g_config; EGLint n = 0;
    eglChooseConfig(g_display, fb_attrs, &config, 1, &n);
    if (!n) { printf("[GL] no EGL config (0x%X)\n", eglGetError()); return false; }
    printf("[GL] eglCreateWindowSurface...\n"); fflush(stdout);
    g_surface = eglCreateWindowSurface(g_display, config, nwindowGetDefault(), nullptr);
    if (g_surface == EGL_NO_SURFACE) { printf("[GL] window surface failed (0x%X)\n", eglGetError()); return false; }
    printf("[GL] eglCreateContext...\n"); fflush(stdout);
    static const EGLint ctx_attrs[] = {
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
        EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 3, EGL_NONE};
    g_context = eglCreateContext(g_display, config, EGL_NO_CONTEXT, ctx_attrs);
    if (g_context == EGL_NO_CONTEXT) { printf("[GL] context failed (0x%X)\n", eglGetError()); return false; }
    printf("[GL] eglCreateContext done\n"); fflush(stdout);
    // Shader-compile workers: contexts sharing objects with the render context, made current
    // surfaceless on their own threads (program compile below).
    const char* exts = eglQueryString(g_display, EGL_EXTENSIONS);
    const bool surfaceless = exts && strstr(exts, "EGL_KHR_surfaceless_context");
    const char* nw = getenv("LSWTCS_GLWORKERS");
    // Default 0 (compile on the render thread): background compiling works (no corruption since the
    // workers never submit) but on a cold start it shows stale frames for minutes, worse than the
    // stall (user test 2026-10-07). LSWTCS_GLWORKERS=1 re-enables it.
    // Default 2 (2026-10-08): a new scene's programs build on the render thread and two workers at once
    // (LSWTCS_GLWAIT). Needs switch-mesa's EGL to honour the share context (mesa_egl_share_edits.py;
    // without it worker programs were unknown names: black title) and rpmalloc (newlib's single malloc
    // lock made parallel builds 20x slower). Title, 12 programs: 0.80 s of worker time, no GL errors.
    // LSWTCS_GLWORKERS=0: everything on the render thread.
    const int want = surfaceless ? std::max(0, std::min(nw ? atoi(nw) : 2, int(kMaxCompileWorkers))) : 0;
    for (int i = 0; i < want; ++i) {
        EGLContext c = eglCreateContext(g_display, config, g_context, ctx_attrs);
        if (c == EGL_NO_CONTEXT) { printf("[GL] worker context %d failed (0x%X)\n", i, eglGetError()); break; }
        g_worker_ctx[g_num_workers++] = c;
    }
    printf("[GL] %d shader-compile worker contexts (surfaceless %s)\n", g_num_workers, surfaceless ? "yes" : "NO");
    eglMakeCurrent(g_display, g_surface, g_surface, g_context);
    if (!gladLoadGL()) { printf("[GL] gladLoadGL failed\n"); return false; }
    eglSwapInterval(g_display, 1);
    printf("[GL] %s | %s | GLSL %s\n", (const char*)glGetString(GL_RENDERER),
           (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));
    // switch-glad stops at GL 4.3; glClipControl (4.5 / ARB_clip_control) comes from EGL.
    p_glClipControl = (PFN_ClipControl)eglGetProcAddress("glClipControl");
    p_glBufferStorage = (PFN_BufferStorage)eglGetProcAddress("glBufferStorage");
    GLint ssbo_max = 0, ubo_align = 0;
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &ssbo_max);
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &ubo_align);
    printf("[GL] glClipControl %s, max SSBO block %d MB, UBO offset alignment %d\n",
           p_glClipControl ? "available" : "MISSING (image will be flipped, depth halved)", ssbo_max >> 20, ubo_align);
    return true;
}

// ---- resources --------------------------------------------------------------------------------
GLuint g_vao = 0, g_shm = 0, g_arena = 0;
GLsizeiptr g_arena_cap = 0;
GLuint g_scene_fbo = 0, g_scene_color = 0, g_scene_depth = 0;
GLuint g_dummy[3] = {};   // 2D array, cube, 3D: 1x1 zero texel for unbound / unsupported textures

int depth_readback_mode();   // gl_rt.inc (build 211)
void resources_init() {
    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
    glGenBuffers(1, &g_shm);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_shm);
    glBufferData(GL_SHADER_STORAGE_BUFFER, kShmSize, nullptr, GL_DYNAMIC_DRAW);
    for (GLuint i = 0; i < 4; ++i) glBindBufferRange(GL_SHADER_STORAGE_BUFFER, i, g_shm, i * kShmBinding, kShmBinding);
    glGenTextures(1, &g_scene_color);
    glBindTexture(GL_TEXTURE_2D, g_scene_color);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kSceneW, kSceneH);
    glGenRenderbuffers(1, &g_scene_depth);
    glBindRenderbuffer(GL_RENDERBUFFER, g_scene_depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH32F_STENCIL8, kSceneW, kSceneH);
    glGenFramebuffers(1, &g_scene_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_scene_color, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_scene_depth);
    const GLenum fbs = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    const uint32_t zero[6] = {};
    glGenTextures(3, g_dummy);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_dummy[0]);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 1, 1, 1);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glBindTexture(GL_TEXTURE_CUBE_MAP, g_dummy[1]);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, 1, GL_RGBA8, 1, 1);
    for (int f = 0; f < 6; ++f)
        glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    glBindTexture(GL_TEXTURE_3D, g_dummy[2]);
    glTexStorage3D(GL_TEXTURE_3D, 1, GL_RGBA8, 1, 1, 1);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    // The shaders read shared memory through an R32UI buffer texture on kLswShmTextureUnit
    // (storage-buffer reads are dropped by Eden; lsw_spirv_glsl.cc).
    GLuint shm_tex;
    glGenTextures(1, &shm_tex);
    glActiveTexture(GL_TEXTURE0 + kLswShmTextureUnit);
    glBindTexture(GL_TEXTURE_BUFFER, shm_tex);
    glTexBufferRange(GL_TEXTURE_BUFFER, GL_R32UI, g_shm, 0, kShmSize);
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (p_glClipControl) p_glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
    glDisable(GL_PRIMITIVE_RESTART);
    {   // Build 211: how this GL reads depth back ([DEPTHREAD]; gl_rt.inc depth_readback_mode), once, before any draw.
        GLint dfb = 0, rfb = 0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
        depth_readback_mode();
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(dfb)); glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(rfb));
    }
    glEnable(GL_SCISSOR_TEST);
    printf("[GL] resources: shared memory %lld MB, scene FBO status 0x%X, error 0x%X\n",
           (long long)(kShmSize >> 20), fbs, glGetError());
    fflush(stdout);
}

// ---- shaders / programs -----------------------------------------------------------------------
uint32_t g_compiled = 0, g_compile_failed = 0, g_link_failed = 0;

GLuint shader_object(const LswGlShader* s) {
    LswGlShader* m = const_cast<LswGlShader*>(s);   // `gl` is render-thread owned (lsw_gl_shader.h)
    if (m->gl) return m->gl == kLswGlFailed ? 0 : m->gl;
    static const GLenum kType[3] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER, GL_GEOMETRY_SHADER};
    GLuint sh = glCreateShader(kType[s->stage]);
    const char* src = s->glsl.c_str();
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        if (++g_compile_failed <= 10) {
            static const char* const kExt[3] = {"vert", "frag", "geom"};
            char path[64];
            snprintf(path, sizeof path, "glsl_fail_%u.%s", g_compile_failed, kExt[s->stage]);
            if (FILE* f = fopen(path, "w")) { fputs(src, f); fclose(f); }
            printf("[GL] shader %016llX compile FAILED (%s): %s\n", (unsigned long long)s->key, path, log);
            fflush(stdout);
        }
        glDeleteShader(sh);
        m->gl = kLswGlFailed;
        return 0;
    }
    ++g_compiled;
    m->gl = sh;
    return sh;
}

// ---- programs: background compile, program list, binary cache --------------------------------
// Mesa compiles each translated program in ~2 s of Switch CPU time (hub: 29 programs = 57 s, measured
// 2026-10-07), and switch-mesa has no disk shader cache, so it reports 0 program-binary formats.
// Instead of stalling the render thread:
//  - programs are compiled and linked on worker threads (own GL contexts sharing objects with the
//    render context); a draw whose program is not ready yet is skipped for that frame;
//  - the GLSL of every program the game uses is saved to sdmc:/lswtcs/glprogs/<key>.glsl3, and at
//    boot all saved programs are queued, so programs from earlier sessions compile in the background
//    during the boot / title screens; programs the game asks for jump the queue;
//  - if the driver ever offers program binaries (a Mesa with its disk cache), workers also save and
//    load binaries in sdmc:/lswtcs/glcache (LSWTCS_GLCACHE=0 disables).
// Key = hash of the three GLSL sources + driver. LSWTCS_GLWORKERS = worker count (default 2; 0 =
// compile synchronously on the render thread, the old behaviour).
bool g_binary_cache_on = false;
uint64_t g_driver_hash = 0;
constexpr uint32_t kProgMagic = 0x5057534Cu, kProgVersion = 1;   // "LSWP" binary file
constexpr uint32_t kSrcMagic = 0x5357534Cu;                        // "LSWS" source file

struct ProgSources { std::string vs, ps, gs; };   // ps/gs empty = none
enum ProgState : uint8_t { kProgQueued, kProgReady, kProgFailed };
struct ProgEntry { ProgState state = kProgQueued; GLuint prog = 0; bool requested = false; bool level = false; };   // level: build 256
std::mutex g_prog_mtx;
std::condition_variable g_prog_cv;
std::unordered_map<uint64_t, ProgEntry> g_prog_entries;            // by content key
std::deque<std::pair<uint64_t, ProgSources>> g_prog_queue;          // front = most urgent
// Stats (under g_prog_mtx).
uint32_t g_prog_compiled = 0, g_prog_from_binary = 0, g_prog_cache_written = 0, g_prog_boot_queued = 0;
uint64_t g_prog_compile_ns = 0;
uint32_t g_prog_pending_draws = 0;   // render thread only: draws skipped this replay (program not ready)
std::condition_variable g_prog_done_cv;   // a worker published a program (render thread waits on it)
// Worker 1 (core 0) helps only while the render thread waits for a frame's programs (log71): then the game is held anyway. Run 70:
// with it compiling the saved list on core 0 at the guest threads' priority, the game's audio feed fell from 750 to 478-526 calls a
// second and the hub's first seconds had 0.3-0.6 s of empty audio per second, at normal frame rates. LSWTCS_GLWORKER1=always: as before.
std::condition_variable g_prog_cv1;
std::atomic<bool> g_prog_frame_wait{false};
// log73: while a replay waits for its programs, worker 0 runs above the audio threads on core 2 (LSWTCS_GLWAITBOOST, default 0x2A;
// 0 = off). Run 73 (a level never seen before): the game's new program went to worker 0 at once, the render thread found nothing
// left to build and waited 500-600 ms for one program that takes about 100 ms, worker 0 sharing core 2 at 0x2D with the audio
// threads (0x2B) and the log writer and Mesa's thread (0x2C). The audio is held during the wait anyway (host_audio_hold).
Handle g_worker0_handle = INVALID_HANDLE;
// log73: saved programs not yet asked for are not compiled while the heap has less than LSWTCS_GLKEEPMB free (default 512 MB since
// log74: run 74 crashed in Mesa's compiler with about 200 MB left, after a level load);
// such a program is built on request if the game asks for it later.
uint32_t g_prog_dropped = 0;
uint32_t keep_free_mb() {
    static const uint32_t mb = [] { const char* e = getenv("LSWTCS_GLKEEPMB"); return e ? uint32_t(atoi(e)) : 512u; }();
    return mb;
}
// Build 256: the current level's saved programs are still built down to this many MB free (LSWTCS_GLKEEPLEVELMB, default 256;
// at or above LSWTCS_GLKEEPMB = no difference). Console 252p's Hobbiton session dropped 1,088 saved programs at ~350-430 MB free,
// the current level's among them, and with build 255 a level start knows which ones those are.
uint32_t keep_level_free_mb() {
    static const uint32_t mb = [] { const char* e = getenv("LSWTCS_GLKEEPLEVELMB"); return e ? uint32_t(atoi(e)) : 256u; }();
    return mb;
}
uint32_t g_prog_level_built_low = 0, g_prog_level_requeued = 0;   // under g_prog_mtx
std::vector<uint64_t> g_frame_wait;      // render thread: content keys the current replay waits for
// LSWTCS_GLWAIT (default 1): a replay whose programs are not built yet waits for them, the render thread
// building queued programs itself next to the workers (all of a new scene's programs in parallel; the
// guest is held meanwhile by gpu_d3d12_present). 0 = the old behaviour: skip the frame, show the last
// complete one (stale frames for minutes on a cold start).
bool prog_wait_mode() {
    static const bool on = env_on("LSWTCS_GLWAIT", true);
    return on;
}
// LSWTCS_GLPROGLIST (default on since 2026-10-09, user decision; was off under the 2026-10-07 "cheaper,
// not cached" rule): save every program's GLSL to sdmc:/lswtcs/glprogs and queue the saved ones at
// boot, so a scene seen in an earlier session (cutscene cuts: ~70 ms per program on hardware, 27 at
// once) finds its programs already built by the workers in spare CPU time. =0 turns it off.
// Bump when the generated GLSL changes for every program (saved sources from older generators would be compiled
// at every boot for nothing): glprogs2 = pixel shaders without `precise` (2026-10-09). Old folders are left alone.
// Build 262: g_proglist_dir (defined with egl_init) moves with LSWTCS_NEWPLAYER.
#define LSW_PROGLIST_DIR g_proglist_dir.c_str()
void note_build_ns(uint64_t dt);   // build 262, with prog_wait_budget_ms
bool prog_list_on() {
    static const bool on = env_on("LSWTCS_GLPROGLIST", true);
    return on;
}

uint64_t program_cache_key(const ProgSources& s) {
    uint64_t h = XXH3_64bits_withSeed(s.vs.data(), s.vs.size(), g_driver_hash);
    h = XXH3_64bits_withSeed(s.ps.empty() ? "-" : s.ps.data(), s.ps.empty() ? 1 : s.ps.size(), h);
    return XXH3_64bits_withSeed(s.gs.empty() ? "-" : s.gs.data(), s.gs.empty() ? 1 : s.gs.size(), h);
}

// Binary cache (dormant unless the driver reports binary formats).
GLuint program_binary_load(uint64_t ckey) {
    char path[64];
    snprintf(path, sizeof path, "glcache/%016llX.bin", (unsigned long long)ckey);
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t hdr[4] = {};
    std::vector<uint8_t> bin;
    bool ok = fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == kProgMagic && hdr[1] == kProgVersion && hdr[3] > 0 &&
              hdr[3] < (64u << 20);
    if (ok) { bin.resize(hdr[3]); ok = fread(bin.data(), 1, bin.size(), f) == bin.size(); }
    fclose(f);
    GLuint prog = 0;
    if (ok) {
        prog = glCreateProgram();
        glProgramBinary(prog, GLenum(hdr[2]), bin.data(), GLsizei(bin.size()));
        GLint linked = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &linked);
        if (!linked) { glDeleteProgram(prog); prog = 0; }
    }
    if (!prog) remove(path);
    return prog;
}
bool program_binary_store(uint64_t ckey, GLuint prog) {
    GLint len = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0) return false;
    std::vector<uint8_t> bin(static_cast<size_t>(len));
    GLenum format = 0;
    GLsizei got = 0;
    glGetProgramBinary(prog, len, &got, &format, bin.data());
    if (got <= 0) return false;
    char path[64], tmp[72];
    snprintf(path, sizeof path, "glcache/%016llX.bin", (unsigned long long)ckey);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    const uint32_t hdr[4] = {kProgMagic, kProgVersion, uint32_t(format), uint32_t(got)};
    const bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1 && fwrite(bin.data(), 1, size_t(got), f) == size_t(got);
    fclose(f);
    if (ok && rename(tmp, path) == 0) return true;
    remove(tmp);
    return false;
}

// Program list on the SD card: "LSWS", 3 lengths, then the three sources.
// Build 270 (sd_pack.cpp, LSWTCS_SDPACK=1): new programs go to glprogs2/progs.pack, one append-only file, instead of one file each
// (a create, a write and a rename on the card); the files of earlier sessions are still read.
void program_list_save(uint64_t ckey, const ProgSources& s) {
    if (lsw_pack_prog_has(ckey)) return;
    char path[64], tmp[72];
    snprintf(path, sizeof path, "%s/%016llX.glsl3", LSW_PROGLIST_DIR, (unsigned long long)ckey);
    struct stat st;
    // Build 271 (LSWTCS_SDPACK_MIGRATE=1): no stat (each one walks the flat glprogs2 folder): a program saved as a file before goes
    // into the pack too.
    if (!lsw_pack_migrate_on() && stat(path, &st) == 0) return;
    const uint32_t hdr[4] = {kSrcMagic, uint32_t(s.vs.size()), uint32_t(s.ps.size()), uint32_t(s.gs.size())};
    if (lsw_pack_on()) {
        std::vector<uint8_t> rec(sizeof hdr + s.vs.size() + s.ps.size() + s.gs.size());
        uint8_t* at = rec.data();
        memcpy(at, hdr, sizeof hdr); at += sizeof hdr;
        for (const std::string* p : {&s.vs, &s.ps, &s.gs}) { memcpy(at, p->data(), p->size()); at += p->size(); }
        if (lsw_pack_prog_put(ckey, rec.data(), rec.size())) return;
    }
    const uint64_t t0 = gp_now();
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (const std::string* p : {&s.vs, &s.ps, &s.gs}) ok = ok && fwrite(p->data(), 1, p->size(), f) == p->size();
    fclose(f);
    if (!(ok && rename(tmp, path) == 0)) remove(tmp);
    if (lsw_pack_on()) lsw_pack_note_file_write(gp_now() - t0);
}
bool program_list_parse(const uint8_t* d, size_t n, ProgSources& s) {
    uint32_t hdr[4] = {};
    if (n < sizeof hdr) return false;
    memcpy(hdr, d, sizeof hdr);
    if (!(hdr[0] == kSrcMagic && hdr[1] && hdr[1] < (8u << 20) && hdr[2] < (8u << 20) && hdr[3] < (8u << 20))) return false;
    if (n != sizeof hdr + size_t(hdr[1]) + hdr[2] + hdr[3]) return false;
    const char* at = reinterpret_cast<const char*>(d) + sizeof hdr;
    s.vs.assign(at, hdr[1]); at += hdr[1];
    s.ps.assign(at, hdr[2]); at += hdr[2];
    s.gs.assign(at, hdr[3]);
    return true;
}
// Build 271: a whole glprogs2 file (to parse, and to pack as it is with LSWTCS_SDPACK_MIGRATE=1).
bool program_file_bytes(const char* path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fseek(f, 0, SEEK_END) == 0;
    const long n = ok ? ftell(f) : -1;
    ok = ok && n > 0 && n < (32l << 20) && fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        out.resize(size_t(n));
        ok = fread(out.data(), 1, out.size(), f) == out.size();
    }
    fclose(f);
    return ok;
}
// A saved program by the key it was asked for with: the pack first, then its file.
bool program_saved_read(uint64_t key, ProgSources& s) {
    std::vector<uint8_t> rec;
    const bool files_first = lsw_pack_files_first();   // build 272 (LSWTCS_SDPACK_BOOTAB)
    if (!files_first && lsw_pack_prog_get(key, rec) && program_list_parse(rec.data(), rec.size(), s)) return true;
    char path[64];
    snprintf(path, sizeof path, "%s/%016llX.glsl3", LSW_PROGLIST_DIR, (unsigned long long)key);
    if (!program_file_bytes(path, rec) || !program_list_parse(rec.data(), rec.size(), s))
        return files_first && lsw_pack_prog_get(key, rec) && program_list_parse(rec.data(), rec.size(), s);
    lsw_pack_prog_migrate(key, rec.data(), rec.size());
    return true;
}

// Use order (log70): glprogs2/order.bin holds the keys of the programs a session asked for, in the order of the first request; the
// next boot queues those first, the rest after in directory order. Run 69: with the boot 13 s shorter, the hub came up while about
// 150 of the 950 saved programs still waited in directory order; the render thread built 23 of them during the arrival with the audio
// held (5-49 FPS for 8 s, 1.9 s of empty audio in play). LSWTCS_GLPROGORDER=0: directory order only.
constexpr uint32_t kOrderMagic = 0x4F57534Cu;   // "LSWO"
std::vector<uint64_t> g_prog_prev_order;   // read at boot (program_cache_init), before any request
std::vector<uint64_t> program_order_read() {
    std::vector<uint64_t> keys;
    if (FILE* f = fopen((g_proglist_dir + "/order.bin").c_str(), "rb")) {
        uint32_t hdr[2] = {};
        if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == kOrderMagic && hdr[1] <= 8192) {
            keys.resize(hdr[1]);
            if (hdr[1] && fread(keys.data(), sizeof(uint64_t), hdr[1], f) != hdr[1]) keys.clear();
        }
        fclose(f);
    }
    return keys;
}
void program_order_save(const std::vector<uint64_t>& keys) {
    const std::string path_s = g_proglist_dir + "/order.bin", tmp_s = g_proglist_dir + "/order.tmp";
    const char* path = path_s.c_str();
    const char* tmp = tmp_s.c_str();
    FILE* f = fopen(tmp, "wb");
    if (!f) return;
    if (lsw_writes_batched()) setvbuf(f, nullptr, _IOFBF, 128 << 10);   // build 273: one write (272p: ~2.4 KB each)
    const uint32_t hdr[2] = {kOrderMagic, uint32_t(keys.size())};
    const bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1 && fwrite(keys.data(), sizeof(uint64_t), keys.size(), f) == keys.size();
    fclose(f);
    if (!ok) { remove(tmp); return; }
    remove(path);   // the SD card's rename does not replace
    if (rename(tmp, path) != 0) remove(tmp);
}
// Render thread: the first request of each program this session. Saved every 32 programs up to 2048 (log71; log70 saved at 32, 128,
// 256, 512 and 1024 only, and a session asks for about 300-400, so the hub's later programs missed the file), this session's
// order first, then the previous order's keys not asked for yet (a short session keeps the older tail).
std::unordered_set<uint64_t> g_order_seen;
std::vector<uint64_t> g_order;
bool g_order_pending = false;   // build 273, batched: a save skipped, done by lists_tick
void program_order_submit() {
    g_order_pending = false;
    auto keys = std::make_shared<std::vector<uint64_t>>(g_order);
    for (uint64_t k : g_prog_prev_order)
        if (keys->size() < 8192 && !g_order_seen.count(k)) keys->push_back(k);
    lsw_bg_submit_other(keys->size() * 8, [keys] { program_order_save(*keys); });
}
void note_program_use(uint64_t ckey) {
    if (!prog_list_on() || !g_order_seen.insert(ckey).second) return;
    g_order.push_back(ckey);
    const size_t n = g_order.size();
    if (n % 32 != 0 || n > 2048) return;
    if (lsw_writes_batched()) g_order_pending = true;   // build 273: saved by lists_tick
    else program_order_submit();
}

// log78: programs by level (glprogs2/levels.bin; LSWTCS_GLPROGLEVEL, default on). Run 79: the saved programs are queued in the last
// session's order of first use, so a level met again found its programs anywhere in the queue: at the Gungan_B entry 533 were still
// queued and the render thread waited 535-688 ms on single programs. Each level (lsw_level_name) now keeps the programs it used, over
// sessions; when the game starts a level, its saved programs not built yet move to the front of the queue, in the level's order of
// first use, behind the ones the game already asked for. Again when the saved-program reader finishes.
constexpr uint32_t kLevelsMagic = 0x4C57534Cu;   // "LSWL"
constexpr uint32_t kLevelsMax = 512, kLevelKeysMax = 4096;
using LevelLists = std::unordered_map<uint64_t, std::vector<uint64_t>>;   // level (hash of its name) -> program keys
LevelLists g_level_prev;              // read at boot: earlier sessions
LevelLists g_level_now;               // render thread: this session, first use first
std::unordered_set<uint64_t> g_level_seen;   // render thread: level and key pairs noted this session
uint64_t g_level_hash = 0;            // render thread: the current level, 0 before the first
char g_level_label[128] = "";         // render thread: its name
uint32_t g_level_seq_cur = 0;         // render thread: lsw_level_seq() last seen
uint32_t g_level_unsaved = 0;         // render thread: notes since the last save
uint32_t g_level_moved = 0;           // render thread: saved programs moved ahead, session
std::atomic<bool> g_prog_reader_done{false};
bool prog_level_on() {
    static const bool on = env_on("LSWTCS_GLPROGLEVEL", true);
    return on;
}
uint64_t level_pair(uint64_t level, uint64_t key) { return level * 0x9E3779B97F4A7C15ull ^ key; }
LevelLists program_levels_read() {
    LevelLists out;
    FILE* f = fopen((g_proglist_dir + "/levels.bin").c_str(), "rb");
    if (!f) return out;
    uint32_t hdr[2] = {};
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == kLevelsMagic && hdr[1] <= kLevelsMax) {
        for (uint32_t i = 0; i < hdr[1]; ++i) {
            uint64_t level = 0;
            uint32_t n = 0;
            if (fread(&level, sizeof level, 1, f) != 1 || fread(&n, sizeof n, 1, f) != 1 || n > kLevelKeysMax) { out.clear(); break; }
            std::vector<uint64_t>& keys = out[level];
            keys.resize(n);
            if (n && fread(keys.data(), sizeof(uint64_t), n, f) != n) { out.clear(); break; }
        }
    }
    fclose(f);
    return out;
}
void program_levels_save(const std::vector<std::pair<uint64_t, std::vector<uint64_t>>>& levels) {
    const std::string path_s = g_proglist_dir + "/levels.bin", tmp_s = g_proglist_dir + "/levels.tmp";
    const char* path = path_s.c_str();
    const char* tmp = tmp_s.c_str();
    FILE* f = fopen(tmp, "wb");
    if (!f) return;
    if (lsw_writes_batched()) setvbuf(f, nullptr, _IOFBF, 256 << 10);   // build 273
    const uint32_t hdr[2] = {kLevelsMagic, uint32_t(levels.size())};
    bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (const auto& [level, keys] : levels) {
        const uint32_t n = uint32_t(keys.size());
        ok = ok && fwrite(&level, sizeof level, 1, f) == 1 && fwrite(&n, sizeof n, 1, f) == 1 &&
             fwrite(keys.data(), sizeof(uint64_t), n, f) == n;
    }
    fclose(f);
    if (!ok) { remove(tmp); return; }
    remove(path);   // the SD card's rename does not replace
    if (rename(tmp, path) != 0) remove(tmp);
}
// Render thread: this session's lists, then the earlier sessions' keys this session did not note for that level, saved off this thread.
void program_levels_flush() {
    g_level_unsaved = 0;
    auto out = std::make_shared<std::vector<std::pair<uint64_t, std::vector<uint64_t>>>>();
    size_t bytes = 0;
    auto add = [&](uint64_t level) {
        if (out->size() >= kLevelsMax) return;
        std::vector<uint64_t> keys;
        if (auto it = g_level_now.find(level); it != g_level_now.end()) keys = it->second;
        if (auto it = g_level_prev.find(level); it != g_level_prev.end())
            for (uint64_t k : it->second)
                if (keys.size() < kLevelKeysMax && !g_level_seen.count(level_pair(level, k))) keys.push_back(k);
        bytes += keys.size() * 8 + 12;
        out->emplace_back(level, std::move(keys));
    };
    for (const auto& kv : g_level_now) add(kv.first);
    for (const auto& kv : g_level_prev) if (!g_level_now.count(kv.first)) add(kv.first);
    lsw_bg_submit_other(bytes, [out] { program_levels_save(*out); });
}
// Render thread: a program drawn in the current level (once per level and program).
void note_level_use(uint64_t ckey) {
    if (!g_level_hash || !prog_list_on() || !prog_level_on()) return;
    if (!g_level_seen.insert(level_pair(g_level_hash, ckey)).second) return;
    std::vector<uint64_t>& keys = g_level_now[g_level_hash];
    if (keys.size() < kLevelKeysMax) keys.push_back(ckey);
    if (++g_level_unsaved >= 32 && !lsw_writes_batched()) program_levels_flush();   // build 273: batched, lists_tick saves
}
// Build 273, render thread once per replay: batched (LSWTCS_WRITEBATCH / WRITEAB), the lists are saved once a minute, or at once
// when the game is left (HOME). A level change still flushes levels.bin (level_watch). Unbatched, nothing waits here.
void lists_tick() {
    static uint64_t last = 0;
    if (!g_order_pending && g_level_unsaved < 32) return;
    const uint64_t now = armTicksToNs(armGetSystemTick());
    if (lsw_writes_batched() && !lsw_app_away() && now - last < 60000000000ull) return;
    last = now;
    if (g_order_pending) program_order_submit();
    if (g_level_unsaved) program_levels_flush();
}
// Build 256, background file thread: the level's saved programs that are not queued any more, read from their files and queued
// behind the programs the game asked for. A file is named by the key the program was asked for with, as the level lists are.
void prog_level_reread(const std::vector<uint64_t>& keys) {
    uint32_t read = 0, queued = 0;
    for (uint64_t k : keys) {
        ProgSources s;
        if (!program_saved_read(k, s)) continue;
        ++read;
        s.vs = lsw_glsl_fold_fetch(s.vs);
        s.ps = lsw_glsl_fold_fetch(s.ps);
        const uint64_t ckey = program_cache_key(s);
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        if (g_prog_entries.count(ckey)) continue;
        ProgEntry e; e.level = true;
        g_prog_entries[ckey] = e;
        auto at = g_prog_queue.begin();
        while (at != g_prog_queue.end()) {
            auto f = g_prog_entries.find(at->first);
            if (f == g_prog_entries.end() || !f->second.requested) break;
            ++at;
        }
        g_prog_queue.emplace(at, ckey, std::move(s));
        ++queued; ++g_prog_level_requeued;
    }
    if (queued) g_prog_cv.notify_one();
    printf("[GLPROG] level programs read again from the card: %zu asked, %u read, %u queued\n", keys.size(), read, queued);
    fflush(stdout);
}
// Render thread: the queue becomes [asked for by the game] [this level's saved programs, in its order] [the rest]; later copies of a
// key are dropped (a worker would skip them anyway, and two adjacent copies could be built twice at once).
void prog_queue_level_first(const char* why) {
    std::unordered_map<uint64_t, uint32_t> rank;
    auto add = [&](const LevelLists& lists) {
        auto it = lists.find(g_level_hash);
        if (it != lists.end()) for (uint64_t k : it->second) rank.emplace(k, uint32_t(rank.size()));
    };
    add(g_level_now);
    add(g_level_prev);
    size_t asked = 0, moved = 0, total = 0;
    auto missing = std::make_shared<std::vector<uint64_t>>();   // build 256: dropped earlier (low memory) or never read
    if (!rank.empty()) {
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        std::deque<std::pair<uint64_t, ProgSources>> first, rest;
        std::vector<std::pair<uint32_t, std::pair<uint64_t, ProgSources>>> level;
        std::unordered_set<uint64_t> placed;
        for (const auto& kv : rank) {   // build 256: the level's programs a worker may build below LSWTCS_GLKEEPMB
            auto e = g_prog_entries.find(kv.first);
            if (e == g_prog_entries.end()) missing->push_back(kv.first);
            else if (e->second.state == kProgQueued) e->second.level = true;
        }
        for (auto& job : g_prog_queue) {
            if (!placed.insert(job.first).second) continue;
            auto e = g_prog_entries.find(job.first);
            const bool queued = e != g_prog_entries.end() && e->second.state == kProgQueued;
            auto r = rank.find(job.first);
            if (queued && e->second.requested) first.push_back(std::move(job));
            else if (queued && r != rank.end()) level.emplace_back(r->second, std::move(job));
            else rest.push_back(std::move(job));
        }
        std::stable_sort(level.begin(), level.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        asked = first.size();
        moved = level.size();
        g_prog_queue = std::move(first);
        for (auto& j : level) g_prog_queue.push_back(std::move(j.second));
        for (auto& j : rest) g_prog_queue.push_back(std::move(j));
        total = g_prog_queue.size();
    }
    g_level_moved += uint32_t(moved);
    printf("[GLPROG] level %s (%s): %zu saved programs known for it, %zu still queued moved ahead (behind %zu asked for), %zu queued, "
           "%zu to read again from the card\n", g_level_label, why, rank.size(), moved, asked, total, missing->size());
    fflush(stdout);
    if (moved) g_prog_cv.notify_one();
    // Build 256: the level's saved programs no longer queued (the warm-up dropped them below LSWTCS_GLKEEPMB) are read again from their
    // files off this thread and queued behind the programs the game asked for, marked as this level's. LSWTCS_GLLEVELREREAD=0: not.
    static const bool reread = [] { const char* e = getenv("LSWTCS_GLLEVELREREAD"); return !(e && e[0] == '0'); }();
    if (reread && !missing->empty() && prog_list_on())
        lsw_bg_submit_other(missing->size() * 64, [missing] { prog_level_reread(*missing); });
}
// log81: the texture storage pool's demand (bo_check.cpp), kept over sessions in bopool.bin: magic, count, entries.
constexpr uint32_t kBoPoolMagic = 0x4257534Cu;   // "LSWB"
void bopool_read() {
    if (!lsw_bo_pool_seed) return;
    std::vector<LswBoPoolDemand> v;
    if (FILE* f = fopen((g_data_prefix + "bopool.bin").c_str(), "rb")) {
        uint32_t hdr[2] = {};
        if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == kBoPoolMagic && hdr[1] <= 1024) {
            v.resize(hdr[1]);
            if (hdr[1] && fread(v.data(), sizeof(LswBoPoolDemand), hdr[1], f) != hdr[1]) v.clear();
        }
        fclose(f);
    }
    if (!v.empty()) lsw_bo_pool_seed(v.data(), v.size());
    printf("[BOPOOL] %zu storage kinds remembered from earlier sessions\n", v.size());
}
void bopool_save() {
    if (!lsw_bo_pool_demand) return;
    auto v = std::make_shared<std::vector<LswBoPoolDemand>>(1024);
    v->resize(lsw_bo_pool_demand(v->data(), v->size()));
    if (v->empty()) return;
    lsw_bg_submit_other(v->size() * sizeof(LswBoPoolDemand), [v] {
        const std::string bin = g_data_prefix + "bopool.bin", tmp = g_data_prefix + "bopool.tmp";
        FILE* f = fopen(tmp.c_str(), "wb");
        if (!f) return;
        const uint32_t hdr[2] = {kBoPoolMagic, uint32_t(v->size())};
        const bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1 && fwrite(v->data(), sizeof(LswBoPoolDemand), v->size(), f) == v->size();
        fclose(f);
        if (!ok) { remove(tmp.c_str()); return; }
        remove(bin.c_str());   // the SD card's rename does not replace
        if (rename(tmp.c_str(), bin.c_str()) != 0) remove(tmp.c_str());
    });
}

// Render thread, once per replay.
void level_watch() {
    lists_tick();   // build 273
    static uint32_t bopool_seq = 0;   // log81: the pool's demand is saved at each level change
    if (const uint32_t s = lsw_level_seq(); s != bopool_seq) { bopool_seq = s; bopool_save(); }
    if (!prog_list_on() || !prog_level_on() || g_num_workers == 0) return;
    static bool reader_seen = false;
    const uint32_t seq = lsw_level_seq();
    if (seq != g_level_seq_cur) {
        g_level_seq_cur = seq;
        if (g_level_unsaved) program_levels_flush();
        lsw_level_name(g_level_label, sizeof g_level_label);
        g_level_hash = g_level_label[0] ? (XXH3_64bits(g_level_label, strlen(g_level_label)) | 1) : 0;
        if (g_level_hash) prog_queue_level_first("level start");
    }
    if (!reader_seen && g_prog_reader_done.load(std::memory_order_acquire)) {
        reader_seen = true;
        if (g_level_hash) prog_queue_level_first("saved list read");
    }
}

// Compile + link one program in the calling thread's context. Returns 0 on failure (logged).
// Compiled shader stages shared by programs (LSWTCS_GLSTAGEREUSE, default on), keyed by GLSL + stage:
// programs pair a few vertex / geometry shaders with many pixel shaders, and each stage used to be
// compiled again for every program (hub: 52 programs over 77 unique shaders). In-memory for the session
// only; objects are shared across the compile contexts (EGL share context). 0 = failed to compile.
std::mutex g_stage_mtx;
// Compiled stages kept for the next program that shares one. Bounded since log74 (LSWTCS_GLSTAGEMAX, default 96, least recently
// used out first; a stage between its compile and its program's link is pinned). Run 74: 822 stages alive at the end, and Mesa
// keeps each compiled-but-unlinked shader's whole GLSL IR (for a later link); the heap grew about 0.6-1 MB per program built and
// the session crashed in Mesa's compiler with about 200 MB left.
struct Stage { GLuint sh = 0; uint64_t last = 0; uint32_t pins = 0; };
std::unordered_map<uint64_t, Stage> g_stages;
uint64_t g_stage_clock = 0;
uint32_t g_stage_reused = 0, g_stage_evicted = 0;
// Heap kept by each step (log74), from the heap's in-use bytes around it; other threads allocate meanwhile, so these are averages
// over many builds: a stage compile (kept while the stage is cached) and a link (kept while the program lives).
int64_t g_kept_compile = 0, g_kept_link = 0;
uint32_t g_kept_compile_n = 0, g_kept_link_n = 0;
bool stage_reuse_on() {
    static const bool on = env_on("LSWTCS_GLSTAGEREUSE", true);
    return on;
}
size_t stage_max() {
    static const size_t n = [] { const char* e = getenv("LSWTCS_GLSTAGEMAX"); return e ? size_t(atoi(e)) : size_t(96); }();
    return n;
}
int64_t heap_in_use() {
    uint64_t size, used, inside, top;
    lsw_heap_stats(&size, &used, &inside, &top);
    return int64_t(used);
}
// Under g_stage_mtx: delete the least recently used unpinned stages past the limit (programs already linked do not need them).
void evict_stages_locked() {
    while (g_stages.size() > stage_max()) {
        auto victim = g_stages.end();
        for (auto it = g_stages.begin(); it != g_stages.end(); ++it)
            if (it->second.pins == 0 && (victim == g_stages.end() || it->second.last < victim->second.last)) victim = it;
        if (victim == g_stages.end()) return;
        if (victim->second.sh) glDeleteShader(victim->second.sh);
        g_stages.erase(victim);
        ++g_stage_evicted;
    }
}
void release_stage(uint64_t h) {
    std::lock_guard<std::mutex> lk(g_stage_mtx);
    auto it = g_stages.find(h);
    if (it != g_stages.end() && it->second.pins) --it->second.pins;
    evict_stages_locked();
}

extern uint64_t g_replays;   // defined with the texture cache below (build 243's leak test reads it)
GLuint program_build(uint64_t ckey, const ProgSources& s) {
    auto compile_new = [&](GLenum type, const std::string& src) -> GLuint {
        GLuint sh = glCreateShader(type);
        const char* c = src.c_str();
        glShaderSource(sh, 1, &c, nullptr);
        glCompileShader(sh);
        GLint ok = 0;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024] = {};
            glGetShaderInfoLog(sh, sizeof log, nullptr, log);
            printf("[GLPROG] %016llX: %s compile FAILED: %s\n", (unsigned long long)ckey,
                   type == GL_VERTEX_SHADER ? "VS" : type == GL_FRAGMENT_SHADER ? "PS" : "GS", log);
            fflush(stdout);
            glDeleteShader(sh);
            return 0;
        }
        return sh;
    };
    uint64_t pinned[3];
    int npinned = 0;
    auto compile = [&](GLenum type, const std::string& src) -> GLuint {
        if (!stage_reuse_on()) return compile_new(type, src);
        const uint64_t h = XXH3_64bits_withSeed(src.data(), src.size(), type);
        {
            std::lock_guard<std::mutex> lk(g_stage_mtx);
            auto it = g_stages.find(h);
            if (it != g_stages.end()) {
                ++g_stage_reused;
                ++it->second.pins;
                it->second.last = ++g_stage_clock;
                pinned[npinned++] = h;
                return it->second.sh;
            }
        }
        const int64_t u0 = heap_in_use();
        const GLuint sh = compile_new(type, src);   // outside the lock: other threads keep compiling
        const int64_t kept = heap_in_use() - u0;
        std::lock_guard<std::mutex> lk(g_stage_mtx);
        g_kept_compile += kept;
        ++g_kept_compile_n;
        auto ins = g_stages.emplace(h, Stage{sh, ++g_stage_clock, 0});
        if (!ins.second) {   // another thread compiled the same stage meanwhile: use theirs
            if (sh) glDeleteShader(sh);
            ++g_stage_reused;
        }
        ++ins.first->second.pins;
        ins.first->second.last = g_stage_clock;
        pinned[npinned++] = h;
        const GLuint out = ins.first->second.sh;
        evict_stages_locked();
        return out;
    };
    // Draws without a pixel shader (depth-only; colour writes masked) get an empty fragment shader:
    // a VS+GS program with no fragment stage hung Eden's shader recompiler.
    static const std::string kEmptyFs = "#version 430\nvoid main() {}\n";
    const uint64_t t_compile = gp_now();
    const GLuint v = compile(GL_VERTEX_SHADER, s.vs);
    const GLuint p = compile(GL_FRAGMENT_SHADER, s.ps.empty() ? kEmptyFs : s.ps);
    const GLuint g = s.gs.empty() ? 0 : compile(GL_GEOMETRY_SHADER, s.gs);
    const uint64_t t_link = gp_now();
    const int64_t link_u0 = heap_in_use();
    GLuint prog = 0;
    if (v && p && (s.gs.empty() || g)) {
        prog = glCreateProgram();
        glAttachShader(prog, v);
        glAttachShader(prog, p);
        if (g) glAttachShader(prog, g);
        if (g_binary_cache_on) glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        glLinkProgram(prog);
        GLint ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[1024] = {};
            glGetProgramInfoLog(prog, sizeof log, nullptr, log);
            printf("[GLPROG] %016llX: link FAILED: %s\n", (unsigned long long)ckey, log);
            fflush(stdout);
            glDeleteProgram(prog);
            prog = 0;
        } else {
            glDetachShader(prog, v);
            glDetachShader(prog, p);
            if (g) glDetachShader(prog, g);
        }
    }
    if (prog) {
        const int64_t kept = heap_in_use() - link_u0;
        std::lock_guard<std::mutex> lk(g_stage_mtx);
        g_kept_link += kept;
        ++g_kept_link_n;
    }
    if (!stage_reuse_on())   // shared stages stay alive for the next program (up to stage_max)
        for (GLuint sh : {v, p, g}) if (sh) glDeleteShader(sh);
    for (int i = 0; i < npinned; ++i) release_stage(pinned[i]);
    static const bool timing = env_on("LSWTCS_GLTIMING", false);
    if (timing) {
        printf("[GLPROGT] %016llX: compile %llu ms, link %llu ms (VS %zu KB, PS %zu KB, GS %zu KB)\n", (unsigned long long)ckey,
               (unsigned long long)((t_link - t_compile) / 1000000), (unsigned long long)((gp_now() - t_link) / 1000000),
               s.vs.size() / 1024, s.ps.size() / 1024, s.gs.size() / 1024);
        fflush(stdout);
    }
    // Build 243 diagnostic (LSWTCS_GLLEAKTEST=N, off by default): once, on the first program built after replay 1500, build the same
    // program N more times (its stages are shared, so these are links only), then delete them all, then N times with fresh shader
    // objects (stage reuse bypassed by a comment appended to the source: compile + link), then delete those. Heap in use is read
    // after each step: does glDeleteProgram give the memory back, and is the cost in compiling or linking? [LEAKTEST] lines.
    static const int leak_n = [] { const char* e = getenv("LSWTCS_GLLEAKTEST"); return e ? atoi(e) : 0; }();
    static std::atomic<bool> leak_done{false};
    if (leak_n > 0 && prog && g_replays >= 1500 && !leak_done.exchange(true)) {
        auto used_mb = [] { return double(heap_in_use()) / 1048576.0; };
        std::vector<GLuint> extra;
        const double m0 = used_mb();
        for (int i = 0; i < leak_n; ++i) extra.push_back(program_build(ckey, s));
        glFinish();
        const double m1 = used_mb();
        for (GLuint e : extra) if (e) glDeleteProgram(e);
        glFinish();
        const double m2 = used_mb();
        extra.clear();
        for (int i = 0; i < leak_n; ++i) {
            ProgSources u = s;
            u.vs += "// leaktest " + std::to_string(i) + "\n";
            u.ps += "// leaktest " + std::to_string(i) + "\n";
            extra.push_back(program_build(ckey, u));
        }
        glFinish();
        const double m3 = used_mb();
        for (GLuint e : extra) if (e) glDeleteProgram(e);
        glFinish();
        const double m4 = used_mb();
        // Third round, fresh sources again: rpmalloc keeps what is freed in its caches (never back to newlib, so "in use" cannot
        // fall); if it reuses it, this round grows less than the second.
        extra.clear();
        for (int i = 0; i < leak_n; ++i) {
            ProgSources u = s;
            u.vs += "// leaktest b" + std::to_string(i) + "\n";
            u.ps += "// leaktest b" + std::to_string(i) + "\n";
            extra.push_back(program_build(ckey, u));
        }
        glFinish();
        const double m5 = used_mb();
        for (GLuint e : extra) if (e) glDeleteProgram(e);
        glFinish();
        printf("[LEAKTEST] %d programs at replay %llu: links only +%.1f MB, after deleting them %+.1f MB (kept %.0f KB each); "
               "compile + link +%.1f MB, after deleting them %+.1f MB (kept %.0f KB each); again after the deletes +%.1f MB "
               "(less than the round before = freed memory reused)\n", leak_n, (unsigned long long)g_replays,
               m1 - m0, m2 - m1, (m2 - m0) * 1024.0 / leak_n, m3 - m2, m4 - m3, (m4 - m2) * 1024.0 / leak_n, m5 - m4);
        fflush(stdout);
    }
    return prog;
}

// Worker thread: takes queued programs (front first), builds them, publishes the result.
// Threads otherwise all start on the process's default core (libnx), next to the guest threads.
// Layout: guest threads core 0, render thread core 1, shader-compile workers core 2.
void pin_to_core(int core, const char* what) {
    if (env_on("LSWTCS_NOPIN", false)) return;   // DIAG: keep the default core
    const Result rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    printf("[NX] %s pinned to core %d (rc 0x%X)\n", what, core, rc);
    fflush(stdout);
}

// Build 267: LSWTCS_MIXAB (mixab_tick) keeps compile worker 1 idle in its phases C and D (no frame-wait help, no loading-screen
// prebuild); worker 0 and the render thread's own wait are unchanged.
std::atomic<bool> g_loadhelp_rt{true};
void compile_worker_main(int index) {
    lsw_prof_register(index ? "compile_1" : "compile_0", -1);
    // Worker 0 on core 2 (idle). Worker 1 on core 0 at the lowest priority: the guest threads live there
    // but are held while a new scene's programs build. From log71 it takes jobs only then (g_prog_frame_wait).
    // log99: with the fourth core, worker 1 runs there and takes jobs all the time (below).
    const bool on_core3 = index == 1 && lsw_core3_begin_bursty("compile_1", 0x3F);   // below texdec_0 (log100)
    if (on_core3) {
    } else if (index == 1) {
        pin_to_core(0, "shader-compile worker 1");
        const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);   // lowest application priority
        printf("[NX] shader-compile worker 1 priority 0x3B (rc 0x%X)\n", rc);
    } else {
        // Core 2 at 0x2D: below Mesa's glthread worker (0x2C) and the audio output thread (0x2B) there.
        pin_to_core(2, "shader-compile worker");
        const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2D);
        printf("[NX] shader-compile worker 0 priority 0x2D (rc 0x%X)\n", rc);
        g_worker0_handle = threadGetCurHandle();
    }
    if (!eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, g_worker_ctx[index])) {
        printf("[GLPROG] worker %d: eglMakeCurrent failed (0x%X)\n", index, eglGetError());
        fflush(stdout);
        return;
    }
    static const bool helper_only = [] { const char* e = getenv("LSWTCS_GLWORKER1"); return !(e && !strcmp(e, "always")); }();
    // Build 258: LSWTCS_GLLOADHELP (default 1): while the frames are light (a loading screen or a menu, g_frame_light), worker 1,
    // otherwise only the frame-wait helper, also builds saved programs nobody has asked for, from the back of the queue (the
    // front is what the next scene asks for first, and worker 0 takes it). On core 0 at the lowest priority it only gets what
    // the loading guest threads leave idle. Console 251p: waiting for programs was 53 % of the time lost in hitches.
    static const bool load_help = env_on("LSWTCS_GLLOADHELP", true);
    static uint32_t load_built = 0;
    for (;;) {
        // On core 3 worker 1 builds saved programs nobody has asked for yet; sent home by the meter, it is the frame-wait helper
        // again. log102: run 108's title screen waited 2.4 s for 5 programs while worker 1 had taken some of them and used 0.1 % of
        // core 3 in those 10 s; run 107's texture stalls were the same kind of wait on core 3 (texdec_0). Low priorities on core 3
        // can go unrun for seconds (likely the system's file service there during SD-heavy loads; not proven), so nothing the
        // frame waits for runs there. It also starts before the saved-program reader is done: the reader is on core 2.
        const bool core3_bg = index == 1 && on_core3 && lsw_core3_active();
        const bool helper = index == 1 && helper_only && !core3_bg;
        std::pair<uint64_t, ProgSources> job;
        bool light_bg = false;   // build 258: taken from the back during a loading screen or a menu
        {
            std::unique_lock<std::mutex> lk(g_prog_mtx);
            if (core3_bg) {   // own condition variable, as the helper: a notify_one for a requested job must reach worker 0
                bool picked = false;
                while (!picked) {
                    // From the back: the front holds what the game asks for next (last session's order, the level's programs
                    // moved ahead), and a program in build here when the game asks for it would make the frame wait on core 3.
                    for (auto q = g_prog_queue.rbegin(); q != g_prog_queue.rend(); ++q) {
                        auto e = g_prog_entries.find(q->first);
                        if (e == g_prog_entries.end() || e->second.requested || e->second.state != kProgQueued) continue;
                        job = std::move(*q);
                        g_prog_queue.erase(std::next(q).base());
                        picked = true;
                        break;
                    }
                    if (!picked) g_prog_cv1.wait_for(lk, std::chrono::milliseconds(50));
                }
            } else if (helper) {   // own condition variable: a notify_one for a new job always reaches worker 0
                for (;;) {
                    // Build 267: LSWTCS_MIXAB's phases C and D keep worker 1 idle (no helping, no prebuild): run 489 showed that with
                    // LSWTCS_GLWAITMS the frame-wait flag stays on and worker 1 builds as the helper, not as the prebuild.
                    if (!g_loadhelp_rt.load(std::memory_order_relaxed)) { g_prog_cv1.wait_for(lk, std::chrono::milliseconds(50)); continue; }
                    if (!g_prog_queue.empty() && g_prog_frame_wait.load(std::memory_order_relaxed)) break;
                    if (load_help && g_frame_light.load(std::memory_order_relaxed)) {   // build 258: a loading screen or a menu
                        for (auto q = g_prog_queue.rbegin(); q != g_prog_queue.rend(); ++q) {
                            auto e = g_prog_entries.find(q->first);
                            if (e == g_prog_entries.end() || e->second.requested || e->second.state != kProgQueued) continue;
                            job = std::move(*q);
                            g_prog_queue.erase(std::next(q).base());
                            light_bg = true;
                            break;
                        }
                        if (light_bg) break;
                    }
                    g_prog_cv1.wait_for(lk, std::chrono::milliseconds(50));
                }
                if (light_bg && ++load_built % 32 == 1) {
                    printf("[GLPROG] worker 1 built %u saved programs during loading screens and menus so far (LSWTCS_GLLOADHELP)\n",
                           load_built);
                    fflush(stdout);
                }
            } else {
                // log79: while the saved-program reader runs (0x2D, as this worker), only programs the game asked for (they are at the
                // front), so the reader gets this core whenever the SD card answers. Run 79: sharing it, the reader took 131 s.
                g_prog_cv.wait(lk, [] {
                    if (g_prog_queue.empty()) return false;
                    if (g_prog_reader_done.load(std::memory_order_acquire)) return true;
                    auto it = g_prog_entries.find(g_prog_queue.front().first);
                    return it == g_prog_entries.end() || it->second.requested || it->second.state != kProgQueued;
                });
            }
            if (!core3_bg && !light_bg) {
                job = std::move(g_prog_queue.front());
                g_prog_queue.pop_front();
            }
            auto it = g_prog_entries.find(job.first);
            if (it != g_prog_entries.end() && it->second.state != kProgQueued) continue;   // duplicate
            if (it != g_prog_entries.end() && !it->second.requested) {
                const uint32_t free_mb = lsw_heap_free_mb();
                if (free_mb < keep_free_mb() && it->second.level && free_mb >= keep_level_free_mb()) {
                    if (++g_prog_level_built_low % 64 == 1) {   // build 256: this level's, built anyway
                        printf("[GLPROG] %u MB free: %u of this level's saved programs built below LSWTCS_GLKEEPMB so far\n", free_mb,
                               g_prog_level_built_low);
                        fflush(stdout);
                    }
                } else if (free_mb < keep_free_mb()) {   // erased: a later request queues it again with its sources
                    g_prog_entries.erase(it);
                    if (g_prog_dropped++ == 0) {
                        printf("[HEAP] %u MB free: saved programs not asked for are no longer compiled (LSWTCS_GLKEEPMB=%u)\n",
                               free_mb, keep_free_mb());
                        fflush(stdout);
                    }
                    continue;
                }
            }
        }
        const uint64_t t0 = gp_now();
        static const bool steps = env_on("LSWTCS_GLSTEPS", false);   // DIAG: log each worker step
        if (steps) { printf("[GLSTEP] w%d %016llX build (VS %zu PS %zu GS %zu B)\n", index, (unsigned long long)job.first,
                            job.second.vs.size(), job.second.ps.size(), job.second.gs.size()); fflush(stdout); }
        bool from_binary = false, written = false;
        GLuint prog = g_binary_cache_on ? program_binary_load(job.first) : 0;
        if (prog) from_binary = true;
        else {
            prog = program_build(job.first, job.second);
            if (prog && g_binary_cache_on) written = program_binary_store(job.first, prog);
        }
        if (steps) { printf("[GLSTEP] w%d %016llX built (prog %u) in %llu ms\n", index, (unsigned long long)job.first,
                            prog, (unsigned long long)((gp_now() - t0) / 1000000)); fflush(stdout); }
        // NO glFinish / glFlush here: switch-mesa's nouveau contexts share one GPU channel without
        // locking, so a submission from this context interleaves with the render thread's command
        // stream (Eden: "maxwell_3d ... executing_macro" asserts, then the render thread hangs).
        // Compile and link are CPU-only; the program reaches the render context through the shared
        // namespace once published under g_prog_mtx below.
        const uint64_t dt = gp_now() - t0;
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        ProgEntry& e = g_prog_entries[job.first];
        e.state = prog ? kProgReady : kProgFailed;
        e.prog = prog;
        if (from_binary) ++g_prog_from_binary;
        else { ++g_prog_compiled; g_prog_compile_ns += dt; note_build_ns(dt); }
        if (written) ++g_prog_cache_written;
        g_prog_done_cv.notify_all();
    }
}

// Render thread, LSWTCS_GLWAIT: build queued programs here too until every program in g_frame_wait is
// settled (the workers take from the same queue; whichever is free takes the next one).
extern uint64_t g_replays;   // defined with the texture cache below
// Build 257: LSWTCS_GLWAITMS=N (default 0 = wait until built, as before): a replay waits at most N ms for its programs, without
// building any on this thread (one build can take 100-250 ms), then gives up; the caller then holds the frame (the last complete
// picture stays) and the game and its audio go on. Console 251p: waiting for programs was 53 % of the time lost in hitches.
// Returns whether every program the replay waits for is settled.
// Build 262: with LSWTCS_GLWAITMS unset, a cold card (the last builds averaging over LSWTCS_GLCOLDMS, default 150 ms of worker
// time a program; console 260p cold: ~630 ms, warm 252p: 33 ms) gets the bounded wait with LSWTCS_GLWAITCOLDMS (default 50; 0 =
// stall as before): the last picture stays and the game and its sound go on instead of everything stopping 0.3-24 s.
std::atomic<uint32_t> g_build_avg_us{0};   // moving average (1/8) of the last builds' times
void note_build_ns(uint64_t dt) {
    const uint32_t us = uint32_t(std::min<uint64_t>(dt / 1000, 60000000ull));
    const uint32_t old = g_build_avg_us.load(std::memory_order_relaxed);
    g_build_avg_us.store(old ? old - old / 8 + us / 8 : us, std::memory_order_relaxed);
}
uint64_t g_cold_budget_uses = 0;
uint32_t prog_wait_budget_ms() {
    static const uint32_t ms = [] { const char* e = getenv("LSWTCS_GLWAITMS"); return e ? uint32_t(atoi(e)) : 0u; }();
    if (ms) return ms;
    static const uint32_t cold_ms = [] { const char* e = getenv("LSWTCS_GLWAITCOLDMS"); return e ? uint32_t(atoi(e)) : 50u; }();
    static const uint32_t cold_at_us = [] { const char* e = getenv("LSWTCS_GLCOLDMS"); return (e ? uint32_t(atoi(e)) : 150u) * 1000u; }();
    if (!cold_ms || g_build_avg_us.load(std::memory_order_relaxed) < cold_at_us) return 0;
    if (++g_cold_budget_uses % 60 == 1) {
        printf("[GLCOLD] builds average %u ms (cold caches): waiting at most %u ms, then the frame is held; %llu times so far\n",
               g_build_avg_us.load(std::memory_order_relaxed) / 1000, cold_ms, (unsigned long long)g_cold_budget_uses);
        fflush(stdout);
    }
    return cold_ms;
}
uint64_t g_prog_wait_gaveup = 0;   // render thread: replays that stopped waiting at the budget
bool wait_frame_programs() {
    auto pending = [] {
        for (uint64_t k : g_frame_wait) {
            auto it = g_prog_entries.find(k);
            if (it != g_prog_entries.end() && it->second.state == kProgQueued) return true;
        }
        return false;
    };
    static const int boost = [] { const char* e = getenv("LSWTCS_GLWAITBOOST"); return e ? int(strtol(e, nullptr, 0)) : 0x2A; }();
    static bool left_raised = false;   // build 257: a replay that gave up left worker 0 raised and the frame flag on
    std::unique_lock<std::mutex> lk(g_prog_mtx);
    if (!pending()) {
        if (left_raised) {
            left_raised = false;
            if (g_worker0_handle != INVALID_HANDLE) svcSetThreadPriority(g_worker0_handle, 0x2D);
            g_prog_frame_wait.store(false, std::memory_order_relaxed);
        }
        g_frame_wait.clear();
        return true;
    }
    const uint32_t budget_ms = prog_wait_budget_ms();   // once per replay: the end below must see the same value
    if (!budget_ms) host_audio_hold(true);   // the game's audio waits with the picture (audio_switch.cpp)
    g_prog_frame_wait.store(true, std::memory_order_relaxed);
    g_prog_cv1.notify_all();
    const bool boosted = left_raised || (boost > 0 && g_worker0_handle != INVALID_HANDLE &&
                         R_SUCCEEDED(svcSetThreadPriority(g_worker0_handle, boost)));
    const uint64_t wait_t0 = gp_now();
    const uint32_t compiled0 = g_prog_compiled;
    const size_t waited_for = g_frame_wait.size();
    uint32_t here_n = 0;
    uint64_t here_ns = 0, here_max = 0;
    while (pending()) {
        if (budget_ms) {   // build 257: wait for the workers only, up to the budget
            const uint64_t spent = (gp_now() - wait_t0) / 1000000;
            if (spent >= budget_ms) break;
            g_prog_done_cv.wait_for(lk, std::chrono::milliseconds(budget_ms - spent));
            continue;
        }
        if (!g_prog_queue.empty()) {
            auto job = std::move(g_prog_queue.front());
            g_prog_queue.pop_front();
            auto it = g_prog_entries.find(job.first);
            if (it != g_prog_entries.end() && it->second.state != kProgQueued) continue;   // duplicate
            lk.unlock();
            const uint64_t t0 = gp_now();
            const GLuint prog = program_build(job.first, job.second);
            const uint64_t dt = gp_now() - t0;
            lk.lock();
            ProgEntry& e = g_prog_entries[job.first];
            e.state = prog ? kProgReady : kProgFailed;
            e.prog = prog;
            ++g_prog_compiled;
            g_prog_compile_ns += dt;
            note_build_ns(dt);
            ++here_n;
            here_ns += dt;
            here_max = std::max(here_max, dt);
        } else {
            g_prog_done_cv.wait(lk);   // the rest is being built by workers
        }
    }
    const bool settled = !pending();
    if (!settled && ++g_prog_wait_gaveup % 30 == 1) {
        printf("[GLWAIT] replay %llu: gave up after %u ms (LSWTCS_GLWAITMS), the frame is held; %llu times so far\n",
               (unsigned long long)g_replays, budget_ms, (unsigned long long)g_prog_wait_gaveup);
        fflush(stdout);
    }
    if (settled || !budget_ms) {   // build 257: a held frame keeps worker 0 raised and the workers on the frame's programs
        if (boosted) svcSetThreadPriority(g_worker0_handle, 0x2D);
        g_prog_frame_wait.store(false, std::memory_order_relaxed);
        left_raised = false;
    } else {
        left_raised = true;   // the frame flag (and maybe worker 0's priority) stay until a replay finds them settled
    }
    if (!budget_ms) host_audio_hold(false);
    const uint64_t wait_ms = (gp_now() - wait_t0) / 1000000;
    if (wait_ms >= 100) {   // log73: who built what while the picture waited
        printf("[GLWAIT] replay %llu waited %llu ms for %zu programs: %u built here (%llu ms, longest %llu ms), %u by the workers meanwhile, "
               "%zu still queued, worker 0 %s\n",
               (unsigned long long)g_replays, (unsigned long long)wait_ms, waited_for, here_n,
               (unsigned long long)(here_ns / 1000000), (unsigned long long)(here_max / 1000000), g_prog_compiled - compiled0 - here_n,
               g_prog_queue.size(), boosted ? "raised" : "not raised");
        fflush(stdout);
    }
    g_frame_wait.clear();
    return settled;
}

// Boot: binary-cache detection, then queue every program saved by earlier sessions and start workers.
void program_cache_init() {
    GLint formats = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
    const char* e = getenv("LSWTCS_GLCACHE");
    // Opt-in (LSWTCS_GLCACHE=1). Off by default: shader work is made cheaper, not cached (user rule), and
    // with the rebuilt Mesa reporting a binary format the workers' glGetProgramBinary path went live on
    // 2026-10-08: programs built on workers took ~2 s each (vs ~0.2 s) and the title rendered as garbage.
    g_binary_cache_on = formats > 0 && e && e[0] == '1';
    const std::string drv = std::string((const char*)glGetString(GL_RENDERER)) + "|" + (const char*)glGetString(GL_VERSION);
    g_driver_hash = XXH3_64bits(drv.data(), drv.size());
    if (g_binary_cache_on) mkdir("glcache", 0777);
    if (prog_list_on()) mkdir(LSW_PROGLIST_DIR, 0777);
    lsw_pack_set_progs_path(g_proglist_dir + "/progs.pack");   // build 270 (sd_pack.cpp, LSWTCS_SDPACK)
    // The saved programs (about 950 files, 48 MB) were read here, on the render thread, before the first frame; the guest sat 94-99 %
    // idle meanwhile (run 66). Now a reader thread queues them while the game boots (log67, LSWTCS_GLPROGBG, default on). A program
    // the game asks for before the reader gets to it is built on request as before; the reader then skips its key.
    if (prog_list_on() && env_on("LSWTCS_GLPROGORDER", true)) g_prog_prev_order = program_order_read();
    bopool_read();
    if (prog_list_on() && prog_level_on()) {
        g_level_prev = program_levels_read();
        size_t n = 0;
        for (const auto& kv : g_level_prev) n += kv.second.size();
        printf("[GLPROG] programs by level: %zu levels, %zu entries from earlier sessions\n", g_level_prev.size(), n);
    }
    auto read_list = [] {
        const uint64_t t0 = gp_now();
        lsw_pack_open_all();   // build 271: the packs' headers read here, off the render and compile threads
        uint32_t queued = 0, ordered = 0;
        std::unordered_set<uint64_t> done;   // keys already read (through the order, then the pack)
        uint32_t from_pack = 0, from_files = 0;
        uint64_t file_ns = 0, pack_ns = 0, cpu_ns = 0;   // build 271: where the reader's time goes
        auto queue_sources = [&](ProgSources&& s) {
            const uint64_t c0 = gp_now();
            s.vs = lsw_glsl_fold_fetch(s.vs);   // saved before fetch folding: what the game will now ask for
            s.ps = lsw_glsl_fold_fetch(s.ps);
            const uint64_t ckey = program_cache_key(s);   // driver changed -> different key: still compiled
            cpu_ns += gp_now() - c0;
            {
                std::lock_guard<std::mutex> lk(g_prog_mtx);
                if (g_prog_entries.count(ckey)) return true;
                g_prog_entries[ckey] = ProgEntry{};
                g_prog_queue.emplace_back(ckey, std::move(s));
                ++queued;
                g_prog_boot_queued = queued;
            }
            g_prog_cv.notify_one();
            return true;
        };
        std::vector<uint8_t> rec;
        auto queue_file = [&](const char* n) {
            char path[64];
            snprintf(path, sizeof path, "%s/%s", LSW_PROGLIST_DIR, n);
            ProgSources s;
            const uint64_t r0 = gp_now();
            if (!program_file_bytes(path, rec)) { file_ns += gp_now() - r0; return false; }   // missing (or unreadable now)
            const bool ok = program_list_parse(rec.data(), rec.size(), s);
            file_ns += gp_now() - r0;
            if (!ok) { remove(path); return false; }   // damaged
            ++from_files;
            // Build 271 (LSWTCS_SDPACK_MIGRATE=1): into the pack under the file's key, so the next boot reads it from there.
            lsw_pack_prog_migrate(strtoull(std::string(n, 16).c_str(), nullptr, 16), rec.data(), rec.size());
            return queue_sources(std::move(s));
        };
        // Build 270: a program from glprogs2/progs.pack (sd_pack.cpp).
        auto queue_packed = [&](uint64_t k) {
            ProgSources s;
            const uint64_t r0 = gp_now();
            const bool ok = lsw_pack_prog_get(k, rec) && program_list_parse(rec.data(), rec.size(), s);
            pack_ns += gp_now() - r0;
            if (!ok) return false;
            ++from_pack;
            return queue_sources(std::move(s));
        };
        const bool files_first = lsw_pack_files_first();   // build 272: LSWTCS_SDPACK_BOOTAB's odd launches
        // Build 275: LSWTCS_GLPREBUILD=N, only the first N saved programs of the last session's order are built at boot (0 = all,
        // as before). Console 273p built all 3,190 (54 s of worker time, ~475 MB) and 2,603 of them were never drawn: the eviction
        // deleted them unused. A level's own list still comes in at its start (prog_queue_level_first reads what is not queued from
        // the pack), and a program the game asks for is built on request as before.
        // Default 600 since build 278 (console 277p against 273p: heap free at the end 436 against 279 MB, 0 programs refused for low
        // memory against 1,331, compile hitches 6 against 12). LSWTCS_GLPREBUILD=0 builds them all again.
        static const uint32_t cap = [] { const char* e = getenv("LSWTCS_GLPREBUILD"); return e ? uint32_t(atoi(e)) : 600u; }();
        const auto capped = [&] { return cap && queued >= cap; };
        for (uint64_t k : g_prog_prev_order) {   // a file is named by the key it was asked for with
            if (capped()) break;
            if (done.count(k)) continue;
            if (files_first) {
                char n[32];
                snprintf(n, sizeof n, "%016llX.glsl3", (unsigned long long)k);
                const uint32_t before = queued;
                if (queue_file(n) || (lsw_pack_prog_has(k) && queue_packed(k))) done.insert(k);
                ordered += queued - before;
                continue;
            }
            if (lsw_pack_prog_has(k)) {
                done.insert(k);
                const uint32_t before = queued;
                queue_packed(k);
                ordered += queued - before;
                continue;
            }
            char n[32];
            snprintf(n, sizeof n, "%016llX.glsl3", (unsigned long long)k);
            const uint32_t before = queued;
            if (queue_file(n)) done.insert(k);   // build 271: no stat first (one walk of the flat folder less per key)
            ordered += queued - before;
        }
        auto pack_rest = [&] {
            if (capped()) return;
            for (uint64_t k : lsw_pack_prog_keys()) {
                if (capped()) break;
                if (done.insert(k).second) queue_packed(k);
            }
        };
        if (!files_first) pack_rest();
        if (DIR* d = capped() ? nullptr : opendir(LSW_PROGLIST_DIR)) {
            while (dirent* de = readdir(d)) {
                const char* n = de->d_name;
                if (strlen(n) != 22 || strcmp(n + 16, ".glsl3") != 0) continue;
                const uint64_t k = strtoull(std::string(n, 16).c_str(), nullptr, 16);
                if (done.count(k)) continue;
                if (capped()) break;
                if (queue_file(n)) done.insert(k);
            }
            closedir(d);
        }
        if (files_first) pack_rest();   // build 272: the old files first, the pack for what no file holds
        printf("[GLPROG] %u saved programs queued for background compile in %llu ms, %u of them first in the last session's order (%zu keys), %u from the pack"
               " | %u from files | reading files %llu ms, the pack %llu ms, folding and keys %llu ms\n",
               queued, (unsigned long long)((gp_now() - t0) / 1000000), ordered, g_prog_prev_order.size(), from_pack, from_files,
               (unsigned long long)(file_ns / 1000000), (unsigned long long)(pack_ns / 1000000), (unsigned long long)(cpu_ns / 1000000));
        if (cap) printf("[GLPROG] boot prebuild capped at %u programs (LSWTCS_GLPREBUILD): %s\n", cap,
                        capped() ? "the rest come with their level or on request" : "fewer saved than the cap");
        fflush(stdout);
        {
            std::lock_guard<std::mutex> lk(g_prog_mtx);
            g_prog_reader_done.store(true, std::memory_order_release);
        }
        g_prog_cv.notify_all();
    };
    for (int i = 0; i < g_num_workers; ++i) std::thread(compile_worker_main, i).detach();
    // log114 (LSWTCS_GLXLATEASYNC=1): SPIRV-Cross for new shaders on core 2, at compile worker 0's priority, so neither takes
    // the core from the other. log115 put it one below (0x2E): in the emulator the translations then waited behind the
    // compiles and the cold route's long frames grew from 52-58 s to 75-90 s. Not on core 3: threads there can go unrun for
    // seconds (log102), and the frame waits for these.
    if (lsw_xlate_async_on())
        std::thread([] {
            lsw_prof_register("xlate", -1);
            pin_to_core(2, "translation worker");
            const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2D);
            printf("[NX] translation worker priority 0x2D (rc 0x%X)\n", rc);
            lsw_xlate_async_worker();
        }).detach();
    const bool list = g_num_workers > 0 && prog_list_on();
    if (list && env_on("LSWTCS_GLPROGBG", true)) {
        std::thread([read_list] {
            // log71: core 2 beside worker 0, below the audio threads there. On core 0 at 0x3B (log67-70) it competed with the guest
            // threads for 8-15 s of the boot, the logos and menus included.
            // log78 ran it at 0x2C, above worker 0: run 80 read the 1255 files in 17 s (run 79: 131 s), but the boot's logo frames
            // came 270-550 ms apart for those 17 s (run 79: smooth): Mesa's GL thread, which presents, is at 0x2C on this core too.
            // log79: back to 0x2D, and worker 0 takes only the programs the game asks for until the reader is done (below).
            lsw_sdio_name_thread("prog_reader");   // build 272: its card calls under a name in [SDIO]
            pin_to_core(2, "saved-program reader");
            svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2D);
            read_list();
        }).detach();
    } else if (list) {
        read_list();
    } else {
        g_prog_reader_done.store(true, std::memory_order_release);   // no reader: worker 0 takes everything
    }
    g_prog_cv.notify_all();
    printf("[GLPROG] %d compile workers; saved programs read %s; binary cache %s (%d formats)\n", g_num_workers,
           !list ? "never" : env_on("LSWTCS_GLPROGBG", true) ? "in the background" : "now", g_binary_cache_on ? "ON" : "off", formats);
    fflush(stdout);
}

// DIAG (LSWTCS_GLDBG): 1 = depth/stencil/blend/cull/scissor off and all colour writes on; 2 = also
// every pixel shader replaced by solid magenta. Splits "geometry never reaches the screen" from
// "state or pixel shader rejects it".
int gl_dbg() {
    static int v = -1;
    if (v < 0) { const char* e = getenv("LSWTCS_GLDBG"); v = e ? atoi(e) : 0; }
    return v;
}

struct ProgKey {
    const void *vs, *ps, *gs;
    bool operator==(const ProgKey& o) const { return vs == o.vs && ps == o.ps && gs == o.gs; }
};
struct ProgKeyHash {
    size_t operator()(const ProgKey& k) const {
        return std::hash<const void*>()(k.vs) ^ (std::hash<const void*>()(k.ps) * 31) ^ (std::hash<const void*>()(k.gs) * 131);
    }
};
// Render thread: settled programs; level = g_level_seq_cur when last noted for the level lists (log78).
struct SettledProg { GLuint prog = 0; uint32_t level = 0; uint64_t ckey = 0; uint64_t used = 0; };   // used: g_replays at the last lookup (build 238, evict_programs)
std::unordered_map<ProgKey, SettledProg, ProgKeyHash> g_programs;
std::unordered_map<ProgKey, uint64_t, ProgKeyHash> g_prog_ckeys;   // render thread: content key per shader set

// Program for a draw, or 0 if it is not ready (still compiling: the draw is skipped this frame) or
// failed to build.
GLuint program(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs) {
    // DIAG modes 3-5 (state unchanged, alpha forced to 1): 3 = texture unit 0 in screen space,
    // 4 = interpolator 0 rgb, 5 = interpolator 0 alpha as grey. Only draws that have a pixel shader.
    if (gl_dbg() >= 3 && ps) {
        static LswGlShader dbg[3] = {};
        static const char* const kSrc[3] = {
            "#version 430\nlayout(location = 0) out vec4 o;\nlayout(binding = 0) uniform sampler2DArray t;\n"
            "void main() { o = vec4(texture(t, vec3(gl_FragCoord.xy / 256.0, 0.0)).rgb, 1.0); }\n",
            "#version 430\nlayout(location = 0) out vec4 o;\nlayout(location = 0) in vec4 i0;\n"
            "void main() { o = vec4(i0.rgb, 1.0); }\n",
            "#version 430\nlayout(location = 0) out vec4 o;\nlayout(location = 0) in vec4 i0;\n"
            "void main() { o = vec4(vec3(i0.a), 1.0); }\n"};
        const int m = std::min(gl_dbg(), 5) - 3;
        if (dbg[m].glsl.empty()) { dbg[m].stage = kLswGlPixel; dbg[m].key = 0xDB0 + m; dbg[m].glsl = kSrc[m]; }
        ps = &dbg[m];
    }
    if (gl_dbg() == 2) {   // magenta pixel shader instead of the game's
        static LswGlShader magenta = [] {
            LswGlShader s{};
            s.stage = kLswGlPixel;
            s.key = 0xDB9;
            s.glsl = "#version 430\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(1.0, 0.0, 1.0, 1.0); }\n";
            return s;
        }();
        ps = &magenta;
    }
    const ProgKey key{vs, ps, gs};
    auto it = g_programs.find(key);
    if (it != g_programs.end()) {
        if (it->second.level != g_level_seq_cur) { it->second.level = g_level_seq_cur; note_level_use(it->second.ckey); }
        it->second.used = g_replays;
        return it->second.prog;
    }
    // Content key (hashing ~100 KB of GLSL once per shader set, not per draw).
    uint64_t ckey;
    auto ck = g_prog_ckeys.find(key);
    if (ck != g_prog_ckeys.end()) {
        ckey = ck->second;
    } else {
        ProgSources s{vs->glsl, ps ? ps->glsl : std::string(), gs ? gs->glsl : std::string()};
        ckey = program_cache_key(s);
        g_prog_ckeys.emplace(key, ckey);
        note_program_use(ckey);
        note_level_use(ckey);
        if (g_num_workers == 0) {   // synchronous: build right here (old behaviour)
            const uint64_t t0 = gp_now();
            const GLuint prog = program_build(ckey, s);
            std::lock_guard<std::mutex> lk(g_prog_mtx);
            ++g_prog_compiled;
            g_prog_compile_ns += gp_now() - t0;
            g_programs.emplace(key, SettledProg{prog, g_level_seq_cur, ckey, g_replays});
            return prog;
        }
        // Off this thread: in run 10 the file work of a rewritten list was about 20 % of the render thread's samples in freezes. A full queue only means
        // the program is listed next session instead.
        if (prog_list_on())
            lsw_bg_submit_other(s.vs.size() + s.ps.size() + s.gs.size(), [ckey, copy = std::make_shared<ProgSources>(s)] { program_list_save(ckey, *copy); });
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        ProgEntry& e = g_prog_entries[ckey];
        if (e.state == kProgQueued && !e.requested) {
            // Wanted now: queue it at the front (a boot-queued copy further back becomes a duplicate).
            e.requested = true;
            g_prog_queue.emplace_front(ckey, std::move(s));
            g_prog_cv.notify_one();
        }
    }
    std::lock_guard<std::mutex> lk(g_prog_mtx);
    ProgEntry& e = g_prog_entries[ckey];
    if (e.state == kProgQueued) {
        if (!e.requested) {   // boot-queued but not yet asked for: move it to the front
            e.requested = true;
            for (auto q = g_prog_queue.begin(); q != g_prog_queue.end(); ++q)
                if (q->first == ckey) {
                    auto job = std::move(*q);
                    g_prog_queue.erase(q);
                    g_prog_queue.emplace_front(std::move(job));
                    break;
                }
            g_prog_cv.notify_one();
        }
        ++g_prog_pending_draws;
        g_frame_wait.push_back(ckey);
        return 0;
    }
    g_programs.emplace(key, SettledProg{e.prog, g_level_seq_cur, ckey, g_replays});   // ready or failed: settled
    note_level_use(ckey);
    return e.prog;
}
// State F: early depth and stencil tests for pixel shaders that run late only because of the alpha test the translator emits in each
// of them (its discard and sample mask: 176 of 499 programs, two discards each and no other). Used only for draws whose alpha test is
// set to always pass and whose alpha to coverage is off, where that code never discards. Testing first then changes nothing in the
// picture and skips shading pixels that fail the depth test.
bool g_early_z = false, g_early_force = false;   // force: GPUBENCH only, every draw with the alpha-test code (an upper bound, never shown)
// A/B state z (log55): the bench's forced early depth test, shown, as a visual test. Run 54: nearly every world draw has the alpha test
// (GREATER or GEQUAL, never ALWAYS) and writes depth, so nouveau tests depth after the pixel shader for all of them; forcing the early
// test was -17 % of GPU time in both modes (handheld -7.2 ms of 46.5). It is not exact: a pixel the alpha test discards still writes
// depth, so something drawn later behind a cut-out (leaves, grates, fading objects) can go missing. The tester looks; the author decides.
bool g_early_force_ab = false;
// [EARLYZ] alpha test references of those draws (system constant alpha_test_reference): 0, up to 0.25, 0.5, 0.75, above.
uint64_t g_alpha_ref_hist[5];
uint64_t g_early_eligible = 0, g_early_used = 0, g_early_forced = 0;
uint64_t g_alpha_hist[8][2], g_alpha_depth[8];   // depth: by RB_DEPTHCONTROL bits 0-2 (stencil, z test, z write)   // draws whose program has the alpha-test code, by alpha function (7 = always) and alpha to coverage
std::unordered_set<GLuint> g_early_progs;   // the early-test programs, for the [GLGPU] program lines
const LswGlShader* early_ps(const LswGlShader* ps) {
    static std::unordered_map<const LswGlShader*, std::unique_ptr<LswGlShader>> variants;
    auto it = variants.find(ps);
    if (it != variants.end()) return it->second.get();
    std::unique_ptr<LswGlShader> v;
    size_t discards = 0;
    for (size_t at = ps->glsl.find("discard;"); at != std::string::npos; at = ps->glsl.find("discard;", at + 1)) ++discards;
    const size_t at = ps->glsl.find("\nlayout(");
    if (discards == 2 && at != std::string::npos && ps->glsl.find("gl_FragDepth") == std::string::npos &&
        ps->glsl.find("alpha_test_reference") != std::string::npos) {
        v = std::make_unique<LswGlShader>(*ps);
        v->gl = 0;
        v->key = ps->key ^ 0xEA51E7E57ull;
        v->glsl.insert(at + 1, "layout(early_fragment_tests) in;\n");
    }
    return (variants[ps] = std::move(v)).get();
}
// log56 bench "trivial pixel shaders": every draw's pixel shader replaced by one that writes the same outputs a constant and keeps a
// discard if the original had one (so depth is still tested late where it was). Against the plain frame it gives the shaders' own cost
// (arithmetic and texture fetches); against "pixels off" what is left is filling: rasterising, depth and colour writes. Run 55, handheld:
// pixels were 63 % of the GPU frame, and only this split says whether better translated shaders or less filling is the way.
bool g_bench_trivial = false;
// log57 bench, splitting the shaders' cost further. Run 56, handheld: trivial pixel shaders took off 26.3 ms, as much as no pixels at all
// (26.3 ms), so filling costs next to nothing and the time is inside the shaders. "textures unbound": every unit gets no texture, so each
// fetch still runs but reads no memory (the arithmetic stays); "anisotropic filtering off": the game's samplers at one sample.
bool g_bench_texnone = false, g_bench_noaniso = false;
uint64_t g_bench_trivial_used = 0;
const LswGlShader* trivial_ps(const LswGlShader* ps) {
    static std::unordered_map<const LswGlShader*, std::unique_ptr<LswGlShader>> variants;
    auto it = variants.find(ps);
    if (it != variants.end()) return it->second.get();
    std::unique_ptr<LswGlShader> v;
    if (ps->glsl.find("gl_FragDepth") == std::string::npos) {
        std::string src = "#version 430\n", body;
        for (int i = 0; i < 4; ++i) {
            const std::string name = "xe_out_fragment_data_" + std::to_string(i);
            if (ps->glsl.find(name) == std::string::npos) continue;
            src += "layout(location = " + std::to_string(i) + ") out vec4 " + name + ";\n";
            body += "    " + name + " = vec4(0.5);\n";
        }
        const bool kill = ps->glsl.find("discard;") != std::string::npos;
        src += "void main() {\n" + std::string(kill ? "    if (gl_FragCoord.x < -1.0) discard;\n" : "") + body + "}\n";
        v = std::make_unique<LswGlShader>(*ps);
        v->gl = 0;
        v->key = ps->key ^ 0x7121A15ull;
        v->glsl = src;
    }
    return (variants[ps] = std::move(v)).get();
}
GLuint program_trivial(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs, GLuint prog) {
    const LswGlShader* t = trivial_ps(ps);
    if (!t) return prog;
    const size_t waits = g_frame_wait.size();
    const uint32_t pending = g_prog_pending_draws;
    const GLuint p = program(vs, t, gs);
    if (!p) { g_frame_wait.resize(waits); g_prog_pending_draws = pending; return prog; }   // still compiling: draw as before
    return p;
}
// A/B state e (log57): the pixel shader's epilogue specialised for the draw. Every translated pixel shader decides per pixel, from the
// system constants, things that are fixed for the whole draw: the alpha test function (flags bits 11-13), alpha to coverage, and the
// piecewise gamma conversion of colour outputs 0 and 1 (flags bits 14 and 15). Run 56, handheld: the time is inside the shaders, and the
// world's costliest shader is one texture fetch and a few operations ahead of that epilogue. Here those reads become constants, so the
// compiler drops the branches not taken; the arithmetic of the branch taken is unchanged, so the picture is the same. One variant per
// shader and combination, compiled in the background; until it is ready the draw uses the shader as before.
bool g_epi_ab = false, g_bench_epi = false;
uint64_t g_epi_used = 0, g_epi_drawn = 0;
// A/B state g (log58), with e: also the shaders that write depth (run 57: the second costliest full-screen pass, 283E052419BCC461, writes
// depth and kept its epilogue), and each component of the output exponent bias that is exactly 1 (a multiply per output, every shader).
bool g_epi_ext = false;
// A/B state d (log60), with e: each texture fetch's exponent scale and LOD bias (lsw_fetch_derived[K].w and .z, lsw_glsl_fold.h) become
// constants when they are exactly 1 and 0 for the draw, as they nearly always are: four multiplies and a bias per fetch. Run 59: the
// one-texture world variants are the ones shaded layer upon layer, and those multiplies are a fair part of what is left in them.
// d bits: K for .w == 1, 32 + K for .z == 0, only for slots the shader reads.
bool g_epi_derived = false;
uint64_t epi_derived_bits(const LswGlShader* ps, const float* derived) {
    static std::unordered_map<const LswGlShader*, uint64_t> present;
    auto it = present.find(ps);
    if (it == present.end()) {
        uint64_t m = 0;
        for (int k = 0; k < 32; ++k) {
            const std::string slot = "lsw_fetch_derived[" + std::to_string(k) + "].";
            if (ps->glsl.find(slot + "w") != std::string::npos) m |= 1ull << k;
            if (ps->glsl.find(slot + "z") != std::string::npos) m |= 1ull << (32 + k);
        }
        it = present.emplace(ps, m).first;
    }
    uint64_t bits = 0;
    for (int k = 0; k < 32; ++k) {
        if (((it->second >> k) & 1) && derived[k * 4 + 3] == 1.0f) bits |= 1ull << k;
        if (((it->second >> (32 + k)) & 1) && derived[k * 4 + 2] == 0.0f) bits |= 1ull << (32 + k);
    }
    return bits;
}
struct EpiKey {
    const LswGlShader* ps; uint32_t combo; uint64_t d;
    bool operator==(const EpiKey& o) const { return ps == o.ps && combo == o.combo && d == o.d; }
};
struct EpiKeyHash {
    size_t operator()(const EpiKey& k) const {
        return size_t(uint64_t(reinterpret_cast<uintptr_t>(k.ps)) * 0x9E3779B97F4A7C15ull ^ uint64_t(k.combo) * 0xC2B2AE3D27D4EB4Full ^ k.d * 0x165667B19E3779F9ull);
    }
};
uint64_t mix64(uint64_t x) { x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 27; x *= 0x94D049BB133111EBull; return x ^ (x >> 31); }
// A/B state a (console gameplay 6, the grey band between sky and ground): with e, a draw whose colour target 0 is k_2_10_10_10_FLOAT
// (7e3, RB_COLOR_INFO format 3) gets its output clamped as the 360 stores it: RGB to 0...31.875 (7e3 has no sign, its largest value is
// 31.875) and alpha to 0...1 rounded to 2 bits. Our host target is RGBA16F, which keeps negative, larger and in-between values. The level's
// HDR scene is such a target (exponent bias +2: x4 before the store), and the composite (pixel shader 1B9B267C) blends the sharp scene
// with a blurred copy by that alpha.
bool g_clamp7e3_ab = false;
uint64_t g_clamp7e3_draws = 0;
const LswGlShader* epilogue_ps(const LswGlShader* ps, uint32_t flags, uint32_t a2m, uint32_t bias_one = 0, uint64_t dbits = 0, uint32_t rt7e3 = 0) {
    static const char* const kFunc = "bitfieldExtract(xe_uniform_system_constants.flags, int(11u), int(3u))";
    static const char* const kA2m = "if (xe_uniform_system_constants.alpha_to_mask != 0u)";
    static const char* const kMask = "gl_SampleMask[0] = -1;";
    static const char* const kGamma[2] = {"if ((xe_uniform_system_constants.flags & 16384u) != 0u)", "if ((xe_uniform_system_constants.flags & 32768u) != 0u)"};
    const uint32_t combo = ((flags >> 11) & 7) | (a2m ? 8u : 0u) | (((flags >> 14) & 3) << 4) | ((bias_one & 15) << 6) | ((rt7e3 & 1) << 10);
    static std::unordered_map<EpiKey, std::unique_ptr<LswGlShader>, EpiKeyHash> variants;
    const EpiKey key{ps, combo, dbits};
    auto it = variants.find(key);
    if (it != variants.end()) return it->second.get();
    std::unique_ptr<LswGlShader> v;
    std::string g = ps->glsl;
    auto replace_all = [&g](const std::string& from, const std::string& to) {
        size_t n = 0;
        for (size_t at = g.find(from); at != std::string::npos; at = g.find(from, at + to.size())) { g.replace(at, from.size(), to); ++n; }
        return n;
    };
    size_t changed = replace_all(kFunc, std::to_string((flags >> 11) & 7) + "u");
    changed += replace_all(kA2m, a2m ? "if (true)" : "if (false)");
    if (!a2m) changed += replace_all(kMask, "");   // writing every sample changes nothing
    for (int i = 0; i < 2; ++i) changed += replace_all(kGamma[i], (flags >> (14 + i)) & 1 ? "if (true)" : "if (false)");
    for (int i = 0; i < 4; ++i)   // state g: a bias of exactly 1 multiplies by 1
        if ((bias_one >> i) & 1) changed += replace_all(std::string("xe_uniform_system_constants.color_exp_bias.") + "xyzw"[i], "1.0");
    for (int k = 0; k < 32; ++k) {   // state d
        const std::string slot = "lsw_fetch_derived[" + std::to_string(k) + "].";
        if ((dbits >> k) & 1) changed += replace_all(slot + "w", "1.0");
        if ((dbits >> (32 + k)) & 1) changed += replace_all(slot + "z", "0.0");
    }
    if (rt7e3 & 1)   // state a
        changed += replace_all("xe_out_fragment_data_0 = xe_var_fragment_data_0;",
                               "xe_out_fragment_data_0 = vec4(clamp(xe_var_fragment_data_0.xyz, vec3(0.0), vec3(31.875)), "
                               "round(clamp(xe_var_fragment_data_0.w, 0.0, 1.0) * 3.0) / 3.0);");
    if (changed) {
        v = std::make_unique<LswGlShader>(*ps);
        v->gl = 0;
        v->key = ps->key ^ mix64((0xE91ull << 8 | combo) ^ mix64(dbits + 0x5D));
        v->glsl = std::move(g);
    }
    return (variants[key] = std::move(v)).get();
}
GLuint program_epilogue(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs, GLuint prog, uint32_t flags, uint32_t a2m,
                        uint32_t bias_one, uint64_t dbits, uint32_t rt7e3 = 0) {
    const LswGlShader* e = epilogue_ps(ps, flags, a2m, bias_one, dbits, rt7e3);
    if (!e) return prog;
    const size_t waits = g_frame_wait.size();
    const uint32_t pending = g_prog_pending_draws;
    const GLuint p = program(vs, e, gs);
    if (!p) { g_frame_wait.resize(waits); g_prog_pending_draws = pending; return prog; }   // still compiling: draw as before
    return p;
}
// A/B state p (log59): a depth pre-pass for alpha-tested draws whose pixel shader reads two or more textures. Run 58, handheld: the
// specialised world shader (one texture) still took 2.7 ms over 36 draws, as only many layers explain: nouveau runs the depth test after
// the shader when the shader can discard, so every hidden pixel is shaded in full. Pass 1 draws with colour writes off and a shader whose
// colour outputs are zero, so the compiler keeps only what the alpha test needs; it writes depth where the alpha test passes. Pass 2 runs
// the full shader with the depth test before it, EQUAL and no depth write, and with the alpha test folded to always (pass 1 decided it):
// only the visible pixels are shaded in full. Only for draws that test and write depth with LEQUAL, no stencil and no alpha to coverage;
// LEQUAL then passes exactly where EQUAL passes after pass 1. The vertex shaders' position path is `precise`, so both passes place
// every pixel at the same depth.
bool g_prepass_ab = false, g_bench_prepass = false;
uint64_t g_prepass_eligible = 0, g_prepass_used = 0;
const LswGlShader* prepass_ps(const LswGlShader* epi) {
    static std::unordered_map<const LswGlShader*, std::unique_ptr<LswGlShader>> variants;
    auto it = variants.find(epi);
    if (it != variants.end()) return it->second.get();
    std::unique_ptr<LswGlShader> v;
    std::string g = epi->glsl;
    size_t changed = 0;
    for (int i = 0; i < 4; ++i) {
        const std::string from = "xe_out_fragment_data_" + std::to_string(i) + " = xe_var_fragment_data_" + std::to_string(i) + ";";
        const size_t at = g.find(from);
        if (at == std::string::npos) continue;
        g.replace(at, from.size(), "xe_out_fragment_data_" + std::to_string(i) + " = vec4(0.0);");
        ++changed;
    }
    if (changed) {
        v = std::make_unique<LswGlShader>(*epi);
        v->gl = 0;
        v->key = epi->key ^ 0x9E1A55ull;
        v->glsl = std::move(g);
    }
    return (variants[epi] = std::move(v)).get();
}
const LswGlShader* mainpass_ps(const LswGlShader* epi_always) {
    static std::unordered_map<const LswGlShader*, std::unique_ptr<LswGlShader>> variants;
    auto it = variants.find(epi_always);
    if (it != variants.end()) return it->second.get();
    std::unique_ptr<LswGlShader> v;
    const size_t at = epi_always->glsl.find("\nlayout(");
    if (at != std::string::npos) {
        v = std::make_unique<LswGlShader>(*epi_always);
        v->gl = 0;
        v->key = epi_always->key ^ 0x3A1B9A55ull;
        v->glsl.insert(at + 1, "layout(early_fragment_tests) in;\n");
    }
    return (variants[epi_always] = std::move(v)).get();
}
// A/B state q (log63): quad lists drawn as indexed triangles instead of through the quad geometry shader (lsw_gpu_geometry_shader
// type 3). That shader drops a quad with a NaN position and otherwise emits the strip 0,1,3,2: triangles 0,1,3 and 3,1,2, each with
// its last vertex as the provoking vertex. Here the same two triangles come from indices: a fixed pattern for non-indexed draws, and
// the draw's own raw elements reordered for indices in the arena (the vertex shader swaps them, so they are copied as they are).
// Indices in shared memory keep the shader: guest memory at replay time may differ from what the GPU reads. Only the NaN case can
// differ, so q has a pixel check (LSWTCS_EXACTCHECK). Run 62's bench: with pixels, vertices, buffers, textures and state off, quad
// draws still took 2.75 ms for 213, three times a plain draw's cost.
bool g_quad_tris = false;
uint64_t g_quad_draws = 0, g_quad_as_tris = 0, g_quad_kept_shm = 0, g_quad_kept_compiling = 0;
// Build 277, A/B letter c (was ZCULL, now LSWTCS_ZCULL=1): the draws of the pixel shaders in LSWTCS_GLSKIPPS (the key's top 32 bits,
// hex, comma-separated; default 4AC0A42C, the additive effect of 128-384 blended triangles over the screen, 4.2-4.6 ms of GPU at full
// scale in gameplay 15) are not issued, capture frames included: the effect's price in the frame. A visual change, for a price.
bool g_skipps_ab = false;
uint64_t g_skipps_skipped = 0;
static bool skipps_match(uint64_t key) {
    static const std::vector<uint32_t> list = [] {
        std::vector<uint32_t> v; const char* e = getenv("LSWTCS_GLSKIPPS");
        if (!e) e = "4AC0A42C";
        for (const char* c = e; *c;) { v.push_back(uint32_t(strtoul(c, nullptr, 16))); while (*c && *c != ',') ++c; if (*c == ',') ++c; }
        return v; }();
    for (uint32_t h : list) if (uint32_t(key >> 32) == h) return true;
    return false;
}
uint64_t g_noout_skipped = 0;   // build 213: draws with no colour, depth or stencil write, not issued ([NOOUT], LSWTCS_GLSKIPNOOUT)
GLuint g_quad_pattern = 0, g_quad_exp = 0;
uint32_t g_quad_pattern_quads = 0;
std::vector<uint32_t> g_quad_exp_off;   // per record of the frame: byte offset of its reordered indices in g_quad_exp, or UINT32_MAX
// Builds the frame's reordered indices and makes the pattern long enough. Leaves the arena bound as the index buffer.
void quad_expand_frame(const LswGpuFrame& f) {
    g_quad_exp_off.assign(f.draws.size(), UINT32_MAX);
    if (!g_quad_tris) return;
    static std::vector<uint8_t> bytes;
    static const uint8_t order[6] = {0, 1, 3, 3, 1, 2};
    bytes.clear();
    uint32_t pattern_quads = 0;
    for (size_t i = 0; i < f.draws.size(); ++i) {
        const LswGpuDrawRec& r = f.draws[i];
        if (r.kind != 0 || r.gs_type != 3 || r.topology != 10) continue;
        const uint32_t n = r.ib_count ? r.ib_count : r.vertex_count, quads = n / 4;
        if (!quads) continue;
        if (!r.ib_count) { pattern_quads = std::max(pattern_quads, quads); continue; }
        const uint32_t esz = r.ib_32bit ? 4u : 2u;
        if (r.ib_shm || uint64_t(r.ib_off) + uint64_t(n) * esz > f.arena.size()) continue;
        const size_t at = (bytes.size() + 3) & ~size_t(3);
        bytes.resize(at + size_t(quads) * 6 * esz);
        const uint8_t* src = f.arena.data() + r.ib_off;
        uint8_t* dst = bytes.data() + at;
        for (uint32_t q = 0; q < quads; ++q)
            for (int k = 0; k < 6; ++k) memcpy(dst + (size_t(q) * 6 + k) * esz, src + (size_t(q) * 4 + order[k]) * esz, esz);
        g_quad_exp_off[i] = uint32_t(at);
    }
    bool bound = false;
    if (pattern_quads > g_quad_pattern_quads) {
        uint32_t cap = 4096;
        while (cap < pattern_quads) cap *= 2;
        std::vector<uint32_t> idx(size_t(cap) * 6);
        for (uint32_t q = 0; q < cap; ++q)
            for (int k = 0; k < 6; ++k) idx[size_t(q) * 6 + k] = q * 4 + order[k];
        if (!g_quad_pattern) glGenBuffers(1, &g_quad_pattern);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quad_pattern);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(idx.size() * 4), idx.data(), GL_STATIC_DRAW);
        g_quad_pattern_quads = cap;
        bound = true;
    }
    if (!bytes.empty()) {
        if (!g_quad_exp) glGenBuffers(1, &g_quad_exp);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quad_exp);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(bytes.size()), bytes.data(), GL_STREAM_DRAW);
        bound = true;
    }
    if (bound) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_arena);
}
GLuint program_ready(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs) {   // 0 while it compiles
    const size_t waits = g_frame_wait.size();
    const uint32_t pending = g_prog_pending_draws;
    const GLuint p = program(vs, ps, gs);
    if (!p) { g_frame_wait.resize(waits); g_prog_pending_draws = pending; }
    return p;
}
GLuint program_early(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs, GLuint prog) {
    const LswGlShader* e = early_ps(ps);
    if (!e) return prog;
    ++g_early_eligible;
    const size_t waits = g_frame_wait.size();
    const uint32_t pending = g_prog_pending_draws;
    const GLuint p = program(vs, e, gs);
    if (!p) { g_frame_wait.resize(waits); g_prog_pending_draws = pending; return prog; }   // still compiling: draw as before, and do not hold the frame for it
    ++g_early_used;
    g_early_progs.insert(p);
    return p;
}

// ---- DIAG: render-thread profile ----------------------------------------------------------------
// Leaf stages of a replay (ns, render thread only). [GLSTALL] prints the split of one stalled replay,
// [GLPROF] the average per replay every 60 replays. Draw calls include Mesa's validation, so a new
// program's backend compile (nouveau compiles at first draw) lands in RP_DRAW.
// Stages are exclusive since 2026-10-11 s8: a stage nested in another (texsrc inside units inside loop) is counted
// once, in the innermost stage. Before that, nested stages counted twice, so the old "other" was a lower bound.
// take = gpu_frame_take, plan = plan_dead_work + plan_untile, units = collect_units outside its texture stages,
// loop = the draw loop's own work (record walk, untiling copies, residency uploads that are not shm copies),
// tail = after the loop (present source, last-good copy, [GLDRAW] diagnostics, frame log), fence = arena_fence.
// decwait (log101) = the texture pre-pass waiting, after its last upload, for decode helpers that joined the batch to leave it.
enum { RP_UPLOAD, RP_SHM, RP_FWAIT, RP_PROGRAM, RP_TEXSRC, RP_TEXKEY, RP_DECODE, RP_TEXUP, RP_SAMPLER, RP_RT, RP_BIND, RP_STATE,
       RP_DRAW, RP_RESOLVE, RP_TAKE, RP_PLAN, RP_UNITS, RP_LOOP, RP_TAIL, RP_FENCE,
       RP_PRESENT, RP_SWAP, RP_EVICT, RP_GPUWAIT, RP_PIPE, RP_DECWAIT, RP_COUNT };
const char* const kRpName[RP_COUNT] = {"upload", "shm", "fwait", "program", "texsrc", "texkey", "decode", "texup", "sampler", "rt",
                                       "bind", "state", "draw", "resolve", "take", "plan", "units", "loop", "tail", "fence",
                                       "present", "swap", "evict", "gpuwait", "pipewait", "decwait"};
uint64_t g_rp[RP_COUNT];
uint64_t g_rp_scoped;   // time inside open stages, inclusive (render thread; racy only with LSWTCS_GLPIPE)

// DIAG (LSWTCS_GLGPUPROF=N): every Nth replay, a GPU timestamp after every draw and resolve (and after the
// present blit); the GPU time between two timestamps is charged to the later item. Printed as [GLGPU]:
// totals by kind and the programs that cost the most GPU time. Approximate (the GPU overlaps
// neighbouring draws) and texture-source blits count toward the next draw. Ends with a glFinish, so
// only the sampled frame is slowed. For the Switch, where the GPU took 60-80 ms per hub frame.
extern uint64_t g_replays;   // defined with the texture cache below
// GK_TEXSRC: blits made for a draw's texture sources (texture_source: sized views, stitched composites), timed on their
// own since 2026-10-11 s7 (before, they were charged to the next draw: 15 rect draws "cost" 3.9 ms with pixels off).
// GK_OTHER: GPU time just before such a blit (state setup, nothing drawn).
enum { GK_START, GK_PLAIN, GK_POINTS, GK_RECTS, GK_QUADS, GK_RESOLVE, GK_PRESENT, GK_TEXSRC, GK_OTHER, GK_N };
struct GpuStamp { uint8_t kind; GLuint prog; uint64_t ps_key; int32_t pixels; uint32_t pass; };
bool g_gpuprof_frame = false;
// [GLPASS], in profiled frames: GPU cost per render pass, a pass being the draws to one set of targets up to a resolve or a change of targets. It lists where the GPU's time
// goes for work on Mesa, and is the map a Deko render pass plan would follow (resolves, targets and their order). Only frames with stamps, so it costs nothing else.
struct GpuPass { uint32_t pitch, msaa, c0, c0f, c1, c1f, nrt, d, df, draws[4], resolves, dest_w, dest_h, dest_fmt; uint64_t verts; bool open;
                 float vpw, vph; };   // vpw/vph (build 249): the largest viewport of the pass's draws, clear quads left out
std::vector<GpuPass> g_passes;
void pass_note_draw(const LswGpuDrawRec& r, uint32_t nrt) {
    if (!g_gpuprof_frame) return;
    const uint32_t pitch = r.surf_info & 0x3FFF, msaa = (r.surf_info >> 16) & 3, c0 = nrt ? r.color_info & 0xFFF : 0, c0f = nrt ? (r.color_info >> 16) & 0xF : 0,
                   c1 = nrt > 1 ? r.color_info_mrt[1] & 0xFFF : 0, c1f = nrt > 1 ? (r.color_info_mrt[1] >> 16) & 0xF : 0, d = r.depth_info & 0xFFF, df = (r.depth_info >> 16) & 1;
    bool same = !g_passes.empty();
    if (same) {
        const GpuPass& p = g_passes.back();
        same = p.open && p.pitch == pitch && p.msaa == msaa && p.c0 == c0 && p.c0f == c0f && p.c1 == c1 && p.c1f == c1f && p.nrt == nrt && p.d == d && p.df == df;
    }
    if (!same) { GpuPass p{}; p.pitch = pitch; p.msaa = msaa; p.c0 = c0; p.c0f = c0f; p.c1 = c1; p.c1f = c1f; p.nrt = nrt; p.d = d; p.df = df; p.open = true; g_passes.push_back(p); }
    ++g_passes.back().draws[r.gs_type & 3];
    if (r.viewport[2] < 4096.0f && r.viewport[3] < 4096.0f) {
        GpuPass& q = g_passes.back(); q.vpw = std::max(q.vpw, r.viewport[2]); q.vph = std::max(q.vph, r.viewport[3]);
    }
    g_passes.back().verts += r.ib_count ? r.ib_count : r.vertex_count;
}
void pass_note_resolve(const LswGpuDrawRec& r) {
    if (!g_gpuprof_frame) return;
    if (g_passes.empty()) { GpuPass p{}; g_passes.push_back(p); }
    GpuPass& p = g_passes.back();
    ++p.resolves; p.dest_w = r.rs_dest_pitch; p.dest_h = r.rs_dest_height; p.dest_fmt = r.rs_dest_fmt; p.open = false;
}
// [GLINV] (LSWTCS_GLINV=1): what the game asks of a renderer, over every 16th replay: targets, formats, primitives, textures and how EDRAM is used. Printed every 1600 replays,
// as running totals. For scoping a Deko backend without another run (CPU_ROADMAP.md): each line answers something that backend has to implement or can leave out.
struct GlInventory {
    std::map<uint64_t, uint64_t> rts, topo, tex, res;
    std::unordered_set<uint64_t> progs, vs, ps, gs, blends, depths;
    uint64_t draws = 0, frames = 0, stencil = 0, pswz = 0, polyofs = 0, ib32 = 0, nonidx = 0, vstex = 0, mrt = 0, uncleared = 0, reentry = 0, alias = 0, col_dep_same = 0, dead = 0;
    uint64_t arena_max = 0, ranges_max = 0, recs_max = 0;
    uint32_t units_max = 0, tex_w_max = 0, tex_h_max = 0;
    // This frame only.
    std::unordered_map<uint32_t, uint32_t> base_fmt;    // EDRAM base -> pitch and format last seen on it
    std::unordered_set<uint32_t> cleared, seen;
    uint32_t last_rt = ~0u;
} g_inv;
bool g_inv_frame = false;
void inv_frame_begin(const LswGpuFrame& f) {
    static const bool on = env_on("LSWTCS_GLINV", false);
    g_inv_frame = on && (g_replays & 15) == 0;
    if (!g_inv_frame) return;
    ++g_inv.frames;
    g_inv.arena_max = std::max<uint64_t>(g_inv.arena_max, f.arena.size());
    uint64_t rb = 0;
    for (const LswGpuRange& rg : f.ranges) rb += rg.size;
    g_inv.ranges_max = std::max(g_inv.ranges_max, rb);
    g_inv.recs_max = std::max<uint64_t>(g_inv.recs_max, f.draws.size());
    g_inv.base_fmt.clear(); g_inv.cleared.clear(); g_inv.seen.clear(); g_inv.last_rt = ~0u;
}
void inv_note_rt(bool depth, uint32_t base, uint32_t pitch, uint32_t msaa, uint32_t fmt) {
    ++g_inv.rts[(uint64_t(depth) << 63) | (uint64_t(base) << 40) | (uint64_t(pitch) << 24) | (uint64_t(msaa) << 20) | fmt];
    const uint32_t id = base | (uint32_t(depth) << 31), val = (pitch << 8) | fmt;
    auto it = g_inv.base_fmt.find(id);
    if (it != g_inv.base_fmt.end() && it->second != val) ++g_inv.alias;
    g_inv.base_fmt[id] = val;
}
void inv_note_draw(const LswGpuDrawRec& r, uint32_t nrt, size_t units) {
    if (!g_inv_frame) return;
    GlInventory& v = g_inv;
    ++v.draws;
    const uint32_t pitch = r.surf_info & 0x3FFF, msaa = (r.surf_info >> 16) & 3;
    for (uint32_t i = 0; i < nrt; ++i) { const uint32_t ci = i ? r.color_info_mrt[i] : r.color_info; inv_note_rt(false, ci & 0xFFF, pitch, msaa, (ci >> 16) & 0xF); }
    inv_note_rt(true, r.depth_info & 0xFFF, pitch, msaa, (r.depth_info >> 16) & 1);
    if (nrt && (r.color_info & 0xFFF) == (r.depth_info & 0xFFF)) ++v.col_dep_same;
    if (nrt > 1) ++v.mrt;
    const uint32_t rt = (r.color_info & 0xFFF) | ((r.depth_info & 0xFFF) << 12);
    if (rt != v.last_rt) {   // the targets changed: new this frame without a clear means the old contents load; seen before means a return to them
        if (v.seen.count(rt)) ++v.reentry;
        else if (!v.cleared.count(r.color_info & 0xFFF) && !v.cleared.count((r.depth_info & 0xFFF) | 0x80000000u)) ++v.uncleared;
        v.seen.insert(rt);
        v.last_rt = rt;
    }
    ++v.topo[(uint64_t(r.topology) << 8) | (r.gs_type & 3)];
    v.progs.insert(r.vs_key ^ (r.ps_key * 31)); v.vs.insert(r.vs_key); if (r.ps_key) v.ps.insert(r.ps_key); if (r.gs_dxbc) v.gs.insert(uint64_t(uintptr_t(r.gs_dxbc)));
    v.blends.insert(r.blendcontrol); v.depths.insert(r.depthcontrol);
    if (r.depthcontrol & 1) ++v.stencil;
    if (r.ps_writes_depth) ++v.pswz;
    if (r.poly_scale != 0 || r.poly_offset != 0) ++v.polyofs;
    if (r.ib_count && r.ib_32bit) ++v.ib32;
    if (!r.ib_count) ++v.nonidx;
    if (r.vs_tex_count) ++v.vstex;
    v.units_max = std::max<uint32_t>(v.units_max, uint32_t(units));
}
void inv_note_texture(uint32_t fmt, uint32_t dim, uint32_t w, uint32_t h, uint32_t source) {   // source: 0 memory, 1 a resolve, 2 not bound as asked
    if (!g_inv_frame) return;
    ++g_inv.tex[(uint64_t(dim) << 16) | (uint64_t(fmt) << 8) | source];
    g_inv.tex_w_max = std::max(g_inv.tex_w_max, w); g_inv.tex_h_max = std::max(g_inv.tex_h_max, h);
}
void inv_note_resolve(const LswGpuDrawRec& r, bool copied) {
    if (!g_inv_frame) return;
    const bool depth = r.rs_src == 4;
    const uint32_t fmt = depth ? (r.depth_info >> 16) & 1 : (r.color_info >> 16) & 0xF;
    ++g_inv.res[(uint64_t(depth) << 40) | (uint64_t(fmt) << 32) | (uint64_t(r.rs_dest_fmt) << 16) | (uint64_t((r.surf_info >> 16) & 3) << 8) | (uint64_t(r.rs_clear_color != 0) << 1) | uint64_t(r.rs_clear_depth != 0)];
    if (!copied) ++g_inv.dead;
    if (r.rs_clear_color) g_inv.cleared.insert(r.color_info & 0xFFF);
    if (r.rs_clear_depth) g_inv.cleared.insert((r.depth_info & 0xFFF) | 0x80000000u);
    g_inv.last_rt = ~0u;
}
void inv_report() {
    if (!g_inv_frame || (g_replays % 1600) != 0 || !g_inv.draws) return;
    const GlInventory& v = g_inv;
    auto top = [](const std::map<uint64_t, uint64_t>& m, size_t n) {
        std::vector<std::pair<uint64_t, uint64_t>> s(m.begin(), m.end());
        std::sort(s.begin(), s.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        if (s.size() > n) s.resize(n);
        return s;
    };
    printf("[GLINV] replay %llu: %llu frames, %llu draws | programs %zu, VS %zu, PS %zu, GS %zu | blend states %zu, depth states %zu | stencil %llu, PS writes depth %llu, polygon offset %llu, MRT %llu, "
           "VS textures %llu, 32-bit indices %llu, no indices %llu | units per draw up to %u, texture up to %ux%u\n", (unsigned long long)g_replays, (unsigned long long)v.frames, (unsigned long long)v.draws,
           v.progs.size(), v.vs.size(), v.ps.size(), v.gs.size(), v.blends.size(), v.depths.size(), (unsigned long long)v.stencil, (unsigned long long)v.pswz, (unsigned long long)v.polyofs, (unsigned long long)v.mrt,
           (unsigned long long)v.vstex, (unsigned long long)v.ib32, (unsigned long long)v.nonidx, v.units_max, v.tex_w_max, v.tex_h_max);
    u64 used = 0, total = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    printf("[GLINV] EDRAM use: target changes with old contents loaded %llu, returns to a target %llu, same base with another format or pitch %llu, colour and depth at one base %llu | dead resolves %llu | largest frame: "
           "%llu records, arena %llu KB, uploads %llu KB | memory %llu of %llu MB\n", (unsigned long long)v.uncleared, (unsigned long long)v.reentry, (unsigned long long)v.alias, (unsigned long long)v.col_dep_same,
           (unsigned long long)v.dead, (unsigned long long)v.recs_max, (unsigned long long)(v.arena_max >> 10), (unsigned long long)(v.ranges_max >> 10), (unsigned long long)(used >> 20), (unsigned long long)(total >> 20));
    char b[1400]; int k = snprintf(b, sizeof b, "[GLINV] targets (d/c base pitch msaa fmt: draws):");
    for (const auto& e : top(v.rts, 24)) k += snprintf(b + k, sizeof b - k, " %c%u,%u,%u,%u:%llu", (e.first >> 63) ? 'd' : 'c', unsigned((e.first >> 40) & 0xFFF), unsigned((e.first >> 24) & 0xFFFF), unsigned((e.first >> 20) & 15), unsigned(e.first & 0xFFFFF), (unsigned long long)e.second);
    puts(b);
    k = snprintf(b, sizeof b, "[GLINV] topology,gs:");
    for (const auto& e : top(v.topo, 16)) k += snprintf(b + k, sizeof b - k, " %u,%u:%llu", unsigned(e.first >> 8), unsigned(e.first & 255), (unsigned long long)e.second);
    puts(b);
    k = snprintf(b, sizeof b, "[GLINV] textures (dim,fmt,resolved:binds):");
    for (const auto& e : top(v.tex, 30)) k += snprintf(b + k, sizeof b - k, " %u,%u,%u:%llu", unsigned(e.first >> 16), unsigned((e.first >> 8) & 255), unsigned(e.first & 255), (unsigned long long)e.second);
    puts(b);
    k = snprintf(b, sizeof b, "[GLINV] resolves (depth,src fmt,dest fmt,msaa,clears:n):");
    for (const auto& e : top(v.res, 24)) k += snprintf(b + k, sizeof b - k, " %u,%u,%u,%u,%u:%llu", unsigned(e.first >> 40), unsigned((e.first >> 32) & 255), unsigned((e.first >> 16) & 0xFFFF), unsigned((e.first >> 8) & 255), unsigned(e.first & 255), (unsigned long long)e.second);
    puts(b);
    fflush(stdout);
}
// Timestamp queries on switch-mesa return the GPU timer in ticks that run at 384/625 of real time (the Tegra X1 GPU
// timer; yuzu/Eden convert with the same 384/625 ratio), not nanoseconds. Console 2026-10-11: the paused game swapped
// every 16.67 ms (vsync) and the raw stamps read 10.2 ms apart; in a level 34-35 ms frames read 21.0 ms. All [GLGPU]
// numbers before this fix are 1.63x too small.
inline GLuint64 gpu_ticks_to_ns(GLuint64 t) { return t / 384 * 625 + t % 384 * 625 / 384; }
// DIAG (LSWTCS_GLGPUSPLIT=1, with LSWTCS_GLGPUPROF): profiled replays cycle normal / "PIXELS OFF" (every draw with a
// 1x1 scissor: almost no pixels shaded) / "PIXELS+VERTS OFF" (also at most 6 vertices per draw). Normal minus pixels-off
// = pixel cost; pixels-off minus pixels+verts-off = vertex cost; the rest = fixed per-draw cost (state, driver).
// Hardware 2026-10-09: pixels-off cost ~7 us per plain draw for every program. Those replays' pictures (and resolves,
// which the scissor also clips) are wrong for one frame. [GLGPU] also reports the vertices (or indices) submitted.
// Until 2026-10-11 s7 PIXELS OFF bumped g_gl_epoch after every draw, so the next draw re-bound every UBO, texture,
// sampler and state block: the "fixed cost" it measured included that. Now only the state block is re-applied when it
// changes (apply_state always enables the scissor test; the 1x1 scissor is set again after it).
// LSWTCS_GLGPUSPLIT=2: six variants, each on top of the previous one: normal / PIXELS OFF / +VERTS OFF / +UBO FROZEN
// (no UBO rebinds after the first in a state epoch) / +TEX FROZEN (no texture, swizzle or sampler rebinds) / +STATE
// FROZEN (no state block changes). Differences = GPU cost of each kind of per-draw change. Pictures wrong for one frame.
bool g_gpuprof_nopix = false, g_gpuprof_novtx = false;
// LSWTCS_GPUBENCH (gpu_bench): one heavy frame drawn again with one change at a time, GPU-timed. kind = omission level as GLGPUSPLIT.
int g_bench_kind = -1;
bool g_bench_prewarm = false;
const char* g_bench_label = nullptr;
bool g_bench_noresolve = false, g_bench_nocopy = false;
// log54 bench: resolve copies off by destination size, 1 = full size (1024 pixels wide or more), 2 = reduced (narrower). Run 53's bench:
// all resolve copies were 3.2 ms of a 20.8 ms docked frame; this says which group a cheaper resolve path should go after first.
int g_bench_nocopy_size = 0;
// log55 bench: full-size resolve copies over half their width and height. Run 54, handheld: those copies were 3.1 ms for about three a
// frame, several times what their bytes need; if a quarter of the area still costs most of it, the cost is the wait around each copy.
bool g_bench_copy_quarter = false;
// log56 bench: the resolve copies that could hand their texture over instead of copying. A colour resolve that clears its source right
// after, from the origin into the origin, leaves the source's contents dead: the destination could take the render target's texture and
// the target a fresh one, cleared as it would be anyway. Run 55's capture: three of the five full-size copies and most small ones.
bool g_bench_nocopy_cleared = false;
// Build 218 bench: "dead clears off" (state 2's plan_dead_clears for that replay) and "clear rectangles off" (every clear rectangle
// that writes only depth and stencil left out; the picture of that replay is wrong): what clears cost in one frame. Gameplay 13's
// [GLPASS] put ~0.03 ms on each dead clear and 0.3-1.45 ms on others, but a stamp holds everything since the previous one.
bool g_bench_deadclear = false, g_bench_noclear = false;
bool bench_skips_copy(const LswGpuDrawRec& r) {
    if (g_bench_nocopy) return true;
    if (g_bench_nocopy_cleared)
        return r.rs_src < 4 && r.rs_clear_color && r.rs_rect[0] == 0 && r.rs_rect[1] == 0 && r.rs_dest_x == 0 && r.rs_dest_y == 0;
    if (!g_bench_nocopy_size) return false;
    return (r.rs_dest_pitch >= 1024) == (g_bench_nocopy_size == 1);
}
bool g_gpuprof_noubo = false, g_gpuprof_notex = false, g_gpuprof_nostate = false;
bool g_blit_stamp = false;   // blit() stamps itself as GK_TEXSRC (set around texture_source)
uint64_t g_gpuprof_verts = 0;
std::vector<GLuint> g_gpq_pool;
std::vector<GpuStamp> g_gpq_labels;
// LSWTCS_GLGPUPIX=1: also a sample counter around each draw of a profiled frame, for pixels per program. Run 10's one sample of the heaviest level had 61 of 94 ms
// in one simple smoke shader; time per pixel says whether fill is the limit, and comparing shaders whether the shader or the blending is. It counts what passed the
// depth test. The counter around each draw may stretch the timings of that frame a little.
std::vector<GLuint> g_gpx_pool;
size_t g_gpx_used = 0;
bool gpu_pixels_on() { static const bool on = env_on("LSWTCS_GLGPUPIX", false); return on; }
void gpu_pixels_begin() {
    if (!g_gpuprof_frame || !gpu_pixels_on()) return;
    if (g_gpx_used >= g_gpx_pool.size()) {
        const size_t add = std::max<size_t>(256, g_gpx_pool.size());
        g_gpx_pool.resize(g_gpx_pool.size() + add);
        glGenQueries(GLsizei(add), g_gpx_pool.data() + g_gpx_pool.size() - add);
    }
    glBeginQuery(GL_SAMPLES_PASSED, g_gpx_pool[g_gpx_used]);
}
int32_t gpu_pixels_end() {
    if (!g_gpuprof_frame || !gpu_pixels_on()) return -1;
    glEndQuery(GL_SAMPLES_PASSED);
    return int32_t(g_gpx_used++);
}
// log63 bench: only the frame's first and last stamps. Each stamp is a report that flushes the pipeline up to stream output
// (nvc0_hw_query, 0x00005002: no flush-disable bit), so per-draw stamps may cost GPU time of their own.
bool g_bench_nostamps = false;
void gpu_stamp(uint8_t kind, GLuint prog = 0, uint64_t ps_key = 0, int32_t pixels = -1) {
    if (!g_gpuprof_frame) return;
    if (g_bench_nostamps && kind != GK_START && kind != GK_PRESENT) return;
    const size_t i = g_gpq_labels.size();
    if (i >= g_gpq_pool.size()) {
        const size_t add = std::max<size_t>(256, g_gpq_pool.size());
        g_gpq_pool.resize(g_gpq_pool.size() + add);
        glGenQueries(GLsizei(add), g_gpq_pool.data() + g_gpq_pool.size() - add);
    }
    glQueryCounter(g_gpq_pool[i], GL_TIMESTAMP);
    g_gpq_labels.push_back({kind, prog, ps_key, pixels, g_passes.empty() ? 0u : uint32_t(g_passes.size() - 1)});
}
void gpu_prof_finish() {
    if (!g_gpuprof_frame) return;
    gpu_stamp(GK_PRESENT);
    g_gpuprof_frame = false;
    glFinish();
    const size_t n = g_gpq_labels.size();
    std::vector<GLuint64> t(n);
    for (size_t i = 0; i < n; ++i) { glGetQueryObjectui64v(g_gpq_pool[i], GL_QUERY_RESULT, &t[i]); t[i] = gpu_ticks_to_ns(t[i]); }
    uint64_t by_kind[GK_N] = {}, cnt[GK_N] = {};
    struct ProgCost { uint64_t ns = 0; uint32_t draws = 0; uint64_t ps_key = 0; uint64_t pixels = 0; };
    std::unordered_map<GLuint, ProgCost> by_prog;
    uint64_t pixels_total = 0;
    struct PassCost { uint64_t draw_ns = 0, res_ns = 0, pixels = 0; };
    std::vector<PassCost> pass_cost(g_passes.size() + 1);
    uint64_t pass_draws = 0;
    for (size_t i = 1; i < n; ++i) {
        const uint64_t d = t[i] > t[i - 1] ? t[i] - t[i - 1] : 0;
        const GpuStamp& s = g_gpq_labels[i];
        by_kind[s.kind] += d;
        ++cnt[s.kind];
        GLuint64 px = 0;
        if (s.pixels >= 0) { glGetQueryObjectui64v(g_gpx_pool[size_t(s.pixels)], GL_QUERY_RESULT, &px); pixels_total += px; }
        if (s.prog) { ProgCost& c = by_prog[s.prog]; c.ns += d; ++c.draws; c.ps_key = s.ps_key; c.pixels += px; ++pass_draws; }
        if (s.pass < pass_cost.size()) { if (s.kind == GK_RESOLVE) pass_cost[s.pass].res_ns += d; else if (s.prog) pass_cost[s.pass].draw_ns += d; pass_cost[s.pass].pixels += px; }
    }
    {   // The heavy frames first: a light frame's passes say little and fill the log.
        static int heavy_prints = 0, light_prints = 0;
        const bool heavy = pass_draws >= 1000;
        if (heavy ? heavy_prints++ < 40 : light_prints++ < 8) {
            for (size_t i = 0; i < g_passes.size(); ++i) {
                const GpuPass& p = g_passes[i];
                printf("[GLPASS] replay %llu pass %zu: pitch %u msaa %u c0 %u/%u c1 %u/%u nrt %u d %u/%u | draws %u/%u/%u/%u verts %llu | draw %.2f ms %.2f Mpx | resolves %u %.2f ms to %ux%u fmt %u | vp %.0fx%.0f\n",
                       (unsigned long long)g_replays, i, p.pitch, p.msaa, p.c0, p.c0f, p.c1, p.c1f, p.nrt, p.d, p.df, p.draws[0], p.draws[1], p.draws[2], p.draws[3], (unsigned long long)p.verts,
                       pass_cost[i].draw_ns / 1e6, pass_cost[i].pixels / 1e6, p.resolves, pass_cost[i].res_ns / 1e6, p.dest_w, p.dest_h, p.dest_fmt,
                       (double)p.vpw, (double)p.vph);
            }
        }
        g_passes.clear();
    }
    g_gpx_used = 0;
    const uint64_t total = n > 1 && t[n - 1] > t[0] ? t[n - 1] - t[0] : 0;
    char bench_variant[64];
    if (g_bench_label) snprintf(bench_variant, sizeof bench_variant, " BENCH %s", g_bench_label);
    const char* variant = g_bench_label ? bench_variant : g_gpuprof_nostate ? " PIXELS+VERTS+UBO+TEX+STATE OFF" : g_gpuprof_notex ? " PIXELS+VERTS+UBO+TEX OFF"
                        : g_gpuprof_noubo ? " PIXELS+VERTS+UBO OFF" : g_gpuprof_novtx ? " PIXELS+VERTS OFF" : g_gpuprof_nopix ? " PIXELS OFF" : "";
    printf("[GLGPU] replay %llu%s: GPU %.2f ms, %llu verts | plain %.2f (%llu) points %.2f (%llu) rects %.2f (%llu) quads %.2f (%llu) "
           "resolves %.2f (%llu) texsrc blits %.2f (%llu, pre %.2f) present %.2f | %.1f Mpx\n", (unsigned long long)g_replays, variant,
           total / 1e6, (unsigned long long)g_gpuprof_verts,
           by_kind[GK_PLAIN] / 1e6, (unsigned long long)cnt[GK_PLAIN], by_kind[GK_POINTS] / 1e6, (unsigned long long)cnt[GK_POINTS],
           by_kind[GK_RECTS] / 1e6, (unsigned long long)cnt[GK_RECTS], by_kind[GK_QUADS] / 1e6, (unsigned long long)cnt[GK_QUADS],
           by_kind[GK_RESOLVE] / 1e6, (unsigned long long)cnt[GK_RESOLVE], by_kind[GK_TEXSRC] / 1e6, (unsigned long long)cnt[GK_TEXSRC],
           by_kind[GK_OTHER] / 1e6, by_kind[GK_PRESENT] / 1e6, pixels_total / 1e6);
    std::vector<std::pair<GLuint, ProgCost>> top(by_prog.begin(), by_prog.end());
    std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.second.ns > b.second.ns; });
    for (size_t i = 0; i < top.size() && i < 10; ++i) {
        uint64_t ckey = 0;   // names the program's GLSL in sdmc:/lswtcs/glprogs2
        for (const auto& kv : g_programs) if (kv.second.prog == top[i].first) { auto ck = g_prog_ckeys.find(kv.first); if (ck != g_prog_ckeys.end()) ckey = ck->second; break; }
        printf("[GLGPU]   program %u (PS %016llX, file %016llX%s): %.2f ms over %u draws, %.2f Mpx\n", top[i].first, (unsigned long long)top[i].second.ps_key,
               (unsigned long long)ckey, g_early_progs.count(top[i].first) ? ", early tests" : "",
               top[i].second.ns / 1e6, top[i].second.draws, top[i].second.pixels / 1e6);
    }
    fflush(stdout);
    g_gpq_labels.clear();
}

// DIAG (LSWTCS_GLGPUSPAN=1): GPU timestamps in EVERY replay (no glFinish): before the replay, where the draws begin
// (after the arena upload), after the present blit and after the swap. Read back one frame later, right after the
// render thread's wait on the previous frame's fence, so the results are already there. Printed as [GLSPAN] every
// 60 frames: where the GPU's time per frame goes, including the idle gap between one frame's swap and the next
// frame's first command. Not with LSWTCS_GLPIPE (the fence wait runs on the glthread worker there).
// Console 2026-10-11 (Negotiations start, 921 MHz): swap-to-swap = draws..present = the whole 34 ms frame, idle gap 0:
// the GPU is busy all frame. Paused (27-30 draws), draws..present also fills the 16.7 ms frame (probably the present blit
// waiting on the GPU for a free window buffer, i.e. vsync), so paused frames show no idle gap either. (A first version also compared
// GL_TIMESTAMP read on the CPU: it always read "0 ms behind", a different clock base; removed.)
enum { SPAN_START, SPAN_DRAWS, SPAN_PRESENT, SPAN_SWAP, SPAN_N };
bool gpuspan_on() { static const bool on = env_on("LSWTCS_GLGPUSPAN", false); return on; }
GLuint g_span_q[4][SPAN_N];
uint64_t g_span_frame = 0;      // replays stamped so far
void span_stamp(int which) {
    if (!gpuspan_on()) return;
    if (!g_span_q[0][0]) glGenQueries(4 * SPAN_N, &g_span_q[0][0]);
    glQueryCounter(g_span_q[g_span_frame & 3][which], GL_TIMESTAMP);
}
void span_begin() { span_stamp(SPAN_START); }
void span_end() {   // after the swap
    if (!gpuspan_on()) return;
    span_stamp(SPAN_SWAP);
    ++g_span_frame;
}
// After the wait on the previous frame's fence (set after its swap): read the previous frame's stamps.
void span_collect() {
    if (!gpuspan_on() || g_span_frame < 1) return;
    const uint64_t fr = g_span_frame - 1;   // the current replay is g_span_frame (started, not swapped yet)
    GLuint64 t[SPAN_N];
    for (int k = 0; k < SPAN_N; ++k) {
        GLint avail = 0;
        glGetQueryObjectiv(g_span_q[fr & 3][k], GL_QUERY_RESULT_AVAILABLE, &avail);
        if (!avail) return;
        glGetQueryObjectui64v(g_span_q[fr & 3][k], GL_QUERY_RESULT, &t[k]);
        t[k] = gpu_ticks_to_ns(t[k]);
    }
    static GLuint64 prev_swap = 0;
    static std::vector<double> v[5];   // period, pre-draw, draws, swap, idle gap
    auto ms = [](GLuint64 a, GLuint64 b) { return b > a ? (b - a) / 1e6 : 0.0; };
    if (prev_swap) {
        v[0].push_back(ms(prev_swap, t[SPAN_SWAP]));
        v[4].push_back(ms(prev_swap, t[SPAN_START]));
    }
    v[1].push_back(ms(t[SPAN_START], t[SPAN_DRAWS]));
    v[2].push_back(ms(t[SPAN_DRAWS], t[SPAN_PRESENT]));
    v[3].push_back(ms(t[SPAN_PRESENT], t[SPAN_SWAP]));
    prev_swap = t[SPAN_SWAP];
    if (v[1].size() < 60) return;
    auto pct = [](std::vector<double>& x, double p) {
        if (x.empty()) return 0.0;
        std::sort(x.begin(), x.end());
        return x[size_t(p * (x.size() - 1))];
    };
    double p50[5], p90[5];
    for (int k = 0; k < 5; ++k) { p50[k] = pct(v[k], .5); p90[k] = pct(v[k], .9); }
    printf("[GLSPAN] %zu frames, GPU ms p50/p90: swap-to-swap %.1f/%.1f = pre-draw %.2f/%.2f + draws..present %.1f/%.1f + "
           "swap %.2f/%.2f + idle gap %.1f/%.1f\n",
           v[1].size(), p50[0], p90[0], p50[1], p90[1], p50[2], p90[2], p50[3], p90[3], p50[4], p90[4]);
    fflush(stdout);
    for (auto& x : v) x.clear();
}

// LSWTCS_GLFLUSHN=N (default 0 = off): glFlush after every Nth draw of a replay, so the driver hands the GPU work
// during the replay instead of when its push buffer fills or at the frame's fence / swap.
void maybe_flush_draws() {
    static const int every = [] { const char* e = getenv("LSWTCS_GLFLUSHN"); return e ? atoi(e) : 0; }();
    static int n = 0;
    if (every > 0 && ++n >= every) { n = 0; glFlush(); }
}
// Closes a stage opened at t0 when g_rp_scoped was in0: adds its time minus the nested stages' time.
inline void rp_close(int k, uint64_t t0, uint64_t in0) {
    const uint64_t d = gp_now() - t0, inner = g_rp_scoped - in0;
    g_rp[k] += d > inner ? d - inner : 0;
    g_rp_scoped = in0 + d;
}
struct RpScope {
    int k; uint64_t t0, in0;
    explicit RpScope(int stage) : k(stage), t0(gp_now()), in0(g_rp_scoped) {}
    ~RpScope() { rp_close(k, t0, in0); }
};

// Bumped by everything outside the draw path that changes GL state or deletes objects (blits, clears,
// texture / render-target / framebuffer creation and deletion, arena reallocation, each new replay):
// the draw loop's redundant-state cache (GlStateCache) starts over when it changes. Deleted names can be
// reused by GL, so deletion must bump it too.
uint64_t g_gl_epoch = 1;

// ---- textures / samplers ----------------------------------------------------------------------
struct GlTex { GLuint tex = 0; GLenum target = 0; uint32_t bytes = 0; uint64_t last_used = 0; };
std::unordered_map<uint64_t, GlTex> g_textures;
uint32_t g_tex_created = 0, g_tex_evicted = 0;
uint64_t g_tex_bytes = 0;   // GPU memory held by g_textures
uint64_t g_replays = 0;

bool gl_format(uint32_t dxgi, GLenum& internal, GLenum& format, GLenum& type, bool& compressed) {
    compressed = false;
    switch (dxgi) {
        case 28: internal = GL_RGBA8; format = GL_RGBA; type = GL_UNSIGNED_BYTE; return true;
        case 49: internal = GL_RG8; format = GL_RG; type = GL_UNSIGNED_BYTE; return true;
        case 61: internal = GL_R8; format = GL_RED; type = GL_UNSIGNED_BYTE; return true;
        case 71: internal = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT; compressed = true; return true;
        case 74: internal = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT; compressed = true; return true;
        case 77: internal = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT; compressed = true; return true;
        case 83: internal = GL_COMPRESSED_RG_RGTC2; compressed = true; return true;
        // B-first DXGI formats keep blue in the low bits; GL's packed types below do the same.
        case 85: internal = GL_RGB565; format = GL_RGB; type = GL_UNSIGNED_SHORT_5_6_5; return true;
        case 86: internal = GL_RGB5_A1; format = GL_BGRA; type = GL_UNSIGNED_SHORT_1_5_5_5_REV; return true;
        case 115: internal = GL_RGBA4; format = GL_BGRA; type = GL_UNSIGNED_SHORT_4_4_4_4_REV; return true;
        default: return false;
    }
}

// Build 252: the texture upload in progress, for the crash handler (platform_switch.cpp). The console play session of build 251p ended in
// Mesa's memcpy into a texture staging mapping during glCompressedTexSubImage3D, after a ~2 MB copy began; which texture it
// was is not in the log ([TEXSLOW] stops at 300 lines).
GlTex create_texture(const LswGpuTexDesc& d) {
    GlTex t;
    GLenum internal, format = 0, type = 0; bool compressed;
    if (!gl_format(d.dxgi, internal, format, type, compressed)) return t;
    const bool cube = d.dim == 2 && d.layers == 6;
    t.target = cube ? GL_TEXTURE_CUBE_MAP : d.dim == 3 ? GL_TEXTURE_3D : GL_TEXTURE_2D_ARRAY;   // build 251: volumes (the cutscenes' colour LUT)
    const GLsizei mips = GLsizei(d.mips ? d.mips : 1);
    ++g_gl_epoch;   // binds on the active unit
    glGenTextures(1, &t.tex);
    glBindTexture(t.target, t.tex);
    if (cube) glTexStorage2D(t.target, mips, internal, d.width, d.height);
    else glTexStorage3D(t.target, mips, internal, d.width, d.height, d.layers);
    for (uint32_t l = 0; l < d.layers; ++l)
        for (GLsizei m = 0; m < mips; ++m) {
            const uint8_t* src = d.data + size_t(l) * d.layer_bytes + d.mip_offset[m];
            const GLsizei w = GLsizei(std::max(d.width >> m, 1u)), h = GLsizei(std::max(d.height >> m, 1u));
            const GLsizei bytes = GLsizei(d.mip_row_bytes[m] * d.mip_rows[m]);
            lsw_gl_upload_now[1] = d.width; lsw_gl_upload_now[2] = d.height; lsw_gl_upload_now[3] = d.layers;
            lsw_gl_upload_now[4] = uint32_t(mips); lsw_gl_upload_now[5] = d.dxgi; lsw_gl_upload_now[6] = d.dim;
            lsw_gl_upload_now[7] = uint32_t(m); lsw_gl_upload_now[8] = l; lsw_gl_upload_now[9] = uint32_t(bytes);
            lsw_gl_upload_replay = g_replays; lsw_gl_upload_now[0] = 1;
            if (cube) {
                const GLenum face = GL_TEXTURE_CUBE_MAP_POSITIVE_X + l;
                if (compressed) glCompressedTexSubImage2D(face, m, 0, 0, w, h, internal, bytes, src);
                else glTexSubImage2D(face, m, 0, 0, w, h, format, type, src);
            } else {
                if (compressed) glCompressedTexSubImage3D(t.target, m, 0, 0, GLint(l), w, h, 1, internal, bytes, src);
                else glTexSubImage3D(t.target, m, 0, 0, GLint(l), w, h, 1, format, type, src);
            }
            lsw_gl_upload_now[0] = 0; ++lsw_gl_upload_count;
        }
    t.bytes = d.layer_bytes * d.layers;
    if (d.dim == 3) {   // build 251: each new volume texture (the cutscenes' colour LUT), with the average of its first slice's texels
        static uint32_t n3d = 0;
        if (++n3d <= 30) {
            uint64_t sum[4] = {0, 0, 0, 0}; const uint32_t px = d.bpb == 4 ? d.layer_bytes / 4 : 0;
            for (uint32_t i = 0; i < px; ++i) for (int c = 0; c < 4; ++c) sum[c] += d.data[i * 4 + c];
            printf("[GLTEX3D] #%u %ux%ux%u dxgi %u bpb %u, slice 0 bytes avg %llu %llu %llu %llu (err 0x%X)\n", n3d, d.width, d.height,
                   d.layers, d.dxgi, d.bpb, px ? (unsigned long long)(sum[0] / px) : 0ull, px ? (unsigned long long)(sum[1] / px) : 0ull,
                   px ? (unsigned long long)(sum[2] / px) : 0ull, px ? (unsigned long long)(sum[3] / px) : 0ull, glGetError());
            fflush(stdout);
        }
    }
    if (++g_tex_created <= 40) {
        printf("[GL] texture #%u %ux%u x%u mips %u dxgi %u %s (err 0x%X)\n", g_tex_created, d.width, d.height, d.layers,
               d.mips, d.dxgi, cube ? "cube" : d.dim == 3 ? "3d" : "2d-array", glGetError());
        fflush(stdout);
    }
    return t;
}

// log73: what new textures cost. Run 73: entering an area decoded and uploaded 100-160 textures in one frame, 0.3-0.6 s decoding
// and 0.7-1.1 s uploading, about 7 ms a texture, with nothing saying which ones. [TEXSLOW]: each texture over 8 ms (first 300);
// [TEXCOST] (with [HEAP]): new textures since the last report by format (DXGI number): count, MB, decode ms, upload ms.
struct TexCost { uint32_t n = 0; uint64_t bytes = 0, dec_ns = 0, up_ns = 0, sync_ns = 0; };
std::map<uint32_t, TexCost> g_tex_cost;
// log80: the render thread's waits for Mesa's GL thread (_mesa_glthread_finish_before: every GL call glthread cannot queue, the
// texture uploads among them), from lsw_glthread_sync_hook, now set whenever glthread is on. Runs 80-81: area entries spent most of
// their time in uploads, many waiting 13-41 ms (about a display refresh) whatever the texture's size, and one upload of 10 KB took
// 220-420 ms in the next frame; profiles put the render thread in that wait, but not what the GL thread was doing.
// [TEXSLOW] / [TEXCOST] give the waiting part of each upload; [GLSTALL] the waits of 5 ms or more in that replay by call;
// [GLSYNCLONG] any single wait of 200 ms or more (first 100), e.g. run 81's 1.9 s freeze in Gungan_B with a 14 ms replay.
uint64_t g_sync_wait_ns = 0;
struct LongSync { const char* func; uint32_t n; uint64_t ns; };
LongSync g_long_sync[8];
uint32_t g_long_sync_used = 0;
void note_sync_wait(const char* func, uint64_t ns) {
    g_sync_wait_ns += ns;
    if (ns < 5000000) return;
    if (ns >= 200000000) {
        static uint32_t logged = 0;
        if (logged++ < 100) printf("[GLSYNCLONG] replay %llu: %s waited %.1f ms for Mesa's GL thread\n", (unsigned long long)g_replays,
                                   func ? func : "?", ns / 1e6);
    }
    for (uint32_t i = 0; i < g_long_sync_used; ++i)
        if (g_long_sync[i].func == func) { ++g_long_sync[i].n; g_long_sync[i].ns += ns; return; }
    if (g_long_sync_used < 8) g_long_sync[g_long_sync_used++] = {func, 1, ns};
}
uint64_t g_tex_pre_made = 0, g_tex_pre_skipped = 0;   // log75 texture_prepass
uint64_t g_dec_batches = 0, g_dec_wall_ns = 0, g_dec_work_ns = 0;   // log78 parallel decode: batches, wall time, summed work
void save_png(const char* path, std::vector<uint8_t>&& rgba, int w, int h);
// DIAG LSWTCS_TEXPNG=WxH[,WxH...] (log127): every LSWTCS_TEXPNGEVERY-th (default 8) new 8-bit texture (DXGI R8) of one of those
// sizes is saved as a grey PNG, texpng_<replay>_<w>x<h>.png, as decoded from guest memory and untiled, before any GL call. Up to
// 60 files. For the title-idle movie (Y 1280x720, U and V 640x360): it tells decoder output from what the GPU then shows, which
// the emulator's own GPU cannot (its resolved-texture reads are noise).
void texpng_maybe(const LswGpuTexDesc& d) {
    static const std::string sizes = [] { const char* e = getenv("LSWTCS_TEXPNG"); return std::string(e ? e : ""); }();
    if (sizes.empty() || d.dxgi != 61 || !d.data || d.layers != 1) return;
    char wh[32]; snprintf(wh, sizeof wh, "%ux%u", d.width, d.height);
    if (("," + sizes + ",").find("," + std::string(wh) + ",") == std::string::npos) return;
    static const uint32_t every = [] { const char* e = getenv("LSWTCS_TEXPNGEVERY"); return e && atoi(e) > 0 ? uint32_t(atoi(e)) : 8u; }();
    static const uint32_t skip = [] { const char* e = getenv("LSWTCS_TEXPNGSKIP"); return e ? uint32_t(atoi(e)) : 0u; }();   // matches to pass over first
    static uint32_t seen = 0, saved = 0;
    if (saved >= 60 || seen < skip || ((seen++ - skip) % every) != 0) { if (seen < skip) ++seen; return; }
    if (size_t(d.row_bytes) * d.rows > d.data_size || d.row_bytes < d.width) return;
    std::vector<uint8_t> rgba(size_t(d.width) * d.height * 4);
    for (uint32_t y = 0; y < d.height; ++y)
        for (uint32_t x = 0; x < d.width; ++x) {
            const uint8_t v = d.data[size_t(y) * d.row_bytes + x];
            uint8_t* o = &rgba[(size_t(y) * d.width + x) * 4];
            o[0] = o[1] = o[2] = v; o[3] = 255;
        }
    char name[96]; snprintf(name, sizeof name, "texpng_%llu_%s_%02u.png", (unsigned long long)g_replays, wh, saved);
    char path[160]; lsw_log_path(path, sizeof path, name);   // the session's log folder, beside stdout.log
    ++saved;
    save_png(path, std::move(rgba), int(d.width), int(d.height));
}
void note_texture_cost(const LswGpuTexDesc& d, uint64_t dec_ns, uint64_t up_ns, uint64_t sync_ns) {
    texpng_maybe(d);
    TexCost& c = g_tex_cost[d.dxgi];
    ++c.n; c.bytes += uint64_t(d.layer_bytes) * d.layers; c.dec_ns += dec_ns; c.up_ns += up_ns; c.sync_ns += sync_ns;
    static uint32_t logged = 0;
    if (dec_ns + up_ns >= 8000000 && logged < 300) {
        ++logged;
        printf("[TEXSLOW] replay %llu: %ux%u x%u %s, mips %u, dxgi %u, %u KB: decode %.1f ms, upload %.1f ms (%.1f waiting for Mesa's "
               "GL thread)\n",
               (unsigned long long)g_replays, d.width, d.height, d.layers, d.dim == 2 && d.layers == 6 ? "cube" : "2d-array", d.mips,
               d.dxgi, (d.layer_bytes * d.layers) >> 10, dec_ns / 1e6, up_ns / 1e6, sync_ns / 1e6);
    }
}
void report_texture_cost() {
    if (g_tex_cost.empty()) return;
    std::string s;
    uint32_t n = 0; uint64_t bytes = 0, dec = 0, up = 0, sync = 0;
    for (const auto& kv : g_tex_cost) {
        const TexCost& c = kv.second;
        n += c.n; bytes += c.bytes; dec += c.dec_ns; up += c.up_ns; sync += c.sync_ns;
        char b[96];
        snprintf(b, sizeof b, " %u:%u/%lluMB/%llu+%llums", kv.first, c.n, (unsigned long long)(c.bytes >> 20),
                 (unsigned long long)(c.dec_ns / 1000000), (unsigned long long)(c.up_ns / 1000000));
        s += b;
    }
    printf("[TEXCOST] replay %llu: %u new textures, %llu MB, decode %llu ms, upload %llu ms (%llu waiting for Mesa's GL thread) | "
           "by dxgi count/MB/decode+upload:%s | "
           "session: made before the draws %llu, left to the draw loop (resolve memory) %llu, parallel decode batches %llu "
           "(%llu ms of decode work in %llu ms)\n",
           (unsigned long long)g_replays, n, (unsigned long long)(bytes >> 20), (unsigned long long)(dec / 1000000),
           (unsigned long long)(up / 1000000), (unsigned long long)(sync / 1000000), s.c_str(), (unsigned long long)g_tex_pre_made, (unsigned long long)g_tex_pre_skipped,
           (unsigned long long)g_dec_batches, (unsigned long long)(g_dec_work_ns / 1000000), (unsigned long long)(g_dec_wall_ns / 1000000));
    g_tex_cost.clear();
}

// Fetch constant -> texture; memoised per replay (lsw_gpu_texture_key probes texture memory).
struct FetchKey { uint32_t w[6]; bool operator==(const FetchKey& o) const { return !memcmp(w, o.w, sizeof w); } };
struct FetchKeyHash {
    size_t operator()(const FetchKey& k) const {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t v : k.w) h = (h ^ v) * 1099511628211ull;
        return size_t(h);
    }
};
std::unordered_map<FetchKey, GlTex, FetchKeyHash> g_tex_memo;

// log88: where a texture's bytes are read from for the frame being replayed: its copy taken at a GPU interrupt, if one covers this
// frame (kernel_stubs.cpp, tex_snapshot_at_interrupt), else guest memory. The copy stays alive until the next replay.
uint64_t g_replay_serial = 0;
std::vector<std::shared_ptr<const std::vector<uint8_t>>> g_snap_keep;
const uint8_t* tex_source(const uint32_t* f6, const uint8_t* phys) {
    if (!lsw_tex_snapshots_active()) return phys;
    std::shared_ptr<const std::vector<uint8_t>> d;
    uint32_t lo = 0;
    if (!lsw_tex_snapshot_find(f6, g_replay_serial, &d, &lo)) return phys;
    g_snap_keep.push_back(d);
    return d->data() - lo;   // read at (physical address) as guest memory would be
}
GlTex get_texture(const uint32_t* fetch6) {
    FetchKey fk; memcpy(fk.w, fetch6, sizeof fk.w);
    auto mi = g_tex_memo.find(fk);
    if (mi != g_tex_memo.end()) return mi->second;
    const uint8_t* phys = tex_source(fetch6, g_base + 0x80000000ull);
    uint64_t key;
    { RpScope rp(RP_TEXKEY); key = lsw_gpu_texture_key(fetch6, phys); }
    GlTex t;
    auto it = g_textures.find(key);
    if (it != g_textures.end()) {
        it->second.last_used = g_replays;
        t = it->second;
    } else {
        LswGpuTexDesc d;
        bool ok;
        const uint64_t td0 = gp_now();
        { RpScope rp(RP_DECODE); ok = lsw_gpu_decode_texture(fetch6, phys, &d) && d.ok; }
        const uint64_t td1 = gp_now();
        const uint64_t sync0 = g_sync_wait_ns;
        if (ok) { RpScope rp(RP_TEXUP); t = create_texture(d); }
        if (ok) note_texture_cost(d, td1 - td0, gp_now() - td1, g_sync_wait_ns - sync0);
        t.last_used = g_replays;
        g_tex_bytes += t.bytes;
        g_textures.emplace(key, t);
    }
    g_tex_memo.emplace(fk, t);
    return t;
}

// Texture memory budget (LSWTCS_GLTEXMB, default 192 MB): past it, textures not bound in the last
// two replays are deleted, least recently used first, down to 3/4 of the budget. Unbounded caching ran
// Eden out of GPU address space when the hub loaded ("Failed to allocate free space in the GPU AS").
void evict_textures() {
    static const uint64_t budget = [] {
        const char* e = getenv("LSWTCS_GLTEXMB");
        return uint64_t(e ? atoi(e) : 192) << 20;
    }();
    if (g_tex_bytes <= budget) return;
    std::vector<std::pair<uint64_t, uint64_t>> old;   // (last_used, key)
    for (const auto& kv : g_textures)
        if (kv.second.last_used + 2 < g_replays) old.emplace_back(kv.second.last_used, kv.first);
    std::sort(old.begin(), old.end());
    for (const auto& o : old) {
        if (g_tex_bytes <= budget * 3 / 4) break;
        auto it = g_textures.find(o.second);
        if (it->second.tex) { ++g_gl_epoch; glDeleteTextures(1, &it->second.tex); }
        g_tex_bytes -= it->second.bytes;
        g_textures.erase(it);
        ++g_tex_evicted;
    }
}

std::unordered_map<std::string, GLuint> g_samplers;

GLuint get_sampler(const uint32_t* fetch6, const LswGpuSamplerBinding& b) {
    RpScope rp(RP_SAMPLER);
    LswGpuSamplerDesc s;
    lsw_gpu_sampler(fetch6, &b, &s);
    if (g_bench_noaniso) s.max_aniso = 1;   // bench only: its own sampler objects (the key includes the descriptor)
    std::string key(reinterpret_cast<const char*>(&s), sizeof s);
    auto it = g_samplers.find(key);
    if (it != g_samplers.end()) return it->second;
    GLuint smp;
    glGenSamplers(1, &smp);
    glSamplerParameteri(smp, GL_TEXTURE_MAG_FILTER, s.mag_linear ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(smp, GL_TEXTURE_MIN_FILTER,
                        s.min_linear ? (s.mip_linear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
                                     : (s.mip_linear ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST));
    auto addr = [](uint32_t d3d) -> GLint {   // D3D12_TEXTURE_ADDRESS_MODE
        switch (d3d) {
            case 1: return GL_REPEAT; case 2: return GL_MIRRORED_REPEAT; case 3: return GL_CLAMP_TO_EDGE;
            case 4: return GL_CLAMP_TO_BORDER; default: return GL_MIRROR_CLAMP_TO_EDGE;
        }
    };
    glSamplerParameteri(smp, GL_TEXTURE_WRAP_S, addr(s.address_u));
    glSamplerParameteri(smp, GL_TEXTURE_WRAP_T, addr(s.address_v));
    glSamplerParameteri(smp, GL_TEXTURE_WRAP_R, addr(s.address_w));
    glSamplerParameterfv(smp, GL_TEXTURE_BORDER_COLOR, s.border);
    if (s.max_aniso > 1) glSamplerParameterf(smp, GL_TEXTURE_MAX_ANISOTROPY_EXT, float(s.max_aniso));
    g_samplers.emplace(std::move(key), smp);
    return smp;
}

// ---- EDRAM render targets / resolves (port of gpu_xedraw.inc) -----------------------------------
// DIAG: the frame being captured (shot_now / LSWTCS_GLTEST replays 300 and 1500) logs every draw. (Declared before gl_rt.inc: do_resolve reads it.)
bool g_capture_frame = false;
#include "gl_rt.inc"

// DIAG [POSTDBG] (LOTR, 30 Nov 2026; LSWTCS_POSTDBG=0 off): console gameplay 4's level picture went from saturated blobs (build 161) to
// nearly black (build 162, k_16_16_16_16 render targets divided by 32), and the emulator cannot show the level. On capture frames, every
// resolve prints the source render target's format and exponent bias (RB_COLOR_INFO bits 20-25), the copy's destination format and
// exponent bias (RB_COPY_DEST_INFO bits 16-21), and the float values of 5 pixels of the source before the copy and of the destination
// after it, so the scale each step of the game's post-processing chain works in can be read off the numbers.
bool postdbg_on() { static const bool on = [] { const char* e = getenv("LSWTCS_POSTDBG"); return !(e && e[0] == '0'); }(); return on; }
void postdbg_read(const HostTex& t, int x, int y, float out[4]) {
    out[0] = out[1] = out[2] = out[3] = -999.0f;
    if (!t.tex || t.fmt == kDxgiD32S8 || x < 0 || y < 0 || uint32_t(x) >= t.w || uint32_t(y) >= t.h) return;
    GLint prev_read = 0, prev_draw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(t));
    // Run 206: single reads came back one call late (each returned the previous read's pixel; Mesa's glthread). Finish, read twice,
    // keep the second.
    x = sc_map(x, t.sn); y = sc_map(y, t.sn);   // A1: the guest pixel's storage pixel
    glFinish();
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, out);
    glFinish();
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, out);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(prev_read));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(prev_draw));
    ++g_gl_epoch;   // single_fbo may have bound a new framebuffer: the draw loop's state cache starts over
}
void postdbg_resolve(const LswGpuFrame& f, const LswGpuDrawRec& r, uint32_t rec_i, bool after) {
    if (!postdbg_on() || r.rs_src >= 4) return;
    uint32_t info = 0;
    for (const LswGpuResolveRegisters& rr : f.resolve_registers) if (rr.record == rec_i) { info = rr.info; break; }
    const int32_t x0 = r.rs_rect[0], y0 = r.rs_rect[1], x1 = r.rs_rect[2], y1 = r.rs_rect[3];
    const int px[5] = {(x0 + x1) / 2, x0 + (x1 - x0) / 4, x0 + 3 * (x1 - x0) / 4, (x0 + x1) / 2, (x0 + x1) / 2};
    const int py[5] = {(y0 + y1) / 2, (y0 + y1) / 2, (y0 + y1) / 2, y0 + (y1 - y0) / 4, y0 + 3 * (y1 - y0) / 4};
    char b[700]; int k;
    if (!after) {
        Rt* src = rt_color(r.surf_info, r.color_info);
        const int32_t cbias = int32_t(r.color_info << 6) >> 26, dbias = int32_t(info << 10) >> 26;
        k = snprintf(b, sizeof b, "[POSTDBG] resolve to %08X: src RT fmt %u (host %u) bias %d -> dest tfmt %u bias %d swap %u | src px:", r.rs_dest,
                     (r.color_info >> 16) & 0xF, src ? src->t.fmt : 0u, cbias, (info >> 7) & 0x3F, dbias, (info >> 24) & 1);
        for (int i = 0; i < 5 && src; ++i) { float v[4]; postdbg_read(src->t, px[i], py[i], v); k += snprintf(b + k, sizeof b - k, " (%.4g %.4g %.4g %.4g)", v[0], v[1], v[2], v[3]); }
        // Console gameplay 7 (the grey band): the pixel shader float constants of the last draw before this resolve (for 1B9B267C, the
        // composite: blur factor sat(2 (A.a c0.x + c0.y) - c2.z), tone map c1-c4), so its maths can be redone offline. Here rather than
        // in replay(): a PGO build drops the profile of a function whose control flow changed, and replay() is hot.
        for (uint32_t j = rec_i; j-- > 0 && rec_i - j <= 4;) {
            const LswGpuDrawRec& d = f.draws[j];
            if (d.kind != 0) continue;
            if (d.ps_key && d.cb_psf_size >= 16 && size_t(d.cb_psf_off) + d.cb_psf_size <= f.arena.size()) {
                const float* c = reinterpret_cast<const float*>(f.arena.data() + d.cb_psf_off);
                const uint32_t nc = std::min<uint32_t>(d.cb_psf_size / 16, 8);
                printf("[POSTCONST] resolve to %08X after draw #%u ps %016llX, %u bytes:", r.rs_dest, j, (unsigned long long)d.ps_key, d.cb_psf_size);
                for (uint32_t q = 0; q < nc; ++q) printf(" c%u=(%.5g %.5g %.5g %.5g)", q, c[q * 4], c[q * 4 + 1], c[q * 4 + 2], c[q * 4 + 3]);
                // The vertex shader's too: 63ADE09F's blur amount sat(depth k + b) takes k and b from an interpolator the VS writes.
                if (d.cb_vsf_size >= 16 && size_t(d.cb_vsf_off) + d.cb_vsf_size <= f.arena.size()) {
                    const float* v = reinterpret_cast<const float*>(f.arena.data() + d.cb_vsf_off);
                    const uint32_t nv = std::min<uint32_t>(d.cb_vsf_size / 16, 8);
                    printf(" | vs %016llX, %u bytes:", (unsigned long long)d.vs_key, d.cb_vsf_size);
                    for (uint32_t q = 0; q < nv; ++q) printf(" c%u=(%.5g %.5g %.5g %.5g)", q, v[q * 4], v[q * 4 + 1], v[q * 4 + 2], v[q * 4 + 3]);
                }
                putchar(10);
            }
            break;
        }
        // [POSTALPHA] (console gameplay 6: the grey band between sky and ground). The level's composite (pixel shader 1B9B267C) blends the
        // sharp scene with a blurred copy by the HDR scene's ALPHA. On the 360 that target is k_2_10_10_10_FLOAT (format 3): 2-bit UNORM alpha,
        // clamped to 0...1 after the target's exponent bias (+2, x4). Our host target is RGBA16F, which neither clamps nor quantizes.
        // For a float source: alpha histogram and the mean alpha in 9 horizontal bands, read every 8th row (one row of floats at a time).
        // Console gameplay 7: the composite's blur factor reads the ALPHA of the 640x360 copy 0EDD5000, whose source is a format-5
        // target (k_16_16_16_16, -32...32; the host RGBA16 SNORM holds the value / 32): those are measured too, in Xenos units (x 32).
        const uint32_t sfmt = (r.color_info >> 16) & 0xF;
        const float aunit = sfmt == 5 && (src && src->t.fmt == 13) ? 32.0f : 1.0f;
        if (src && src->t.tex && src->t.sn == 16 && (sfmt == 3 || sfmt == 5 || sfmt == 6 || sfmt == 7) && x1 > x0 && y1 > y0) {   // full size only
            const int w = x1 - x0;
            std::vector<float> row(size_t(w) * 4);
            uint32_t hist[9] = {}; double band_sum[9] = {}; uint32_t band_n[9] = {};
            GLint prev_read = 0; glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(src->t));
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glFinish();
            for (int y = y0; y < y1; y += 8) {
                // As postdbg_read: under Mesa's glthread a read can return the previous read's data (run 206); read each row twice.
                glReadPixels(x0, y, w, 1, GL_RGBA, GL_FLOAT, row.data());
                glFinish();
                glReadPixels(x0, y, w, 1, GL_RGBA, GL_FLOAT, row.data());
                const int bnd = std::min(8, (y - y0) * 9 / (y1 - y0));
                for (int x = 0; x < w; ++x) {
                    const float a = row[size_t(x) * 4 + 3] * aunit;
                    const int h = !(a >= 0.0f) ? 0 : a < 0.01f ? 1 : a < 1.0f / 3 ? 2 : a < 2.0f / 3 ? 3 : a < 0.999f ? 4 : a <= 1.001f ? 5 : a <= 2.0f ? 6 : a <= 4.0f ? 7 : 8;
                    ++hist[h]; band_sum[bnd] += a; ++band_n[bnd];
                }
            }
            // Console gameplay 7: the composite's blur factor comes from DEPTH (shader 63ADE09F writes the 640x360 copy's alpha as
            // sat(depth k + b)), not from the scene's alpha. Pictures of the float source, at most 640x360, show whether the band is
            // already in the HDR scene (format 3) or in the half-size copies (format 5): post_<dest>_r<replay>_rgb.png (v / (1 + v),
            // Xenos units) and _a.png (alpha: grey 0...1, orange 1...2, red > 2, blue < 0, magenta NaN). Capture frames only.
            if (w >= 640 && y1 - y0 >= 360) {
                const int step = w >= 1280 ? 2 : 1, ow = w / step, oh = (y1 - y0) / step;
                std::vector<uint8_t> rgb(size_t(ow) * oh * 4), am(size_t(ow) * oh * 4);
                for (int oy = 0; oy < oh; ++oy) {
                    const int y = y0 + oy * step;
                    glReadPixels(x0, y, w, 1, GL_RGBA, GL_FLOAT, row.data());
                    glFinish();
                    glReadPixels(x0, y, w, 1, GL_RGBA, GL_FLOAT, row.data());
                    for (int ox = 0; ox < ow; ++ox) {
                        const float* p = &row[size_t(ox) * step * 4];
                        uint8_t* o = &rgb[(size_t(oy) * ow + ox) * 4];
                        for (int c = 0; c < 3; ++c) { const float v = p[c] * aunit; o[c] = !(v > 0.0f) ? 0 : uint8_t(255.0f * (v / (1.0f + v)) + 0.5f); }
                        o[3] = 255;
                        const float a = p[3] * aunit;
                        uint8_t* q = &am[(size_t(oy) * ow + ox) * 4];
                        if (!(a == a)) { q[0] = 255; q[1] = 0; q[2] = 255; }
                        else if (a < 0.0f) { q[0] = 0; q[1] = 0; q[2] = 255; }
                        else if (a <= 1.0f) { q[0] = q[1] = q[2] = uint8_t(255.0f * a + 0.5f); }
                        else if (a <= 2.0f) { q[0] = 255; q[1] = 140; q[2] = 0; }
                        else { q[0] = 255; q[1] = 0; q[2] = 0; }
                        q[3] = 255;
                    }
                }
                char nm[64], path[160];
                snprintf(nm, sizeof nm, "post_%08X_r%llu_rgb.png", r.rs_dest, (unsigned long long)g_replay_serial);
                lsw_log_path(path, sizeof path, nm);
                save_png(path, std::move(rgb), ow, oh);
                snprintf(nm, sizeof nm, "post_%08X_r%llu_a.png", r.rs_dest, (unsigned long long)g_replay_serial);
                lsw_log_path(path, sizeof path, nm);
                save_png(path, std::move(am), ow, oh);
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(prev_read));
            ++g_gl_epoch;
            char ab[600]; int ak = snprintf(ab, sizeof ab, "[POSTALPHA] resolve to %08X src fmt %u %dx%d: alpha <0 %u, <0.01 %u, <1/3 %u, <2/3 %u, <1 %u, =1 %u, <=2 %u, <=4 %u, >4 %u | mean by band (top to bottom):",
                                            r.rs_dest, sfmt, w, y1 - y0, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7], hist[8]);
            for (int i = 0; i < 9; ++i) ak += snprintf(ab + ak, sizeof ab - ak, " %.3f", band_n[i] ? band_sum[i] / band_n[i] : -1.0);
            puts(ab);
        }
    } else {
        auto it = g_resolved.find(r.rs_dest);
        if (it == g_resolved.end()) return;
        const HostTex& t = it->second.t;
        k = snprintf(b, sizeof b, "[POSTDBG]   dest %08X host fmt %u %ux%u px:", r.rs_dest, t.fmt, t.w, t.h);
        for (int i = 0; i < 5; ++i) { float v[4]; postdbg_read(t, r.rs_dest_x + px[i] - x0, r.rs_dest_y + py[i] - y0, v); k += snprintf(b + k, sizeof b - k, " (%.4g %.4g %.4g %.4g)", v[0], v[1], v[2], v[3]); }
    }
    puts(b);
}

bool g_resdump_requested = false;   // full capture combo: maybe_resdump dumps at this replay's present
bool g_hist_dump_requested = false;   // capture combo: the frames before this one go out too (hist_dump)
bool g_replay_same = false;   // LSWTCS_GLUNTILECHECK: replay the frame just drawn again, without taking a newer one
uint64_t g_inputcheck_captured_serial=0;
unsigned g_inputcheck_capture_count=0;
bool g_inputcheck_rendered=false;
std::string g_unit_log;   // texture units of the current draw (capture frame only)

// One texture unit of a draw, resolved before any state is bound (texture sources may blit).
// swz: Xenia's 12-bit host swizzle (3 bits per component: 0-3 = R/G/B/A, 4 = 0, 5 = 1), applied as GL
// texture swizzle (the translator's image_view_format_swizzle, gl_bridge.cc) instead of in the shader.
struct UnitBind { uint32_t unit; GLenum target; GLuint tex; GLuint sampler; uint32_t swz; };

// LSWTCS_GLVIEWSWZ=0: swizzles in the shader again (must match gl_bridge.cc).
bool view_swizzle_on() {
    static const bool on = env_on("LSWTCS_GLVIEWSWZ", true);
    return on;
}

void apply_swizzle(GLenum target, uint32_t swz) {
    GLint s[4];
    for (int c = 0; c < 4; ++c) {
        const uint32_t v = (swz >> (3 * c)) & 7;
        s[c] = v < 4 ? GLint(GL_RED + v) : (v & 1) ? GL_ONE : GL_ZERO;
    }
    // Mesa ignores unchanged values, so setting it on every bind costs only the call.
    glTexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, s);
}
uint32_t g_res_tex_binds = 0;

// A cube map sampled while the fetch constant holds a 2D texture (log66, LSWTCS_CUBE2D, default on). The brick and stud shader
// AB23B41D (runs 17-20 and 65) samples a cube map; the game binds a 1024 x 1024 2D texture there. Xenos addresses a texture by its
// fetch constant, so the hardware reads the 2D image at the face coordinates. The host bound its black dummy cube instead, so those
// bricks' sides and studs came out black. A cube map whose six faces are copies of the 2D image (every level) now stands in for it,
// made once per texture ([CUBE2D]). Only square images; others keep the dummy.
std::unordered_map<GLuint, GLuint> g_cube2d;   // 2D array texture -> its cube stand-in (0: none possible)
uint64_t g_cube2d_epoch = 0, g_cube2d_made = 0, g_cube2d_binds = 0;
GLuint cube_from_2d(GLuint src) {
    if (g_cube2d_epoch != g_tex_evicted) {   // a texture name may have been deleted and reused: start again
        for (auto& kv : g_cube2d) if (kv.second) glDeleteTextures(1, &kv.second);
        g_cube2d.clear();
        g_cube2d_epoch = g_tex_evicted;
    }
    auto it = g_cube2d.find(src);
    if (it != g_cube2d.end()) return it->second;
    ++g_gl_epoch;   // binds on the active unit
    glBindTexture(GL_TEXTURE_2D_ARRAY, src);
    GLint w = 0, h = 0, ifmt = 0, levels = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_WIDTH, &w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_HEIGHT, &h);
    glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_INTERNAL_FORMAT, &ifmt);
    glGetTexParameteriv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
    if (levels < 1) levels = 1;
    GLuint cube = 0;
    if (w > 0 && w == h && ifmt) {
        glGenTextures(1, &cube);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
        glTexStorage2D(GL_TEXTURE_CUBE_MAP, levels, GLenum(ifmt), w, h);
        for (GLint l = 0; l < levels; ++l) {
            const GLint lw = std::max(1, w >> l), lh = std::max(1, h >> l);
            for (GLint face = 0; face < 6; ++face)
                glCopyImageSubData(src, GL_TEXTURE_2D_ARRAY, l, 0, 0, 0, cube, GL_TEXTURE_CUBE_MAP, l, 0, 0, face, lw, lh, 1);
        }
        ++g_cube2d_made;
        if (g_cube2d_made <= 16) {
            printf("[CUBE2D] cube stand-in %u for 2D texture %u: %dx%d, %d levels, format 0x%X (err 0x%X)\n", cube, src, w, h, levels, ifmt, glGetError());
            fflush(stdout);
        }
    }
    g_cube2d.emplace(src, cube);
    return cube;
}

// Texture units of a shader: resolved EDRAM data (gl_rt.inc texture_source) when the fetch points at
// it, else the decoded guest texture. `swz` collects swizzle overrides for resolved sources
// (fetch -> 12-bit mapping, written into a per-draw copy of the system constants).
void collect_units(const LswGlShader* s, const uint32_t* fetch_all, bool gpurt, std::vector<UnitBind>& out,
                   std::vector<std::pair<uint32_t, uint32_t>>& swz) {
    if (!s) return;
    static const bool notex = env_on("LSWTCS_GPUDRAW_NOTEX", false);
    for (const LswGlShaderUnit& u : s->units) {
        const uint32_t* f6 = fetch_all + (u.fetch_constant & 31) * 6;
        const GLenum want = u.dimension == 3 ? GL_TEXTURE_CUBE_MAP : u.dimension == 2 ? GL_TEXTURE_3D : GL_TEXTURE_2D_ARRAY;
        uint32_t base = 0, fmt = 0, gswz = 0, w = 0, h = 0, dim = 0;
        const int info = lsw_gpu_texture_info(f6, &base, &fmt, &gswz, &w, &h, &dim);
        const char* how = "";
        GLuint tex = 0;
        uint32_t map = lsw_gpu_texture_mapping(f6);
        if (gpurt && !notex && info && u.dimension <= 1) {
            const HostTex* src = nullptr;
            bool found, rswap = false;
            {
                RpScope rp(RP_TEXSRC);
                g_blit_stamp = true;
                found = texture_source(base & 0x1FFFFFFFu, fmt, w, h, src, &rswap);
                g_blit_stamp = false;
            }
            if (found && src && src->tex) {
                tex = src->tex;
                map = resolved_swizzle(gswz, fmt, src->fmt, rswap);
                swz.emplace_back(u.fetch_constant & 31, map);
                ++g_res_tex_binds;
                how = " RESOLVED";
            }
        }
        if (!tex) {
            GlTex t = notex ? GlTex{} : get_texture(f6);
            static const bool cube2d = env_on("LSWTCS_CUBE2D", true);
            if (t.target == want) tex = t.tex;
            else if (cube2d && t.tex && want == GL_TEXTURE_CUBE_MAP && t.target == GL_TEXTURE_2D_ARRAY && (tex = cube_from_2d(t.tex)) != 0) {
                how = " CUBE-FROM-2D";
                ++g_cube2d_binds;
            }
            else how = !info ? " NOT-TEXTURE" : t.tex ? " DIM-MISMATCH" : " DUMMY";
        }
        inv_note_texture(fmt, u.dimension, w, h, how[1] == 'R' ? 1 : how[1] == 'C' ? 0 : how[0] ? 2 : 0);
        if (!tex) tex = g_dummy[want == GL_TEXTURE_CUBE_MAP ? 1 : want == GL_TEXTURE_3D ? 2 : 0];
        if (g_capture_frame) {
            char b[160];
            snprintf(b, sizeof b, " u%u:f%u%s fmt%u %ux%u dim%u/%u swz%03o base%08X%s", u.unit, u.fetch_constant,
                     u.is_signed ? "s" : "", fmt, w, h, dim, u.dimension, gswz, base, how);
            g_unit_log += b;
            snprintf(b, sizeof b, " f6=%08X,%08X,%08X,%08X,%08X,%08X", f6[0], f6[1], f6[2], f6[3], f6[4], f6[5]);   // Run 86: the raw fetch constant
            g_unit_log += b;
            if (fmt == 18 && w == 1024 && h == 1024) {   // Run 86: how much of the 512 KB of texture data is non-zero, per 32 KB
                const uint32_t* m = reinterpret_cast<const uint32_t*>(g_base + 0x80000000ull + base);
                std::string s = " nz32K:";
                for (uint32_t c = 0; c < 16; ++c) { uint32_t nz = 0; for (uint32_t i = 0; i < 8192; ++i) nz += m[c * 8192 + i] != 0; snprintf(b, sizeof b, " %u", nz); s += b; }
                g_unit_log += s;
                static bool dumped = false;
                if (!dumped) { dumped = true; char path[160]; lsw_log_path(path, sizeof path, "tex_1024_dxt1.bin"); if (FILE* fo = fopen(path, "wb")) { fwrite(m, 1, 0x80000, fo); fclose(fo); } }   // Run 92: raw guest bytes, decoded offline
            }
        }
        out.push_back({u.unit, want, tex, get_sampler(f6, u.sampler), map & 0xFFFu});
    }
}

// ---- fixed function ---------------------------------------------------------------------------
GLenum blend_factor(uint32_t f) {
    static const GLenum m[17] = {GL_ZERO, GL_ONE, GL_ZERO, GL_ZERO, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR,
                                 GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                                 GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_CONSTANT_COLOR,
                                 GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA,
                                 GL_SRC_ALPHA_SATURATE};
    return f < 17 ? m[f] : GL_ONE;
}
GLenum blend_op(uint32_t o) {
    static const GLenum m[5] = {GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_REVERSE_SUBTRACT};
    return o < 5 ? m[o] : GL_FUNC_ADD;
}
const GLenum kStencilOp[8] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};

// Render-target geometry of a draw: msx/msy = MSAA sample-space scale, rt_w/rt_h = target size.
// sn: the target's storage scale in sixteenths (A1, gl_rt.inc sc_map); rt_w and rt_h stay guest pixels.
struct DrawTarget { uint32_t nrt = 1, msx = 1, msy = 1, rt_w = kSceneW, rt_h = kSceneH, sn = 16; };

bool g_polyofs_on = false;   // A/B state O
bool g_sc_invalidate_pending = false;
// Capture frames (LSWTCS_GLPROBE, default on): after each draw into a scene-wide colour target, the target is shrunk to 32 x 18
// cells and read back, and the cells whose colour changed are printed ([GLPROBE], a 576-bit mask, row 0 first). It tells which draw
// last wrote a region of the screenshot, such as the studs drawn over the characters in run 17 and 18. Slow: one GPU wait per draw.
void capture_probe(uint32_t draw_index, const DrawTarget& dt) {
    // Off unless set: run 19's renders were about twice as slow per draw after the first capture with it; not shown to be its fault.
    static const bool on = [] { const char* e = getenv("LSWTCS_GLPROBE"); return e && e[0] == '1'; }();
    if (!on || dt.rt_w < 1280) return;
    constexpr int kW = 32, kH = 18;
    static GLuint fbo = 0, tex = 0;
    if (!fbo) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kW, kH);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    }
    GLint cur = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &cur);
    static std::unordered_map<GLint, std::vector<uint32_t>> last;
    glDisable(GL_SCISSOR_TEST);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(cur));
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    const GLint sw = GLint(sc_map(int32_t(kSceneW * dt.msx), dt.sn)), sh = GLint(sc_map(int32_t(kSceneH * dt.msy), dt.sn));
    glBlitFramebuffer(0, 0, sw, sh, 0, 0, kW, kH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    std::vector<uint32_t> px(kW * kH);
    glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(cur));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(cur));
    g_sc_invalidate_pending = true;   // scissor and colour mask changed behind the state cache
    std::vector<uint32_t>& prev = last[cur];
    if (prev.size() != px.size()) prev.assign(px.size(), 0);
    char hex[kW * kH / 4 + 1];
    int changed = 0;
    for (int i = 0; i < kW * kH / 4; ++i) {
        int nib = 0;
        for (int b = 0; b < 4; ++b) if (px[i * 4 + b] != prev[i * 4 + b]) { nib |= 8 >> b; ++changed; }
        hex[i] = "0123456789ABCDEF"[nib];
    }
    hex[kW * kH / 4] = 0;
    prev.swap(px);
    if (changed) printf("[GLPROBE] #%u fbo %d: %d cells %s\n", draw_index, cur, changed, hex);
}
// LSWTCS_ZPROBE=1 (log66, capture frames only): after each draw into a scene-wide target, colour 0 and depth are sampled on a 160 x 90
// grid of the target (nearest, row 0 at the top) and read back. The cells that changed since that framebuffer's last probe go to
// zprobe_<replay>.bin: per draw a header ("ZPRB", draw index, framebuffer, RB_DEPTHCONTROL, blend control, cell count, VS and PS keys)
// and per cell a u16 index, RGBA8 and a float depth. It tells, per screen cell, which draws wrote colour and depth and at what depth:
// the studs drawn over the characters (runs 17-20 and 65). One GPU wait per draw. private/session-tools/zprobe.py reads it.
namespace zp {
constexpr int kW = 160, kH = 90;
std::vector<uint8_t> g_buf;
uint64_t g_replay = ~0ull;
uint32_t g_draws = 0;
struct Fbo { GLuint fbo = 0, col = 0, dep = 0; };
Fbo g_fbo[2];   // probe targets for D24S8 and D32F_S8 sources (a depth blit needs matching formats)
std::unordered_map<GLint, std::pair<std::vector<float>, std::vector<uint32_t>>> g_last;
}
void zprobe(uint32_t draw_index, const DrawTarget& dt, const LswGpuDrawRec& r) {
    static const bool on = env_on("LSWTCS_ZPROBE", false);
    if (!on || dt.rt_w < 1280) return;
    GLint cur = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &cur);
    if (!cur) return;
    GLint type = GL_NONE, ctype = GL_NONE;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    if (type == GL_NONE) return;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE, &ctype);
    const int k = ctype == GL_FLOAT ? 1 : 0;
    zp::Fbo& p = zp::g_fbo[k];
    if (!p.fbo) {
        ++g_gl_epoch;   // binds on the active unit
        glGenTextures(1, &p.col);
        glBindTexture(GL_TEXTURE_2D, p.col);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, zp::kW, zp::kH);
        glGenTextures(1, &p.dep);
        glBindTexture(GL_TEXTURE_2D, p.dep);
        glTexStorage2D(GL_TEXTURE_2D, 1, k ? GL_DEPTH32F_STENCIL8 : GL_DEPTH24_STENCIL8, zp::kW, zp::kH);
        glGenFramebuffers(1, &p.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, p.fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p.col, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, p.dep, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(cur));
    }
    if (zp::g_replay != g_replays) { zp::g_replay = g_replays; zp::g_buf.clear(); zp::g_last.clear(); zp::g_draws = 0; }
    GLint pack = 0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    if (pack) glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(cur));
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, p.fbo);
    const GLint sw = GLint(sc_map(int32_t(kSceneW * dt.msx), dt.sn)), sh = GLint(sc_map(int32_t(kSceneH * dt.msy), dt.sn));
    glBlitFramebuffer(0, 0, sw, sh, 0, 0, zp::kW, zp::kH, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    static std::vector<uint32_t> px(zp::kW * zp::kH);
    static std::vector<float> z(zp::kW * zp::kH);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, p.fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, zp::kW, zp::kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glReadPixels(0, 0, zp::kW, zp::kH, GL_DEPTH_COMPONENT, GL_FLOAT, z.data());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(cur));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(cur));
    if (pack) glBindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(pack));
    g_sc_invalidate_pending = true;   // scissor, masks and buffers changed behind the state cache
    auto& last = zp::g_last[cur];
    if (last.first.size() != z.size()) { last.first.assign(z.size(), -1.0f); last.second.assign(px.size(), 0x01020304u); }
    struct Hdr { char magic[4]; uint32_t draw, fbo, zctl, blend, cells; uint64_t vs, ps; };
    Hdr hd{{'Z', 'P', 'R', 'B'}, draw_index, uint32_t(cur), r.depthcontrol, r.blendcontrol, 0, r.vs_key, r.ps_key};
    const size_t at = zp::g_buf.size();
    zp::g_buf.resize(at + sizeof hd);
    for (size_t i = 0; i < z.size(); ++i) {
        if (z[i] == last.first[i] && px[i] == last.second[i]) continue;
        last.first[i] = z[i]; last.second[i] = px[i];
        const uint16_t cell = uint16_t(i);
        const size_t o = zp::g_buf.size();
        zp::g_buf.resize(o + 10);
        memcpy(zp::g_buf.data() + o, &cell, 2);
        memcpy(zp::g_buf.data() + o + 2, &px[i], 4);
        memcpy(zp::g_buf.data() + o + 6, &z[i], 4);
        ++hd.cells;
    }
    memcpy(zp::g_buf.data() + at, &hd, sizeof hd);
    ++zp::g_draws;
}
void zprobe_end() {   // from maybe_capture, after the captured replay: the file goes out in the background
    if (zp::g_buf.empty() || zp::g_replay != g_replays) return;
    char name[48], path[128];
    snprintf(name, sizeof name, "zprobe_%llu.bin", (unsigned long long)g_replays);
    lsw_log_path(path, sizeof path, name);
    const size_t bytes = zp::g_buf.size();
    auto job = [p = std::string(path), data = std::make_shared<std::vector<uint8_t>>(std::move(zp::g_buf))] {
        if (FILE* f = fopen(p.c_str(), "wb")) { fwrite(data->data(), 1, data->size(), f); fclose(f); }
    };
    zp::g_buf.clear();
    if (!lsw_bg_submit(bytes, job)) printf("[ZPROBE] skipped %s: the SD card queue is full\n", path);
    else printf("[ZPROBE] %s: %u draws, %zu KB\n", path, zp::g_draws, bytes >> 10);
    fflush(stdout);
}

// Build 230: the viewport, scissor and depth range apply_state last set, for clear_quad_issue. Reading them back with glGetIntegerv /
// glGetFloatv made Mesa's glthread finish its whole queue at every clear quad (gameplay 21 hwprof: 65 % of the render thread's waits,
// ~23 % of its samples, in _mesa_glthread_finish under _mesa_marshal_GetIntegerv). Every other setter of these states bumps g_gl_epoch,
// which makes the next draw run apply_state again, so these hold the GL state whenever a draw is issued (the state cache relies on the
// same). LSWTCS_CLEARQUAD_GLGET=1: read them back from GL (old); LSWTCS_CLEARQUAD_CHECK=1: read both, print differences ([CQCHECK]).
GLint g_applied_vp[4] = {0, 0, 1, 1}, g_applied_sc[4] = {0, 0, 1, 1};
GLfloat g_applied_dr[2] = {0.0f, 1.0f};
bool g_cq_glget_ab = false;   // A/B letter '~' (build 230): the old read-back, for measuring the fix in-session
void apply_state(const LswGpuDrawRec& r, const DrawTarget& dt) {
    // Blend and colour mask per render target (RB_BLENDCONTROL0..3, RB_COLOR_MASK nibbles).
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t bc = i == 0 ? r.blendcontrol : r.blend_mrt[i];
        const uint32_t cs = bc & 0x1F, cop = (bc >> 5) & 7, cd = (bc >> 8) & 0x1F;
        const uint32_t as = (bc >> 16) & 0x1F, aop = (bc >> 21) & 7, ad = (bc >> 24) & 0x1F;
        if (i >= dt.nrt || (cs == 1 && cd == 0 && cop == 0 && as == 1 && ad == 0 && aop == 0)) {
            glDisablei(GL_BLEND, i);
        } else {
            glEnablei(GL_BLEND, i);
            glBlendFuncSeparatei(i, blend_factor(cs), blend_factor(cd), blend_factor(as), blend_factor(ad));
            glBlendEquationSeparatei(i, blend_op(cop), blend_op(aop));
        }
        uint32_t cm = r.ps_dxbc ? ((r.color_mask >> (4 * i)) & 0xF) : 0;
        if (i > 0 && !(r.ps_rt_mask & (1u << i))) cm = 0;
        if (i >= dt.nrt) cm = 0;
        glColorMaski(i, cm & 1, (cm >> 1) & 1, (cm >> 2) & 1, (cm >> 3) & 1);
    }
    // Depth (RB_DEPTHCONTROL: bit1 enable, bit2 write, 4-6 func; Xenos and GL compare orders match). With the test off, Xenos does
    // not write depth either (as D3D's ZENABLE, and Xenia's normalized depth control). Until log67 the write was kept, as an
    // always-passing test: a box the game draws before the characters with 0x734 (test off, write bit on, alpha blended:
    // CDF1199F, in every capture since run 17) stamped its depth over them. What lay behind it then failed the test and stayed
    // black (the dark outlines under the bricks), and the studs' dark decal drawn after it (85DC6248) passed over the characters
    // standing on the bricks (run 66, zprobe_8197). LSWTCS_ZWRITE_NOTEST=1 brings the old behaviour back.
    static const bool write_without_test = env_on("LSWTCS_ZWRITE_NOTEST", false);
    const bool zen = (r.depthcontrol >> 1) & 1, zwr = ((r.depthcontrol >> 2) & 1) && (zen || write_without_test);
    if (zen || zwr) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(zen ? GL_NEVER + ((r.depthcontrol >> 4) & 7) : GL_ALWAYS);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask(zwr ? GL_TRUE : GL_FALSE);
    // Polygon offset (A/B state O). Until log19 it was never applied. Units as Xenia's host-render-target path: the scale is in 1/16
    // subpixels, and the offset in depth units becomes about 2^24 host units, as for the guest's 24-bit depth on a float32 buffer.
    if (g_polyofs_on && (r.poly_scale != 0 || r.poly_offset != 0)) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        // A1: the slope factor per storage pixel is the guest's per guest pixel times the scale (sn / 16).
        glPolygonOffset(r.poly_scale * (1.0f / 16.0f) * float(std::max(dt.msx, dt.msy)) * (float(dt.sn) * (1.0f / 16.0f)), r.poly_offset * 16777215.0f);
    } else {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    // Stencil (bit0 enable, bit7 separate back face; front 8-19, back 20-31).
    if (r.depthcontrol & 1) {
        const uint32_t dc = r.depthcontrol;
        const GLint ref = GLint(r.stencil_ref & 0xFF);
        const GLuint rmask = (r.stencil_ref >> 8) & 0xFF, wmask = (r.stencil_ref >> 16) & 0xFF;
        glEnable(GL_STENCIL_TEST);
        auto face = [&](GLenum f, uint32_t sh) {
            glStencilFuncSeparate(f, GL_NEVER + ((dc >> sh) & 7), ref, rmask);
            glStencilOpSeparate(f, kStencilOp[(dc >> (sh + 3)) & 7], kStencilOp[(dc >> (sh + 9)) & 7],
                                kStencilOp[(dc >> (sh + 6)) & 7]);
            glStencilMaskSeparate(f, wmask);
        };
        face(GL_FRONT, 8);
        face(GL_BACK, (dc & 0x80) ? 20 : 8);
    } else {
        glDisable(GL_STENCIL_TEST);
    }
    // Cull (PA_SU_SC_MODE_CNTL: bit0 cull front, bit1 cull back, bit2 1 = clockwise is front). With
    // glClipControl(GL_UPPER_LEFT) GL evaluates winding as D3D does, so the guest's orientation maps
    // directly (verified in Eden 2026-10-07: the mirrored mapping culled every single-sided 2D element of
    // the title). LSWTCS_GLFACE=1 swaps it back (diagnostic).
    const uint32_t cull = r.sc_mode_cntl & 3;
    if (cull) {
        glEnable(GL_CULL_FACE);
        glCullFace(cull == 1 ? GL_FRONT : cull == 2 ? GL_BACK : GL_FRONT_AND_BACK);
    } else {
        glDisable(GL_CULL_FACE);
    }
    static const bool swap_face = env_on("LSWTCS_GLFACE", false);
    const bool cw_front = (r.sc_mode_cntl & 4) != 0;
    glFrontFace((cw_front != swap_face) ? GL_CW : GL_CCW);
    // Viewport / scissor / depth range in sample space (rows top-down).
    float vx = r.viewport[0] * dt.msx, vy = r.viewport[1] * dt.msy, vw = r.viewport[2] * dt.msx, vh = r.viewport[3] * dt.msy;
    if (vw <= 0 || vh <= 0) { vx = 0; vy = 0; vw = float(dt.rt_w); vh = float(dt.rt_h); }
    if (dt.sn != 16) {   // A1: the viewport in storage pixels (NDC is relative to it, so the picture keeps its framing)
        const float fs = float(dt.sn) * (1.0f / 16.0f);
        // Edges rounded as sc_map rounds them (nearest, halves up), as the scissor and the target's storage size are. Build 223
        // scaled the origin and size and truncated them: a 320x180 pass at 7/8 drew 157 rows (157.5) into storage of 158, the
        // undrawn row kept the clear colour, and the quarter-size depth-of-field and bloom inputs carried a black last row into
        // the composite: ~8 black rows at the bottom of the picture at 7/8, ~11 at 5/8, none at 3/4 where 180 rows map exactly
        // (gameplay 18). LSWTCS_RESVPTRUNC=1: the old truncation (diagnostic).
        static const bool trunc = env_on("LSWTCS_RESVPTRUNC", false);
        if (trunc) {
            vx *= fs; vy *= fs; vw *= fs; vh *= fs;
        } else {
            const float x0 = std::floor(vx * fs + 0.5f), y0 = std::floor(vy * fs + 0.5f);
            const float x1 = std::floor((vx + vw) * fs + 0.5f), y1 = std::floor((vy + vh) * fs + 0.5f);
            vx = x0; vy = y0; vw = std::max(1.0f, x1 - x0); vh = std::max(1.0f, y1 - y0);
        }
    }
    glViewport(GLint(vx), GLint(vy), GLsizei(vw), GLsizei(vh));
    glDepthRangef(r.viewport[4], r.viewport[5]);
    glEnable(GL_SCISSOR_TEST);
    g_applied_vp[0] = GLint(vx); g_applied_vp[1] = GLint(vy); g_applied_vp[2] = GLint(vw); g_applied_vp[3] = GLint(vh);
    g_applied_dr[0] = std::clamp(r.viewport[4], 0.0f, 1.0f); g_applied_dr[1] = std::clamp(r.viewport[5], 0.0f, 1.0f);
    const GLsizei full_w = GLsizei(sc_map(int32_t(dt.rt_w), dt.sn)), full_h = GLsizei(sc_map(int32_t(dt.rt_h), dt.sn));
    if (r.scissor[2] && r.scissor[3]) {
        const int sx0 = int(r.scissor[0] * dt.msx), sy0 = int(r.scissor[1] * dt.msy);
        const int sx1 = sx0 + int(r.scissor[2] * dt.msx), sy1 = sy0 + int(r.scissor[3] * dt.msy);
        const int X0 = sc_map(sx0, dt.sn), Y0 = sc_map(sy0, dt.sn);
        glScissor(X0, Y0, sc_map(sx1, dt.sn) - X0, sc_map(sy1, dt.sn) - Y0);
        g_applied_sc[0] = X0; g_applied_sc[1] = Y0; g_applied_sc[2] = sc_map(sx1, dt.sn) - X0; g_applied_sc[3] = sc_map(sy1, dt.sn) - Y0;
    } else {
        glScissor(0, 0, full_w, full_h);
        g_applied_sc[0] = 0; g_applied_sc[1] = 0; g_applied_sc[2] = full_w; g_applied_sc[3] = full_h;
    }
    if (gl_dbg() == 1 || gl_dbg() == 2) {
        glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_CULL_FACE);
        for (uint32_t i = 0; i < 4; ++i) { glDisablei(GL_BLEND, i); glColorMaski(i, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); }
        glScissor(0, 0, full_w, full_h);
        g_applied_sc[0] = 0; g_applied_sc[1] = 0; g_applied_sc[2] = full_w; g_applied_sc[3] = full_h;
    }
}

// Build 214: the game's EDRAM clear rectangles (r.clear_quad, read at record time in kernel_stubs.cpp) as glClearBuffer under a
// scissor of the pixels the rectangle covers, after apply_state set everything else. Gameplay 11 (console, handheld): ~12 such draws a
// level frame, 2.2-3.5 ms of GPU ([GLGPU] rects), each rasterising a whole depth/stencil target; a clear also lets the driver use its
// fast clear. Only when the draw's outcome is a clear: no pixel shader (colour masked), no culling, no polygon offset, depth test
// always passing, stencil test always passing with REPLACE on pass (both faces). Window rows as glClipControl(GL_UPPER_LEFT) maps
// them; pixel centres inside the rectangle are covered. LSWTCS_GLCLEARQUAD=0: drawn as before.
uint64_t g_clearquad_done = 0, g_clearquad_refused = 0, g_clearquad_empty = 0;
bool clear_quad_issue(const LswGpuDrawRec& r, const float* ndc) {   // ndc: the system block's ndc_scale (0-2) and ndc_offset (4-6)
    static const bool on = env_on("LSWTCS_GLCLEARQUAD", true);
    static const bool write_without_test = env_on("LSWTCS_ZWRITE_NOTEST", false);
    if (!on || !r.clear_quad || gl_dbg() != 0) return false;
    const uint32_t dc = r.depthcontrol;
    const bool zen = (dc >> 1) & 1, zwr = zen && ((dc >> 2) & 1), st = dc & 1;
    auto refuse = [] { ++g_clearquad_refused; return false; };
    if (r.ps_dxbc || (r.sc_mode_cntl & 3) || r.poly_scale != 0 || r.poly_offset != 0) return refuse();
    if (!zen && ((dc >> 2) & 1) && write_without_test) return refuse();
    if (zen && ((dc >> 4) & 7) != 7) return refuse();   // the depth test must always pass
    auto face_ok = [&](uint32_t sh) { return ((dc >> sh) & 7) == 7 && ((dc >> (sh + 6)) & 7) == 2; };   // ALWAYS, REPLACE on pass
    const GLint ref = GLint(r.stencil_ref & 0xFF);
    const GLuint wmask = (r.stencil_ref >> 16) & 0xFF;
    const bool swr = st && wmask != 0;
    if (swr && (!face_ok(8) || ((dc & 0x80) && !face_ok(20)))) return refuse();
    if (!zwr && !swr) { ++g_clearquad_empty; return true; }   // writes nothing
    GLint vp[4], sc[4]; GLfloat dr[2];
    static const bool glget = env_on("LSWTCS_CLEARQUAD_GLGET", false), check = env_on("LSWTCS_CLEARQUAD_CHECK", false);
    const bool use_glget = glget || g_cq_glget_ab;
    if (use_glget || check) { glGetIntegerv(GL_VIEWPORT, vp); glGetIntegerv(GL_SCISSOR_BOX, sc); glGetFloatv(GL_DEPTH_RANGE, dr); }
    if (check) {
        static uint64_t n = 0, bad = 0;
        ++n;
        const bool same = !memcmp(vp, g_applied_vp, sizeof vp) && !memcmp(sc, g_applied_sc, sizeof sc) && std::fabs(dr[0] - g_applied_dr[0]) < 1e-6f &&
                          std::fabs(dr[1] - g_applied_dr[1]) < 1e-6f;
        if (!same && ++bad <= 20) {
            printf("[CQCHECK] clear quad %llu: GL viewport %d,%d %dx%d scissor %d,%d %dx%d range %.6f..%.6f; shadow %d,%d %dx%d / %d,%d %dx%d / %.6f..%.6f%c",
                   (unsigned long long)n, vp[0], vp[1], vp[2], vp[3], sc[0], sc[1], sc[2], sc[3], dr[0], dr[1], g_applied_vp[0], g_applied_vp[1],
                   g_applied_vp[2], g_applied_vp[3], g_applied_sc[0], g_applied_sc[1], g_applied_sc[2], g_applied_sc[3], g_applied_dr[0], g_applied_dr[1], 10);
            fflush(stdout);
        }
        if ((n & (n - 1)) == 0 && n >= 64) { printf("[CQCHECK] %llu clear quads checked, %llu differ%c", (unsigned long long)n, (unsigned long long)bad, 10); fflush(stdout); }
    }
    if (!use_glget) { memcpy(vp, g_applied_vp, sizeof vp); memcpy(sc, g_applied_sc, sizeof sc); dr[0] = g_applied_dr[0]; dr[1] = g_applied_dr[1]; }
    if (!ndc) return refuse();
    // The VS's NDC: position * ndc_scale + ndc_offset (w = 1). The game's clear vertices are in pixels (-0.5..639.5).
    const float sx = ndc[0], sy = ndc[1], sz = ndc[2], ox = ndc[4], oy = ndc[5], oz = ndc[6];
    const float* q = r.clear_quad_rect;
    const float X0 = float(vp[0]) + (q[0] * sx + ox + 1.0f) * float(vp[2]) * 0.5f, X1 = float(vp[0]) + (q[2] * sx + ox + 1.0f) * float(vp[2]) * 0.5f;
    const float Ya = float(vp[1]) + (1.0f - (q[1] * sy + oy)) * float(vp[3]) * 0.5f, Yb = float(vp[1]) + (1.0f - (q[3] * sy + oy)) * float(vp[3]) * 0.5f;
    const float Y0 = std::min(Ya, Yb), Y1 = std::max(Ya, Yb);
    int x0 = int(std::ceil(X0 - 0.5f)), x1 = int(std::ceil(X1 - 0.5f)), y0 = int(std::ceil(Y0 - 0.5f)), y1 = int(std::ceil(Y1 - 0.5f));
    x0 = std::max(x0, sc[0]); y0 = std::max(y0, sc[1]); x1 = std::min(x1, sc[0] + sc[2]); y1 = std::min(y1, sc[1] + sc[3]);
    static int shown = 0;
    if (shown < 6) {
        ++shown;
        printf("[CLEARQUAD] rect %.4f,%.4f..%.4f,%.4f z %.6f ndc scale %g,%g,%g offset %g,%g,%g | viewport %d,%d %dx%d scissor %d,%d %dx%d range %.3f..%.3f -> pixels %d,%d..%d,%d depth %s stencil %s ref %d mask %02X%c",
               q[0], q[1], q[2], q[3], q[4], sx, sy, sz, ox, oy, oz, vp[0], vp[1], vp[2], vp[3], sc[0], sc[1], sc[2], sc[3], dr[0], dr[1], x0, y0, x1, y1,
               zwr ? "yes" : "no", swr ? "yes" : "no", int(ref), unsigned(wmask), 10);
        fflush(stdout);
    }
    if (x1 <= x0 || y1 <= y0) { ++g_clearquad_empty; return true; }
    const float z = std::clamp(dr[0] + (q[4] * sz + oz) * (dr[1] - dr[0]), 0.0f, 1.0f);
    glScissor(x0, y0, x1 - x0, y1 - y0);
    if (zwr && swr) glClearBufferfi(GL_DEPTH_STENCIL, 0, z, ref);
    else if (zwr) glClearBufferfv(GL_DEPTH, 0, &z);
    else glClearBufferiv(GL_STENCIL, 0, &ref);
    glScissor(sc[0], sc[1], sc[2], sc[3]);   // as apply_state left it (the state cache's key still holds)
    ++g_clearquad_done;
    return true;
}

// Redundant-state cache of the draw loop (the PC's skip of unchanged root bindings, f7032ea / 8c092ce):
// calls whose value is the same as at the previous draw are skipped. Mesa marks state dirty on most of
// them even when nothing changes, and each dirty bit costs revalidation at the next draw. Everything is
// forgotten when g_gl_epoch moves (blits, clears, object creation / deletion). LSWTCS_GLSTATECACHE=0: off.
struct StateKey {   // every input of apply_state
    uint32_t blend[4], color_mask, has_ps, ps_rt_mask, depthcontrol, stencil_ref, sc_mode_cntl, dbg;
    float poly_scale, poly_offset;   // zero unless state O
    float viewport[6];
    uint32_t scissor[4];
    DrawTarget dt;
};
// DIAG: GL state changes actually issued per replay ([GLPROF] "changes"): program, framebuffer, UBO
// range, texture, swizzle, sampler, fixed-function state block, state-cache resets.
uint64_t g_ubo_slot[8];   // binding changes per uniform block ([GLUBO]): which blocks change between draws
enum { SC_PROG, SC_FBO, SC_UBO, SC_TEX, SC_SWZ, SC_SMP, SC_STATE, SC_RESET, SC_N };
uint64_t g_sc_changes[SC_N];
struct GlStateCache {
    static constexpr int kUnits = 32;
    uint64_t epoch = 0;
    GLuint prog = 0, fbo = 0;
    struct Ubo { GLuint buf; GLintptr off; GLsizeiptr size; } ubo[7];
    GLuint tex[kUnits][3], smp[kUnits];
    GLint active = -1;
    std::unordered_map<GLuint, uint32_t> swz;   // texture -> swizzle last set on it
    bool key_valid = false;
    StateKey key;
    void sync() {
        static const bool on = env_on("LSWTCS_GLSTATECACHE", true);
        if (on && epoch == g_gl_epoch) return;
        ++g_sc_changes[SC_RESET];
        epoch = g_gl_epoch;
        prog = fbo = ~0u;
        for (Ubo& u : ubo) u = {~0u, -1, -1};
        memset(tex, 0xFF, sizeof tex);
        memset(smp, 0xFF, sizeof smp);
        active = -1;
        swz.clear();
        key_valid = false;
    }
    void use_program(GLuint p) { if (p != prog) { glUseProgram(p); prog = p; ++g_sc_changes[SC_PROG]; } }
    void bind_fbo(GLuint f) { if (f != fbo) { glBindFramebuffer(GL_FRAMEBUFFER, f); fbo = f; ++g_sc_changes[SC_FBO]; } }
    void bind_ubo(GLuint i, GLuint b, GLintptr off, GLsizeiptr size) {
        Ubo& u = ubo[i];
        if (u.buf == b && u.off == off && u.size == size) return;
        if (g_gpuprof_noubo && u.buf != ~0u) return;   // DIAG (GLGPUSPLIT=2)
        glBindBufferRange(GL_UNIFORM_BUFFER, i, b, off, size);
        u = {b, off, size};
        ++g_sc_changes[SC_UBO];
        if (i < 8) ++g_ubo_slot[i];
    }
    void bind_unit(GLuint unit, GLenum target, GLuint t, GLuint sampler, bool set_swz, uint32_t s) {
        const int ti = target == GL_TEXTURE_CUBE_MAP ? 1 : target == GL_TEXTURE_3D ? 2 : 0;
        const bool tracked = unit < GLuint(kUnits);
        if (g_gpuprof_notex && tracked && tex[unit][ti] != ~0u && smp[unit] != ~0u) return;   // DIAG (GLGPUSPLIT=2)
        auto activate = [&] { if (active != GLint(unit)) { glActiveTexture(GL_TEXTURE0 + unit); active = GLint(unit); } };
        if (!tracked || tex[unit][ti] != t) { activate(); glBindTexture(target, t); if (tracked) tex[unit][ti] = t; ++g_sc_changes[SC_TEX]; }
        if (set_swz) {
            auto it = swz.find(t);
            if (it == swz.end() || it->second != s) { activate(); apply_swizzle(target, s); swz[t] = s; ++g_sc_changes[SC_SWZ]; }
        }
        if (!tracked || smp[unit] != sampler) { glBindSampler(unit, sampler); if (tracked) smp[unit] = sampler; ++g_sc_changes[SC_SMP]; }
    }
};
GlStateCache g_sc;

// Build 238 (7 December 2026): linked programs evicted under memory pressure. Play sessions 1-2 (docked, open world) aborted when the
// heap ran out: each linked program keeps ~495 KB ([HEAPGL] "heap kept per link"), ~870 MB for the ~1750 programs of the open world.
// Every 60 replays, while the heap has less than LSWTCS_GLEVICTMB free (default 400; 0 = off), the programs not looked up for
// LSWTCS_GLEVICTIDLE replays (default 1800, about a minute) are deleted, oldest first, at most 256 per check. A program is held only
// by g_programs (per shader-pointer set), g_prog_ckeys, g_prog_entries and the state cache's bound program; all four forget it, so
// the next draw that needs it hashes its GLSL again and queues it like a new program (a compile wait instead of a crash). Saved
// programs not yet asked for are not built below LSWTCS_GLKEEPMB (default 512, above this floor, so the two do not fight).
uint32_t g_prog_evicted = 0, g_prog_evict_checks = 0;
void evict_programs() {
    static const uint32_t floor_mb = [] { const char* e = getenv("LSWTCS_GLEVICTMB"); return e ? uint32_t(atoi(e)) : 400u; }();
    static const uint64_t idle = [] { const char* e = getenv("LSWTCS_GLEVICTIDLE"); return e ? uint64_t(atoll(e)) : 1800ull; }();
    static uint64_t next = 0;
    if (!floor_mb || g_replays < next) return;
    next = g_replays + 60;
    const uint32_t free_mb = lsw_heap_free_mb();
    if (free_mb >= floor_mb) return;
    ++g_prog_evict_checks;
    std::unordered_map<uint64_t, std::pair<uint64_t, GLuint>> by_ckey;   // content key -> (latest lookup, program)
    for (const auto& kv : g_programs) {
        if (!kv.second.prog) continue;
        auto& b = by_ckey[kv.second.ckey];
        b.first = std::max(b.first, kv.second.used);
        b.second = kv.second.prog;
    }
    std::vector<std::pair<uint64_t, uint64_t>> old;   // (latest lookup, content key)
    for (const auto& kv : by_ckey)
        if (kv.second.first + idle < g_replays) old.emplace_back(kv.second.first, kv.first);
    {   // Build 239: programs built from the saved list at boot that no draw has looked up yet are in g_prog_entries only; they go
        // first (latest lookup 0).
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        for (const auto& kv : g_prog_entries)
            if (kv.second.state == kProgReady && kv.second.prog && !by_ckey.count(kv.first)) {
                by_ckey[kv.first] = {0, kv.second.prog};
                old.emplace_back(0, kv.first);
            }
    }
    if (old.empty()) {
        static uint32_t told = 0;
        if (told++ < 20) { printf("[GLEVICT] replay %llu: heap %u MB free (floor %u), nothing idle for %llu replays among %zu programs\n",
                                  (unsigned long long)g_replays, free_mb, floor_mb, (unsigned long long)idle, by_ckey.size()); fflush(stdout); }
        return;
    }
    std::sort(old.begin(), old.end());
    if (old.size() > 256) old.resize(256);
    std::unordered_set<uint64_t> victims;
    for (const auto& o : old) victims.insert(o.second);
    for (auto it = g_programs.begin(); it != g_programs.end();)
        it = victims.count(it->second.ckey) ? g_programs.erase(it) : std::next(it);
    for (auto it = g_prog_ckeys.begin(); it != g_prog_ckeys.end();)
        it = victims.count(it->second) ? g_prog_ckeys.erase(it) : std::next(it);
    uint32_t n = 0;
    {
        std::lock_guard<std::mutex> lk(g_prog_mtx);
        for (uint64_t ck : victims) {
            const GLuint prog = by_ckey[ck].second;
            auto e = g_prog_entries.find(ck);
            if (e != g_prog_entries.end() && e->second.state != kProgQueued) g_prog_entries.erase(e);
            glDeleteProgram(prog);
            ++n;
        }
    }
    g_sc.prog = ~0u;   // a deleted program's name may come back for a new one: bind again on the next draw
    g_prog_evicted += n;
    printf("[GLEVICT] replay %llu: heap %u MB free (floor %u): %u programs idle since replay %llu..%llu deleted (%u so far), %zu left; "
           "heap now %u MB free\n", (unsigned long long)g_replays, free_mb, floor_mb, n, (unsigned long long)old.front().first,
           (unsigned long long)old.back().first, g_prog_evicted, g_programs.size(), lsw_heap_free_mb());
    fflush(stdout);
}

// ---- EDRAM depth restore (LOTR, 30 Nov 2026; LSWTCS_GLDEPTHRESTORE=0: off) --------------------------------------------------
// The grey band between sky and ground (console gameplay 5-7). Emulator runs 238-240 (LSWTCS_GLRESOLVECPU=1): the scene is right after
// the fog pass (mountains, the distant army, the towers), and the distant-mist ring (pixel shader 4AC0A42C, a 2048x256 DXT5 texture,
// depth LEQUAL) then covers it all, the elves' helmets included. The level draws its G-buffer in two predicated tiles, resolves the depth
// to memory (0x121D3000 rows 0-512, 0x12453000 the rest), and puts it back into EDRAM by drawing it as 32-bit COLOUR at the depth
// buffer's own EDRAM base: #1721 full screen, and #3154 the first 112 rows again after the shadow map (EDRAM base 720, pitch 960)
// overwrote them. On the 360 colour and depth share that memory, so that restores the depth. Here colour and depth are different host
// textures (gl_rt.inc rt_get), so the depth buffer kept only the last tile and "far" above it.
// Such a draw (32-bit colour at the depth's EDRAM base, sampling a depth resolve) now also writes that depth into the host depth buffer,
// within its scissor, from the resolve's host texture (R32F, the depth as the host had it). The colour draw still runs (into a colour
// texture nothing reads). D24S8 only; stencil left as it is. noinline and noexcept, called from an existing block of the draw loop: a
// call that cannot throw adds no block, so the PGO profile of the draw loop keeps matching.
uint64_t g_depth_restores = 0, g_depth_restore_px = 0;
// State i (build 210): the restore on for that state's windows, so a session can compare it in place (the A/B toggle combo).
bool g_depth_restore_ab = false;
bool g_restore_skip_ab = false;   // state 3 (build 219): the restore skips parts already in the stitched composite
const Resolved* depth_resolve_at(uint32_t base) {
    auto it = g_resolved.find(base);
    if (it == g_resolved.end() || it->second.tfmt != 22 || !it->second.t.tex || it->second.t.fmt != kDxgiR32F) return nullptr;
    return &it->second;
}
__attribute__((noinline)) void depth_restore_maybe(const LswGpuFrame& f, const LswGpuDrawRec& r, Rt* drt, GLuint draw_fbo_name) noexcept {
    // Default OFF (run 242): it removes the band (the mountains, the army and the towers show, as in the original), but the depth of field
    // then blurs the whole picture (the 640x360 copy's alpha 1 everywhere): the wrong depth had hidden a second fault in that chain (lead:
    // the 10x5 texture 0E56F000 that CCD62F8B reads from guest memory, which no resolve of the frame writes). On once that is understood.
    // Build 210: run 242 was an emulator picture run, whose resolves go through glReadPixels, and Ryubing returns the depth there with
    // the bytes mixed up (run 311: the ground's depth in repeating bands), so its depth-of-field inputs were wrong anyway. And
    // CCD62F8B uses the 10x5 texture for colour only, not for the blur amount. The console has not tried it yet: state i turns it on.
    // Build 219: state i is in the default A/B state (console gameplay 14: band gone, middle of the picture sharp, speed neutral).
    static const bool on = env_on("LSWTCS_GLDEPTHRESTORE", false);
    if (!(on || g_depth_restore_ab) || !drt || !drt->t.tex || r.edram_mode != 4 || !r.ps_dxbc || !r.ps_tex_count) return;
    const uint32_t cfmt = (r.color_info >> 16) & 0xF;
    if ((r.color_info & 0xFFF) != (r.depth_info & 0xFFF) || (cfmt != 0 && cfmt != 1) || ((r.depth_info >> 16) & 1)) return;
    if (!(r.color_mask & 0xF) || ((r.surf_info >> 16) & 3)) return;   // colour written, 1x surface
    if (size_t(r.cb_fetch_off) + 32 * 6 * 4 > f.arena.size()) return;
    const uint32_t* f6 = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_fetch_off) + size_t(r.ps_tex_fetch[0] & 31) * 6;
    uint32_t base = 0, tfmt = 0, gswz = 0, tw = 0, th = 0, dim = 0;
    if (!lsw_gpu_texture_info(f6, &base, &tfmt, &gswz, &tw, &th, &dim)) return;
    base &= 0x1FFFFFFFu;
    // Run 241: with stitching (state S) this region's resolves go straight into its composite (g_composed, [GLSTITCH]) and the part's own
    // texture keeps an older frame's depth (the mist ring's own depth included, so the band stayed where it was): the composite first.
    const HostTex* comp = nullptr;
    {
        auto cit = g_composed.find(base);
        if (cit != g_composed.end() && cit->second.t.tex && cit->second.t.fmt == kDxgiR32F) comp = &cit->second.t;
    }
    const Resolved* part = comp ? nullptr : depth_resolve_at(base);
    if (!comp && !part) return;
    static GLuint prog = 0;
    static GLint u_off = -1;
    if (!prog) {
        static const char* const kVs =
            "#version 430\nvoid main() { vec2 t = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
            "  gl_Position = vec4(t * 2.0 - 1.0, 0.0, 1.0); }\n";
        static const char* const kFs =
            "#version 430\nlayout(binding = 0) uniform sampler2DArray src;\nuniform ivec2 off;\n"
            "void main() { gl_FragDepth = texelFetch(src, ivec3(ivec2(gl_FragCoord.xy) + off, 0), 0).r; }\n";
        GLuint v = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(v, 1, &kVs, nullptr); glCompileShader(v);
        glShaderSource(fs, 1, &kFs, nullptr); glCompileShader(fs);
        prog = glCreateProgram();
        glAttachShader(prog, v); glAttachShader(prog, fs); glLinkProgram(prog);
        GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { char log[512] = {}; glGetProgramInfoLog(prog, sizeof log, nullptr, log); printf("[DEPTHRESTORE] link failed: %s\n", log); fflush(stdout); }
        u_off = glGetUniformLocation(prog, "off");
    }
    // The draw's scissor (x, y, w, h), else the whole target.
    const int sx0 = r.scissor[2] && r.scissor[3] ? int(r.scissor[0]) : 0, sy0 = r.scissor[2] && r.scissor[3] ? int(r.scissor[1]) : 0;
    const int sx1 = r.scissor[2] && r.scissor[3] ? sx0 + int(r.scissor[2]) : int(drt->t.w), sy1 = r.scissor[2] && r.scissor[3] ? sy0 + int(r.scissor[3]) : int(th ? th : 720);
    ++g_gl_epoch;
    glBindFramebuffer(GL_FRAMEBUFFER, single_fbo(drt->t));
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_CULL_FACE); glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); glDepthMask(GL_TRUE);
    glEnable(GL_SCISSOR_TEST);
    // A1: storage pixels; the source textures (composite, parts) share the target's scale, so a part's row offset maps like an edge.
    const uint32_t ssn = drt->t.sn;
    auto scissor_rows = [ssn](int x0, int y0, int x1, int y1) {
        const int X0 = sc_map(x0, ssn), Y0 = sc_map(y0, ssn);
        glScissor(X0, Y0, sc_map(x1, ssn) - X0, sc_map(y1, ssn) - Y0);
    };
    glViewport(0, 0, GLsizei(drt->t.sw()), GLsizei(drt->t.sh()));
    // The resolve may be in parts, one predicated tile each, the next at the row its predecessor ends (0x12453000 = 0x121D3000 + 512 rows).
    int y = 0;
    uint32_t pbase = base;
    uint64_t px = 0;
    if (comp && sx1 > sx0 && sy1 > sy0) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, comp->tex);
        glUniform2i(u_off, 0, 0);
        scissor_rows(sx0, sy0, sx1, sy1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        px = uint64_t(sx1 - sx0) * uint64_t(sy1 - sy0);
        // Build 211 (emulator runs 314-315, [GLDUMPZ] with the read-back fixed): the stitched composite holds only the first tile (rows
        // 0-512); the second tile's resolve (0x12453000 = the region + 512 rows) is not stitched into it, so rows 512-720 of the restored
        // depth stayed 0. Depth resolves that start inside the region are drawn over it at their row. LSWTCS_GLRESTOREPARTS=0: as before.
        static const bool parts_on = env_on("LSWTCS_GLRESTOREPARTS", true);
        // Build 219 (console gameplay 14, state 1i, [GLDUMPZ]): on the console the second tile's resolve does go straight into the
        // composite (direct), and its own texture keeps the rows of the frame before stitching began: drawn over the composite, rows
        // 512-720 of the restored depth were 0.997 at (640,600) in replays 1,299 and 5,689 alike, against 0.9495 in the G-buffer,
        // so the far blur still blurred the bottom of the picture. State 3: a part whose last resolve went into the composite is
        // skipped (LSWTCS_GLRESTORESKIP=1 always). Not the default: in the emulator (build 219's picture run, resolves through the
        // CPU) the composite's rows 512-720 then read 0 under the far blur, so whether the composite holds them on the console is
        // for gameplay 15's captures (1i against 1i3) to say. Depth 0 there would hide later depth-tested draws in those rows.
        static const bool skip_forced = env_on("LSWTCS_GLRESTORESKIP", false);
        const bool skip_direct = skip_forced || g_restore_skip_ab;
        const uint64_t row_bytes = uint64_t(comp->w) * 4u, region_end = uint64_t(base) + row_bytes * uint64_t(th ? th : 720);
        for (const auto& kv : parts_on ? g_resolved : decltype(g_resolved){}) {
            const Resolved& q = kv.second;
            if (q.direct && skip_direct) continue;   // its rows are in the composite already (state 3)
            if (kv.first <= base || kv.first >= region_end || q.tfmt != 22 || !q.t.tex || q.t.fmt != kDxgiR32F || q.t.w != comp->w) continue;
            if ((uint64_t(kv.first - base) % row_bytes) != 0) continue;
            const int row = int(uint64_t(kv.first - base) / row_bytes);
            const int rows = int(q.vy1 > q.vy0 && q.vy0 != 0xFFFFFFFFu ? q.vy1 : q.t.h);
            const int y0 = std::max(row, sy0), y1 = std::min(row + rows, sy1);
            if (y1 <= y0) continue;
            glBindTexture(GL_TEXTURE_2D_ARRAY, q.t.tex);
            glUniform2i(u_off, 0, -sc_map(row, ssn));
            scissor_rows(sx0, y0, sx1, y1);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            px += uint64_t(sx1 - sx0) * uint64_t(y1 - y0);
        }
    }
    for (int k = 0; k < 4 && part && y < sy1; ++k) {
        const int rows = int(part->vy1 > part->vy0 && part->vy0 != 0xFFFFFFFFu ? part->vy1 : part->t.h);
        const int y0 = std::max(y, sy0), y1 = std::min(y + rows, sy1);
        if (y1 > y0 && sx1 > sx0) {
            glBindTexture(GL_TEXTURE_2D_ARRAY, part->t.tex);
            glUniform2i(u_off, 0, -sc_map(y, ssn));
            scissor_rows(sx0, y0, sx1, y1);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            px += uint64_t(sx1 - sx0) * uint64_t(y1 - y0);
        }
        y += rows;
        pbase += uint32_t(rows) * part->t.w * 4u;
        part = depth_resolve_at(pbase);
    }
    ++g_depth_restores;
    g_depth_restore_px += px;
    if (g_depth_restores <= 4 || (g_depth_restores & (g_depth_restores - 1)) == 0) {
        printf("[DEPTHRESTORE] %llu restores (last: EDRAM base %u from %08X%s, scissor %d,%d..%d,%d, %llu px; total %llu Mpx)%c", (unsigned long long)g_depth_restores,
               r.depth_info & 0xFFF, base, comp ? " (stitched composite)" : "", sx0, sy0, sx1, sy1, (unsigned long long)px, (unsigned long long)(g_depth_restore_px >> 20), 10);
        fflush(stdout);
    }
    // The draw goes on with its own framebuffer; the state cache starts over, so its program, textures and state are set again.
    g_sc.sync();
    g_sc.bind_fbo(draw_fbo_name);
}

GLenum topology(uint32_t d3d) {
    switch (d3d) {
        case 1: return GL_POINTS; case 2: return GL_LINES; case 3: return GL_LINE_STRIP;
        case 5: return GL_TRIANGLE_STRIP; case 10: return GL_LINES_ADJACENCY; default: return GL_TRIANGLES;
    }
}

// ---- replay -----------------------------------------------------------------------------------
void dump_first_program(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs);

// DIAG: GLSL of every shader a captured frame uses, once per shader: sdmc:/lswtcs/capglsl/<key>.vert|frag|geom
// (to compare a hardware capture's shaders with Eden's or the PC's).
// Called for every shader of every draw of the frame: the stat() this did on the SD card each time was most of a light
// capture's 13-15 s (run 6), so what was written is remembered here and the writes leave this thread.
void dump_capture_glsl(const LswGlShader* s) {
    if (!s || s->glsl.empty()) return;
    static std::unordered_set<uint64_t> written;
    if (!written.insert(s->key).second) return;
    static char dir[80];
    if (!dir[0]) { lsw_log_path(dir, sizeof dir, "capglsl"); mkdir(dir, 0777); }
    static const char* const kExt[3] = {"vert", "frag", "geom"};
    char path[112];
    snprintf(path, sizeof path, "%s/%016llX.%s", dir, (unsigned long long)s->key, kExt[s->stage < 3 ? s->stage : 0]);
    auto write_file = [p = std::string(path), s] {   // the shader lives as long as the process
        if (FILE* f = fopen(p.c_str(), "wb")) { fwrite(s->glsl.data(), 1, s->glsl.size(), f); fclose(f); }
    };
    if (!lsw_bg_submit(s->glsl.size(), write_file)) { printf("[CAPSAVE] skipped %s: the queue is full\n", path); fflush(stdout); }
}

// What present_frame shows: a resolve target / render target (top-down rows) or the scene FBO.
// w, h: the picture in guest pixels; sw, sh: its GL storage (smaller under A1's scale, present_frame scales it up).
struct PresentSrc { GLuint fbo = 0; uint32_t w = kSceneW, h = kSceneH, sw = kSceneW, sh = kSceneH; };
PresentSrc present_of(const HostTex& t, uint32_t w, uint32_t h) {
    return {single_fbo(t), w, h, uint32_t(sc_map(int32_t(w), t.sn)), uint32_t(sc_map(int32_t(h), t.sn))};
}
HostTex g_last_good;          // last complete frame (shown while a frame is held for compiling programs)

// A1: reads a w x h picture whose storage in `fbo` is sw x sh, scaled up as present_frame shows it (bilinear), into out (RGBA8).
// The storage is read as it is and scaled up on the CPU: on Ryubing a framebuffer blit of a render target reads a stale, cropped
// picture (open problem 2), and the first version (a GPU blit, then the read) dumped the emulator's 320-column crop (run 353).
void read_rgba8_shown(GLuint fbo, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h, uint8_t* out) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (sw == w && sh == h) { glReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, out); return; }
    static std::vector<uint8_t> src;
    src.resize(size_t(sw) * sh * 4);
    // Twice after a finish, as the CPU resolve path: run 354's first dump of the frame came back all zero and each later one
    // looked like the one before (Mesa glthread handing back the previous read, run 206).
    glFinish();
    glReadPixels(0, 0, GLsizei(sw), GLsizei(sh), GL_RGBA, GL_UNSIGNED_BYTE, src.data());
    glFinish();
    glReadPixels(0, 0, GLsizei(sw), GLsizei(sh), GL_RGBA, GL_UNSIGNED_BYTE, src.data());
    const float fx = float(sw) / float(w), fy = float(sh) / float(h);
    for (uint32_t y = 0; y < h; ++y) {
        const float v = std::max(0.0f, (float(y) + 0.5f) * fy - 0.5f);
        const uint32_t y0 = std::min(uint32_t(v), sh - 1), y1 = std::min(y0 + 1, sh - 1);
        const float b = v - float(y0);
        for (uint32_t x = 0; x < w; ++x) {
            const float u = std::max(0.0f, (float(x) + 0.5f) * fx - 0.5f);
            const uint32_t x0 = std::min(uint32_t(u), sw - 1), x1 = std::min(x0 + 1, sw - 1);
            const float a = u - float(x0);
            const uint8_t* p00 = &src[(size_t(y0) * sw + x0) * 4];
            const uint8_t* p01 = &src[(size_t(y0) * sw + x1) * 4];
            const uint8_t* p10 = &src[(size_t(y1) * sw + x0) * 4];
            const uint8_t* p11 = &src[(size_t(y1) * sw + x1) * 4];
            uint8_t* o = &out[(size_t(y) * w + x) * 4];
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p01[c] - p00[c]) * a, bot = p10[c] + (p11[c] - p10[c]) * a;
                o[c] = uint8_t(top + (bot - top) * b + 0.5f);
            }
        }
    }
}

// ---- A1: change of the internal resolution scale (build 223; docs/08-plan-30fps-handheld.md) -------------------------------------
// Between frames, every scene texture (render targets, resolve targets, composites, sized views) is copied into new storage at the new
// scale (nearest) and the old one freed, so content the game drew once (a snapshot, a texture rendered at load) survives the change.
// A handed-over destination becomes a plain texture; spare storages and their views are freed; the stitch regions keep (guest units).
HostTex rescaled_copy(const HostTex& t, uint32_t sn) {
    HostTex n = host_tex_create(t.w, t.h, t.fmt, sn);
    const GLuint rf = single_fbo(t), df = single_fbo(n);
    glDisable(GL_SCISSOR_TEST);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, df);
    const GLbitfield mask = t.fmt == kDxgiD32S8 ? GLbitfield(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT) : GLbitfield(GL_COLOR_BUFFER_BIT);
    glBlitFramebuffer(0, 0, GLint(t.sw()), GLint(t.sh()), 0, 0, GLint(n.sw()), GLint(n.sh()), mask, GL_NEAREST);
    glEnable(GL_SCISSOR_TEST);
    return n;
}
uint64_t g_scene_rescales = 0;
void scene_rescale(uint32_t sn) {
    const uint32_t old = g_res_sn;
    const uint64_t t0 = gp_now();
    // Nouveau frees a deleted texture's memory only once the GPU is past it, so without a wait the old and the new storage would both
    // be held until the end (run 355: up to 288 MB of targets at full size, ~390 MB free on the console in the level): a glFinish
    // after every 64 MB of new storage keeps the extra to about that much.
    uint64_t since_wait = 0;
    auto swap_in = [sn, &since_wait](HostTex& t) {
        if (!t.tex) return;
        HostTex n = rescaled_copy(t, sn);
        host_tex_free(t);
        t = n;
        since_wait += uint64_t(n.sw()) * n.sh() * 8;   // an upper bound per pixel (RGBA16, D32S8)
        if (since_wait >= (64ull << 20)) { glFinish(); since_wait = 0; }
    };
    for (auto& kv : g_rts) swap_in(kv.second.t);
    for (auto& kv : g_resolved) {
        Resolved& r = kv.second;
        if (!r.t.tex) continue;
        if (r.handed) {   // a view of a target's storage: copied out, the storage goes to the spares (freed below)
            HostTex n = rescaled_copy(r.t, sn);
            resolved_free_tex(r);
            r.t = n;
        } else {
            swap_in(r.t);
        }
    }
    for (auto& kv : g_composed) {   // build 235: a composite can hold a target's storage too (region_finish)
        Resolved& r = kv.second;
        if (!r.t.tex) continue;
        if (r.handed) { HostTex n = rescaled_copy(r.t, sn); resolved_free_tex(r); r.t = n; }
        else swap_in(r.t);
    }
    for (auto& kv : g_views) swap_in(kv.second.t);
    for (auto& kv : g_storage_views) { forget_fbos_of(kv.second); glDeleteTextures(1, &kv.second); }
    g_storage_views.clear();
    for (HostTex& t : g_spare_storage) host_tex_free(t);
    g_spare_storage.clear();
    host_tex_free(g_last_good);
    for (auto& kv : g_cube2d) if (kv.second) glDeleteTextures(1, &kv.second);   // keyed by texture names, some of which were just freed
    g_cube2d.clear();
    g_res_sn = sn;
    ++g_src_epoch;
    ++g_gl_epoch;
    ++g_scene_rescales;
    printf("[RESSCALE] replay %llu: scene targets at %u/16 of each side (was %u/16): 1280x720 drawn as %dx%d; %zu render targets, %zu resolve "
           "targets, %zu composites, %zu views copied in %.1f ms (CPU); %llu MB in targets%c", (unsigned long long)g_replays, sn, old,
           sc_map(1280, sn), sc_map(720, sn), g_rts.size(), g_resolved.size(), g_composed.size(), g_views.size(), (gp_now() - t0) / 1e6,
           (unsigned long long)(g_rt_bytes >> 20), 10);
    fflush(stdout);
}
// The scale wanted for the next replay: an A/B letter (ab_cycle_tick: 8 = 14/16, 6 = 12/16, 9 = 10/16), else LSWTCS_RESSCALE (a fraction,
// 0.5-1.0, taken to the nearest sixteenth), else full size. Called before each replay on the render thread.
uint32_t g_res_sn_ab = 0;
void res_scale_tick() {
    static const uint32_t env_sn = [] {
        const char* e = getenv("LSWTCS_RESSCALE");
        if (!e || !*e) return 16u;
        return uint32_t(std::clamp(int(atof(e) * 16.0 + 0.5), 8, 16));
    }();
    const uint32_t want = g_res_sn_ab ? g_res_sn_ab : env_sn;
    if (want != g_res_sn) scene_rescale(want);
}
uint64_t g_frames_held = 0;
uint64_t g_stall_replay = 0;  // DIAG (LSWTCS_STALLSHOTS): last replay that took 1 s or more

// Arena (constants + indices) -> one buffer, bound as UBO ranges and as the index buffer. A ring of
// three fixed buffers, reallocated only when a frame needs more: orphaning one buffer every frame
// (glBufferData) ran Eden out of GPU address space in the hub.
// Writes never let nouveau synchronise: switch-libdrm's nouveau_bo_wait kicks the pushbuffer if the
// buffer is in it and then blocks on its fence, so any synchronised write (glBufferSubData, a plain
// map) into a buffer the GPU touched recently costs a submit plus a wait for the GPU. That hidden
// per-frame glFinish cost 12-13 ms of a 30 ms hub replay in Eden (2026-10-07, [GLPROF] upload/shm).
// Instead the slot is written through an unsynchronised map (bo_map with no access flags: no kick, no
// wait) and the render thread itself waits on the fence placed after that slot's replay, three replays
// back ([GLPROF] fwait = time the GPU really is behind). LSWTCS_GLUPMODE: 0 = glBufferSubData (old),
// 1 = unsynchronised map (default), 2 = persistent coherent map (glBufferStorage; in Eden its CPU
// mapping is unmapped memory: 20k "Unmapped Write8" in eden_log and the render thread crawls).
struct ArenaSlot { GLuint buf = 0; GLsizeiptr cap = 0; uint8_t* map = nullptr; GLsync fence = nullptr; };
ArenaSlot g_ring[3];
uint32_t g_ring_i = 0;
bool g_ring_written = false;   // the current slot was written by this replay: fence it afterwards
bool g_ring_piped = false;     // ... by the glthread worker (LSWTCS_GLPIPE): fence it there too

// LSWTCS_GLPIPE (default OFF; =1 with glthread on). Hardware 2026-10-09: GPU-bound, so it gained little (frame median
// 39.7 -> 35.8 ms, p90 unchanged), added a frame of input latency the user noticed, and the render thread then just
// waited on a full glthread queue. Worth retrying once the GPU cost is down. glFenceSync, glClientWaitSync, glMapBufferRange and
// eglSwapBuffers each make the render thread wait until glthread's worker has executed everything recorded so far
// (Eden 2026-10-09: ~3.2 ms per replay, all in the two glFenceSync calls; hardware ~6.7 ms "other"). With the
// pipeline those run on the worker instead, queued in order with the GL commands (lsw_glthread_call, switch-mesa
// mesa_glthread_edits.py): the render thread records replay N+1 while the worker executes replay N. Only the worker
// touches g_ring[].fence then, and the render thread waits (RP_PIPE) before the next replay until the worker has
// done the previous upload (f.arena is about to be handed back to the guest) and at most one swap is outstanding.
extern "C" int lsw_glthread_call(void (*fn)(void*), void* arg);
extern "C" EGLBoolean lsw_egl_swap_buffers_worker(EGLDisplay dpy, EGLSurface surface);
bool g_glpipe = false;
// Build 234, A/B state $: the pipeline per state (the render loop switches between replays; turning it off first waits until the
// worker has run everything queued, swaps included). Gameplay 24 (233p): the render thread's replay was 38 ms of wall a frame with
// 19 ms of CPU, 9.3 ms of it in arena_fence's glFenceSync waiting for the worker to finish the frame; the frame was 45 ms and the
// render thread its third chain beside the main thread and the GPU. One frame more of input latency while on.
bool g_glpipe_ok = false, g_glpipe_env = false, g_glpipe_ab = false;
std::mutex g_pipe_mtx;
std::condition_variable g_pipe_cv;
uint64_t g_pipe_up_done = 0, g_pipe_swap_done = 0;   // worker progress (under g_pipe_mtx)
uint64_t g_pipe_up_queued = 0, g_pipe_swap_queued = 0;   // render thread only
struct ArenaJob { uint32_t slot; GLsizeiptr size, new_cap; const uint8_t* data; uint64_t seq; };
ArenaJob g_arena_job[3];

// glthread worker: the arena upload of one replay (fence wait for the slot, realloc, unsynchronised map + copy).
void arena_job_run(void* p) {
    const ArenaJob& j = *static_cast<const ArenaJob*>(p);
    ArenaSlot& s = g_ring[j.slot];
    if (s.fence) {
        RpScope rp(RP_FWAIT);
        glClientWaitSync(s.fence, GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(2000000000));
        glDeleteSync(s.fence);
        s.fence = nullptr;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, s.buf);
    if (j.new_cap) glBufferData(GL_UNIFORM_BUFFER, j.new_cap, nullptr, GL_DYNAMIC_DRAW);
    if (j.size) {
        if (void* m = glMapBufferRange(GL_UNIFORM_BUFFER, 0, j.size,
                                       GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT)) {
            memcpy(m, j.data, size_t(j.size));
            glUnmapBuffer(GL_UNIFORM_BUFFER);
        } else {
            glBufferSubData(GL_UNIFORM_BUFFER, 0, j.size, j.data);
        }
    }
    { std::lock_guard<std::mutex> lk(g_pipe_mtx); g_pipe_up_done = j.seq; }
    g_pipe_cv.notify_all();
}

// glthread worker: fence after the replay that wrote ring slot *p.
void arena_fence_job(void* p) {
    g_ring[*static_cast<const uint32_t*>(p)].fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

// 5 (build 220): the arena copy of the default upload (unsynchronised map) on a helper thread, while the render thread plans the
// frame. Console gameplay 15 (219p, handheld, level): both came before the first draw of every replay, upload 4.2 ms (memcpy of
// ~7.5 MB into the map at ~2 GB/s, [GLUPLOAD]) and plan 6.8 ms ([GLPROF]), while the GPU had probably run out of work (gpu_load
// ~81 %, GPU 42-44 ms against a 48-52 ms replay). The render thread maps the slot, the helper copies, the plan runs meanwhile, and
// arena_copy_finish waits for the copy and unmaps before any GL command reads the arena: the prelude's shared-memory copies
// (glCopyBufferSubData from a mapped buffer is an error) wait for it too. Nothing writes f.arena during the plan.
// The helper is pinned to core 2 at 0x2C, like the texture decode helper there: the glthread worker's core, idle while the
// render thread plans (the swap before has drained it). Not with LSWTCS_GLPIPE, whose upload runs on the worker.
bool g_arena_async_ab = false;
struct ArenaCopy {
    std::mutex m;
    std::condition_variable cv, done_cv;
    uint8_t* dst = nullptr;
    const uint8_t* src = nullptr;
    size_t n = 0;
    uint64_t gen = 0, done = 0;
};
ArenaCopy g_acopy;
GLuint g_acopy_buf = 0;        // the mapped slot buffer, unmapped by arena_copy_finish
bool g_acopy_pending = false;  // render thread only
void arena_copy_helper() {
    lsw_prof_register("arena_copy", -1);
    pin_to_core(2, "arena copy helper");
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2C);
    uint64_t seen = 0;
    for (;;) {
        uint8_t* d;
        const uint8_t* s;
        size_t n;
        {
            std::unique_lock<std::mutex> lk(g_acopy.m);
            g_acopy.cv.wait(lk, [&] { return g_acopy.gen != seen; });
            seen = g_acopy.gen;
            d = g_acopy.dst; s = g_acopy.src; n = g_acopy.n;
        }
        memcpy(d, s, n);
        {
            std::lock_guard<std::mutex> lk(g_acopy.m);
            g_acopy.done = seen;
        }
        g_acopy.done_cv.notify_all();
    }
}
void arena_copy_start(uint8_t* dst, const uint8_t* src, size_t n, GLuint buf) {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(arena_copy_helper).detach(); });
    {
        std::lock_guard<std::mutex> lk(g_acopy.m);
        g_acopy.dst = dst; g_acopy.src = src; g_acopy.n = n;
        ++g_acopy.gen;
    }
    g_acopy.cv.notify_one();
    g_acopy_buf = buf;
    g_acopy_pending = true;
}
// Waits for the helper's copy and unmaps the slot; a no-op when no copy is pending. Leaves the slot bound to GL_UNIFORM_BUFFER,
// as arena_upload's own path does.
uint64_t g_acopy_wait_ns = 0, g_acopy_n = 0;   // DIAG: render-thread wait for the helper ([ARENACOPY])
void arena_copy_finish() {
    if (!g_acopy_pending) return;
    g_acopy_pending = false;
    {
        RpScope rp(RP_UPLOAD);
        const uint64_t t0 = gp_now();
        std::unique_lock<std::mutex> lk(g_acopy.m);
        g_acopy.done_cv.wait(lk, [] { return g_acopy.done == g_acopy.gen; });
        g_acopy_wait_ns += gp_now() - t0;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, g_acopy_buf);
    glUnmapBuffer(GL_UNIFORM_BUFFER);
    if (++g_acopy_n == 300) {
        printf("[ARENACOPY] state 5: the render thread waited %.2f ms a replay for the helper's arena copy (300 replays)\n",
               g_acopy_wait_ns / 1e6 / double(g_acopy_n));
        fflush(stdout);
        g_acopy_wait_ns = g_acopy_n = 0;
    }
}

void arena_upload(const LswGpuFrame& f) {
    static const int mode = [] {
        const char* e = getenv("LSWTCS_GLUPMODE");
        int m = e ? atoi(e) : 1;
        if (m == 2 && !p_glBufferStorage) m = 1;
        static const char* const kName[3] = {"glBufferSubData", "unsynchronised map", "persistent coherent map"};
        printf("[GL] arena ring: %s\n", kName[m < 0 || m > 2 ? 0 : m]);
        return m;
    }();
    const GLsizeiptr need = GLsizeiptr(f.arena.size()) + 256;
    g_ring_i = (g_ring_i + 1) % 3;
    ArenaSlot& s = g_ring[g_ring_i];
    if (g_glpipe && mode == 1) {   // the upload itself runs on the glthread worker (arena_job_run)
        RpScope rp(RP_UPLOAD);
        if (!s.buf) glGenBuffers(1, &s.buf);   // returns names: a worker sync, once per slot
        glBindBuffer(GL_UNIFORM_BUFFER, s.buf);
        GLsizeiptr new_cap = 0;
        if (need > s.cap) {
            ++g_gl_epoch;
            new_cap = std::max<GLsizeiptr>(need + need / 2, GLsizeiptr(4) << 20);
            s.cap = new_cap;
        }
        g_arena_job[g_ring_i] = {g_ring_i, GLsizeiptr(f.arena.size()), new_cap, f.arena.data(), ++g_pipe_up_queued};
        lsw_glthread_call(arena_job_run, &g_arena_job[g_ring_i]);
        g_ring_written = g_ring_piped = true;
        g_arena = s.buf;
        g_arena_cap = g_ring[0].cap + g_ring[1].cap + g_ring[2].cap;
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_arena);   // indices live in the arena too (VAO state)
        return;
    }
    if (s.fence) {
        RpScope rp(RP_FWAIT);
        glClientWaitSync(s.fence, GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(2000000000));
        glDeleteSync(s.fence);
        s.fence = nullptr;
    }
    RpScope rp(RP_UPLOAD);
    if (!s.buf) glGenBuffers(1, &s.buf);
    glBindBuffer(GL_UNIFORM_BUFFER, s.buf);
    if (need > s.cap) {
        ++g_gl_epoch;
        const GLsizeiptr cap = std::max<GLsizeiptr>(need + need / 2, GLsizeiptr(4) << 20);
        if (mode == 2) {   // immutable storage: replace the buffer
            glDeleteBuffers(1, &s.buf);
            glGenBuffers(1, &s.buf);
            glBindBuffer(GL_UNIFORM_BUFFER, s.buf);
            const GLbitfield map_flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            p_glBufferStorage(GL_UNIFORM_BUFFER, cap, nullptr, map_flags | GL_DYNAMIC_STORAGE_BIT);
            s.map = static_cast<uint8_t*>(glMapBufferRange(GL_UNIFORM_BUFFER, 0, cap, map_flags));
            if (!s.map) printf("[GL] arena slot %u: persistent map failed (0x%X), using glBufferSubData\n", g_ring_i, glGetError());
        } else {
            glBufferData(GL_UNIFORM_BUFFER, cap, nullptr, GL_DYNAMIC_DRAW);
        }
        s.cap = cap;
    }
    const GLsizeiptr size = GLsizeiptr(f.arena.size());
    bool written = false;
    if (s.map) {
        memcpy(s.map, f.arena.data(), f.arena.size());
        written = true;
    } else if (mode == 1 && size) {
        static uint64_t t_map = 0, t_copy = 0, t_unmap = 0, n = 0;   // DIAG: split of the upload
        const uint64_t t0 = gp_now();
        void* p = glMapBufferRange(GL_UNIFORM_BUFFER, 0, size, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
        if (p && g_arena_async_ab) {   // state 5: the helper copies; arena_copy_finish unmaps
            arena_copy_start(static_cast<uint8_t*>(p), f.arena.data(), f.arena.size(), s.buf);
            written = true;
            p = nullptr;
        }
        if (p) {
            const uint64_t t1 = gp_now();
            memcpy(p, f.arena.data(), f.arena.size());
            const uint64_t t2 = gp_now();
            glUnmapBuffer(GL_UNIFORM_BUFFER);
            t_map += t1 - t0; t_copy += t2 - t1; t_unmap += gp_now() - t2;
            written = true;
            if (++n == 300) {
                // DIAG: arena bytes by block kind (unique offsets) for this frame.
                std::unordered_map<uint32_t, uint32_t> seen[7];
                for (const LswGpuDrawRec& r : f.draws) {
                    if (r.kind != 0) continue;
                    seen[0].emplace(r.cb_sys_off, r.cb_sys_size);
                    seen[1].emplace(r.cb_vsf_off, r.cb_vsf_size);
                    seen[2].emplace(r.cb_psf_off, r.cb_psf_size);
                    seen[3].emplace(r.cb_bool_off, 160u);
                    seen[4].emplace(r.cb_fetch_off, 768u);
                    if (r.ib_count && !r.ib_shm) seen[5].emplace(r.ib_off, r.ib_count * (r.ib_32bit ? 4u : 2u));
                    for (uint32_t k = 0; k < r.range_count; ++k) {
                        const LswGpuRange& rg = f.ranges[r.first_range + k];
                        if (rg.arena_off != kLswRangeResident) seen[6].emplace(rg.arena_off, rg.size);
                    }
                }
                static const char* const kKind[7] = {"sys", "vsf", "psf", "bool", "fetch", "index", "vtx"};
                char line[256]; int len = 0;
                for (int k = 0; k < 7; ++k) {
                    uint64_t bytes = 0;
                    for (const auto& kv : seen[k]) bytes += kv.second;
                    len += snprintf(line + len, sizeof line - len, " %s=%zux/%lluKB", kKind[k], seen[k].size(),
                                    (unsigned long long)(bytes >> 10));
                }
                printf("[GLARENA] %zu draws:%s\n", f.draws.size(), line);
                printf("[GLUPLOAD] per replay: map=%.2fms memcpy=%.2fms unmap=%.2fms (%zu KB, map %p)\n", t_map / 1e6 / n,
                       t_copy / 1e6 / n, t_unmap / 1e6 / n, f.arena.size() / 1024, p);
                fflush(stdout);
                t_map = t_copy = t_unmap = n = 0;
            }
        }
    }
    if (!written) glBufferSubData(GL_UNIFORM_BUFFER, 0, size, f.arena.data());
    g_ring_written = mode != 0;
    g_ring_piped = false;
    g_arena = s.buf;
    g_arena_cap = g_ring[0].cap + g_ring[1].cap + g_ring[2].cap;
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_arena);   // indices live in the arena too (VAO state)
}

// After a replay: fence the arena slot it wrote (mapped modes).
void arena_fence() {
    if (!g_ring_written) return;
    g_ring_written = false;
    if (g_ring_piped) {
        static const uint32_t kSlot[3] = {0, 1, 2};
        lsw_glthread_call(arena_fence_job, const_cast<uint32_t*>(&kSlot[g_ring_i]));
        return;
    }
    g_ring[g_ring_i].fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

// Host render-target key of a guest colour / depth surface (as rt_get), without creating the target.
uint64_t rt_key(bool depth, uint32_t surf_info, uint32_t info) {
    uint32_t sx, sy;
    msaa_scale(surf_info, sx, sy);
    const uint32_t w = (surf_info & 0x3FFF) * sx;
    const uint32_t fmt = depth ? uint32_t(kDxgiD32S8) : rt_color_format((info >> 16) & 0xF);
    return (uint64_t(depth) << 63) | (uint64_t(info & 0xFFF) << 40) | (uint64_t(w) << 16) | uint64_t(fmt);
}
// Colour targets a draw writes (bit i = RT i), as the draw loop decides.
uint32_t draw_color_targets(const LswGpuDrawRec& r) {
    if (!(r.edram_mode == 4 && r.ps_dxbc)) return 0;
    const uint32_t psm = r.ps_rt_mask ? r.ps_rt_mask : 1u;
    uint32_t want = 0;
    for (uint32_t i = 0; i < 4; ++i) if ((psm & (1u << i)) && ((r.color_mask >> (4 * i)) & 0xF)) want |= 1u << i;
    if (!want && (r.color_mask & 0xF)) want = 1u;
    return want;
}
// Marks dead work in a recorded frame (see dest_dead): resolves whose destination is dead (2), and draws
// that write a single colour target whose next use is such a resolve that also clears it, with a depth
// target nothing in the frame reads (1).
// Content key of a draw: shaders, constant / index CONTENTS (each draw gets its own arena copy, so offsets differ),
// geometry uploads and fixed state. Only tile-patched system fields, viewport Y
// and scissor may differ. Ranges are upload deltas, not complete vertex spans:
// equality here does not validate the recorder's earlier walk-time input reuse.
// Zero means uncheckable and must never authorize a merge.
// Split in two for the plan: a walk-time copy (tile_repeat) differs from its source only in the tile part, so the base
// of its source stands for its own and its constants and geometry are not hashed again (run 6: up to 8 ms per replay).
// Build 245 (7 December 2026): plan_untile hashed every draw's constant blocks, index data and vertex ranges anew. Console 242p
// (open world, handheld): RP_PLAN 12.5 ms of the render thread's 47.5 ms replay; hwprof: plan_untile 15.5 % of the render thread's
// samples, 55 % of that in XXH3 and lsw_gl_tile_system_key. A taken frame's arena does not change, and the recorder shares one copy
// between draws whose data matched, so one hash per distinct (offset, size) a frame serves every draw that points there; the draw's
// key mixes that 64-bit hash instead of the bytes (keys are only compared within the frame).
// [KEYMEMO] every 600 replays: lookups, hits, bytes not hashed again.
// Build 246: OFF by default. Console 245p (open world, handheld, 8,500-11,000 draws): 52 % of lookups hit, yet RP_PLAN was the
// same with and without it (18.4 against 18.3 ms at 8,483 draws, 24.4 against 24.1 at 11,160) and hashing stayed ~10.5 % of the
// render thread's samples in both (the memo's own lookups took what the hashes saved). LSWTCS_GLKEYMEMO=1 or state letter '`'
// turns it on (before build 246 the letter turned it off).
namespace {
struct KeyMemoEnt { uint64_t key; uint64_t h; uint32_t gen; };
constexpr uint32_t kKeyMemoSize = 1u << 14;
KeyMemoEnt g_km[kKeyMemoSize];
uint32_t g_km_gen = 1;
uint64_t g_km_serial = ~0ull, g_km_lookups = 0, g_km_hits = 0, g_km_saved = 0;
bool g_km_ab_on = false;   // state letter '`' (A/B, build 246): the memo on
bool key_memo_on() {
    static const bool on = [] { const char* e = getenv("LSWTCS_GLKEYMEMO"); return e && e[0] == '1'; }();
    return on || g_km_ab_on;
}
void key_memo_frame(const LswGpuFrame& f) {
    if (f.serial == g_km_serial) return;
    g_km_serial = f.serial;
    if (++g_km_gen == 0) { memset(g_km, 0, sizeof g_km); g_km_gen = 1; }
    static uint64_t last = 0;
    if (g_replays - last >= 600 && g_km_lookups) {
        last = g_replays;
        printf("[KEYMEMO] replay %llu: %llu lookups, %llu hits (%.1f %%), %.1f MB not hashed again\n", (unsigned long long)g_replays,
               (unsigned long long)g_km_lookups, (unsigned long long)g_km_hits, 100.0 * g_km_hits / g_km_lookups, g_km_saved / 1048576.0);
        g_km_lookups = g_km_hits = g_km_saved = 0;
    }
}
// key: the range (offset, size) or, for the system block, its offset with a tag bit; make() hashes on a miss.
template <class Make> uint64_t key_memo(uint64_t key, uint64_t bytes, Make make) {
    ++g_km_lookups;
    KeyMemoEnt& e = g_km[(key * 0x9E3779B97F4A7C15ull) >> 50];
    if (e.gen == g_km_gen && e.key == key) { ++g_km_hits; g_km_saved += bytes; return e.h; }
    e.key = key; e.gen = g_km_gen; e.h = make();
    return e.h;
}
}  // namespace
uint64_t draw_base_key(const LswGpuFrame& f, const LswGpuDrawRec& r, bool range_data = true) {
    if (uint64_t(r.first_range) + r.range_count > f.ranges.size() ||
        r.ps_tex_count > 32 || r.vs_tex_count > 32 || r.ps_smp_count > 32 || r.vs_smp_count > 32) return 0;
    uint64_t k = XXH3_64bits(&r.vs_key, sizeof r.vs_key) ^ (r.ps_key * 0x9E3779B97F4A7C15ull);
    const uint32_t parts[] = {r.ib_count, r.ib_shm, r.ib_shm ? r.ib_off : 0u, r.vertex_count, r.surf_info,
        r.color_info, r.depth_info, range_data ? r.range_count : 0u, r.blendcontrol, r.depthcontrol, r.topology, r.ib_32bit,
        r.edram_mode, r.color_mask, r.sc_mode_cntl, r.stencil_ref, r.stencil_ref_bf, r.ps_rt_mask,
        r.ps_writes_depth, r.gs_type, r.vs_size, r.ps_size, r.gs_size, r.cb_vsf_size, r.cb_psf_size,
        r.ps_tex_count, r.vs_tex_count, r.ps_smp_count, r.vs_smp_count};
    k = XXH3_64bits_withSeed(parts, sizeof parts, k);
    const uintptr_t shaders[] = {reinterpret_cast<uintptr_t>(r.vs_dxbc), reinterpret_cast<uintptr_t>(r.ps_dxbc),
                                 reinterpret_cast<uintptr_t>(r.gs_dxbc)};
    k = XXH3_64bits_withSeed(shaders, sizeof shaders, k);
    k = XXH3_64bits_withSeed(r.color_info_mrt, sizeof r.color_info_mrt, k);
    k = XXH3_64bits_withSeed(r.blend_mrt, sizeof r.blend_mrt, k);
    const bool memo = key_memo_on();
    if (memo) key_memo_frame(f);
    auto arena_hash = [&](uint32_t off, uint64_t size) {
        if (uint64_t(off) + size > f.arena.size()) return false;
        if (memo && size >= 128 && size < (1ull << 31)) {
            const uint8_t* p = f.arena.data() + off;
            const uint64_t h = key_memo((uint64_t(size) << 32) | off, size, [&] { return XXH3_64bits(p, size_t(size)); });
            k = XXH3_64bits_withSeed(&h, sizeof h, k);
        } else if (size) {
            k = XXH3_64bits_withSeed(f.arena.data() + off, size_t(size), k);
        }
        return true;
    };
    if (!arena_hash(r.cb_vsf_off, r.cb_vsf_size) || !arena_hash(r.cb_psf_off, r.cb_psf_size) ||
        !arena_hash(r.cb_bool_off, 160) || !arena_hash(r.cb_fetch_off, 768)) return 0;
    if (!r.ib_shm && !arena_hash(r.ib_off, uint64_t(r.ib_count) * (r.ib_32bit ? 4u : 2u))) return 0;
    k = XXH3_64bits_withSeed(r.ps_tex_fetch, r.ps_tex_count, k);
    k = XXH3_64bits_withSeed(r.ps_tex_dim, r.ps_tex_count, k);
    k = XXH3_64bits_withSeed(r.vs_tex_fetch, r.vs_tex_count, k);
    k = XXH3_64bits_withSeed(r.vs_tex_dim, r.vs_tex_count, k);
    k = XXH3_64bits_withSeed(r.ps_smp, r.ps_smp_count * sizeof r.ps_smp[0], k);
    k = XXH3_64bits_withSeed(r.vs_smp, r.vs_smp_count * sizeof r.vs_smp[0], k);
    // Run 183-185: the loose key (aligned untile) leaves the vertex ranges out: a later tile's copy of a draw can carry none (the range was
    // already recorded this frame) or a newer snapshot of the same buffer; the buffer address itself is in the fetch constants hashed above.
    for (uint32_t q = 0; range_data && q < r.range_count; ++q) {
        const LswGpuRange& rg = f.ranges[r.first_range + q];
        const uint32_t rp[2] = {rg.phys, rg.size};
        k = XXH3_64bits_withSeed(rp, sizeof rp, k);
        if (rg.arena_off == kLswRangeResident || !arena_hash(rg.arena_off, rg.size)) return 0;
    }
    return k;
}
uint64_t draw_tile_key(const LswGpuFrame& f, const LswGpuDrawRec& r, uint64_t base) {
    if (!base || uint64_t(r.cb_sys_off) + r.cb_sys_size > f.arena.size()) return 0;
    // Tile state, not identity: y and height. GetHostViewportInfo clamps y to 0 and shrinks the height by the tile's
    // offset, so hashing height rejected every real group. plan_untile checks the bottoms agree (bottom_of).
    uint64_t k = XXH3_64bits_withSeed(r.viewport, sizeof(float), base);
    k = XXH3_64bits_withSeed(r.viewport + 2, sizeof(float), k);
    k = XXH3_64bits_withSeed(r.viewport + 4, 2 * sizeof(float), k);
    if (key_memo_on()) {
        key_memo_frame(f);
        const bool points = r.gs_type == 1;
        const uint64_t h = key_memo((1ull << 63) | (uint64_t(points) << 62) | (uint64_t(r.cb_sys_size) << 32) | r.cb_sys_off, r.cb_sys_size,
                                    [&] { return lsw_gl_tile_system_key(f.arena.data() + r.cb_sys_off, r.cb_sys_size, points, 0); });
        return h ? XXH3_64bits_withSeed(&h, sizeof h, k) : 0;
    }
    return lsw_gl_tile_system_key(f.arena.data() + r.cb_sys_off, r.cb_sys_size, r.gs_type == 1, k);
}
uint64_t draw_content_key(const LswGpuFrame& f, const LswGpuDrawRec& r) { return draw_tile_key(f, r, draw_base_key(f, r)); }

// ---- untiling (LSWTCS_GLUNTILE, default on) -----------------------------------------------------
// The game renders its world with predicated tiling: the whole draw list once per EDRAM tile (1280x704 frame:
// tiles of 320 / 320 / 128 rows), each tile with the viewport moved up by the tile's window offset (Xenia's
// GetHostViewportInfo clamps the viewport and moves the rest into the NDC offset of the system constants), then
// that tile's resolves copy its rows out. The host render targets are kRtH rows tall, so the tile split is not
// needed: tile 0 (offset 0, the full-frame transform) is drawn once with its scissor extended to the frame bottom,
// the later tiles' draws (exact repeats of tile 0's: same shaders, constants, geometry) are skipped, and their
// resolves read their rows from the full render target (rectangle shifted by the tile's offset; their clears
// likewise). Switch 2026-10-09: 64 % of hub draws and ~3,200 of ~5,000 draws per cutscene frame were tile repeats.
// A group is untiled only if every later tile repeats tile 0's draw sequence exactly and the offsets agree.
enum : uint8_t { UT_NONE = 0, UT_EXTEND = 1, UT_SKIP = 2, UT_SHIFT_RESOLVE = 3, UT_SHIFT_CLEAR = 4 };
// clear: resolves of an untiled group, 1 = copy now but apply its clears later, 2 = the group's last resolve: after
// it, apply the held clears. Every tile's resolve reads the one full render target, and the tiles overlap (Switch
// 2026-10-09 hub: rows 0-320, 288-608, 576-704), so tile 0's clear would wipe rows that tile 1 copies next.
// order: the records in replay order. A later tile's EDRAM clear quad (UT_SHIFT_CLEAR, arg = host rows) moves up to
// right after tile 0's and is drawn moved down by its tile's offset: a clear quad's rectangle covers its own tile only,
// so untiled, tile 0's cleared rows 0-320 and the rows below kept every earlier frame (Switch / Eden 2026-10-09: the
// "melting" bottom band, a staircase of old frames in rows 608-704). Drawn there (before any world draw of the
// group) the tiles' clears cover the frame exactly as the tiled clears did.
struct UntilePlan { std::vector<uint8_t> act, clear; std::vector<int32_t> arg, arg2; std::vector<uint32_t> order;
                    std::vector<uint64_t> base, key;   // key: the draws of candidate segments only, 0 elsewhere
                    uint32_t groups = 0, skipped = 0; };
// Candidate groups the plan refused, by the first reason, since the last report ([GLUNTILE] rejected).
enum { UTR_LENGTH, UTR_UNCHECKABLE, UTR_CONTENT, UTR_TILE, UTR_BOTTOM, UTR_ORDER, UTR_COUNT };
uint32_t g_ut_rejects[UTR_COUNT];
// Replay-side switches: LSWTCS_ABCYCLE and the LSWTCS_GLUNTILECHECK replays turn merging off without touching the recording.
bool g_ut_off_ab = false, g_ut_off_check = false;
bool untile_on() {
    static const bool on = [] { const char* e = getenv("LSWTCS_GLUNTILE"); return !(e && e[0] == '0'); }();
    return on && !g_ut_off_ab && !g_ut_off_check;
}
bool is_clear_quad(const LswGpuDrawRec& r) { return r.viewport[2] >= 4096.0f || r.viewport[3] >= 4096.0f; }
bool g_ut_align_ab = false;   // state u (ab_cycle_tick)
bool untile_align_on() {
    // 30 Nov 2026 (runs 183-186): default on (LOTR level: the 2-tile G-buffer was drawn twice, console gameplay 1: passes 5/13, 1.15 M vertices
    // each); with helper draws passed over, the loose key and the later tiles' own clears it merges the level frames. LSWTCS_GLUNTILEALIGN=0 off.
    static const bool env = [] { const char* e = getenv("LSWTCS_GLUNTILEALIGN"); return !(e && e[0] == '0'); }();
    return env || g_ut_align_ab;
}
void plan_untile(LswGpuFrame& f, UntilePlan& p) {
    const size_t n = f.draws.size();
    p.act.assign(n, UT_NONE);
    p.clear.assign(n, 0);
    p.order.resize(n);
    for (size_t i = 0; i < n; ++i) p.order[i] = uint32_t(i);
    p.arg.assign(n, 0);
    p.arg2.assign(n, 0);
    p.groups = p.skipped = 0;
    p.base.assign(n, 0);
    p.key.assign(n, 0);
    if (!untile_on()) return;
    // Segments: a run of draws followed by a run of resolves.
    struct Seg { size_t d0, d1, r1; };
    std::vector<Seg> segs;
    for (size_t i = 0; i < n;) {
        const size_t d0 = i;
        while (i < n && f.draws[i].kind == 0) ++i;
        const size_t d1 = i;
        while (i < n && f.draws[i].kind == 1) ++i;
        if (d1 > d0 && i > d1) segs.push_back({d0, d1, i});
        else if (d1 == d0 && i == d1) ++i;
    }
    // Only a segment next to one of its own length can merge; the rest of the frame (post-processing) is not hashed.
    std::vector<uint64_t>& key = p.key;
    std::vector<uint64_t>& base = p.base;
    // Console 4 (29 November 2026, LOTR intro scene): the two tiles have the same 907 world draws but different numbers of EDRAM clear
    // quads (173 / 51), so the segments differ in length and never became candidates. LSWTCS_GLUNTILEALIGN (or state u): a segment
    // also counts as a neighbour when its number of non-clear draws is equal, and aligned_tile() below matches such tiles by those draws.
    const bool align = untile_align_on();
    std::vector<size_t> ncl(segs.size(), 0);
    for (size_t j = 0; j < segs.size(); ++j)   // run 182: small helper draws (<= 4 vertices, no textures) not counted, as aligned_tile passes them over
        for (size_t i = segs[j].d0; i < segs[j].d1; ++i) { const LswGpuDrawRec& r = f.draws[i]; ncl[j] += !is_clear_quad(r) && !(r.vertex_count <= 4 && r.ps_tex_count == 0 && r.vs_tex_count == 0); }
    for (size_t j = 0; j < segs.size(); ++j) {
        const size_t len = segs[j].d1 - segs[j].d0;
        if (len < 8) continue;
        // Console gameplay 2 (30 Nov 2026): the level's two tiles had 835 / 811 world draws (draws predicated out of one tile), so equal counts
        // never made them candidates. With gaps on (LSWTCS_GLUNTILEGAPS, default on) counts within 10 % are enough; aligned_tile pairs them.
        static const bool gaps_cand = [] { const char* e = getenv("LSWTCS_GLUNTILEGAPS"); return !(e && e[0] == '0'); }();
        auto near_n = [&](size_t a, size_t b) { return a == b || (gaps_cand && a >= 8 && b >= 8 && std::max(a, b) - std::min(a, b) <= std::max(a, b) / 10); };
        const bool next = j + 1 < segs.size() && (segs[j + 1].d1 - segs[j + 1].d0 == len || (align && near_n(ncl[j + 1], ncl[j]) && ncl[j] >= 8));
        const bool prev = j > 0 && (segs[j - 1].d1 - segs[j - 1].d0 == len || (align && near_n(ncl[j - 1], ncl[j]) && ncl[j] >= 8));
        if (!next && !prev) continue;
        for (size_t i = segs[j].d0; i < segs[j].d1; ++i) {
            // State 5 (build 220): the records are ~1.7 KB apart and their fields miss the cache (gameplay 15 hwprof: the hottest
            // lines of plan_untile were loads of tile_repeat and of draw_base_key's fields); fetch them a few records ahead, and the
            // heads of the next record's constant blocks.
            if (g_arena_async_ab) {
                if (i + 3 < segs[j].d1) {
                    const char* q = reinterpret_cast<const char*>(&f.draws[i + 3]);
                    for (size_t o = 0; o < offsetof(LswGpuDrawRec, ps_smp); o += 64) __builtin_prefetch(q + o);
                    __builtin_prefetch(q + offsetof(LswGpuDrawRec, tile_repeat));
                }
                if (i + 1 < segs[j].d1) {
                    const LswGpuDrawRec& q = f.draws[i + 1];
                    if (size_t(q.cb_vsf_off) < f.arena.size()) __builtin_prefetch(f.arena.data() + q.cb_vsf_off);
                    if (size_t(q.cb_fetch_off) < f.arena.size()) __builtin_prefetch(f.arena.data() + q.cb_fetch_off);
                }
            }
            const LswGpuDrawRec& r = f.draws[i];
            // tile_skip_copy starts from a copy of the record; what it replaces is exactly what draw_tile_key reads. The
            // comparison keeps a damaged link from standing in for a real hash.
            const LswGpuDrawRec* src = r.tile_repeat && r.tile_repeat <= i ? &f.draws[r.tile_repeat - 1] : nullptr;
            const bool shared = src && src->kind == 0 && base[r.tile_repeat - 1] && src->vs_key == r.vs_key && src->ps_key == r.ps_key &&
                                src->first_range == r.first_range && src->range_count == r.range_count &&
                                src->cb_vsf_off == r.cb_vsf_off && src->cb_psf_off == r.cb_psf_off &&
                                src->cb_bool_off == r.cb_bool_off && src->cb_fetch_off == r.cb_fetch_off &&
                                src->ib_off == r.ib_off && src->ib_count == r.ib_count && src->surf_info == r.surf_info;
            base[i] = shared ? base[r.tile_repeat - 1] : draw_base_key(f, r);
            key[i] = draw_tile_key(f, r, base[i]);
        }
    }
    auto bottom_of = [&](const Seg& s, float& out) {   // the shared viewport bottom of a tile's world draws
        bool have = false;
        for (size_t i = s.d0; i < s.d1; ++i) {
            const LswGpuDrawRec& r = f.draws[i];
            if (is_clear_quad(r)) continue;
            const float b = r.viewport[1] + r.viewport[3];
            if (!have) { out = b; have = true; }
            else if (b != out) return false;
        }
        return have;
    };
    static const bool dbg = env_on("LSWTCS_GLUNTILEDBG", false);
    if (dbg && (g_replays % 300) == 1) {   // DIAG: the segment structure and why groups are rejected
        char line[1024]; int len = 0;
        for (size_t j = 0; j < segs.size() && len < 900; ++j) {
            float b = -1;
            const bool ok = bottom_of(segs[j], b);
            len += snprintf(line + len, sizeof line - len, " [%zu:%zu d, %zu r, bottom %s%.0f]", j, segs[j].d1 - segs[j].d0,
                            segs[j].r1 - segs[j].d1, ok ? "" : "MIXED ", b);
        }
        printf("[GLUNTILE] replay %llu: %zu segments:%s\n", (unsigned long long)g_replays, segs.size(), line);
        for (size_t j = 0; j + 1 < segs.size(); ++j) {
            const size_t l0 = segs[j].d1 - segs[j].d0, l1 = segs[j + 1].d1 - segs[j + 1].d0;
            if (l0 != l1 || l0 < 8) continue;
            size_t first_diff = l0;
            for (size_t q = 0; q < l0; ++q) if (!is_clear_quad(f.draws[segs[j].d0 + q]) && (!key[segs[j].d0 + q] || key[segs[j].d0 + q] != key[segs[j + 1].d0 + q])) { first_diff = q; break; }
            printf("[GLUNTILE]   segments %zu/%zu: %zu draws, first key difference at %zu\n", j, j + 1, l0, first_diff);
        }
    }
    // LSWTCS_GLUNTILEALIGN: a later tile whose non-clear draws equal tile 0's one by one, whatever the number of EDRAM clear quads around
    // them. map[q] (q = index in tile 0's segment) = the tile's record index of the draw that repeats tile 0's draw q, or -1. Tile 0's
    // clear quads with no counterpart stay as they are (tile 0 draws them in its own rows); every clear quad of the later tile must find
    // a tile-0 clear quad with the same number of world draws before it and the same base key, or the group is refused.
    auto aligned_tile = [&](const Seg& t0, const Seg& tk, std::vector<int64_t>& map, std::vector<std::pair<size_t, size_t>>& extra) -> int {
        extra.clear();
        std::vector<size_t> n0, nk;
        for (size_t i = t0.d0; i < t0.d1; ++i) if (!is_clear_quad(f.draws[i])) n0.push_back(i);
        for (size_t i = tk.d0; i < tk.d1; ++i) if (!is_clear_quad(f.draws[i])) nk.push_back(i);
        if (n0.size() != nk.size() || n0.size() < 8) return UTR_LENGTH;
        static int ndiag = 0; static uint64_t diag_next = 0;   // 30 Nov 2026 (LOTR level, console gameplay 1): why aligned groups are refused, one per 50 replays
        auto diag = [&](const char* what, size_t a, size_t b) {
            if (ndiag >= 40 || g_replays < diag_next) return; ++ndiag; diag_next = g_replays + 50;
            const LswGpuDrawRec& x = f.draws[a]; const LswGpuDrawRec& y = f.draws[b];
            int vf = -1;   // first differing vertex float constant
            if (x.cb_vsf_size == y.cb_vsf_size && size_t(x.cb_vsf_off) + x.cb_vsf_size <= f.arena.size() && size_t(y.cb_vsf_off) + y.cb_vsf_size <= f.arena.size())
                for (uint32_t q = 0; q < x.cb_vsf_size / 4; ++q) if (memcmp(f.arena.data() + x.cb_vsf_off + q * 4, f.arena.data() + y.cb_vsf_off + q * 4, 4)) { vf = int(q); break; }
            int pf = -1;
            if (x.cb_psf_size == y.cb_psf_size && size_t(x.cb_psf_off) + x.cb_psf_size <= f.arena.size() && size_t(y.cb_psf_off) + y.cb_psf_size <= f.arena.size())
                for (uint32_t q = 0; q < x.cb_psf_size / 4; ++q) if (memcmp(f.arena.data() + x.cb_psf_off + q * 4, f.arena.data() + y.cb_psf_off + q * 4, 4)) { pf = int(q); break; }
            auto same_blk = [&](uint32_t oa, uint32_t ob, size_t n) { return size_t(oa) + n <= f.arena.size() && size_t(ob) + n <= f.arena.size() && !memcmp(f.arena.data() + oa, f.arena.data() + ob, n); };
            bool rng = x.range_count == y.range_count;
            for (uint32_t q = 0; rng && q < x.range_count; ++q) { const LswGpuRange& u = f.ranges[x.first_range + q]; const LswGpuRange& v = f.ranges[y.first_range + q]; rng = u.phys == v.phys && u.size == v.size && (u.arena_off == v.arena_off || (u.arena_off != kLswRangeResident && v.arena_off != kLswRangeResident && same_blk(u.arena_off, v.arena_off, u.size))); }
            printf("[GLUNTILE]   %s detail: fetch %d bool %d ranges %d ib %d (shm %u/%u off %u/%u) tex fetch %d dim %d smp %d surf %08X/%08X color %08X/%08X mask %08X/%08X\n", what,
                   int(same_blk(x.cb_fetch_off, y.cb_fetch_off, 768)), int(same_blk(x.cb_bool_off, y.cb_bool_off, 160)), int(rng),
                   int(x.ib_count == y.ib_count && (x.ib_shm ? x.ib_off == y.ib_off : same_blk(x.ib_off, y.ib_off, size_t(x.ib_count) * (x.ib_32bit ? 4 : 2)))), x.ib_shm, y.ib_shm, x.ib_off, y.ib_off,
                   int(x.ps_tex_count == y.ps_tex_count && !memcmp(x.ps_tex_fetch, y.ps_tex_fetch, x.ps_tex_count)), int(!memcmp(x.ps_tex_dim, y.ps_tex_dim, std::min<uint32_t>(x.ps_tex_count, 32))),
                   int(x.ps_smp_count == y.ps_smp_count && !memcmp(x.ps_smp, y.ps_smp, x.ps_smp_count * sizeof x.ps_smp[0])), x.surf_info, y.surf_info, x.color_info, y.color_info, x.color_mask, y.color_mask);
            for (uint32_t q = 0; q < std::max(x.range_count, y.range_count) && q < 4; ++q) {   // run 184: the ranges themselves
                const bool hx = q < x.range_count, hy = q < y.range_count;
                const LswGpuRange* u = hx ? &f.ranges[x.first_range + q] : nullptr; const LswGpuRange* v = hy ? &f.ranges[y.first_range + q] : nullptr;
                printf("[GLUNTILE]   range %u: %08X/%u%s vs %08X/%u%s\n", q, u ? u->phys : 0u, u ? u->size : 0u, u && u->arena_off == kLswRangeResident ? " resident" : "",
                       v ? v->phys : 0u, v ? v->size : 0u, v && v->arena_off == kLswRangeResident ? " resident" : "");
            }
            printf("[GLUNTILE] refuse %s replay %llu: draw %zu vs %zu clear %d/%d vs %016llX/%016llX ps %016llX/%016llX ib %u/%u verts %u/%u vsf %u/%u first vsf float %d (c%d.%d) psf %u/%u first psf float %d | "
                   "depth %08X/%08X blend %08X/%08X tex %u/%u viewport %.0f,%.0f,%.0f,%.0f / %.0f,%.0f,%.0f,%.0f\n", what, (unsigned long long)g_replays, a, b,
                   int(is_clear_quad(x)), int(is_clear_quad(y)), (unsigned long long)x.vs_key, (unsigned long long)y.vs_key, (unsigned long long)x.ps_key, (unsigned long long)y.ps_key,
                   x.ib_count, y.ib_count, x.vertex_count, y.vertex_count, x.cb_vsf_size, y.cb_vsf_size, vf, vf >= 0 ? vf / 4 : -1, vf >= 0 ? vf % 4 : -1, x.cb_psf_size, y.cb_psf_size, pf,
                   x.depthcontrol, y.depthcontrol, x.blendcontrol, y.blendcontrol, x.ps_tex_count, y.ps_tex_count,
                   x.viewport[0], x.viewport[1], x.viewport[2], x.viewport[3], y.viewport[0], y.viewport[1], y.viewport[2], y.viewport[3]);
        };
        // 30 Nov 2026 (LOTR level and cutscenes, run 182): a later tile can carry a small helper draw tile 0 does not have (1 vertex, no textures, no
        // depth, VS 51073F9DE49229D2), which shifted every pair after it. Such helpers (<= 4 vertices, no textures) on either side are now passed over;
        // every other draw must still repeat tile 0's one by one. A passed-over helper of a later tile is skipped with the rest of that tile.
        // LSWTCS_GLUNTILEHELPERS=0: the old one-by-one rule.
        static const bool helpers_on = [] { const char* e = getenv("LSWTCS_GLUNTILEHELPERS"); return !(e && e[0] == '0'); }();
        auto helper = [&](size_t i) { const LswGpuDrawRec& r = f.draws[i]; return helpers_on && r.vertex_count <= 4 && r.ps_tex_count == 0 && r.vs_tex_count == 0; };
        if (!helpers_on && n0.size() != nk.size()) return UTR_LENGTH;
        std::vector<std::pair<size_t, size_t>> pairs;
        // Run 183: the same draw recorded for the two tiles at different moments, its vertex data snapshot changed in between (dynamic
        // buffers); address and size are equal, so tile 0's record stands for both (LSWTCS_GLUNTILELOOSE=0: off).
        static const bool loose_on = [] { const char* e = getenv("LSWTCS_GLUNTILELOOSE"); return !(e && e[0] == '0'); }();
        auto match = [&](size_t a, size_t b) {
            if (key[a] && key[a] == key[b]) return true;
            if (!loose_on) return false;
            const uint64_t b0 = draw_base_key(f, f.draws[a], false), bk = draw_base_key(f, f.draws[b], false);
            return b0 && b0 == bk && draw_tile_key(f, f.draws[a], b0) == draw_tile_key(f, f.draws[b], bk);
        };
        // Gaps (console gameplay 2, LSWTCS_GLUNTILEGAPS=0 off): a draw of tile 0 that the later tile lacks stays (tile 0 draws it over the
        // full frame); a draw only the later tile has is drawn moved down by the tile's offset (as its clears are), right before tile 0's draw
        // at that point, so the order of the frame is kept. The next pair is found by looking up to 96 draws ahead on either side.
        static const bool gaps_on = [] { const char* e = getenv("LSWTCS_GLUNTILEGAPS"); return !(e && e[0] == '0'); }();
        size_t only0 = 0, onlyk = 0, i0 = 0, ik = 0;
        auto put_k = [&](size_t b, size_t before0) -> bool {   // draw b of the later tile, placed before tile 0's record before0
            if (before0 <= t0.d0) return false;
            extra.emplace_back(before0 - 1, b); ++onlyk; return true;
        };
        while (i0 < n0.size() && ik < nk.size()) {
            const size_t a = n0[i0], b = nk[ik];
            if (match(a, b)) { pairs.emplace_back(a, b); ++i0; ++ik; continue; }
            if (helper(b)) { ++ik; continue; }
            if (helper(a)) { ++i0; continue; }
            if (!gaps_on) {
                if (key[a] && key[b] && base[a] != base[b]) diag("world", a, b);
                return !key[a] || !key[b] ? UTR_UNCHECKABLE : base[a] != base[b] ? UTR_CONTENT : UTR_TILE;
            }
            size_t d0 = SIZE_MAX, dk = SIZE_MAX;
            for (size_t d = 1; d < 96 && i0 + d < n0.size(); ++d) if (key[b] && key[n0[i0 + d]] == key[b]) { d0 = d; break; }
            for (size_t d = 1; d < 96 && ik + d < nk.size(); ++d) if (key[a] && key[nk[ik + d]] == key[a]) { dk = d; break; }
            if (d0 != SIZE_MAX && d0 <= dk) { only0 += d0; i0 += d0; continue; }
            if (dk != SIZE_MAX) { for (size_t d = 0; d < dk; ++d) if (!helper(nk[ik + d]) && !put_k(nk[ik + d], a)) return UTR_ORDER; ik += dk; continue; }
            ++only0; ++i0;   // no pair near: each draw belongs to its own tile only
            if (!put_k(b, a)) return UTR_ORDER;
            ++ik;
        }
        only0 += n0.size() - i0;
        for (; ik < nk.size(); ++ik) if (!helper(nk[ik])) { extra.emplace_back(t0.d1 - 1, nk[ik]); ++onlyk; }
        if (pairs.size() < 8 || pairs.size() * 2 < nk.size()) { extra.clear(); return UTR_LENGTH; }
        static uint64_t gap_groups = 0, gap_only0 = 0, gap_onlyk = 0, gap_pairs = 0;
        if (only0 || onlyk) {
            ++gap_groups; gap_only0 += only0; gap_onlyk += onlyk; gap_pairs += pairs.size();
            if ((gap_groups % 200) == 1) printf("[GLUNTILE] gaps: %llu groups so far, pairs %llu, only in tile 0 %llu, only in a later tile %llu (drawn moved)\n",
                                                 (unsigned long long)gap_groups, (unsigned long long)gap_pairs, (unsigned long long)gap_only0, (unsigned long long)gap_onlyk);
        }
        map.assign(t0.d1 - t0.d0, -1);
        for (const auto& pr : pairs) map[pr.first - t0.d0] = int64_t(pr.second);
        std::vector<std::pair<size_t, size_t>> c0;   // (world draws before it, index) of tile 0's clear quads
        for (size_t i = t0.d0, w = 0; i < t0.d1; ++i) { if (is_clear_quad(f.draws[i])) c0.emplace_back(w, i); else if (!helper(i)) ++w; }
        std::vector<uint8_t> used(c0.size(), 0);
        for (size_t i = tk.d0, w = 0; i < tk.d1; ++i) {
            if (!is_clear_quad(f.draws[i])) { if (!helper(i)) ++w; continue; }
            bool found = false;
            for (size_t a = 0; a < c0.size() && !found; ++a)
                if (!used[a] && c0[a].first == w && base[c0[a].second] == base[i]) { used[a] = 1; map[c0[a].second - t0.d0] = int64_t(i); found = true; }
            if (!found) {
                // Run 183: a later tile's own EDRAM clear with no equal clear in tile 0 (other surface or constants). Drawn moved by the tile's
                // offset right before tile 0's (w+1)-th world draw (after its last draw when there is none). LSWTCS_GLUNTILEXCLEAR=0: refuse, as before.
                static const bool extra_on = [] { const char* e = getenv("LSWTCS_GLUNTILEXCLEAR"); return !(e && e[0] == '0'); }();
                size_t anchor = SIZE_MAX;
                for (size_t a = t0.d0, ww = 0; a < t0.d1; ++a) {
                    if (is_clear_quad(f.draws[a]) || helper(a)) continue;
                    if (ww == w) { anchor = a; break; }
                    ++ww;
                }
                if (extra_on && anchor != SIZE_MAX && anchor > t0.d0) { extra.emplace_back(anchor - 1, i); continue; }
                if (extra_on && anchor == SIZE_MAX) { extra.emplace_back(t0.d1 - 1, i); continue; }
                size_t cand = SIZE_MAX; for (size_t a = 0; a < c0.size(); ++a) if (!used[a] && c0[a].first == w) { cand = c0[a].second; break; }
                if (cand != SIZE_MAX) diag("clear", cand, i); else if (ndiag < 40 && g_replays >= diag_next) { ++ndiag; diag_next = g_replays + 50; printf("[GLUNTILE] refuse clear replay %llu: tile clear %zu after %zu world draws has no tile-0 clear there\n", (unsigned long long)g_replays, i, w); }
                return UTR_CONTENT;
            }
        }
        return -1;
    };
    std::vector<std::pair<uint32_t, uint32_t>> moved;   // (tile-0 clear quad, a later tile's clear quad) in tile order
    for (size_t j = 0; j + 1 < segs.size();) {
        const Seg& t0 = segs[j];
        const size_t len = t0.d1 - t0.d0;
        float b0;
        if (len < 8 || !bottom_of(t0, b0)) { ++j; continue; }
        size_t m = j + 1;
        std::vector<int32_t> offs;
        std::vector<std::vector<int64_t>> maps;   // per later tile: empty = same index as in tile 0, else aligned_tile's map
        std::vector<std::vector<std::pair<size_t, size_t>>> extras;   // per later tile: (tile-0 anchor, own clear) from aligned_tile
        int why = -1;   // why this group's next tile was refused
        while (m < segs.size()) {
            const Seg& tk = segs[m];
            bool same = false;
            std::vector<int64_t> map;
            std::vector<std::pair<size_t, size_t>> extra;
            if (tk.d1 - tk.d0 != len) why = UTR_LENGTH;
            else {
                same = true;
                // The per-tile EDRAM clear quads (8192-wide viewport) differ per tile; untiled, the later tiles' ones are
                // skipped anyway (they would wipe the full render target), so they only have to line up.
                for (size_t q = 0; q < len && same; ++q) {
                    const bool c0 = is_clear_quad(f.draws[t0.d0 + q]), ck = is_clear_quad(f.draws[tk.d0 + q]);
                    same = (c0 && ck) || (!c0 && !ck && key[t0.d0 + q] && key[t0.d0 + q] == key[tk.d0 + q]);
                    if (!same) why = c0 != ck ? UTR_CONTENT : !key[t0.d0 + q] || !key[tk.d0 + q] ? UTR_UNCHECKABLE :
                                     base[t0.d0 + q] != base[tk.d0 + q] ? UTR_CONTENT : UTR_TILE;
                }
            }
            if (!same && align) {
                const int w = aligned_tile(t0, tk, map, extra);
                if (w < 0) { same = true; why = -1; }
                else if (why < 0 || why == UTR_LENGTH) why = w;
            }
            float bk;
            if (!same) break;
            if (!bottom_of(tk, bk) || !(bk < b0)) { why = UTR_BOTTOM; break; }
            const int32_t off = int32_t(b0 - bk);
            if (!offs.empty() && off <= offs.back()) { why = UTR_ORDER; break; }
            offs.push_back(off);
            maps.push_back(std::move(map));
            extras.push_back(std::move(extra));
            ++m;
        }
        auto at = [&](size_t k, size_t q) -> int64_t { const auto& mp = maps[k - j - 1]; return mp.empty() ? int64_t(segs[k].d0 + q) : mp[q]; };
        if (offs.empty()) {
            // A short segment after a long one is the usual end of a chain, not a refused merge.
            if (why >= 0 && why != UTR_LENGTH) ++g_ut_rejects[why];
            ++j;
            continue;
        }
        // Only an accepted merge is a reuse decision; rejected candidates are not faults.
        if(!f.input_signatures.empty())for(size_t k=j+1;k<m;++k)for(size_t q=0;q<len;++q) {
            if(at(k,q)<0)continue;
            const size_t reference=t0.d0+q,record=size_t(at(k,q));
            if(!is_clear_quad(f.draws[reference]) && reference<f.input_signatures.size() && record<f.input_signatures.size()) {
                if(f.input_signatures[reference].status==1 && f.input_signatures[record].status==1)++f.input_check_merges;
                lsw_gpu_input_note(f.input_mismatch,uint32_t(record),uint32_t(reference),2,
                    f.input_signatures[reference],f.input_signatures[record],false);
            }
        }
        // Tile 0's draws get their real screen scissor: the union over all tiles of the draw's scissor (each tile's
        // is the game's screen scissor clipped to that tile's window, in tile rows) shifted by the tile's offset.
        // A draw whose screen scissor lies below tile 0 (the floor of a cutscene, Switch 2026-10-09: "melting"
        // bottom band) has an empty scissor in tile 0 and only draws in the later tiles. EDRAM clear quads keep
        // their own scissor: the later tiles' ones are drawn moved instead (UT_SHIFT_CLEAR below).
        for (size_t q = 0; q < len; ++q) {
            const size_t i = t0.d0 + q;
            if (is_clear_quad(f.draws[i])) continue;
            int32_t top = INT32_MAX, bot = INT32_MIN, left = INT32_MAX, right = INT32_MIN;
            for (size_t k = j; k < m; ++k) {
                const int64_t ri = k == j ? int64_t(t0.d0 + q) : at(k, q);
                if (ri < 0) continue;
                const LswGpuDrawRec& rk = f.draws[size_t(ri)];
                if (rk.scissor[2] == 0 || rk.scissor[3] == 0) continue;
                const int32_t off = k == j ? 0 : offs[k - j - 1];
                top = std::min(top, int32_t(rk.scissor[1]) + off);
                bot = std::max(bot, int32_t(rk.scissor[1] + rk.scissor[3]) + off);
                left = std::min(left, int32_t(rk.scissor[0]));
                right = std::max(right, int32_t(rk.scissor[0] + rk.scissor[2]));
            }
            if (top >= bot) continue;
            p.act[i] = UT_EXTEND;
            p.arg[i] = (top << 16) | (bot & 0xFFFF);
            p.arg2[i] = (left << 16) | (right & 0xFFFF);
        }
        for (size_t k = j + 1; k < m; ++k) {
            const Seg& tk = segs[k];
            for (size_t i = tk.d0; i < tk.d1; ++i) { p.act[i] = UT_SKIP; ++p.skipped; }
            for (size_t i = tk.d1; i < tk.r1; ++i) { p.act[i] = UT_SHIFT_RESOLVE; p.arg[i] = offs[k - j - 1]; }
        }
        // Host rows of the offsets (they are in the world draws' surface rows).
        uint32_t wsx = 1, wsy = 1;
        for (size_t q = 0; q < len; ++q)
            if (!is_clear_quad(f.draws[t0.d0 + q])) { msaa_scale(f.draws[t0.d0 + q].surf_info, wsx, wsy); break; }
        for (size_t q = 0; q < len; ++q)
            if (is_clear_quad(f.draws[t0.d0 + q]))
                for (size_t k = j + 1; k < m; ++k) {
                    if (at(k, q) < 0) continue;
                    const size_t i = size_t(at(k, q));
                    p.act[i] = UT_SHIFT_CLEAR;
                    p.arg[i] = offs[k - j - 1] * int32_t(wsy);
                    --p.skipped;
                    moved.emplace_back(uint32_t(t0.d0 + q), uint32_t(i));
                }
        for (size_t k = j + 1; k < m; ++k)   // run 183: a later tile's own clears (aligned_tile's extra)
            for (const auto& ex : extras[k - j - 1]) {
                p.act[ex.second] = UT_SHIFT_CLEAR;
                p.arg[ex.second] = offs[k - j - 1] * int32_t(wsy);
                --p.skipped;
                moved.emplace_back(uint32_t(ex.first), uint32_t(ex.second));
            }
        for (size_t k = j; k < m; ++k)
            for (size_t i = segs[k].d1; i < segs[k].r1; ++i) p.clear[i] = 1;
        p.clear[segs[m - 1].r1 - 1] = 2;
        ++p.groups;
        j = m;
    }
    if (moved.empty()) return;
    // Replay order: each moved clear right after the tile-0 clear quad it repeats (moved is sorted by tile-0 index).
    std::stable_sort(moved.begin(), moved.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    p.order.clear();
    size_t mi = 0;
    for (size_t i = 0; i < n; ++i) {
        if (p.act[i] == UT_SHIFT_CLEAR) continue;
        p.order.push_back(uint32_t(i));
        while (mi < moved.size() && moved[mi].first == i) p.order.push_back(moved[mi++].second);
    }
}

void plan_dead_work(const LswGpuFrame& f, std::vector<uint8_t>& dead) {
    const size_t n = f.draws.size();
    dead.assign(n, 0);
    if (!deadskip_on()) return;
    // Full-frame copies are never skipped: in a level the game copies the scene into a full-frame buffer every frame
    // (0x0DE9A000) that nothing samples, and the pause menu shows that buffer while the scene is no longer drawn, so
    // there is no later copy to resume (dest_dead): the pause screen showed the last cutscene frame (console
    // 2026-10-11). The chains worth skipping (hub blur passes) are smaller. LSWTCS_GLDEADFULL=1 = skip them too (old).
    static const bool skip_full = [] { const char* e = getenv("LSWTCS_GLDEADFULL"); return e && e[0] == '1'; }();
    bool any = false;
    for (size_t i = 0; i < n; ++i) {
        const LswGpuDrawRec& r = f.draws[i];
        const bool full = r.rs_dest_pitch >= 1280 && r.rs_dest_height >= 704;
        if (r.kind == 1 && r.rs_copy_cmd <= 1 && r.rs_dest && (skip_full || !full) && dest_dead(r.rs_dest)) { dead[i] = 2; any = true; }
    }
    // After the decisions: every resolve of this replay counts as "recent" for the next ones (dest_dead), so all
    // tile resolves of a one-shot copy in this replay get the same answer.
    for (size_t i = 0; i < n; ++i)
        if (f.draws[i].kind == 1 && f.draws[i].rs_dest) g_dest_last_resolve[f.draws[i].rs_dest] = g_replays;
    if (!any) return;
    std::unordered_set<uint64_t> depth_read;   // depth targets tested against or resolved this frame
    for (const LswGpuDrawRec& r : f.draws) {
        if (r.kind == 1) { if (r.rs_src >= 4) depth_read.insert(rt_key(true, r.surf_info, r.depth_info)); continue; }
        if (r.depthcontrol & 3) depth_read.insert(rt_key(true, r.surf_info, r.depth_info));   // stencil or depth test
    }
    for (size_t i = 0; i < n; ++i) {
        const LswGpuDrawRec& r = f.draws[i];
        if (r.kind != 0 || draw_color_targets(r) != 1u) continue;
        if (((r.depthcontrol >> 1) & 3) && depth_read.count(rt_key(true, r.surf_info, r.depth_info))) continue;
        const uint64_t x = rt_key(false, r.surf_info, r.color_info);
        for (size_t j = i + 1; j < n; ++j) {
            const LswGpuDrawRec& q = f.draws[j];
            if (q.kind == 1) {
                if (q.rs_src < 4 && rt_key(false, q.surf_info, q.color_info) == x) {
                    if (dead[j] == 2 && q.rs_clear_color) dead[i] = 1;
                    break;
                }
                continue;
            }
            const uint32_t t = draw_color_targets(q);
            bool touches = false;
            for (uint32_t k = 0; k < 4 && !touches; ++k)
                if (t & (1u << k)) touches = rt_key(false, q.surf_info, k == 0 ? q.color_info : q.color_info_mrt[k]) == x;
            if (touches) break;
        }
    }
}

// Build 218 (state 2; LSWTCS_GLDEADCLEAR=1 always, =0 never, =2 always and on capture frames too): clear rectangles whose
// depth-stencil target nothing on the host ever reads. The 360 shares EDRAM between colour and depth, and the game clears some EDRAM
// ranges through the depth path (gameplay 11's level capture 4: four clear rectangles a frame at depth bases 512 and 1024,
// tools/capture_passes.py; gameplay 13's [GLPASS] puts only ~0.025 ms on each, so ~0.1 ms a frame); here depth is its own host
// texture (rt_key), which no draw of the frame tests, writes or resolves. Such a record writes only depth and
// stencil (no pixel shader), so it is not issued (dead 3) when its depth target is used by no other record of this frame (depth or
// stencil enabled, or a depth resolve) and by none of an earlier frame. Capture frames keep them, so [GLDRAWCAP] still lists them.
// Risk (not seen): a pass that appears later and reads that target before its own clear, in its first frame only.
uint64_t g_deadclear_skipped = 0;
bool g_deadclear_ab = false;
void plan_dead_clears(const LswGpuFrame& f, std::vector<uint8_t>& dead) {
    // =2: also on capture frames (a picture test of the skip itself; [GLDRAWCAP] then leaves them out).
    static const int forced = [] { const char* e = getenv("LSWTCS_GLDEADCLEAR"); return e && *e ? atoi(e) : -1; }();
    static std::unordered_set<uint64_t> ever_used;   // depth targets some record has used, this session
    const size_t n = f.draws.size();
    if (dead.size() != n) return;
    if (g_bench_noclear) {
        for (size_t i = 0; i < n; ++i)
            if (f.draws[i].kind == 0 && f.draws[i].clear_quad && draw_color_targets(f.draws[i]) == 0 && !dead[i]) dead[i] = 3;
        return;
    }
    if (!g_bench_deadclear && (forced == 0 || (forced < 0 && !g_deadclear_ab) || (g_capture_frame && forced != 2))) return;
    bool any = false;
    for (const LswGpuDrawRec& r : f.draws)
        if (r.kind == 0 && r.clear_quad && draw_color_targets(r) == 0) { any = true; break; }
    if (!any) return;
    for (const LswGpuDrawRec& r : f.draws) {
        const bool use = r.kind == 1 ? r.rs_src >= 4 : !r.clear_quad && (r.depthcontrol & 7u);
        if (use) ever_used.insert(rt_key(true, r.surf_info, r.depth_info));
    }
    for (size_t i = 0; i < n; ++i) {
        const LswGpuDrawRec& r = f.draws[i];
        if (r.kind != 0 || !r.clear_quad || draw_color_targets(r) != 0 || dead[i]) continue;
        if (!ever_used.count(rt_key(true, r.surf_info, r.depth_info))) dead[i] = 3;
    }
}

// ---- frame log (LSWTCS_FRAMELOG, default on): sdmc:/lswtcs/frames.log, one line per replay ---------------------
// Timing rows do not need camera analysis. LSWTCS_CAMLOG=1 opts into matrix probing;
// explicit CAMDUMP/CAMCAPTURE requests also enable it. Camera history is only needed for CAMCAPTURE.
// For the mid-level "show the goal" camera that reaches its target and then swings off in a random direction
// (Switch 2026-10-09): the game's frame time and real frame time, replay / GPU wait / program-build hold, and the
// camera taken from the world draws' vertex constants. The game's shaders read a view matrix (vs_view, NU2
// "projectToEyeSpace") and build worldView on the GPU, so the view matrix is the one rigid 4-register block that
// is identical across most world draws; object matrices differ per draw. Layout (Eden hub dump 2026-10-09,
// LSWTCS_CAMDUMP): c0-c3 viewProj, c4-c6 the view matrix as three rows with the translation in w (c6 = c3), c7-c10
// the world matrix.
// A turn of the view direction by more than 40 degrees in one frame captures the next replay (screenshot and
// per-draw log; at most once per 20 s, 10 per session), so a run needs no button press at the moment it happens.
bool g_cam_auto_capture = false;
uint64_t g_frame_hold_ns = 0;   // this replay's wait for program builds (wait_frame_programs)
// LSWTCS_GLDIAG=0: no periodic render diagnostics ([GLPROF] / [CPULOAD] every 60 replays, the [GLPROG] / [GLDRAW]
// block every 120, whose repeat scan over all draws cost ~1 ms per replay on average on the Switch). For play builds.
bool gldiag_on() {
    static const bool on = env_on("LSWTCS_GLDIAG", true);
    return on;
}
bool framelog_on() {
    static const bool on = env_on("LSWTCS_FRAMELOG", true);
    return on;
}
struct CamProbe { bool ok = false; float eye[3] = {}, fwd[3] = {}; uint32_t reg = 0, votes = 0, draws = 0; char layout = '-'; };
CamProbe cam_probe(const LswGpuFrame& f) {
    CamProbe out;
    struct Vote { uint32_t n = 0; const float* m = nullptr; uint32_t reg = 0; char layout = '-'; };
    std::unordered_map<uint64_t, Vote> votes;
    std::vector<uint64_t> here;
    auto unit = [](const float* a, const float* b) { return std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]); };
    for (const LswGpuDrawRec& r : f.draws) {
        if (r.kind != 0 || r.edram_mode != 4 || r.cb_vsf_size < 64 || is_clear_quad(r)) continue;
        if (++out.draws > 96) break;
        if (size_t(r.cb_vsf_off) + r.cb_vsf_size > f.arena.size()) continue;
        const float* c = reinterpret_cast<const float*>(f.arena.data() + r.cb_vsf_off);
        const uint32_t n = std::min<uint32_t>(r.cb_vsf_size / 16, 256);
        here.clear();
        for (uint32_t k = 0; k + 3 <= n; ++k) {
            const float* m = c + k * 4;
            const char layout = 'V';   // three registers = rows of the view matrix, translation in w
            float rows[3][3];
            for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) rows[i][j] = m[i * 4 + j];
            bool rigid = true;
            for (int i = 0; i < 3 && rigid; ++i) {
                rigid = std::fabs(unit(rows[i], rows[i]) - 1.0f) < 2e-3f;
                for (int j = i + 1; j < 3 && rigid; ++j) rigid = unit(rows[i], rows[j]) < 2e-3f;
            }
            if (!rigid) continue;
            // Unrotated blocks are skipped: static geometry shares translation-only world matrices across many draws.
            if (std::fabs(rows[0][0] - 1) < 1e-4f && std::fabs(rows[1][1] - 1) < 1e-4f && std::fabs(rows[2][2] - 1) < 1e-4f) continue;
            const uint64_t h = XXH3_64bits(m, 48);
            if (std::find(here.begin(), here.end(), h) != here.end()) continue;
            here.push_back(h);
            Vote& v = votes[h];
            if (!v.n) { v.m = m; v.reg = k; v.layout = layout; }
            ++v.n;
        }
    }
    {   // DIAG (LSWTCS_CAMDUMP=<replay>): the vertex constants c0-c31 of the first 6 world draws of that replay
        static const uint64_t at = [] { const char* e = getenv("LSWTCS_CAMDUMP"); return e ? strtoull(e, nullptr, 10) : 0ull; }();
        if (at && g_replays == at) {
            uint32_t shown = 0;
            for (const LswGpuDrawRec& r : f.draws) {
                if (r.kind != 0 || r.edram_mode != 4 || r.cb_vsf_size < 64 || is_clear_quad(r)) continue;
                if (++shown > 6) break;
                const float* c = reinterpret_cast<const float*>(f.arena.data() + r.cb_vsf_off);
                printf("[CAMDUMP] draw %u vs %016llX vsf %u regs:\n", shown, (unsigned long long)r.vs_key, r.cb_vsf_size / 16);
                for (uint32_t k = 0; k < 32 && k < r.cb_vsf_size / 16; ++k)
                    printf("[CAMDUMP]   c%-2u %10.4f %10.4f %10.4f %10.4f\n", k, c[k * 4], c[k * 4 + 1], c[k * 4 + 2], c[k * 4 + 3]);
            }
            printf("[CAMDUMP] %zu distinct rigid blocks voted\n", votes.size());
            fflush(stdout);
        }
    }
    const Vote* best = nullptr;
    // Ties go to the higher register: c3 (viewProj's last row) equals c6, so c3-c5 is rigid too and as common.
    for (const auto& kv : votes)
        if (!best || kv.second.n > best->n || (kv.second.n == best->n && kv.second.reg > best->reg)) best = &kv.second;
    if (!best || best->n < std::max<uint32_t>(4, std::min<uint32_t>(out.draws, 96) / 3)) return out;
    const float* m = best->m;
    out.ok = true; out.reg = best->reg; out.votes = best->n; out.layout = best->layout;
    for (int j = 0; j < 3; ++j) {   // eye = -R^T t; forward = the view z row
        out.eye[j] = -(m[0 * 4 + j] * m[0 * 4 + 3] + m[1 * 4 + j] * m[1 * 4 + 3] + m[2 * 4 + j] * m[2 * 4 + 3]);
        out.fwd[j] = m[2 * 4 + j];
    }
    return out;
}
// This replay's plan, for the frames.log columns and frame history: tile groups merged, walk-time copies drawn unmerged.
uint32_t g_frame_groups = 0, g_frame_copies = 0;
uint32_t g_split_views = 1;   // build 239: 1 or 2 views ([SPLIT], held 30 replays); frames.log writes "# views N" on each change

// LSWTCS_ABCYCLE=seconds: cycles through LSWTCS_ABSTATES during play, so one session compares settings over the same
// scenes without a restart per setting. Each state is any of M (tile merging on), A (audio threads first in the guest
// scheduler, LSWTCS_AUDIOPRIO), W (PM4 walk off the rotation, LSWTCS_WALKOFF), T (tile repeats checked per draw, kernel_stubs.cpp), N (native audio mixer, native_mixer.cpp), Q (guest scheduler quantum 4x longer) and V (LSWTCS_GLUNTILECHECK runs, its
// hitches kept out of the other states' numbers); "-" is none. Written to frames.log as
// "# ab STATE"; tools/analyze_run.py compares the states. Off by default: without it nothing changes during play.
std::string g_ab_state;
uint32_t g_ab_changes = 0;
// LSWTCS_ABTOGGLE (log65): states the A/B toggle combo (hold L + R, click the left stick) steps through, then back to the cycle
// above. A toggled state holds until the next press ([ABTOGGLE]; frames.log writes it as "# ab STATE" like any state). For a
// fault that shows in one place: the tester stands there and steps through the suspects.
extern "C" void lsw_cpu_clock_set(unsigned mhz);
extern "C" void lsw_detail_ab_set(int crowd_pct, int far_pct, int special_pct);   // lotr_detail.inc (build 237, LOTR)
extern "C" void lsw_grass_ab_set(int far_pct);       // lotr_detail.inc (build 241): '{' grass patch far clip x0.5, '}' x0.25
extern "C" void lsw_foliage_bias_set(int quarters);  // gl_bridge.cc (build 241): '[' alpha-tested textures +1 mip, ']' +2
extern "C" void lsw_light_ab_set(int mask);          // lotr_detail.inc (build 242): '(' soft shadows off, ')' samples /2, '#' god rays off (ranges x0.5: LSWTCS_LIGHTAB=4 only, from 249)
extern "C" void lsw_shadow_skip_set(int mode);       // kernel_stubs.cpp (build 248): '"' shadow cascades skipped at record (default from build 249), '\' all but the first
extern "C" void lsw_early_skip_set(int on);          // kernel_stubs.cpp (build 249): '|' the open world's early 512x512 scene render skipped at record
extern "C" void lsw_gpu_boost_set(bool on);   // hw_monitor.cpp (log92, state v)
extern "C" void lsw_gpu_clock_set(unsigned mhz);   // hw_monitor.cpp (build 247, state ')
extern "C" void lsw_gpu_mem_set(bool m1600);  // hw_monitor.cpp (build 217, state 7)
uint64_t g_ab_since_ns = 0;   // gp_now() when the current A/B state began (build 217, LSWTCS_SHOTSTATES)
extern "C" bool lsw_script_over();   // win32_switch.cpp: the input script is done, failed or was taken over (build 217)
// Build 265: LSWTCS_CORE3AB=seconds alternates the guest threads between cores 0-3 (as the forwarder launch starts them) and cores
// 0-2 (hw_profiler.cpp lsw_guest_nocore3_set), starting with 0-3, and prints each phase's submits of 100 ms or more ([CORE3AB]);
// LSWTCS_GUESTNOCORE3=1 keeps them on 0-2 for the session. A separate cycle: every A/B letter is taken. Console 263p: 50 submits of
// 100 ms or more in 10.5 min (12 of 1 s or more), 6 of the 12 longest with one guest worker busy; whether core 3 is the link is
// what this measures. Does nothing when the process has no core 3.
extern "C" void lsw_guest_nocore3_set(int on);                    // hw_profiler.cpp
extern "C" void lsw_gpu_kick_long_stats(uint64_t* n, uint64_t* ns) __attribute__((weak));   // bo_check.cpp
void core3ab_tick() {
    static const bool proc_core3 = [] { u64 m = 0; return R_SUCCEEDED(svcGetInfo(&m, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (m & 8); }();
    static const uint64_t period_ns = [] { const char* e = getenv("LSWTCS_CORE3AB"); return uint64_t(e ? atoi(e) : 0) * 1000000000ull; }();
    static const bool always = [] { const char* e = getenv("LSWTCS_GUESTNOCORE3"); return e && e[0] == '1'; }();
    static bool started = false;
    static int phase = 0;   // 0: cores 0-3, 1: cores 0-2
    static uint64_t phase_t0 = 0, n0 = 0, ns0 = 0, frames0 = 0;
    if (!proc_core3) return;
    if (always) {
        if (!started) { started = true; lsw_guest_nocore3_set(1); std::printf("[CORE3AB] guest threads on cores 0-2 for the session\n"); }
        return;
    }
    if (!period_ns) return;
    const uint64_t now = gp_now();
    uint64_t n = 0, ns = 0;
    if (lsw_gpu_kick_long_stats) lsw_gpu_kick_long_stats(&n, &ns);
    if (!started) { started = true; phase_t0 = now; n0 = n; ns0 = ns; frames0 = g_frames_posted; return; }
    if (now - phase_t0 < period_ns) return;
    std::printf("[CORE3AB] phase cores %s ended: %.1f s, %llu frames, submits of 100 ms+ %llu (%.0f ms)\n", phase ? "0-2" : "0-3",
                (now - phase_t0) / 1e9, (unsigned long long)(g_frames_posted - frames0), (unsigned long long)(n - n0), (ns - ns0) / 1e6);
    phase ^= 1;
    lsw_guest_nocore3_set(phase);
    phase_t0 = now; n0 = n; ns0 = ns; frames0 = g_frames_posted;
}
// Build 267: LSWTCS_MIXAB=seconds, one console session instead of three (the maintainer, 8 December: could one session switch
// between A/B/C instead?). Four phases in turn, each N seconds: A cores 0-3 + compile worker 1 on (the default), B cores 0-2 +
// worker 1 on, C cores 0-3 + worker 1 idle, D cores 0-2 + worker 1 idle. Each phase's end prints [MIXAB] with its replays (to bin [HITCH]
// lines by replay), frames and submits of 100 ms or more. Console 265p: submits stuck 0.5-15 s in nvservices, 39.6 s in 12 min,
// the largest beside worker 1's loading-screen prebuild and a busy guest worker. When the timed GPU bench starts (LSWTCS_GPUBENCH_AT) the cycle stops
// in A. Without core 3 (the emulator, hbloader) only the worker half changes. Not used with LSWTCS_CORE3AB.
std::atomic<bool> g_bench_started{false};
void mixab_tick() {
    static const uint64_t period_ns = [] { const char* e = getenv("LSWTCS_MIXAB"); return uint64_t(e ? atoi(e) : 0) * 1000000000ull; }();
    if (!period_ns) return;
    static const bool proc_core3 = [] { u64 m = 0; return R_SUCCEEDED(svcGetInfo(&m, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (m & 8); }();
    static bool started = false, stopped = false;
    static int phase = 0;
    static uint64_t phase_t0 = 0, n0 = 0, ns0 = 0, frames0 = 0, replay0 = 0, t_start = 0;
    static const char* const kName[4] = {"A cores 0-3, worker 1 on", "B cores 0-2, worker 1 on", "C cores 0-3, worker 1 off",
                                         "D cores 0-2, worker 1 off"};
    if (stopped) return;
    const uint64_t now = gp_now();
    uint64_t n = 0, ns = 0;
    if (lsw_gpu_kick_long_stats) lsw_gpu_kick_long_stats(&n, &ns);
    auto apply = [](int p) {
        if (proc_core3) lsw_guest_nocore3_set(p & 1);
        g_loadhelp_rt.store(p < 2, std::memory_order_relaxed);
    };
    auto end_line = [&](const char* why) {
        std::printf("[MIXAB] phase %s %s: %.0f to %.0f s, replays %llu-%llu, %llu frames, submits of 100 ms+ %llu (%.0f ms)%s\n",
                    kName[phase], why, (phase_t0 - t_start) / 1e9, (now - t_start) / 1e9, (unsigned long long)replay0,
                    (unsigned long long)g_replays, (unsigned long long)(g_frames_posted - frames0), (unsigned long long)(n - n0),
                    (ns - ns0) / 1e6, proc_core3 ? "" : " (no core 3: cores unchanged)");
        std::fflush(stdout);
    };
    if (!started) {
        started = true;
        t_start = phase_t0 = now; n0 = n; ns0 = ns; frames0 = g_frames_posted; replay0 = g_replays;
        apply(0);
        std::printf("[MIXAB] on: four phases of %llu s (A cores 0-3 + worker 1, B cores 0-2 + worker 1, C cores 0-3, D cores 0-2)%s\n",
                    (unsigned long long)(period_ns / 1000000000ull), proc_core3 ? "" : "; no core 3 in this process");
        std::fflush(stdout);
        return;
    }
    if (g_bench_started.load(std::memory_order_relaxed)) {
        end_line("ended by the GPU bench");
        stopped = true;
        apply(0);
        return;
    }
    if (now - phase_t0 < period_ns) return;
    end_line("ended");
    phase = (phase + 1) & 3;
    apply(phase);
    phase_t0 = now; n0 = n; ns0 = ns; frames0 = g_frames_posted; replay0 = g_replays;
}
void ab_cycle_tick() {
    // LOTR (30 Nov 2026, console gameplay 4): without LSWTCS_ABCYCLE the measured state below is applied, as TCS's player profile
    // does with ABCYCLE=6 and one state (one state = the same settings re-applied every period). LSWTCS_ABCYCLE=0: none of them (as before).
#ifdef LSW_GAME_LOTR
    static const uint64_t period_ns = [] { const char* e = getenv("LSWTCS_ABCYCLE"); return uint64_t(e ? atoi(e) : 6) * 1000000000ull; }();
#else
    static const uint64_t period_ns = [] { const char* e = getenv("LSWTCS_ABCYCLE"); return uint64_t(e ? atoi(e) : 0) * 1000000000ull; }();
#endif
    static const bool toggles_set = [] { const char* e = getenv("LSWTCS_ABTOGGLE"); return e && *e; }();
    if (!period_ns && !toggles_set) return;
    auto parse = [](const char* e, const char* dflt) {
        std::vector<std::string> v;
        std::string list = e ? e : dflt;
        for (size_t at = 0; at <= list.size();) {
            const size_t comma = std::min(list.find(',', at), list.size());
            if (comma > at) v.push_back(list.substr(at, comma - at));
            at = comma + 1;
        }
        return v;
    };
    // Two phases in one session: LSWTCS_ABSTATES until the player first comes back to the hub from a level, then LSWTCS_ABSTATES2
    // (if set). Run 21's request: one session instead of two, with a clean first pass before anything that may leave a trace.
#ifdef LSW_GAME_LOTR
    // Console gameplay 4 (build 162, handheld, level, 9 visit pairs of 15 s): MPSHBIkwregdqn against M, frame 185 -> 131 ms, frames per
    // second x1.418 (90 % interval 1.408-1.428). TCS's player state without A X U N (they broke LOTR's audio, emulator run 202) and L
    // (needs LSWTCS_SPINREAL=1 from boot).
    // Console gameplay 9 (build 197, handheld, level, 15 s windows, 1900+ draws): b +14.5 % frames/s (90 %: +1.0 to +27.9), bm +72.1 %
    // (+66.7 to +77.5) against MPSHBIkwregdqn; bmy -10.4 % against bm. b and m are in the default since build 198;
    // LSWTCS_ABSTATES=MPSHBIkwregdqn turns them off.
    // Console gameplay 11 (build 211p, handheld, level, 15 s windows without captures): bmyz +33.1 % frames/s (90 %: +24.0 to
    // +42.2, 3 windows each) against bm; bmWyz +16.8 %, bmW +9.2 % (not shown), bms -4.8 % (not shown). y and z are in the
    // default since build 212; LSWTCS_ABSTATES=MPSHBIkwregdqnbm turns them off.
    // Console gameplay 12 (build 215p, handheld, level from 330 s, 15 s windows, 7-8 each): bmyz1 +30.8 % frames/s (90 %: +25.2 to
    // +36.3) against bmyz, 17.98 against 13.75; 1 is in the default since build 216; LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz turns it off.
    // Console gameplays 13-14 (216p, 217p, handheld, still view): i (the EDRAM depth restore) +1.0 % and +0.5 % frames/s (neutral);
    // gameplay 14's automatic captures: with i the grey band is gone (mountains, towers and the far army show) and the far blur
    // leaves the middle of the picture sharp (end_present sharpness 214.7 against 127.0; the bottom rows stay blurred: state 3
    // tries a fix). i is in the default since build 219; LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1 turns it off.
    // Console gameplays 14-15 (217p, 219p, handheld, still view): 7 (handheld configuration 0x92220007, memory 1600 MHz) +5.1 %
    // (90 %: +0.7 to +9.4) and +8.2 % (+6.5 to +10.0) frames/s; main's CPU 39.0 against 41.1 ms a frame. Gameplay 15's capture of
    // 3: the restored depth in rows 512-720 equals the G-buffer's (0.94664 / 0.95259 at (640,600) / (200,600); 0.99742 / 0.99690
    // without 3), the bottom rows sharp, nothing missing; speed +0.3 % (neutral). 7 and 3 are in the default since build 220;
    // LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i turns them off.
    // Console gameplay 16 (221p, handheld, still view): 5 (the arena copy on a helper thread while the frame is planned) +2.7 %
    // frames/s against 1i37 from 300 s (90 %: +1.1 to +4.3; +0.9 %, -2.9 to +4.6, from the script's end, where the first windows
    // were not load-matched); the GPU's idle gap between frames 3.2 -> 0.5 ms (p50), the render thread's upload 3.85 -> 0.19 ms;
    // 1i375's capture right. In the default since build 222; LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i37 turns it off.
    // Console gameplay 25 (235p, handheld, still view, 3-4 windows a state): * (the G-buffer's tile copies handed over) GPU -1.39 ms
    // (90 %: +-0.54), its resolves -1.22 (+-0.23), frames/s +1.2 % (not shown), captures normal; @ (the free XAudio thread on core 3,
    // 4-core forwarder only) the render thread's replay 40.5 -> 33.0 ms (median; -10.1 +-5.3 mean), frames/s +2.8 % (not shown: the
    // GPU and the main thread hold the frame). 6 (the 3D scene at 12/16 of each side; gameplay 18: GPU ~42 -> 30.6 ms) by the maintainer's
    // choice (6 December 2026: 3/4 resolution approved). All three in the default since build 236;
    // LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375 turns them off.
    // < (the CPU at 1224 MHz through clkrst; gameplay 25: +6.1 % frames/s at full scale, shown) in the default since build 237 by
    // The maintainer's choice (6 December 2026: up to 1224 in handheld, never the docked/boost 1785 behind the player's back; 1020 comes back
    // above 70 C). LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6 turns it off.
    // Console 248p (build 248, handheld, open world still at ~6,200 recorded draws): " (every shadow cascade skipped at record)
    // 16.62 -> 18.63 frames/s (+12 %; render replay 48.8 -> 39.1 ms, the turn's sched 7 33.5 -> 28.3, GPU 33 -> 27); the maintainer prefers the
    // game without shadows (7 December 2026: the game looks better without shadows anyway). In the default since build 249;
    // LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6> (or LSWTCS_SHADOWSKIP=0) brings the shadows back.
    // > instead of < from build 249 (the maintainer, 7 December 2026: the high overclock is accepted now): the CPU at 1785 MHz in handheld,
    // 248p +27.7 % frames/s in the open world (shown); back to the configuration's clock above 70 C (LSWTCS_CPUCLK_MAXC).
    // LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6<" = the 1224 MHz default of builds 237-248.
    // | in the default from release 0.1.0 (the maintainer: "use a release com o maximo de performance"): console 249p second session +5.7 %
    // (21.2 / 21.3 against 20.1 frames/s, open world still); the water loses its reflection.
    // 9 (5/8 scale) instead of 6 from build 278 (the maintainer, 9 December 2026: every change that raised frames/s goes in the default): console
    // 277p +7.5 % frames/s (90 %: +1.4 to +13.5), GPU draws..present 26.9 -> 21.0 ms. LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6>"|
    // = the 3/4 default of builds 236-277.
    static const std::vector<std::string> states1 = parse(getenv("LSWTCS_ABSTATES"), "MPSHBIkwregdqnbmyz1i375@*9>\"|");
#else
    static const std::vector<std::string> states1 = parse(getenv("LSWTCS_ABSTATES"), "MA,M,A");
#endif
    static const std::vector<std::string> states2 = parse(getenv("LSWTCS_ABSTATES2"), "");
    static int phase_seen = 1;
    static uint64_t next_ns = 0;
    static size_t index = 0;
    const int phase = states2.empty() ? 1 : lsw_ab_phase();
    if (phase != phase_seen) {
        phase_seen = phase;
        index = 0;
        next_ns = 0;
        printf("[ABPHASE] phase %d from replay %llu\n", phase, (unsigned long long)g_replays);
        fflush(stdout);
    }
    const std::vector<std::string>& states = phase == 2 ? states2 : states1;
    const uint64_t now = gp_now();
    static const std::vector<std::string> toggles = parse(getenv("LSWTCS_ABTOGGLE"), "");
    static uint32_t toggle_seen = 0;
    static size_t toggle_at = 0;   // 0: the cycle above; k: toggles[k - 1]
    bool toggled = false;
    if (!toggles.empty()) {
        const uint32_t req = g_ab_toggle_request.load(std::memory_order_relaxed);
        if (req != toggle_seen) { toggle_seen = req; toggle_at = (toggle_at + 1) % (toggles.size() + 1); toggled = true; }
    }
    if (!toggled && (toggle_at || !period_ns)) return;   // a toggled state holds until the next press
    if (!toggle_at && (states.empty() || (!toggled && now < next_ns))) return;
    next_ns = now + period_ns;
    // A new order each round: in run 7's fixed order each state always followed the same one, so a level's rising or
    // falling load read as an effect of the state. Seeded from the clock, so runs differ.
    static std::vector<size_t> order;
    if (!toggle_at && index % states.size() == 0) {
        static uint64_t seed = now | 1;
        order.resize(states.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        for (size_t i = order.size(); i > 1; --i) {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            std::swap(order[i - 1], order[size_t(seed % i)]);
        }
    }
    if (!g_ab_state.empty()) {
        lsw_ab_stat_report(g_ab_state.c_str(), (unsigned long long)g_replays);
        lsw_walk_sites_report(g_ab_state.c_str());
        lsw_thread_cpu_report(g_ab_state.c_str(), (unsigned long long)g_replays);
        lsw_cswait_report(g_ab_state.c_str(), (unsigned long long)g_replays);
        static unsigned long long l_sets = 0, l_same = 0, l_bar = 0, l_ser = 0, l_rep = 0;
        static uint64_t l_ee = 0, l_eu = 0;
        { static uint64_t l_sk = 0; if (g_skipps_skipped != l_sk) printf("[SKIPPS] state %s: %llu draws of LSWTCS_GLSKIPPS's pixel shaders not issued%c", g_ab_state.c_str(), (unsigned long long)(g_skipps_skipped - l_sk), 10); l_sk = g_skipps_skipped; }
        printf("[EARLYZ] state %s: draws eligible %llu, drawn with the early-test variant %llu\n", g_ab_state.c_str(), (unsigned long long)(g_early_eligible - l_ee), (unsigned long long)(g_early_used - l_eu));
        {
            static uint64_t l_ed = 0, l_eu2 = 0;
            printf("[EPILOGUE] state %s: draws that could use a specialised epilogue %llu, drawn with it %llu\n", g_ab_state.c_str(),
                   (unsigned long long)(g_epi_drawn - l_ed), (unsigned long long)(g_epi_used - l_eu2));
            l_ed = g_epi_drawn; l_eu2 = g_epi_used;
            static uint64_t l_pe = 0, l_pu = 0;
            printf("[PREPASS] state %s: draws that could take a depth pre-pass %llu, drawn with it %llu\n", g_ab_state.c_str(),
                   (unsigned long long)(g_prepass_eligible - l_pe), (unsigned long long)(g_prepass_used - l_pu));
            l_pe = g_prepass_eligible; l_pu = g_prepass_used;
        }
        {
            char hb[400]; int hk = snprintf(hb, sizeof hb, "[EARLYZ] draws with the alpha-test code so far, by alpha function 0-7 (7 always), without / with alpha to coverage:");
            for (int a = 0; a < 8; ++a) hk += snprintf(hb + hk, sizeof hb - hk, " %d:%llu/%llu", a, (unsigned long long)g_alpha_hist[a][0], (unsigned long long)g_alpha_hist[a][1]);
            hk += snprintf(hb + hk, sizeof hb - hk, " | by depth control (stencil, z test, z write bits):");
            for (int a = 0; a < 8; ++a) hk += snprintf(hb + hk, sizeof hb - hk, " %d:%llu", a, (unsigned long long)g_alpha_depth[a]);
            hk += snprintf(hb + hk, sizeof hb - hk, " | by reference (0, <=0.25, <=0.5, <=0.75, more):");
            for (int a = 0; a < 5; ++a) hk += snprintf(hb + hk, sizeof hb - hk, " %llu", (unsigned long long)g_alpha_ref_hist[a]);
            puts(hb);
        }
        l_ee = g_early_eligible; l_eu = g_early_used;
        printf("[NVC0CB] state %s: %llu replays, blocks set %llu, skipped as unchanged %llu, constant cache barriers %llu, serializes %llu\n", g_ab_state.c_str(), (unsigned long long)g_replays - l_rep,
               lsw_nvc0_cb_sets - l_sets, lsw_nvc0_cb_same - l_same, lsw_nvc0_cb_barriers - l_bar, lsw_nvc0_cb_serializes - l_ser);
        {
            static unsigned long long l_zb, l_zi, l_zf, l_zg, l_zu, l_zc;
            printf("[ZCULL] state %s: framebuffers with ZCULL %llu, invalidated on a target change %llu, after depth-writing shaders %llu, "
                   "after blits, copies or foreign clears %llu, depth targets without it %llu, regions cut to fit %llu\n", g_ab_state.c_str(),
                   lsw_nvc0_zcull_binds - l_zb, lsw_nvc0_zcull_inval - l_zi, lsw_nvc0_zcull_inval_fp - l_zf, lsw_nvc0_zcull_forgets - l_zg,
                   lsw_nvc0_zcull_unsupported - l_zu, lsw_nvc0_zcull_clamped - l_zc);
            l_zb = lsw_nvc0_zcull_binds; l_zi = lsw_nvc0_zcull_inval; l_zf = lsw_nvc0_zcull_inval_fp; l_zg = lsw_nvc0_zcull_forgets;
            l_zu = lsw_nvc0_zcull_unsupported; l_zc = lsw_nvc0_zcull_clamped;
        }
        {
            static uint64_t l_qd, l_qt, l_qs, l_qc;
            printf("[QUADS] state %s: quad draws %llu, drawn as triangles %llu, kept on the geometry shader: indices in shared memory %llu, "
                   "program still building %llu\n", g_ab_state.c_str(), (unsigned long long)(g_quad_draws - l_qd),
                   (unsigned long long)(g_quad_as_tris - l_qt), (unsigned long long)(g_quad_kept_shm - l_qs), (unsigned long long)(g_quad_kept_compiling - l_qc));
            l_qd = g_quad_draws; l_qt = g_quad_as_tris; l_qs = g_quad_kept_shm; l_qc = g_quad_kept_compiling;
        }
        {
            static uint64_t l_no;
            printf("[NOOUT] state %s: draws with no colour, depth or stencil write not issued %llu%c", g_ab_state.c_str(),
                   (unsigned long long)(g_noout_skipped - l_no), 10);
            l_no = g_noout_skipped;
            static uint64_t l_cd, l_cr, l_ce;
            printf("[CLEARQUAD] state %s: clear rectangles cleared %llu, writing nothing %llu, drawn (state not a clear) %llu%c", g_ab_state.c_str(),
                   (unsigned long long)(g_clearquad_done - l_cd), (unsigned long long)(g_clearquad_empty - l_ce), (unsigned long long)(g_clearquad_refused - l_cr), 10);
            l_cd = g_clearquad_done; l_ce = g_clearquad_empty; l_cr = g_clearquad_refused;
            static uint64_t l_dc;
            printf("[DEADCLEAR] state %s: clear rectangles not issued (their depth target is never tested, written or resolved) %llu%c",
                   g_ab_state.c_str(), (unsigned long long)(g_deadclear_skipped - l_dc), 10);
            l_dc = g_deadclear_skipped;
            unsigned long long miss[6];
            lsw_clearquad_misses(miss);
            printf("[CLEARQUAD] state %s: the clear VS not marked: not a rect list %llu, not auto-index %llu, not 3 vertices %llu, viewport under 4096 %llu, fetch %llu, z differs %llu%c",
                   g_ab_state.c_str(), miss[0], miss[1], miss[2], miss[3], miss[4], miss[5], 10);
        }
        {
            static uint64_t l_c7;
            if (g_clamp7e3_draws != l_c7) printf("[CLAMP7E3] state %s: draws to 7e3 targets clamped %llu%c", g_ab_state.c_str(), (unsigned long long)(g_clamp7e3_draws - l_c7), 10);
            l_c7 = g_clamp7e3_draws;
        }
        static uint64_t l_slot[8];
        char ub[160]; int uk = snprintf(ub, sizeof ub, "[GLUBO] state %s, binding changes by block:", g_ab_state.c_str());
        for (int i = 0; i < 8; ++i) { uk += snprintf(ub + uk, sizeof ub - uk, " %llu", (unsigned long long)(g_ubo_slot[i] - l_slot[i])); l_slot[i] = g_ubo_slot[i]; }
        puts(ub);
        l_sets = lsw_nvc0_cb_sets; l_same = lsw_nvc0_cb_same; l_bar = lsw_nvc0_cb_barriers; l_ser = lsw_nvc0_cb_serializes; l_rep = g_replays;
    }
    if (toggle_at) {
        g_ab_state = toggles[toggle_at - 1];
        lsw_ab_tag = 0;
    } else {
        const size_t state_index = order[index++ % states.size()];
        g_ab_state = states[state_index];
        lsw_ab_tag = state_index < 7 ? uint32_t(state_index + 1 + (phase == 2 ? 8 : 0)) : 0;
    }
    if (toggled) {
        printf("[ABTOGGLE] press %u: %s %s from replay %llu\n", toggle_seen, toggle_at ? "toggle state" : "back to the profile's state",
               g_ab_state.c_str(), (unsigned long long)g_replays);
        fflush(stdout);
    }
    const auto has =[](char c) { return g_ab_state.find(c) != std::string::npos; };
    g_ut_off_ab = !has('M');
    g_km_ab_on = has('`');      // ` (build 246): plan_untile's key memo on (off by default; in build 245 the letter turned it off)
    g_ut_align_ab = has('u');   // u (29 November 2026): later tiles matched by their world draws when the clear quad counts differ (plan_untile aligned_tile)
    lsw_sched_ab_set(has('A'), has('W'));
    lsw_walk_ab_set(has('Y'), has('D'));
    lsw_walk_core_set(has('K') ? 2 : has('t') ? 3 : 0);   // t (log125): the ring walker on core 3 at 0x2D while the core-3 meter allows (kernel_stubs.cpp)
    // R: the render thread at 0x2C instead of 0x3B (run 22: the lowest but one, equal to the guest threads, which may run on its core,
    // and below the file loader's off-turn decompression there). G and C: guest thread priority and core (hw_profiler.cpp).
    svcSetThreadPriority(CUR_THREAD_HANDLE, has('R') ? 0x2C : g_render_prio_start);
    // 1 (build 215, "spread"): the guest threads on the turn one above (0x3A) the render and free main threads, which then get cores
    // 0-2 (ideal core 1) instead of one core each, so the kernel can put them on whichever core goes idle (kernel_stubs.cpp g_free_spread).
    lsw_guest_place_set(has('G') ? 0x2E : has('1') ? 0x3A : 0, has('C') ? 1 : 0);
    // 4 (build 216): with 1, cores 0-3 when the process has core 3 (a forwarder launch with "CPU Cores: 4": gameplay 12 had mask
    // 0xF and the guest threads started with mask 0xF already); the same as 1 otherwise. Core 3 also runs system services, which
    // sit above our priorities and preempt us there.
    static const bool proc_core3 = [] { u64 m = 0; return R_SUCCEEDED(svcGetInfo(&m, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (m & 8); }();
    const int spread_mask = has('1') ? (has('4') && proc_core3 ? 0xF : 7) : 0;
    lsw_free_spread_set(spread_mask);
    lsw_free_xa_mask_set(has('@') && proc_core3 ? 8 : 0);   // @ (build 234): the free XAudio thread on core 3 (kernel_stubs.cpp)
    {
        static int render_mask = 0;
        const int want = spread_mask ? spread_mask : 2;
        if (want != render_mask && R_SUCCEEDED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, u64(want)))) render_mask = want;
    }
    lsw_prep_memo_set(has('P'));
    // i (build 210): the EDRAM depth restore (depth_restore_maybe). Off, the far blur PS 5E91DF66 is tested against a depth buffer that holds
    // only the clear and the sky, so it blurs the whole picture (emulator runs 305-311, [GLDUMPZ]).
    g_depth_restore_ab = has('i');
    g_deadclear_ab = has('2');   // 2 (build 218): clear rectangles whose depth target nothing reads are not issued (plan_dead_clears)
    g_restore_skip_ab = has('3');   // 3 (build 219): with i, the depth restore skips the stitched second tile's stale part
    g_arena_async_ab = has('5');    // 5 (build 220): the arena copy on a helper thread while the frame is planned (arena_copy_start)
    // 8, 6, 9 (build 223, A1 of docs/08-plan-30fps-handheld.md): the scene drawn at 14/16, 12/16 or 10/16 of each side (1280x720 as
    // 1120x630, 960x540, 800x450) and scaled up at the present (res_scale_tick, scene_rescale). None of them: LSWTCS_RESSCALE, else full.
    g_res_sn_ab = has('6') ? 12u : has('8') ? 14u : has('9') ? 10u : 0u;
    lsw_shm_frame_hash_set(has('H'));
    lsw_free_main_ab_set(has('y'));   // y (stage 2): the main guest thread beside the turn, on core 2 at 0x3B
    lsw_free_job_ab_set(has('j'));    // j (gameplay 10): the job workers beside the turn, on core 1 at 0x3B
    lsw_free_main_core1_set(has('z'));   // z (gameplay 10): with y, the main thread on core 1 instead of core 2
    lsw_free_ab_set(has('m'));   // m (1 December 2026): the XAudio guest thread runs beside the turn holder, on core 2 (route 1, stage 1)
    lsw_shm_dirty_set(has('b'));   // b (1 December 2026): the walk hashes only pages written since their last hash (tools/passes/dirty_pages.py)
    lsw_xma_async_set(has('X'));
    lsw_lz2k_off_turn_set(has('X'));
    lsw_tile_relaxed_set(has('T'));
    lsw_native_mix_set(has('N'));
    lsw_audio_offturn_set(has('U'));
    lsw_inflate_offturn_set(has('x'));
    lsw_reads_off_set(has('s'));
    lsw_spin_real_set(has('L'));
    g_rt_pool = has('J') ? 3 : has('Z') ? 1 : 0;   // Z, J: compressed render targets (gl_rt.inc)
    g_early_z = has('F');   // F: early depth tests where the alpha test cannot discard, or depth and stencil are not written (program_early)
    g_early_force_ab = false;   // z is out after run 55: the tester saw transparency broken nearly everywhere (alpha references are about 0.5)
    g_epi_ab = has('e');   // e: pixel shader epilogues specialised for the draw (epilogue_ps); exact
    g_clamp7e3_ab = has('a');   // a (console gameplay 6): with e, 7e3 colour targets clamped and their alpha rounded to 2 bits as on the 360
#ifdef LSW_GAME_LOTR
    lsw_fncount_ab_set(has('l'));   // l: LOTR's per-call function counters on ([FNCOUNT]/[LASTFN]; off by default since build 186)
    lsw_tickprof_ab_set(has('V'));   // V (build 224): the main thread's frame timers on ([TICKPROF]; as LSWTCS_TICKPROF=1, for some states only)
    lsw_vsimem_ab_set(has('0'));     // 0 (build 225): draws run the VS microcode copied at its IM_LOAD, as the GPU does (the stretched triangles; LSWTCS_VSIMEM=1)
    lsw_finesleep_ab_set(has('+'));  // + (build 227): the free main thread's 1 ms guest sleeps last 100 us (LSWTCS_FINESLEEP=1; all letters and digits are taken)
    lsw_packruns_ab_set(has('='));   // = (build 231): shader float constants packed one register at a time (old; default copies runs; LSWTCS_PACKRUNS=0)
    lsw_reczero_ab_set(has('&'));    // & (build 231): the draw record zeroed whole (old; default zeroes all but the texture and sampler tables; LSWTCS_RECZERO=1)
    lsw_flush_ab_set(has('!'));      // ! (build 229): FZ stays off, the generated flush toggles never write FPCR (default since build 230; LSWTCS_FPCRFIXED=0 = off; tools/passes/flush_mask.py)
    g_rt7e3_r11_ab = has('^');       // ^ (build 229): 7e3 colour targets as R11F_G11F_B10F, 4 bytes a pixel (LSWTCS_RT7E3R11=1; gl_rt.inc)
    g_cq_glget_ab = has('~');        // ~ (build 230): clear quads read viewport, scissor and depth range back from GL (old; each read made glthread finish its queue)
#ifdef LSW_GAME_LOTR
    lsw_lotr_memcpy_ab_set(has('%'));   // % (build 230): LOTR's memcpy (sub_82C858A0) runs the guest code instead of a native copy (old)
#endif
#endif
    g_epi_ext = has('g');   // g: with e, also depth-writing shaders and an exponent bias of 1 (g_epi_ext)
    g_prepass_ab = has('p');   // p: depth pre-pass (prepass_ps); out after run 59 (-5.6 %), kept for the bench
    g_epi_derived = has('d');   // d: with e, fetch exponent scales of 1 and LOD biases of 0 as constants (epi_derived_bits)
    lsw_async_walk_set(has('I'));   // I: the frame's ring walk on its own thread (kernel_stubs.cpp)
    lsw_kick_walk_set(has('k'));    // k (lower case; every capital is taken): with I, the walker starts at each kick (async_walk_kick)
    lsw_hsio_nowait_set(has('h'));  // h: flushes do not wait for the GPU, as on a console whose CPU-GPU link trained (lsw_hsio_nowait_set)
    lsw_walk_prio_set(has('w') ? 0x3D : 0);   // w: the off-turn walk below the render thread's priority (kernel_stubs.cpp)
    lsw_ring_early_set(has('r'));   // r: the ring-space wait ends once the reader is past the window (ring_window_wait)
    lsw_walk_lean_set(has('n'));    // n (log126): no tile-skip capture or register hash in the walk (kernel_stubs.cpp)
    lsw_walk_float_set(has('f'));   // f: the off-turn walk on core 1 or 2, whichever has time
    lsw_nvc0_cb_dedupe = has('B');   // B: nouveau skips constant buffer binds that change nothing (mesa_cbdedupe_edits.py)
    lsw_nvc0_zcull = [] { const char* e = getenv("LSWTCS_ZCULL"); return e && e[0] == '1'; }() ? 1 : 0;   // was letter c (log62, no gain)
    g_skipps_ab = has('c');   // c (build 277): LSWTCS_GLSKIPPS's pixel shaders not drawn (default 4AC0A42C)   // c (log62): ZCULL set up in nouveau (mesa_zcull_edits.py); out after run 62, exact but no gain
    g_quad_tris = has('q');   // q (log63): quad lists as indexed triangles, without the quad geometry shader (quad_expand_frame)
    lsw_gpu_mem_set(has('7'));     // 7 (build 217): with the default v, the handheld configuration 0x92220007 (memory 1600 MHz; hw_monitor.cpp)
    lsw_cpu_clock_set(has('>') ? 1785u : has('<') ? 1224u : 0u);   // < > (build 234): CPU 1224 / 1785 MHz (hw_monitor.cpp), off by default
#ifdef LSW_GAME_LOTR
    lsw_detail_ab_set(has('_') ? 25 : has('-') ? 50 : 100, has('?') ? -400 : has('.') ? -800 : has('/') ? 50 : 100, has(':') ? 50 : 100);
    lsw_grass_ab_set(has('}') ? 25 : has('{') ? 50 : 100);
    lsw_foliage_bias_set(has(']') ? 8 : has('[') ? 4 : 0);
    lsw_light_ab_set((has('(') ? 1 : 0) | (has(')') ? 2 : 0) | (has('#') ? 8 : 0));   // '|' (ranges x0.5, builds 242-248) cut nothing; '|' is the early skip from 249
    lsw_shadow_skip_set(has('"') ? 1 : has('\\') ? 2 : 0);   // " \ (build 248; " in the default from 249): cascades skipped at record, all / all but the first (kernel_stubs.cpp)
    lsw_early_skip_set(has('|') ? 1 : 0);   // | (build 249): the open world's early 512x512 scene render (probably water reflection) skipped at record (kernel_stubs.cpp)
    // build 240: _ crowd LOD distances x0.25; . farclip capped at 800 units, ? at 400 (lotr_detail.inc)   // - / : (build 237): crowd LOD distances, farclip, special_draw_distance x0.5 (lotr_detail.inc)
#endif
    lsw_gpu_boost_set(has('v'));   // v (log92): handheld GPU at 460.8 MHz, the official configuration 0x92220008 (hw_monitor.cpp)
    lsw_gpu_clock_set(has('\'') ? 768u : 0u);   // ' (build 247): handheld GPU at 768 MHz, the docked clock (hw_monitor.cpp), off by default
    lsw_shm_age_set(has('E'));
    lsw_quantum_div_set(has('Q') ? 4 : 0);
    g_polyofs_on = has('O');
    g_glpipe_ab = has('$');   // $ (build 234): the glthread pipeline (LSWTCS_GLPIPE) per state; switched in the render loop
    g_handover_ab = has('o');   // o (log123): resolve hand-over instead of the copy (gl_rt.inc resolve_hand_over)
    g_region_ab = has('*');     // * (build 235): an untiled group's stitched copies handed over as one (gl_rt.inc region_finish)
    g_keep_view_fbo_ab = has(';');   // ; (build 246): handed-over views keep their framebuffers (gl_rt.inc keep_view_fbo)
    g_sc.key_valid = false;
    stitch_set(has('S'));
    ++g_ab_changes;
    g_ab_since_ns = gp_now();
    printf("[ABCYCLE] state %s from replay %llu, profile tag %u\n", g_ab_state.c_str(), (unsigned long long)g_replays, (unsigned)lsw_ab_tag);
    fflush(stdout);
}

// ---- [HITCH] (LSWTCS_HITCHMS=N, default 0 = off; 1 December 2026, for the stutters) ----------------------------------------
// A replay that comes N ms or more, and 1.8 times the normal interval or more, after the previous one prints what that interval held: the game's own frame time and real
// swap interval, this replay's time and its largest render categories (g_rp, the [GLPROF] names: program builds, texture
// decode and upload, resolves ...), the GPU wait and program-build hold, the CPU each thread used over the interval (largest
// first: a thread with little CPU was waiting), and the bytes the game read from its files. Up to 600 lines, then only the
// counts. [HITCHSUM] every 60 s: hitches by size and the time they took over the normal frame, by A/B state.
// LSWTCS_HWPROF_STALLMS (hw_profiler.cpp) gives the same stalls function by function.
// Build 257 (step 5 of the stutter plan): what the fence and plan parts of a hitch held. The plan's three parts (dead work,
// dead clears, untile) are timed apart; the driver counters say what the glthread worker had to make during the interval (a
// fence waits for that worker to drain the frame's GL calls): new nvc0 translations (dedup misses) and those read from
// lsw_nvc0.bin, new buffer objects (BO pool misses), textures, and programs built.
uint64_t g_plan_part_ns[3] = {};
void hitch_driver_text(char* out, size_t cap, bool print) {
    static uint64_t last[7] = {};
    uint64_t now[7] = {};
    unsigned hits = 0, misses = 0, checks = 0, mism = 0, kb = 0, loaded = 0, reused = 0, written = 0, checked = 0, differed = 0;
    if (lsw_nvc0_dedup_stats) lsw_nvc0_dedup_stats(&hits, &misses, &checks, &mism, &kb);
    if (lsw_nvc0_disk_stats) lsw_nvc0_disk_stats(&loaded, &reused, &written, &checked, &differed);
    uint64_t bh = 0, bm = 0, bk = 0, bd = 0, bb = 0, made = 0;
    int bstate = 0;
    if (lsw_bo_pool_stats) lsw_bo_pool_stats(&bh, &bm, &bk, &bd, &bb, &bstate, &made);
    now[0] = misses; now[1] = reused; now[2] = bm; now[3] = g_tex_created; now[4] = g_prog_compiled;
    now[5] = g_plan_part_ns[1]; now[6] = g_plan_part_ns[2];
    static uint64_t plan0_last = 0;
    const uint64_t plan0 = g_plan_part_ns[0];
    if (print)
        snprintf(out, cap, "plan parts dead %.1f, clears %.1f, untile %.1f | made: nvc0 %llu (%llu from disk), buffers %llu, textures %llu, programs %llu",
                 (plan0 - plan0_last) / 1e6, (now[5] - last[5]) / 1e6, (now[6] - last[6]) / 1e6,
                 (unsigned long long)(now[0] - last[0]), (unsigned long long)(now[1] - last[1]),
                 (unsigned long long)(now[2] - last[2]), (unsigned long long)(now[3] - last[3]),
                 (unsigned long long)(now[4] - last[4]));
    plan0_last = plan0;
    for (int k = 0; k < 7; ++k) last[k] = now[k];
}
void hitch_note(const LswGpuFrame& f, uint64_t now, uint64_t replay_ns, uint64_t gw, bool repeat) {
    static const double limit_ms = [] { const char* e = getenv("LSWTCS_HITCHMS"); return e ? atof(e) : 0.0; }();
    if (limit_ms <= 0) return;
    static uint64_t last_now = 0, rp_last[RP_COUNT] = {}, file_last = 0, t_sum = 0, printed = 0;
    static uint64_t n_frames = 0, n_hitch[4] = {}, over_ns = 0;
    static double median_ms = 33.0;   // a running estimate of the normal interval, for the time a hitch took beyond it
    char threads[400];
    const bool first = last_now == 0;
    const double ms = first ? 0.0 : (now - last_now) / 1e6;
    last_now = now;
    const uint64_t file_now = g_file_bytes_read.load(std::memory_order_relaxed), file_d = file_now - file_last;
    file_last = file_now;
    uint64_t rp_d[RP_COUNT];
    for (int k = 0; k < RP_COUNT; ++k) { rp_d[k] = g_rp[k] - rp_last[k]; rp_last[k] = g_rp[k]; }
    const bool hitch = !first && ms >= limit_ms && ms >= 1.8 * median_ms;   // long for this scene, not only over a fixed bar
    lsw_thread_cpu_interval(threads, sizeof threads, hitch && printed < 600 ? 1 : 0);
    char driver[240];
    driver[0] = 0;
    hitch_driver_text(driver, sizeof driver, hitch && printed < 600);
    if (first) { t_sum = now; return; }
    ++n_frames;
    if (!hitch) {
        median_ms += (ms > median_ms ? 0.5 : -0.5) * std::min(1.0, std::fabs(ms - median_ms));   // moves 0.5 ms a frame at most
    } else {
        ++n_hitch[ms < 100 ? 0 : ms < 250 ? 1 : ms < 1000 ? 2 : 3];
        over_ns += uint64_t((ms - median_ms) * 1e6);
        if (printed < 600) {
            ++printed;
            int order[RP_COUNT];
            for (int k = 0; k < RP_COUNT; ++k) order[k] = k;
            std::sort(order, order + RP_COUNT, [&](int a, int b) { return rp_d[a] > rp_d[b]; });
            char top[200];
            int k = 0;
            top[0] = 0;
            for (int j = 0; j < 4 && rp_d[order[j]] >= 500000; ++j)
                k += snprintf(top + k, sizeof top - k, " %s %.1f", kRpName[order[j]], rp_d[order[j]] / 1e6);
            printf("[HITCH] replay %llu t %.1f: %.0f ms since the last (normal %.0f) | game frame %.0f, swap interval %.0f | replay %.1f:%s"
                   " | gpu wait %.1f, program hold %.1f | draws %zu%s | file reads %.0f KB | cpu ms:%s | %s | %s\n",
                   (unsigned long long)g_replays, (now - t_sum) / 1e9, ms, median_ms, f.game_ft * 1000.0f, f.swap_real * 1000.0f,
                   replay_ns / 1e6, top[0] ? top : " -", gw / 1e6, g_frame_hold_ns / 1e6, f.draws.size(), repeat ? " (repeat)" : "",
                   file_d / 1024.0, threads[0] ? threads : " -", driver, g_ab_state.c_str());
        }
    }
    static uint64_t sum_last = 0;
    if (now - (sum_last ? sum_last : t_sum) >= 60000000000ull) {
        sum_last = now;
        printf("[HITCHSUM] t %.0f, %llu replays: hitches %llu (%.0f-100 ms %llu, 100-250 %llu, 250-1000 %llu, 1 s+ %llu), %.1f s beyond the"
               " normal %.0f ms frame | %s\n", (now - t_sum) / 1e9, (unsigned long long)n_frames,
               (unsigned long long)(n_hitch[0] + n_hitch[1] + n_hitch[2] + n_hitch[3]), limit_ms, (unsigned long long)n_hitch[0],
               (unsigned long long)n_hitch[1], (unsigned long long)n_hitch[2], (unsigned long long)n_hitch[3], over_ns / 1e9, median_ms,
               g_ab_state.c_str());
        fflush(stdout);
        n_frames = 0; over_ns = 0;
        for (auto& x : n_hitch) x = 0;
    }
}

void frame_log(const LswGpuFrame& f, uint64_t replay_ns) {
    if (!framelog_on()) return;
    static const bool cam_capture = env_on("LSWTCS_CAMCAPTURE", false);
    static const bool cam_log = env_on("LSWTCS_CAMLOG", false) || cam_capture || [] {
        const char* e = getenv("LSWTCS_CAMDUMP");
        return e && strtoull(e, nullptr, 10) != 0;
    }();
    static FILE* fl = [] {
        char name[96], path[104];
        lsw_log_path(name, sizeof name, "frames.log");
        lsw_log_async_path(path, sizeof path, name);
        FILE* x = fopen(path, "w");
        if (x) setvbuf(x, nullptr, _IOFBF, 32 * 1024);   // flushed every 30 lines below, into the ring of log_async.cpp
        if (x) fprintf(x, "# replay serial t_s game_ft_ms swap_real_ms replay_ms gpuwait_ms(prev) hold_ms draws | eye xyz | fwd xyz | "
                          "view block (register, layout C/R, draws agreeing / world draws) | turn_deg move | "
                          "audio buffers played, empty ms | merged tile groups | walk-time copies drawn\n");
        if (x) fprintf(x, "# camera diagnostics %s; NOCAM fields are placeholders when disabled\n", cam_log ? "on" : "off");
        return x;
    }();
    if (!fl) return;
    static uint64_t t0 = gp_now(), last_serial = 0, gpuwait_last = 0, last_capture_ns = 0;
    static uint32_t auto_shots = 0;
    static CamProbe prev;
    const uint64_t now = gp_now();
    const uint64_t gw = g_rp[RP_GPUWAIT] - gpuwait_last;
    gpuwait_last = g_rp[RP_GPUWAIT];
    const bool repeat = f.serial == last_serial;
    last_serial = f.serial;
    const CamProbe cam = cam_log ? cam_probe(f) : CamProbe{};
    float turn = 0, move = 0;
    if (cam.ok && prev.ok && !repeat) {
        const float d = std::clamp(cam.fwd[0] * prev.fwd[0] + cam.fwd[1] * prev.fwd[1] + cam.fwd[2] * prev.fwd[2], -1.0f, 1.0f);
        turn = std::acos(d) * 57.29578f;
        move = std::sqrt((cam.eye[0] - prev.eye[0]) * (cam.eye[0] - prev.eye[0]) + (cam.eye[1] - prev.eye[1]) * (cam.eye[1] - prev.eye[1]) +
                         (cam.eye[2] - prev.eye[2]) * (cam.eye[2] - prev.eye[2]));
    }
    static uint32_t marks_logged = 0;
    const uint32_t marks = g_frame_marks.load(std::memory_order_relaxed);
    if (marks != marks_logged) {
        marks_logged = marks;
        fprintf(fl, "# mark %u replay %llu t %.3f\n", marks, (unsigned long long)g_replays, (now - t0) / 1e9);
    }
    static uint32_t level_logged = 0;
    const uint32_t level_seq = lsw_level_seq();
    if (level_seq != level_logged) {
        level_logged = level_seq;
        char level[128];
        lsw_level_name(level, sizeof level);
        fprintf(fl, "# level %s replay %llu t %.3f\n", level, (unsigned long long)g_replays, (now - t0) / 1e9);
    }
    // Build 217: "# mode handheld|docked" at the start and at each change (one session can now hold a docked and a handheld part;
    // tools/ab_windows.py --mode keeps the windows of one mode and drops those that straddle a change).
    static int mode_logged = -1;
    const int op_mode = appletGetOperationMode() == AppletOperationMode_Handheld ? 0 : 1;
    if (op_mode != mode_logged) {
        mode_logged = op_mode;
        fprintf(fl, "# mode %s replay %llu t %.3f\n", op_mode ? "docked" : "handheld", (unsigned long long)g_replays, (now - t0) / 1e9);
    }
    static uint32_t views_logged = 1;
    if (g_split_views != views_logged) {
        views_logged = g_split_views;
        fprintf(fl, "# views %u replay %llu t %.3f\n", g_split_views, (unsigned long long)g_replays, (now - t0) / 1e9);
    }
    static uint32_t ab_logged = 0;
    if (g_ab_changes != ab_logged) {
        ab_logged = g_ab_changes;
        fprintf(fl, "# ab %s replay %llu t %.3f\n", g_ab_state.c_str(), (unsigned long long)g_replays, (now - t0) / 1e9);
    }
    uint64_t audio_played = 0, audio_empty_ns = 0;
    lsw_audio_stats(&audio_played, &audio_empty_ns);
    fprintf(fl, "%llu %llu%s %.3f %.1f %.1f %.1f %.1f %.1f %zu | %.2f %.2f %.2f | %.3f %.3f %.3f | c%u %c %u/%u | %.1f %.2f%s | %llu %llu | %u | %u\n",
            (unsigned long long)g_replays, (unsigned long long)f.serial, repeat ? "R" : "", (now - t0) / 1e9, f.game_ft * 1000.0f,
            f.swap_real * 1000.0f, replay_ns / 1e6, gw / 1e6, g_frame_hold_ns / 1e6, f.draws.size(), cam.eye[0], cam.eye[1], cam.eye[2],
            cam.fwd[0], cam.fwd[1], cam.fwd[2], cam.reg, cam.layout, cam.votes, cam.draws, turn, move, cam.ok ? "" : " NOCAM",
            (unsigned long long)audio_played, (unsigned long long)(audio_empty_ns / 1000000), g_frame_groups, g_frame_copies);
    hitch_note(f, now, replay_ns, gw, repeat);
    // Camera memory around the globals that hold the view matrix (LSWTCS_CAMFIND, Eden 2026-10-10), kept for the last
    // 16 replays; a sudden turn writes camdump_<replay>.txt: every word 16 replays earlier and now, changed words
    // marked, with float values. For the level-start camera that parks at the world origin (Kamino, 2026-10-10): the
    // camera's target / position fields, then a data breakpoint on them (PC build) finds the code writing the zero.
    static const uint32_t kCamRanges[][2] = {{0x830B5F00u, 0x830B6400u}, {0x82FC6400u, 0x82FC6700u},
                                              {0x82FE7800u, 0x82FE7A00u}, {0x82FF5400u, 0x82FF5700u}};
    static std::vector<uint32_t> cam_hist[16];
    if (cam_capture) {

        std::vector<uint32_t>& h = cam_hist[g_replays % 16];
        h.clear();
        for (const auto& rg : kCamRanges)
            for (uint32_t a = rg[0]; a < rg[1]; a += 4) h.push_back(__builtin_bswap32(*reinterpret_cast<const uint32_t*>(g_base + a)));
    }
    // Opt-in (LSWTCS_CAMCAPTURE=1): every hub/level entry is a camera cut, and the capture stalls that load by
    // seconds (Eden hub entry 2026-10-11: 7.8 s replay + 8.2 s swap) and costs the game clock as much.
    if (cam_capture && turn > 40.0f && auto_shots < 10 && now - last_capture_ns > 20000000000ull) {
        const std::vector<uint32_t>& was = cam_hist[(g_replays + 1) % 16];   // 15 replays ago (oldest kept)
        const std::vector<uint32_t>& is = cam_hist[g_replays % 16];
        char name[48];
        snprintf(name, sizeof name, "camdump_%llu.txt", (unsigned long long)g_replays);
        if (FILE* cf = fopen(name, "w"); cf && was.size() == is.size()) {
            fprintf(cf, "# replay %llu, camera turned %.1f deg; columns: address, 15 replays earlier, now (hex and float), * = changed\n",
                    (unsigned long long)g_replays, turn);
            size_t i = 0;
            for (const auto& rg : kCamRanges)
                for (uint32_t a = rg[0]; a < rg[1]; a += 4, ++i) {
                    float fw, fi;
                    memcpy(&fw, &was[i], 4); memcpy(&fi, &is[i], 4);
                    fprintf(cf, "%08X %08X %08X %c %14.5g %14.5g\n", a, was[i], is[i], was[i] != is[i] ? '*' : ' ', fw, fi);
                }
            fclose(cf);
        }
        printf("[FRAMELOG] camera memory written to %s\n", name);
        g_cam_auto_capture = true;
        last_capture_ns = now;
        ++auto_shots;
        fprintf(fl, "# camera turned %.1f deg in one frame: capturing replay %llu\n", turn, (unsigned long long)g_replays + 1);
        printf("[FRAMELOG] camera turned %.1f deg in one frame at replay %llu: auto capture\n", turn, (unsigned long long)g_replays);
        fflush(stdout);
    }
    if (cam.ok && !repeat) prev = cam;
    static uint32_t lines = 0;
    if ((++lines % 30) == 0 || g_cam_auto_capture) fflush(fl);
}

// log75: the frame's new textures are made before its draws (LSWTCS_TEXPREPASS, default on). Mesa 20.1's glthread runs every
// glTexSubImage / glCompressedTexSubImage with _mesa_glthread_finish_before: the render thread waits until the GL thread has
// executed everything queued so far. Made inside the draw loop, each new texture (and each of its mips) waited for the draws
// queued before it: run 75's [TEXSLOW] had 5 KB textures taking 19 ms and a 2 MB one 9 ms, the cost per call, not per byte.
// Before the draws the queue holds little. A texture whose memory a resolve of this frame (or an earlier one still kept) may
// cover is left to the draw loop, so it is never made from guest memory before the resolve's copy lands there.
bool texture_prepass_on() {
    static const bool on = env_on("LSWTCS_TEXPREPASS", true);
    return on;
}
// log78: the pre-pass decodes its new textures on several threads (LSWTCS_TEXPARALLEL, default on): the render thread and two
// helpers, one on core 2 at 0x2C (above the compile worker) and one on core 0 at 0x3B (the guest threads' priority: it runs when
// they wait, as at an area entry, where the guest is held behind the render thread). Run 79: decoding (untiling and byte swaps,
// pure CPU) took 2.2 ms a texture on the render thread, 9 ms for a BC1 1024x1024, and an area entry brings 80-200 textures. The
// GL calls stay on the render thread, in the old order.
// log79: each texture is uploaded as soon as it is decoded, while the helpers decode the next ones (log78 decoded all, then uploaded
// all). Run 80, the hub's arrival (86 textures): decode fell from 278 to 113 ms against run 79, but the uploads took 459 ms instead of
// 200, 19 of them waiting 13-41 ms (about a display refresh) where run 79 had 6, and the next frame waited 420 ms on one 10 KB upload.
struct DecodeJob {
    uint32_t f6[6]; uint64_t key; std::vector<FetchKey> fks;
    const uint8_t* src = nullptr;   // log88: the texture's copy, else guest memory
    LswGpuTexDesc d; std::vector<uint8_t> buf; bool ok = false; uint64_t ns = 0;
};
struct DecodePool {
    std::mutex m;
    std::condition_variable cv, done_cv;
    std::vector<DecodeJob>* jobs = nullptr;
    uint8_t* ready = nullptr;   // per job: 1 once decoded (atomic access)
    size_t n = 0;
    std::atomic<size_t> next{0}, done{0};
    bool open = false;
    int active = 0;
    uint64_t gen = 0;
};
DecodePool g_dpool;
uint8_t* decode_reserve(void* c, uint32_t bytes) {
    auto* v = static_cast<std::vector<uint8_t>*>(c);
    v->resize(bytes);
    return v->data();
}
void decode_one(DecodeJob& j, const uint8_t* phys) {
    const uint64_t t0 = gp_now();
    j.ok = lsw_gpu_decode_texture_into(j.f6, j.src ? j.src : phys, &j.d, decode_reserve, &j.buf) && j.d.ok;
    j.ns = gp_now() - t0;
}
// Decodes the next job nobody has taken; false when none is left.
bool decode_take(const uint8_t* phys) {
    const size_t i = g_dpool.next.fetch_add(1);
    if (i >= g_dpool.n) return false;
    decode_one((*g_dpool.jobs)[i], phys);
    __atomic_store_n(&g_dpool.ready[i], uint8_t(1), __ATOMIC_RELEASE);
    g_dpool.done.fetch_add(1);
    g_dpool.done_cv.notify_all();   // without the lock: the render thread's wait also times out every 1 ms
    return true;
}
void decode_drain(const uint8_t* phys) {
    while (decode_take(phys)) {}
}
void decode_helper(int core, int prio) {
    lsw_prof_register(core == 2 ? "texdec_2" : "texdec_0", -1);
    // log99-100 moved the core-0 helper to the fourth core. Runs 106-107: it used 0.0 % of core 3, yet texture pre-passes
    // stalled 0.3-2.9 s in `units` (10 in run 107, none in run 105 with the helper on core 0): the pass waits at its end for
    // every helper that joined the batch, and on core 3 the helper was apparently not run for seconds. Back on core 0 (log101).
    pin_to_core(core, "texture decode helper");
    svcSetThreadPriority(CUR_THREAD_HANDLE, prio);
    uint64_t seen = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(g_dpool.m);
            g_dpool.cv.wait(lk, [&] { return g_dpool.open && g_dpool.gen != seen; });
            seen = g_dpool.gen;
            ++g_dpool.active;   // under the lock that closes the batch: no helper joins a closed one
        }
        decode_drain(g_base + 0x80000000ull);
        {
            std::lock_guard<std::mutex> lk(g_dpool.m);
            --g_dpool.active;
        }
        g_dpool.done_cv.notify_all();
    }
}
// Render thread: decodes the jobs (with the helpers from 3 jobs on) and calls upload(job) for each in order, as soon as it is decoded.
// While the next job in order is still being decoded by a helper, this thread decodes one not taken yet.
template <class Upload>
void decode_and_upload(std::vector<DecodeJob>& jobs, Upload&& upload) {
    const uint8_t* phys = g_base + 0x80000000ull;
    static const bool par = env_on("LSWTCS_TEXPARALLEL", true);
    if (!par || jobs.size() < 3) {
        for (DecodeJob& j : jobs) {
            {
                RpScope rp(RP_DECODE);
                const uint64_t t0 = gp_now();
                decode_one(j, phys);
                g_dec_wall_ns += gp_now() - t0;
                g_dec_work_ns += j.ns;
            }
            upload(j);
        }
        return;
    }
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread(decode_helper, 2, 0x2C).detach();
        std::thread(decode_helper, 0, 0x3B).detach();
    });
    std::vector<uint8_t> ready(jobs.size(), 0);
    {
        std::lock_guard<std::mutex> lk(g_dpool.m);
        g_dpool.jobs = &jobs;
        g_dpool.ready = ready.data();
        g_dpool.n = jobs.size();
        g_dpool.next.store(0);
        g_dpool.done.store(0);
        g_dpool.open = true;
        ++g_dpool.gen;
    }
    g_dpool.cv.notify_all();
    for (size_t i = 0; i < jobs.size(); ++i) {
        {
            RpScope rp(RP_DECODE);
            const uint64_t t0 = gp_now();
            while (!__atomic_load_n(&ready[i], __ATOMIC_ACQUIRE)) {
                if (decode_take(phys)) continue;
                std::unique_lock<std::mutex> lk(g_dpool.m);
                g_dpool.done_cv.wait_for(lk, std::chrono::milliseconds(1),
                                         [&] { return __atomic_load_n(&ready[i], __ATOMIC_ACQUIRE) != 0; });
            }
            g_dec_wall_ns += gp_now() - t0;
        }
        upload(jobs[i]);
    }
    {
        RpScope rp(RP_DECWAIT);
        std::unique_lock<std::mutex> lk(g_dpool.m);
        g_dpool.open = false;
        g_dpool.done_cv.wait(lk, [&] { return g_dpool.active == 0; });
        g_dpool.jobs = nullptr;
        g_dpool.ready = nullptr;
        g_dpool.n = 0;
    }
    ++g_dec_batches;
    for (const DecodeJob& j : jobs) g_dec_work_ns += j.ns;
}

void texture_prepass(const LswGpuFrame& f, bool gpurt) {
    std::vector<std::pair<uint32_t, uint32_t>> dst;   // this frame's resolve destinations, bytes (8 a pixel: an upper bound)
    for (const LswGpuDrawRec& r : f.draws)
        if (r.kind == 1) {
            const uint32_t b = r.rs_dest & 0x1FFFFFFFu;
            dst.emplace_back(b, b + std::max(1u, r.rs_dest_pitch) * std::max(1u, r.rs_dest_height) * 8u);
        }
    const uint8_t* phys = g_base + 0x80000000ull;
    const uint32_t made0 = g_tex_created;
    std::vector<DecodeJob> jobs;
    std::unordered_map<uint64_t, size_t> job_of_key;
    for (const LswGpuDrawRec& r : f.draws) {
        if (r.kind == 1) continue;
        const uint32_t* fetch_all = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_fetch_off);
        for (const void* sp : {r.ps_dxbc, r.vs_dxbc}) {
            const auto* s = static_cast<const LswGlShader*>(sp);
            if (!s) continue;
            for (const LswGlShaderUnit& u : s->units) {
                const uint32_t* f6 = fetch_all + (u.fetch_constant & 31) * 6;
                FetchKey fk; memcpy(fk.w, f6, sizeof fk.w);
                if (g_tex_memo.count(fk)) continue;
                uint32_t base = 0, fmt = 0, gswz = 0, w = 0, h = 0, dim = 0;
                if (!lsw_gpu_texture_info(f6, &base, &fmt, &gswz, &w, &h, &dim)) continue;
                uint64_t key;
                const uint8_t* src = tex_source(f6, phys);   // log88
                { RpScope rp(RP_TEXKEY); key = lsw_gpu_texture_key(f6, src); }
                auto it = g_textures.find(key);
                if (it != g_textures.end()) {   // known: memoise it as get_texture would
                    it->second.last_used = g_replays;
                    g_tex_memo.emplace(fk, it->second);
                    continue;
                }
                const uint32_t b = base & 0x1FFFFFFFu, end = b + std::max(1u, w) * std::max(1u, h) * 8u;
                bool covered = false;
                for (const auto& d : dst) if (b < d.second && d.first < end) { covered = true; break; }
                if (!covered && gpurt)
                    for (const auto& kv : g_resolved) if (kv.first >= b && kv.first < end) { covered = true; break; }
                if (covered) { ++g_tex_pre_skipped; continue; }
                auto [jt, fresh] = job_of_key.emplace(key, jobs.size());
                if (fresh) {
                    jobs.emplace_back();
                    memcpy(jobs.back().f6, f6, sizeof jobs.back().f6);
                    jobs.back().key = key;
                    jobs.back().src = src == phys ? nullptr : src;
                }
                jobs[jt->second].fks.push_back(fk);
            }
        }
    }
    if (jobs.empty()) return;
    // The GL side in order, on this thread, as get_texture does.
    static uint64_t since_flush = 0;
    decode_and_upload(jobs, [&](DecodeJob& j) {
        GlTex t;
        if (j.ok) {
            RpScope rp(RP_TEXUP);
            const uint64_t u0 = gp_now(), sync0 = g_sync_wait_ns;
            t = create_texture(j.d);
            note_texture_cost(j.d, j.ns, gp_now() - u0, g_sync_wait_ns - sync0);
        }
        t.last_used = g_replays;
        g_tex_bytes += t.bytes;
        g_textures.emplace(j.key, t);
        for (const FetchKey& fk : j.fks) g_tex_memo.emplace(fk, t);
        std::vector<uint8_t>().swap(j.buf);
        // log76: a flush every 16 MB of new textures lets the copies' fences pass and their staging ranges return
        // to Mesa's suballocator, which keeps every slab it ever made (mesa_texstage_edits.py).
        since_flush += t.bytes;
        if (since_flush >= (16ull << 20)) { glFlush(); since_flush = 0; }
    });
    g_tex_pre_made += g_tex_created - made0;
}

PresentSrc replay() {
    g_inputcheck_rendered=false;
    if (!g_replay_same) { RpScope rp(RP_TAKE); gpu_frame_take(); }
    LswGpuFrame& f = g_gpu_frame_render;   // replayed again if no newer frame was published
    g_snap_keep.clear();          // log88: the previous replay's texture copies
    g_replay_serial = f.serial;
    ++g_replays;
    g_last_frame_draws.store(uint32_t(f.draws.size()), std::memory_order_relaxed);   // 30 Nov 2026: the input script's waitdraws
    level_watch();
    // log119: the kept nvc0 translations reach the card every 300 replays (Mesa writes them through a 256 KB buffer, and a
    // session closed from the HOME menu never flushes it), on the background file thread.
    if (lsw_nvc0_disk_flush && g_replays % 300 == 0) lsw_bg_submit_other(1, [] { lsw_nvc0_disk_flush(); });
    // log114: the GLSL of shaders translated off-thread (LSWTCS_GLXLATEASYNC) is read from here on, so every translation queued
    // so far must be done; queued ones run here meanwhile. (log115 also asked for the programs of draws already translated while
    // waiting; in the emulator that changed nothing measurable, so it was taken out in log116.)
    if (const uint64_t target = lsw_xlate_queued(); !lsw_xlate_done_reached(target)) {
        RpScope rp(RP_PROGRAM);
        const uint64_t t0 = gp_now();
        uint32_t here = 0;
        while (!lsw_xlate_done_reached(target)) {
            if (lsw_xlate_run_one()) ++here;
            else lsw_xlate_wait_done(target, 1);
        }
        printf("[XLATEWAIT] replay %llu: %.1f ms, %u run here\n", (unsigned long long)g_replays, (gp_now() - t0) / 1e6, here);
    }
    ++g_gl_epoch;   // present / capture / clears changed state since the last replay
    {   // Run 119 (test, off by default, LSWTCS_RTRECREATE=1): every colour render target gets new storage each replay (a new GL name), to see whether the sampled view follows
        static const bool on = env_on("LSWTCS_RTRECREATE", false);
        if (on) for (auto it = g_rts.begin(); it != g_rts.end();) { if (!it->second.depth) { host_tex_free(it->second.t); it = g_rts.erase(it); } else ++it; }
    }
    g_tex_memo.clear();
    const bool gpurt = gpurt_on();
    const uint64_t replay_t0 = gp_now();
    uint64_t rp0[RP_COUNT];
    memcpy(rp0, g_rp, sizeof rp0);
    const uint32_t prog0 = g_prog_compiled, tex0 = g_tex_created;
    const uint64_t sync0 = g_sync_wait_ns;
    g_long_sync_used = 0;
    uint64_t ml_ns0, ml_cont0, ml_calls0;
    lsw_malloc_lock_stats(&ml_ns0, &ml_cont0, &ml_calls0);
    g_prog_pending_draws = 0;
    g_frame_hold_ns = 0;
    {   // capture this replay? (trigger file checked twice a second, or the GLTEST frames)
        static const bool gltest = env_on("LSWTCS_GLTEST", false);
        static uint64_t next_check = 0;
        g_capture_frame = gltest && (g_replays == 300 || g_replays == 1500);
        // LSWTCS_SHOTAT=a,b,c: capture these replays (screenshot + per-draw log) without a trigger file
        // (the Switch has no way to create shot_now mid-run).
        static const std::vector<uint64_t> shot_at = [] {
            std::vector<uint64_t> v;
            if (const char* e = getenv("LSWTCS_SHOTAT"))
                for (const char* q = e; *q;) { v.push_back(strtoull(q, const_cast<char**>(&q), 10)); while (*q == ',' || *q == ' ') ++q; if (*q && (*q < '0' || *q > '9')) break; }
            return v;
        }();
        for (uint64_t a : shot_at) if (a == g_replays) g_capture_frame = true;
        // Build 217, LSWTCS_SHOTSTATES=STATE,STATE,...: one capture in each listed A/B state per operation mode (handheld, docked),
        // LSWTCS_SHOTSTATES_S seconds (default 7) into a window of that state, once the input script is over (done, failed or the player
        // took over) and the frame is a level frame (1900+ records). Console gameplay 12 and 13 had no capture in a window of state i,
        // so the depth restore's picture stayed unverified twice. [SHOTSTATE] names each.
        {
            static const std::vector<std::string> shot_states = [] {
                std::vector<std::string> v;
                const std::string list = getenv("LSWTCS_SHOTSTATES") ? getenv("LSWTCS_SHOTSTATES") : "";
                for (size_t at = 0; at <= list.size();) {
                    const size_t comma = std::min(list.find(',', at), list.size());
                    if (comma > at) v.push_back(list.substr(at, comma - at));
                    at = comma + 1;
                }
                return v;
            }();
            static const uint64_t shot_delay_ns = [] { const char* e = getenv("LSWTCS_SHOTSTATES_S"); return uint64_t(e ? atof(e) * 1e9 : 7e9); }();
            // LSWTCS_SHOTSTATES_ANYTIME=1 (emulator tests: tools/emu_run.py stops at the script's end): also while the script runs.
            static const bool shot_anytime = env_on("LSWTCS_SHOTSTATES_ANYTIME", false);
            if (!shot_states.empty() && !g_capture_frame && f.draws.size() >= 1900 && (shot_anytime || lsw_script_over()) &&
                std::find(shot_states.begin(), shot_states.end(), g_ab_state) != shot_states.end() && gp_now() - g_ab_since_ns >= shot_delay_ns) {
                static std::set<std::string> taken;
                const bool docked = appletGetOperationMode() != AppletOperationMode_Handheld;
                if (taken.insert(g_ab_state + (docked ? "/docked" : "/handheld")).second) {
                    g_capture_frame = true;
                    printf("[SHOTSTATE] capture in state %s (%s) at replay %llu, %.1f s into the window%c", g_ab_state.c_str(),
                           docked ? "docked" : "handheld", (unsigned long long)g_replays, (gp_now() - g_ab_since_ns) / 1e9, 10);
                    fflush(stdout);
                }
            }
        }
        if (g_cam_auto_capture) { g_cam_auto_capture = false; g_capture_frame = true; }   // frame_log: sudden camera turn
        static const bool file_trigger = env_on("LSWTCS_TRIGGERS", false);   // a query of the SD card each time; the combos need none
        if (file_trigger && g_replays >= next_check) {
            next_check = g_replays + 30;
            if (FILE* t = fopen("shot_now", "rb")) { fclose(t); remove("shot_now"); g_capture_frame = true; }
        }
        if (!g_replay_same) {
            // Light frames (title, menus, loading): under 150 records. A light stretch after play (4 light replays after 30 heavy
            // ones) moves the load mode on (kernel_stubs.cpp, lsw_load_light_edge), so each load runs in one mode.
            static uint32_t light_run = 0, heavy_run = 0;
            static bool in_light = true;
            if (f.draws.size() < 150) { ++light_run; heavy_run = 0; } else { ++heavy_run; light_run = 0; }
            if (!in_light && light_run >= 4) { in_light = true; lsw_load_light_edge(uint32_t(g_replays)); }
            if (in_light && heavy_run >= 30) in_light = false;
            // Frozen scene (log66): the game paused behind a menu, as the hub's character selection (run 65: about 300 records,
            // constant for seconds, by position because it was not light). Each scene draw (depth tested, not the 720-row HUD
            // viewport) gives a hash of its shaders and first 512 bytes of vertex constants; a replay where at most 1 % of them are
            // new to the previous replay is frozen. Animated characters, water and a moving camera change far more than 1 %.
            // Build 211: the scene part (the hash of every scene draw's constants) runs on one replay in LSWTCS_FROZENEVERY (default 4) and
            // compares with the last replay it ran on; its run counters count those replays, so the thresholds below are divided by it
            // (20 frozen replays, 10 without a scene, 3 live). Console gameplay 10: that hash was 7.1 % of the render thread's samples in bm.
            static const uint32_t frozen_every = [] { const char* e = getenv("LSWTCS_FROZENEVERY"); const int v = e ? atoi(e) : 4; return uint32_t(v >= 1 && v <= 16 ? v : 4); }();
            static uint32_t frozen_tick = 0;
            const bool scene_check = ++frozen_tick % frozen_every == 0;
            static std::vector<uint64_t> prev, now;
            now.clear();
            uint32_t ui = 0, icons = 0;
            for (const LswGpuDrawRec& d : f.draws) {
                if (d.kind != 0 || is_clear_quad(d)) continue;
                if (d.viewport[3] >= 719.5f && d.viewport[3] <= 720.5f) {
                    ++ui;
                    // A button icon (log68): one quad (quad list, 4 vertices) of the 256x128 DXT5 icon sheet. In the cantina shop the text
                    // shader draws "B" and "A" this way before "Exit" and "Select" (run 67, replay 2768: draws 313 and 311, by the depth probe).
                    if (d.gs_type == 3 && d.vertex_count == 4 && d.ib_count == 0 && d.ps_tex_count >= 1 && size_t(d.cb_fetch_off) + 768 <= f.arena.size()) {
                        const uint32_t* f6 = reinterpret_cast<const uint32_t*>(f.arena.data() + d.cb_fetch_off) + (d.ps_tex_fetch[0] & 31) * 6;
                        uint32_t tbase = 0, tfmt = 0, tswz = 0, tw = 0, th = 0, tdim = 0;
                        if (lsw_gpu_texture_info(f6, &tbase, &tfmt, &tswz, &tw, &th, &tdim) && tfmt == 20 && tw == 256 && th == 128) ++icons;
                    }
                    continue;
                }
                if (!scene_check || !(d.depthcontrol & 2)) continue;
                uint64_t h = d.vs_key * 0x9E3779B97F4A7C15ull ^ d.ps_key;
                const uint32_t n = std::min<uint32_t>(d.cb_vsf_size, 512);
                if (n && size_t(d.cb_vsf_off) + n <= f.arena.size()) h ^= XXH3_64bits(f.arena.data() + d.cb_vsf_off, n);
                now.push_back(h);
            }
            std::sort(now.begin(), now.end());
            size_t fresh = 0;
            for (size_t i = 0, j = 0; i < now.size(); ++i) {
                while (j < prev.size() && prev[j] < now[i]) ++j;
                if (j < prev.size() && prev[j] == now[i]) ++j; else ++fresh;
            }
            const bool frozen = now.size() >= 30 && fresh * 100 <= now.size();
            static uint32_t frozen_run = 0, live_run = 0;
            if (scene_check) { if (frozen) { ++frozen_run; live_run = 0; } else { ++live_run; frozen_run = 0; } }
            // No scene at all (log67): the hub's character selection draws 171 records, all HUD (144 in the 720-row viewport),
            // and no scene draw, so it was neither light nor frozen (run 66). Play always has hundreds of scene draws.
            static uint32_t noscene_run = 0;
            if (scene_check) { if (now.size() < 30 && f.draws.size() >= 150) ++noscene_run; else noscene_run = 0; }
            // Button prompts (log68): the cantina shop is a live scene (196-317 scene draws, all of them new each replay, run 67) with
            // "B Exit" and "A Select" over it, so none of the rules above saw a menu. Play's HUD drew no icon in any capture (runs 64-67);
            // a menu shows two prompts or more, a hint during play would show one.
            static uint32_t icon_run = 0, no_icon_run = 0;
            if (icons >= 2) { ++icon_run; no_icon_run = 0; } else { ++no_icon_run; icon_run = 0; }
            static bool menu = false, prompts = false, shown = false;
            const uint32_t fe = frozen_every;
            if (light_run >= 30 || frozen_run * fe >= 20 || noscene_run * fe >= 10) menu = true;
            else if (heavy_run >= 3 && live_run * fe >= 3 && live_run && scene_check && now.size() >= 30) menu = false;
            if (icon_run >= 10) prompts = true;
            else if (no_icon_run >= 10) prompts = false;
            if (menu != g_pad_menu.load(std::memory_order_relaxed)) g_pad_menu.store(menu, std::memory_order_relaxed);   // build 269
            if ((menu || prompts) != shown) {
                shown = menu || prompts;
                g_frame_light.store(shown, std::memory_order_relaxed);
                static uint32_t lines = 0;
                if (lines++ < 400) {
                    printf("[MENUPROBE] replay %llu: %s (%zu records, %zu scene draws, %zu new, %u HUD-viewport draws, %u button icons)\n",
                           (unsigned long long)g_replays,
                           !shown ? "play"
                           : menu ? (light_run >= 30 ? "light, a menu or a loading screen" : noscene_run * frozen_every >= 10 ? "no scene, a menu" : "frozen scene, a menu")
                                  : "button prompts, a menu over a live scene",
                           f.draws.size(), now.size(), fresh, ui, icons);
                    fflush(stdout);
                }
            }
            static uint64_t next_line = 0;   // every 10 s: what the test sees, to tune it
            if (gp_now() >= next_line) {
                next_line = gp_now() + 10000000000ull;
                printf("[MENUPROBE] replay %llu: %zu records, %zu scene draws, %zu new to the last replay, %u HUD-viewport draws, %u button icons, "
                       "frozen run %u, menu %d\n", (unsigned long long)g_replays, f.draws.size(), now.size(), fresh, ui, icons, frozen_run, int(shown));
                fflush(stdout);
            }
            if (scene_check) prev.swap(now);
        }
        // Capture combo: this replay, not the next file check (log6 session: shots came 10-29 replays after the press).
        if (const uint32_t req = g_replay_same ? 0u : g_capture_request.exchange(0, std::memory_order_relaxed)) {
            g_capture_frame = true;
            g_resdump_requested = req == 2;
            g_hist_dump_requested = true;
            printf("[CAPCOMBO] %s capture at replay %llu\n", req == 2 ? "full" : "light", (unsigned long long)g_replays);
            lsw_ft_ring_dump();
        }
        // LSWTCS_STALLSHOTS=1: capture a few replays right after a replay of 1 s or more (scene transitions).
        static const bool stall_shots = env_on("LSWTCS_STALLSHOTS", false);
        // LSWTCS_STALLSHOTOFFS=a,b,c: replays after the stall to capture (default 1,4,8,12,16,24,32,48).
        static const std::vector<uint64_t> offs = [] {
            std::vector<uint64_t> v;
            const char* e = getenv("LSWTCS_STALLSHOTOFFS");
            for (const char* q = e ? e : "1,4,8,12,16,24,32,48"; *q;) {
                v.push_back(strtoull(q, const_cast<char**>(&q), 10));
                while (*q == ',' || *q == ' ') ++q;
                if (*q && (*q < '0' || *q > '9')) break;
            }
            return v;
        }();
        if (stall_shots && g_stall_replay) {
            const uint64_t d = g_replays - g_stall_replay;
            uint64_t last = 0;
            for (uint64_t o : offs) { if (o == d) g_capture_frame = true; last = std::max(last, o); }
            if (d > last) g_stall_replay = 0;
        }
    }
    if (g_capture_frame) printf("[GLDRAWCAP] ==== replay %llu: %zu records ====\n", (unsigned long long)g_replays, f.draws.size());
    PresentSrc present{g_scene_fbo, kSceneW, kSceneH};
    if (!gpurt) {   // LSWTCS_GPURT=0: everything into the scene FBO, cleared per frame
        glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glStencilMask(0xFF);
        glClearColor(0.05f, 0.05f, 0.08f, 1.0f);   // the PC replay's backbuffer clear colour
        glClearDepthf(1.0f);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }
    if (f.draws.empty()) { span_stamp(SPAN_DRAWS); return present; }
    // Arena (constants + indices) -> one buffer, bound as UBO ranges and as the index buffer. A ring of
    // three fixed buffers, reallocated only when a frame needs more: orphaning one buffer every frame
    // (glBufferData) ran Eden out of GPU address space in the hub.
    arena_upload(f);
    {   // DIAG (LSWTCS_GLGPUPROF=N): GPU timestamps in every Nth replay (gpu_stamp / gpu_prof_finish)
        static const uint64_t every = [] { const char* e = getenv("LSWTCS_GLGPUPROF"); return uint64_t(e ? atoi(e) : 0); }();
        g_gpuprof_frame = every && (g_replays % every) == 0;
        // The heaviest frames are few, and run 10 sampled them once: more often there, at most every fifth of the period.
        // 1300 draws since log34: with one tile (LSWTCS_ONETILE) the heaviest frames have about 2,000, and run 33 sampled only 11 frames.
        static uint64_t last_heavy = 0;
        if (every && !g_gpuprof_frame && f.draws.size() >= 1300 && g_replays - last_heavy >= every / 5) g_gpuprof_frame = true;
        if (every && g_capture_frame) g_gpuprof_frame = true;   // a captured frame also has its cost per pass, next to its picture and draw list
        if (g_bench_kind >= 0) g_gpuprof_frame = true;
        inv_frame_begin(f);
        if (g_gpuprof_frame) last_heavy = g_replays;
        static const int split = [] { const char* e = getenv("LSWTCS_GLGPUSPLIT"); return e ? atoi(e) : 0; }();
        static uint64_t samples = 0;
        const uint64_t kind = g_bench_kind >= 0 ? uint64_t(g_bench_kind) : g_gpuprof_frame && split ? samples++ % (split >= 2 ? 6 : 3) : 0;
        g_gpuprof_nopix = kind >= 1;
        g_gpuprof_novtx = kind >= 2;
        g_gpuprof_noubo = kind >= 3;
        g_gpuprof_notex = kind >= 4;
        g_gpuprof_nostate = kind >= 5;
        g_gpuprof_verts = 0;
        gpu_stamp(GK_START);
        span_stamp(SPAN_DRAWS);
    }
    const uint64_t t_arena = gp_now(), t_arena_in = g_rp_scoped;
    // Per-draw system-constant copies with swizzle overrides for resolved textures (2 MB per frame).
    static GLuint patch_ring[3] = {};
    constexpr GLsizeiptr kPatchCap = GLsizeiptr(2) << 20;
    if (!patch_ring[g_ring_i]) {
        glGenBuffers(1, &patch_ring[g_ring_i]);
        glBindBuffer(GL_UNIFORM_BUFFER, patch_ring[g_ring_i]);
        glBufferData(GL_UNIFORM_BUFFER, kPatchCap, nullptr, GL_DYNAMIC_DRAW);
    }
    const GLuint patch_buf = patch_ring[g_ring_i];
    GLintptr patch_off = 0;
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_shm);
    rp_close(RP_UPLOAD, t_arena, t_arena_in);
    uint32_t copies = 0;
    // Shared-memory ranges: GPU copies out of the arena buffer, which already holds their bytes
    // (LSWTCS_GLSHMCOPY=0: glBufferSubData). A CPU write into the 512 MB buffer every draw reads makes
    // nouveau wait for the GPU to finish all work submitted so far: 3 copies of ~13 KB cost 11.3 ms per
    // hub replay in Eden and up to 4.8 s per stalled replay on a cold start (2026-10-07, [GLPROF] shm).
    static const bool shm_gpu_copy = env_on("LSWTCS_GLSHMCOPY", true);
    if (shm_gpu_copy) {
        glBindBuffer(GL_COPY_READ_BUFFER, g_arena);
        glBindBuffer(GL_COPY_WRITE_BUFFER, g_shm);
    }
    auto upload = [&](const LswGpuRange& rg) {
        if (rg.arena_off == kLswRangeResident || GLsizeiptr(rg.phys) + rg.size > kShmSize) return;
        RpScope rp(RP_SHM);
        if (shm_gpu_copy) {
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, GLintptr(rg.arena_off), GLintptr(rg.phys),
                                GLsizeiptr(rg.size));
        } else {
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_shm);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, GLintptr(rg.phys), GLsizeiptr(rg.size), f.arena.data() + rg.arena_off);
        }
        ++copies;
    };
    // State 5: while the helper copies into the mapped arena, its prelude copies wait until arena_copy_finish (after the plan).
    const bool prelude_held = g_acopy_pending;
    if (!prelude_held) for (const LswGpuRange& rg : f.prelude) upload(rg);
    // All-or-nothing frames: if any draw's program is still compiling in the background, run none of
    // the frame (drawing a subset leaves render targets half-built and the composites show garbage:
    // stray texture atlases on black, Eden 2026-10-07) and keep showing the last complete frame. The
    // frame's shared-memory uploads still happen (residency tracking counts on them).
    if (gpurt && g_num_workers > 0) {
        const uint32_t pending0 = g_prog_pending_draws;
        for (const LswGpuDrawRec& r : f.draws) {
            if (r.kind != 0) continue;
            const auto* vs = static_cast<const LswGlShader*>(r.vs_dxbc);
            const auto* gs = static_cast<const LswGlShader*>(r.gs_dxbc);
            if (!vs || (r.gs_type && !gs)) continue;
            RpScope rp(RP_PROGRAM);
            program(vs, static_cast<const LswGlShader*>(r.ps_dxbc), gs);   // requests the compile if needed
        }
        if (g_prog_pending_draws != pending0 && prog_wait_mode()) {
            RpScope rp(RP_PROGRAM);
            const uint64_t th = gp_now();
            const bool settled = wait_frame_programs();
            g_frame_hold_ns += gp_now() - th;
            if (settled) g_prog_pending_draws = pending0;   // the draw loop below finds them settled (else: held below, build 257)
        }
        if (const uint32_t waiting = g_prog_pending_draws - pending0) {
            if (prelude_held) { arena_copy_finish(); for (const LswGpuRange& rg : f.prelude) upload(rg); }
            for (const LswGpuDrawRec& r : f.draws)
                if (r.kind == 0) for (uint32_t k = 0; k < r.range_count; ++k) upload(f.ranges[r.first_range + k]);
            ++g_frames_held;
            if ((g_frames_held % 60) == 1) {
                size_t queued;
                { std::lock_guard<std::mutex> lk(g_prog_mtx); queued = g_prog_queue.size(); }
                printf("[GLHOLD] replay %llu: frame held (%u of %zu records wait on programs, %zu programs queued), %llu frames held so far\n",
                       (unsigned long long)g_replays, waiting, f.draws.size(), queued, (unsigned long long)g_frames_held);
                fflush(stdout);
            }
            if (g_last_good.tex) present = present_of(g_last_good, kSceneW, kSceneH);
            return present;
        }
    }
    uint32_t drawn = 0, no_prog = 0, no_gs = 0, no_rt = 0, resolves = 0, patched = 0;
    uint32_t by_gs[4] = {};   // drawn: plain, point list, rectangle list, quad list
    g_res_tex_binds = 0;
    std::vector<UnitBind> units;
    std::vector<std::pair<uint32_t, uint32_t>> swz;
    uint32_t draw_i = 0;
    uint32_t dead_draws = 0, dead_resolves = 0;
    std::vector<uint8_t> dead;   // per record: 1 = skip the draw, 2 = skip the resolve's copy
    const uint64_t t_plan = gp_now(), t_plan_in = g_rp_scoped;
    if (gpurt) plan_dead_work(f, dead); else dead.assign(f.draws.size(), 0);
    const uint64_t t_plan1 = gp_now();
    if (gpurt) plan_dead_clears(f, dead);   // build 218, state 2: clear rectangles whose depth target nothing reads (dead 3)
    const uint64_t t_plan2 = gp_now();
    g_plan_part_ns[0] += t_plan1 - t_plan; g_plan_part_ns[1] += t_plan2 - t_plan1;
    static UntilePlan ut;
    g_frame_copies = 0;
    struct UntileTime { uint64_t t0; ~UntileTime() { g_plan_part_ns[2] += gp_now() - t0; } };
    if (gpurt) { UntileTime ut_time{gp_now()}; plan_untile(f, ut); } else { ut.act.assign(f.draws.size(), UT_NONE); ut.clear.assign(f.draws.size(), 0); ut.order.resize(f.draws.size()); for (size_t i = 0; i < f.draws.size(); ++i) ut.order[i] = uint32_t(i); ut.arg.assign(f.draws.size(), 0); ut.arg2.assign(f.draws.size(), 0); }
    if(f.input_mismatch.difference && f.serial!=g_inputcheck_captured_serial && g_inputcheck_capture_count<2) {
        const auto& m=f.input_mismatch;
        printf("[INPUTCHECK] MATCH serial=%llu replay=%llu source=%s record=%u reference=%u difference=0x%X; capturing exact replay\n",
            (unsigned long long)f.serial,(unsigned long long)g_replays,m.source==1?"recorder-reuse":"untile-merge",m.record,m.reference,m.difference);
        auto report=[&](FILE* file) {
            if(!file)return;
            fprintf(file,"serial=%llu replay=%llu source=%u record=%u reference=%u difference=0x%X\n",
                (unsigned long long)f.serial,(unsigned long long)g_replays,m.source,m.record,m.reference,m.difference);
            fprintf(file,"expected state=%016llX vertices=%016llX indices=%016llX system=%016llX status=%u bytes=%llu\n",
                (unsigned long long)m.expected.state,(unsigned long long)m.expected.vertices,(unsigned long long)m.expected.indices,
                (unsigned long long)m.expected.system,m.expected.status,(unsigned long long)m.expected.bytes);
            fprintf(file,"actual state=%016llX vertices=%016llX indices=%016llX system=%016llX status=%u bytes=%llu\n",
                (unsigned long long)m.actual.state,(unsigned long long)m.actual.vertices,(unsigned long long)m.actual.indices,
                (unsigned long long)m.actual.system,m.actual.status,(unsigned long long)m.actual.bytes);
            fprintf(file,"coverage reuses=%u merges=%u incomplete=%u hashed=%llu diagnostic_ns=%llu\n",
                f.input_check_reuses,f.input_check_merges,f.input_check_skipped,
                (unsigned long long)f.input_check_bytes,(unsigned long long)f.input_check_ns);
        };
        report(stdout);fflush(stdout);
        char name[64];snprintf(name,sizeof name,"inputcheck_%llu.txt",(unsigned long long)f.serial);
        if(FILE* file=fopen(name,"wb")){report(file);fclose(file);}
        g_capture_frame=true;
    }
    g_frame_groups = ut.groups;
    {   // Build 239 (7 December 2026): split screen. Play session 1 (docked co-op): frames with 2 merged tile groups had 5405 draws
        // p50 against 2170 with 1 group (the scene drawn twice, two views; unverified as split screen but consistent) and 54 against
        // 30 ms. [SPLIT] marks each change held for 30 replays (with the seconds of the previous view count); frames.log gets "# views N".
        static uint32_t shown = 1, cand = 1, held = 0;
        static uint64_t since_ns = 0;
        const uint32_t views = ut.groups >= 2 ? 2 : 1;
        if (views != cand) { cand = views; held = 0; }
        if (cand != shown && ++held >= 30) {
            const uint64_t now = gp_now();
            printf("[SPLIT] replay %llu: the scene is drawn %s now (%u tile groups, %zu draws); %.1f s with %u view%s before\n",
                   (unsigned long long)g_replays, cand == 2 ? "twice (split screen)" : "once (one view)", ut.groups, f.draws.size(),
                   since_ns ? (now - since_ns) / 1e9 : 0.0, shown, shown == 2 ? "s" : "");
            fflush(stdout);
            shown = cand; since_ns = now;
            g_split_views = shown;
        }
    }
    lsw_prof_note_draws(uint32_t(f.draws.size()));
    g_chain_draws = uint32_t(f.draws.size());
    rp_close(RP_PLAN, t_plan, t_plan_in);
    if (prelude_held) { arena_copy_finish(); for (const LswGpuRange& rg : f.prelude) upload(rg); }   // state 5
    quad_expand_frame(f);   // state q
    GLuint ebo_bound = g_arena;   // arena_upload bound the arena as the index buffer
    const uint64_t t_loop = gp_now(), t_loop_in = g_rp_scoped;
    LswGpuDrawRec rmod;   // a record with the untiling changes (scissor extended / resolve rows shifted)
    if (texture_prepass_on()) { RpScope rp(RP_UNITS); texture_prepass(f, gpurt); }
    for (const uint32_t rec_order : ut.order) {
        const size_t rec_i = rec_order;
        const LswGpuDrawRec& r_orig = f.draws[rec_i];
        const LswGpuDrawRec* rp_ = &r_orig;
        if (ut.act[rec_i] == UT_EXTEND) {
            rmod = r_orig;
            const uint32_t top = uint32_t(ut.arg[rec_i]) >> 16, bot = uint32_t(ut.arg[rec_i]) & 0xFFFF;
            const uint32_t left = uint32_t(ut.arg2[rec_i]) >> 16, right = uint32_t(ut.arg2[rec_i]) & 0xFFFF;
            rmod.scissor[0] = left;
            rmod.scissor[1] = top;
            rmod.scissor[2] = right - left;
            rmod.scissor[3] = bot - top;
            rp_ = &rmod;
        } else if (ut.act[rec_i] == UT_SHIFT_CLEAR) {   // a later tile's clear quad, moved down to its tile's rows
            rmod = r_orig;
            uint32_t csx, csy; msaa_scale(r_orig.surf_info, csx, csy);
            const int32_t rows = ut.arg[rec_i] / int32_t(csy);
            rmod.viewport[1] += float(rows);
            rmod.scissor[1] += uint32_t(rows);
            rp_ = &rmod;
        } else if (ut.act[rec_i] == UT_SHIFT_RESOLVE) {
            rmod = r_orig;
            rmod.rs_rect[1] += ut.arg[rec_i];
            rmod.rs_rect[3] += ut.arg[rec_i];
            rp_ = &rmod;
        }
        const LswGpuDrawRec& r = *rp_;
        if (ut.act[rec_i] == UT_SKIP) {   // a later tile's repeat of a tile-0 draw: tile 0 covered its rows
            ++draw_i;
            // Residency, as below (a walk-time copy shares tile 0's ranges, uploaded there).
            if (!r.tile_repeat) for (uint32_t k = 0; k < r.range_count; ++k) upload(f.ranges[r.first_range + k]);
            continue;
        }
        if (r.tile_repeat) {
            // A walk-time copy (kernel_stubs.cpp tile skipping) outside an untiled group: drawn like any record (it has
            // its own tile's viewport, scissor and system constants, lsw_gpu_tile_state). Until 2026-10-11 these were
            // dropped, and everything below tile 0 that only those tiles drew went missing (characters cut off at row
            // 320 in an Episode I level). Counted: it means the walk's repeat check and plan_untile disagree.
            ++g_frame_copies;
            static uint64_t n = 0;
            if ((++n % 1000) == 1) printf("[GLUNTILE] %llu walk-time tile copies outside an untiled group drawn\n", (unsigned long long)n);
        }
        if (r.kind == 1) {   // EDRAM resolve
            if (g_capture_frame)
                printf("[GLDRAWCAP] #%u RESOLVE src=%u rect=%d,%d..%d,%d pitch=%u -> 0x%08X %ux%u at %d,%d tfmt=%u clr c%u d%u\n", draw_i, r.rs_src,
                       r.rs_rect[0], r.rs_rect[1], r.rs_rect[2], r.rs_rect[3], r.surf_info & 0x3FFF, r.rs_dest, r.rs_dest_pitch,
                       r.rs_dest_height, r.rs_dest_x, r.rs_dest_y, r.rs_dest_fmt, r.rs_clear_color, r.rs_clear_depth);
            ++draw_i;
            if (g_capture_frame) postdbg_resolve(f, r, uint32_t(rec_i), false);
            struct PostdbgAfter { const LswGpuFrame& f; const LswGpuDrawRec& r; uint32_t i; ~PostdbgAfter() { if (g_capture_frame) postdbg_resolve(f, r, i, true); } } postdbg_after{f, r, uint32_t(rec_i)};
            if (gpurt && !g_bench_noresolve) {
                RpScope rp(RP_RESOLVE);
                const bool copy = dead[rec_i] != 2 && !bench_skips_copy(r);   // bench: "resolve copies off" keeps the clears
                if (!copy) ++dead_resolves;
                static std::vector<LswGpuDrawRec> held;   // resolves of an untiled group whose clears wait
                if (ut.clear[rec_i]) {
                    g_region_defer = true;    // build 235: stitched copies of whole target rows wait (gl_rt.inc region_finish)
                    do_resolve(r, copy, false);
                    g_region_defer = false;
                    held.push_back(r);
                    if (ut.clear[rec_i] == 2) {
                        region_finish();      // before the clears: hand over what the held copies cover exactly, copy the rest
                        for (const LswGpuDrawRec& h : held) do_resolve(h, false, true);
                        held.clear();
                    }
                } else {
                    do_resolve(r, copy);
                }
                ++resolves;
                pass_note_resolve(r);
                inv_note_resolve(r, copy);
                gpu_stamp(GK_RESOLVE);
            }
            continue;
        }
        if (!g_region_pending.empty()) region_copy_pending("draw", uint32_t(rec_i) | (uint32_t(ut.act[rec_i]) << 24));   // build 235: a draw may change a held copy's target or read its composite
        ++draw_i;
        // 1. Vertex data into shared memory (every recorded draw: residency tracking assumed it). A walk-time tile copy
        //    shares tile 0's ranges, uploaded with tile 0's record.
        if (!r.tile_repeat) for (uint32_t k = 0; k < r.range_count; ++k) upload(f.ranges[r.first_range + k]);
        if (dead[rec_i] == 1) { ++dead_draws; continue; }   // output only feeds a skipped resolve
        if (dead[rec_i] == 3) { ++g_deadclear_skipped; continue; }   // build 218: a clear rectangle whose depth target nothing reads
        // Build 213 (LSWTCS_GLSKIPNOOUT=0 off): a draw that can change nothing here is not issued: every colour write masked off
        // (RB_COLOR_MASK 0), no depth write (RB_DEPTHCONTROL bit 2, with bit 1) and no stencil (bit 0). Memory-exporting shaders are
        // dropped by the bridge already, and nothing reads occlusion counts. Console gameplay 11: ~1,000 such point draws a level
        // frame (VS CF3046249BD855C7, 512 points, 16x16 scissor, no PS), 3.5-21 ms of GPU ([GLGPU] "points") plus their binds.
        // Capture frames keep them, so [GLDRAWCAP] still lists them.
        {
            static const bool skip_noout = [] { const char* e = getenv("LSWTCS_GLSKIPNOOUT"); return !(e && e[0] == '0'); }();
            const bool zwrite = (r.depthcontrol & 6u) == 6u, stencil = (r.depthcontrol & 1u) != 0;
            if (skip_noout && !g_capture_frame && r.color_mask == 0 && !zwrite && !stencil) { ++g_noout_skipped; continue; }
        }
        const auto* vs = static_cast<const LswGlShader*>(r.vs_dxbc);
        const auto* ps = static_cast<const LswGlShader*>(r.ps_dxbc);
        const auto* gs = static_cast<const LswGlShader*>(r.gs_dxbc);
        if (r.gs_type && !gs) { ++no_gs; continue; }
        if (g_skipps_ab && ps && skipps_match(ps->key)) { ++g_skipps_skipped; continue; }   // letter c (build 277)
        // State q: the quad geometry shader gives way to indexed triangles once the program without it is built (quad_expand_frame).
        const LswGlShader* gs_eff = gs;
        bool quad_tris = false;
        if (r.gs_type == 3 && r.topology == 10 && vs) {
            ++g_quad_draws;
            if (g_quad_tris && (r.ib_count ? r.ib_count : r.vertex_count) >= 4) {
                if (r.ib_count && g_quad_exp_off[rec_i] == UINT32_MAX) ++g_quad_kept_shm;
                else if (!program_ready(vs, ps, nullptr)) ++g_quad_kept_compiling;
                else { gs_eff = nullptr; quad_tris = true; ++g_quad_as_tris; }
            }
        }
        GLuint prog = 0, prog_pre = 0, prog_main = 0;
        if (vs) {
            RpScope rp(RP_PROGRAM);
            prog = program(vs, ps, gs_eff);
            const GLuint prog_base = prog;
            if (prog && ps && !r.ps_writes_depth && early_ps(ps)) {
                const uint32_t* sys = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_sys_off);
                const uint32_t func = (sys[0] >> 11) & 7;
                ++g_alpha_hist[func][sys[44] != 0];
                {
                    float ref; memcpy(&ref, &sys[41], sizeof ref);
                    ++g_alpha_ref_hist[ref <= 0.0f ? 0 : ref <= 0.25f ? 1 : ref <= 0.5f ? 2 : ref <= 0.75f ? 3 : 4];
                }
                ++g_alpha_depth[r.depthcontrol & 7];
                if (g_early_force || g_early_force_ab) { const GLuint p = program_early(vs, ps, gs_eff, prog); if (p != prog) ++g_early_forced; prog = p; }
                // State F: the alpha test cannot discard, or (run 42: every such draw has the test on) the draw writes neither depth nor stencil
                // but tests depth: then a discard after an early test changes nothing either.
                else if (g_early_z && ((func == 7 && sys[44] == 0) || (r.depthcontrol & 7) == 2)) prog = program_early(vs, ps, gs_eff, prog);
            }
            if (prog && ps && !r.ps_writes_depth && (g_bench_trivial || g_bench_prewarm)) {   // log56 bench; built in the background before
                const GLuint p = program_trivial(vs, ps, gs_eff, prog);
                if (g_bench_trivial) { if (p != prog) ++g_bench_trivial_used; prog = p; }
            }
            if (prog && prog == prog_base && ps && (!r.ps_writes_depth || g_epi_ext) && (g_epi_ab || g_bench_epi)) {   // state e (epilogue_ps)
                const uint32_t* sys = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_sys_off);
                uint32_t bias_one = 0;   // color_exp_bias is system constant words 48-51
                if (g_epi_ext) for (int i = 0; i < 4; ++i) bias_one |= uint32_t(sys[48 + i] == 0x3F800000u) << i;
                const uint64_t dbits = g_epi_derived && r.cb_derived_off
                    ? epi_derived_bits(ps, reinterpret_cast<const float*>(f.arena.data() + r.cb_derived_off)) : 0;
                const uint32_t rt7e3 = g_clamp7e3_ab && r.edram_mode == 4 && ((r.color_info >> 16) & 0xF) == 3 ? 1u : 0u;   // state a
                if (rt7e3) ++g_clamp7e3_draws;
                const GLuint p = program_epilogue(vs, ps, gs_eff, prog, sys[0], sys[44], bias_one, dbits, rt7e3);
                ++g_epi_drawn;
                if (p != prog) ++g_epi_used;
                prog = p;
            }
            if (prog && ps && !r.ps_writes_depth && (g_prepass_ab || g_bench_prepass) && !g_bench_trivial && ps->units.size() >= 2 &&
                (r.depthcontrol & 7) == 6 && ((r.depthcontrol >> 4) & 7) == 3 && early_ps(ps)) {   // state p (prepass_ps)
                const uint32_t* sys = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_sys_off);
                if (sys[44] == 0) {
                    ++g_prepass_eligible;
                    uint32_t bias_one = 0;
                    if (g_epi_ext) for (int i = 0; i < 4; ++i) bias_one |= uint32_t(sys[48 + i] == 0x3F800000u) << i;
                    const LswGlShader* epi = epilogue_ps(ps, sys[0], 0, bias_one);
                    const LswGlShader* epi7 = epilogue_ps(ps, sys[0] | (7u << 11), 0, bias_one);
                    const LswGlShader* pre = epi ? prepass_ps(epi) : nullptr;
                    const LswGlShader* full = epi7 ? mainpass_ps(epi7) : nullptr;
                    if (pre && full) {
                        prog_pre = program_ready(vs, pre, gs_eff);
                        prog_main = program_ready(vs, full, gs_eff);
                        if (prog_pre && prog_main) ++g_prepass_used; else prog_pre = prog_main = 0;
                    }
                }
            }
        }
        if (!prog) { ++no_prog; continue; }
        static const bool kGlTest = env_on("LSWTCS_GLTEST", false);   // run 46: a getenv here per draw was about 7 % of the render thread
        if (kGlTest) dump_first_program(vs, ps, gs);
        // 2. Texture sources (may blit composites / views: before any binding).
        const uint32_t* fetch_all = reinterpret_cast<const uint32_t*>(f.arena.data() + r.cb_fetch_off);
        units.clear(); swz.clear(); g_unit_log.clear();
        {
            RpScope rp(RP_UNITS);
            collect_units(ps, fetch_all, gpurt, units, swz);
            collect_units(vs, fetch_all, gpurt, units, swz);
        }
        // 3. Render targets (sample space for MSAA surfaces).
        DrawTarget dt;
        const uint64_t t_rt = gp_now(), t_rt_in = g_rp_scoped;
        if (gpurt) {
            msaa_scale(r.surf_info, dt.msx, dt.msy);
            const bool color = r.edram_mode == 4 && r.ps_dxbc;
            uint32_t want = 0;
            if (color) {
                const uint32_t psm = r.ps_rt_mask ? r.ps_rt_mask : 1u;
                for (uint32_t i = 0; i < 4; ++i) if ((psm & (1u << i)) && ((r.color_mask >> (4 * i)) & 0xF)) want |= 1u << i;
                if (!want && (r.color_mask & 0xF)) want = 1u;
            }
            Rt* crts[4] = {};
            uint32_t nrt = 0;
            bool fail = false;
            for (uint32_t i = 0; i < 4; ++i)
                if (want & (1u << i)) {
                    crts[i] = rt_color(r.surf_info, i == 0 ? r.color_info : r.color_info_mrt[i]);
                    if (!crts[i]) fail = true;
                    nrt = i + 1;
                }
            Rt* drt = rt_depth(r.surf_info, r.depth_info);
            if (!drt || fail) { rp_close(RP_RT, t_rt, t_rt_in); ++no_rt; continue; }
            dt.nrt = nrt; dt.rt_w = drt->t.w; dt.rt_h = kRtH; dt.sn = drt->t.sn;
            const GLuint fbo = draw_fbo(crts, nrt, drt);
            g_sc.sync();
            g_sc.bind_fbo(fbo);
            depth_restore_maybe(f, r, drt, fbo);   // the EDRAM depth restore drawn as colour (the grey band); noexcept, no new block
        } else {
            g_sc.sync();
            g_sc.bind_fbo(g_scene_fbo);
        }
        rp_close(RP_RT, t_rt, t_rt_in);
        pass_note_draw(r, dt.nrt);
        inv_note_draw(r, dt.nrt, units.size());
        // 4. Program, constants, textures, state, draw.
        const uint64_t t_bind = gp_now(), t_bind_in = g_rp_scoped;
        g_sc.use_program(prog);
        if (!swz.empty() && !view_swizzle_on()) {   // system constants with the resolved textures' swizzles
            uint8_t sys[kLswGlClipPlaneOffset];
            memcpy(sys, f.arena.data() + r.cb_sys_off, sizeof sys);
            uint32_t* swizzles = reinterpret_cast<uint32_t*>(sys + 96);   // SystemConstants::texture_swizzles
            for (const auto& s : swz) {
                const uint32_t sh = 12 * (s.first & 1);
                swizzles[s.first >> 1] = (swizzles[s.first >> 1] & ~(0xFFFu << sh)) | ((s.second & 0xFFFu) << sh);
            }
            if (patch_off + GLintptr(sizeof sys) > kPatchCap) patch_off = 0;
            glBindBuffer(GL_UNIFORM_BUFFER, patch_buf);
            glBufferSubData(GL_UNIFORM_BUFFER, patch_off, sizeof sys, sys);
            g_sc.bind_ubo(0, patch_buf, patch_off, sizeof sys);
            patch_off += sizeof sys;
            ++patched;
        } else {
            g_sc.bind_ubo(0, g_arena, r.cb_sys_off, kLswGlClipPlaneOffset);
        }
        g_sc.bind_ubo(5, g_arena, r.cb_sys_off + kLswGlClipPlaneOffset, kLswGlClipPlaneSize);
        // A full 256-entry float block means relative addressing: the record padded it to 512 entries
        // (kernel_stubs.cpp put_float, LSWTCS_CBPAD) and the shader declares 512 (spirv_shader_translator.cc), so
        // bind all of it. Bound at 256 entries, skinning's c[a0+112..115] with a0 = 255 read past the range and
        // flung a vertex of Yoda across the screen (Switch 2026-10-11).
        static const bool cb_padded = [] { const char* e = getenv("LSWTCS_CBPAD"); return !(e && e[0] == '0'); }();
        auto float_cb_size = [](uint32_t size) { return cb_padded && size >= 256 * 16 ? 512u * 16 : std::max<uint32_t>(size, 16); };
        g_sc.bind_ubo(1, g_arena, r.cb_vsf_off, float_cb_size(r.cb_vsf_size));
        g_sc.bind_ubo(2, g_arena, r.cb_psf_off, float_cb_size(r.cb_psf_size));
        g_sc.bind_ubo(3, g_arena, r.cb_bool_off, 40 * 4);
        g_sc.bind_ubo(4, g_arena, r.cb_fetch_off, 192 * 4);
        if (r.cb_derived_off) g_sc.bind_ubo(kLswFetchDerivedBinding, g_arena, r.cb_derived_off, kLswFetchDerivedBytes);
        for (const UnitBind& u : units) g_sc.bind_unit(u.unit, u.target, g_bench_texnone ? 0 : u.tex, u.sampler, view_swizzle_on() && !g_bench_texnone, u.swz);
        rp_close(RP_BIND, t_bind, t_bind_in);
        {
            RpScope rp(RP_STATE);
            StateKey k;
            memset(&k, 0, sizeof k);   // padding too: compared with memcmp
            k.blend[0] = r.blendcontrol;
            for (int i = 1; i < 4; ++i) k.blend[i] = r.blend_mrt[i];
            k.color_mask = r.color_mask; k.has_ps = r.ps_dxbc != nullptr; k.ps_rt_mask = r.ps_rt_mask;
            k.depthcontrol = r.depthcontrol; k.stencil_ref = r.stencil_ref; k.sc_mode_cntl = r.sc_mode_cntl;
            if (g_polyofs_on) { k.poly_scale = r.poly_scale; k.poly_offset = r.poly_offset; }
            k.dbg = uint32_t(gl_dbg());
            memcpy(k.viewport, r.viewport, sizeof k.viewport);
            memcpy(k.scissor, r.scissor, sizeof k.scissor);
            k.dt = dt;
            // DIAG (GLGPUSPLIT=2, STATE FROZEN): only after a state-cache reset (a blit, clear or resolve changed GL state)
            if (g_sc_invalidate_pending) { g_sc.key_valid = false; g_sc_invalidate_pending = false; }
            if (!g_sc.key_valid || (!g_gpuprof_nostate && memcmp(&k, &g_sc.key, sizeof k) != 0)) {
                apply_state(r, dt);
                ++g_sc_changes[SC_STATE];
                g_sc.key = k;
                g_sc.key_valid = true;
                if (g_gpuprof_nopix) glScissor(0, 0, 1, 1);   // DIAG: PIXELS OFF (stays until the next apply_state)
            }
        }
        {   // Run 159 (LOTR, diagnostic, LSWTCS_CAMPROBE=1): c0-c7 of the first MRT draw of one replay every 150, to see whether the camera moves
            static const bool probe = [] { const char* e = getenv("LSWTCS_CAMPROBE"); return e && atol(e) >= 1; }();
            static const uint64_t probe_every = [] { const char* e = getenv("LSWTCS_CAMPROBE"); const long v = e ? atol(e) : 0; return v >= 2 ? uint64_t(v) : uint64_t(150); }();   // 30 Nov: =N probes every N replays
            static uint64_t next_probe = 0;
            if (probe && dt.nrt >= 3 && g_replays >= next_probe && r.cb_vsf_size >= 128 && size_t(r.cb_vsf_off) + 128 <= f.arena.size()) {
                next_probe = g_replays + probe_every;
                float cv[32]; memcpy(cv, f.arena.data() + r.cb_vsf_off, 128);
                printf("[CAMPROBE] replay %llu draws=%zu vs=%016llX |", (unsigned long long)g_replays, f.draws.size(), (unsigned long long)vs->key);
                for (int c = 0; c < 8; ++c) printf(" c%d=(%g,%g,%g,%g)", c, cv[c * 4], cv[c * 4 + 1], cv[c * 4 + 2], cv[c * 4 + 3]);
                printf("%c", 10);
            }
        }
        if (g_capture_frame) {
            // c03 (log65): hash of the vertex constants c0-c3, the view-projection rows in the world shaders (the studs' vertex shader
            // 8B12FE19F8B3BA1D multiplies by c0-c3 after its world rows c6-c8). Draws of one camera share it; a draw with another
            // value (a stale or different camera) is the suspect for the studs drawn over the legs (RUN2_FINDINGS.md, runs 17-20).
            // [GLCAPVP] prints each distinct block once per capture.
            uint64_t c03 = 0;
            if (r.cb_vsf_size >= 64 && size_t(r.cb_vsf_off) + 64 <= f.arena.size()) {
                const float* c = reinterpret_cast<const float*>(f.arena.data() + r.cb_vsf_off);
                c03 = XXH3_64bits(c, 64);
                static uint64_t shown_replay = ~0ull;
                static std::vector<uint64_t> shown;
                if (shown_replay != g_replays) { shown_replay = g_replays; shown.clear(); }
                if (shown.size() < 96 && std::find(shown.begin(), shown.end(), c03) == shown.end()) {
                    shown.push_back(c03);
                    char vb[400]; int vk = snprintf(vb, sizeof vb, "[GLCAPVP] c0-c3 %016llX first at #%u:", (unsigned long long)c03, draw_i - 1);
                    for (int k = 0; k < 16 && vk < int(sizeof vb) - 16; ++k) vk += snprintf(vb + vk, sizeof vb - vk, " %.6g", c[k]);
                    puts(vb);
                }
            }
            // sys (log66): the vertex system constants that place depth after the shader: flags (bit 3 x/y divided by w, 4 z
            // divided by w, 5 w is 1/w), ndc_scale and ndc_offset (XeSystemConstants_vs offsets 0, 16 and 32).
            uint32_t sflags = 0; float nsc[3] = {}, nof[3] = {};
            if (r.cb_sys_size >= 48 && size_t(r.cb_sys_off) + 48 <= f.arena.size()) {
                const uint8_t* sb = f.arena.data() + r.cb_sys_off;
                memcpy(&sflags, sb, 4); memcpy(nsc, sb + 16, 12); memcpy(nof, sb + 32, 12);
            }
            printf("[GLDRAWCAP] #%u prim %u gs %u n=%u ib=%u mode=%u pitch=%u msaa=%u col=%u/%u dep=%u nrt=%u blend=%08X cmask=%X "
                   "zctl=%08X cull=%u vp=%.0f,%.0f,%.0fx%.0f sc=%u,%u..%u,%u ps=%s vs=%016llX ps=%016llX gs=%016llX prog=%u scm=%08X po=%g/%g z=%.4f..%.4f c03=%016llX "
                   "sys=%X ndc=%g,%g,%g/%g,%g,%g |%s\n", draw_i - 1,
                   r.topology, r.gs_type, r.vertex_count,
                   r.ib_count, r.edram_mode, r.surf_info & 0x3FFF, (r.surf_info >> 16) & 3, r.color_info & 0xFFF,
                   (r.color_info >> 16) & 0xF, r.depth_info & 0xFFF, dt.nrt, r.blendcontrol, r.color_mask, r.depthcontrol,
                   r.sc_mode_cntl & 7, r.viewport[0], r.viewport[1], r.viewport[2], r.viewport[3],
                   r.scissor[0], r.scissor[1], r.scissor[2], r.scissor[3], ps ? "y" : "n",
                   (unsigned long long)vs->key, (unsigned long long)(ps ? ps->key : 0), (unsigned long long)(gs ? gs->key : 0), prog,
                   r.sc_mode_cntl, r.poly_scale, r.poly_offset, r.viewport[4], r.viewport[5], (unsigned long long)c03,
                   sflags, nsc[0], nsc[1], nsc[2], nof[0], nof[1], nof[2], g_unit_log.c_str());
            if (dt.nrt >= 3 && r.cb_vsf_size >= 128 && size_t(r.cb_vsf_off) + 128 <= f.arena.size()) {   // Run 154 (LOTR, diagnostic): the VS float constants c0-c7 (view/projection) of the MRT draws
                static std::atomic<int> ncam{0};
                if (ncam++ < 80) {
                    float cv[32]; memcpy(cv, f.arena.data() + r.cb_vsf_off, 128);
                    int bad = 0; for (float x : cv) bad += !std::isfinite(x);
                    printf("[GLCAMCAP] #%u vs=%016llX nrt=%u vsf_size=%u nonfinite=%d |", draw_i - 1, (unsigned long long)vs->key, dt.nrt, r.cb_vsf_size, bad);
                    for (int c = 0; c < 8; ++c) printf(" c%d=(%g,%g,%g,%g)", c, cv[c * 4], cv[c * 4 + 1], cv[c * 4 + 2], cv[c * 4 + 3]);
                    printf("%c", 10);
                }
            }
            dump_capture_glsl(vs);
            dump_capture_glsl(ps);
            dump_capture_glsl(gs);
        }
        const GLenum mode = topology(r.topology);
        // DIAG (LSWTCS_GLTIMING=1): the first draw of each program, finished, includes mesa's lazy backend
        // compile (TGSI -> GPU code happens at validation, not at link).
        static const bool timing = env_on("LSWTCS_GLTIMING", false);
        static std::unordered_map<GLuint, bool> drawn_once;
        const bool first_use = timing && !drawn_once[prog];
        int32_t draw_pixels = -1;
        uint64_t t_first = 0;
        if (first_use) { glFinish(); t_first = gp_now(); drawn_once[prog] = true; }
        {
            RpScope rp(RP_DRAW);
            // Index source: the arena, or guest memory in shared memory (r.ib_shm, kernel_stubs LSWTCS_IBSHM).
            const GLuint ebo = r.ib_shm ? g_shm : g_arena;
            if (r.ib_count && !quad_tris && ebo != ebo_bound) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); ebo_bound = ebo; }
            GLsizei count = GLsizei(r.ib_count ? r.ib_count : r.vertex_count);
            if (g_gpuprof_frame) g_gpuprof_verts += uint64_t(count);
            if (g_gpuprof_novtx) count = std::min<GLsizei>(count, 6);   // DIAG
            gpu_pixels_begin();
            // DIAG (build 209) LSWTCS_GLSKIPPS=hash,hash,...: draws with these pixel shaders are not issued (everything around them
            // still is). For looking at the picture without one pass: console gameplay 10's softness came from PS 5E91DF66
            // (draw #3152, a depth-tested far blur that blurred the player as well).
            static const std::unordered_set<uint64_t> skipps = [] {
                std::unordered_set<uint64_t> s; const char* e = getenv("LSWTCS_GLSKIPPS");
                for (const char* c = e ? e : ""; *c;) { s.insert(strtoull(c, nullptr, 16)); while (*c && *c != ',') ++c; if (*c == ',') ++c; }
                return s; }();
            const bool skip_draw = !skipps.empty() && ps && skipps.count(ps->key);
            auto issue = [&] {
                if (skip_draw) return;
                if (r.clear_quad && clear_quad_issue(r, r.cb_sys_size >= 44 ? reinterpret_cast<const float*>(f.arena.data() + r.cb_sys_off + 16) : nullptr)) return;
                if (quad_tris) {   // state q: two triangles per quad
                    const GLsizei n = count / 4 * 6;
                    if (r.ib_count) {
                        if (ebo_bound != g_quad_exp) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quad_exp); ebo_bound = g_quad_exp; }
                        glDrawElements(GL_TRIANGLES, n, r.ib_32bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                                       reinterpret_cast<const void*>(uintptr_t(g_quad_exp_off[rec_i])));
                    } else {
                        if (ebo_bound != g_quad_pattern) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quad_pattern); ebo_bound = g_quad_pattern; }
                        glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_INT, nullptr);
                    }
                } else if (r.ib_count)
                    glDrawElements(mode, count, r.ib_32bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                                   reinterpret_cast<const void*>(uintptr_t(r.ib_off)));
                else
                    glDrawArrays(mode, 0, count);
            };
            if (prog_pre && prog_main) {   // state p: depth pre-pass, then the visible pixels only
                g_sc.use_program(prog_pre);
                for (GLuint i = 0; i < 4; ++i) glColorMaski(i, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                issue();
                apply_state(r, dt);   // colour masks back
                glDepthFunc(GL_EQUAL);
                glDepthMask(GL_FALSE);
                if (g_gpuprof_nopix) glScissor(0, 0, 1, 1);
                g_sc.use_program(prog_main);
                issue();
                g_sc.key_valid = false;   // depth state no longer matches the cached key
            } else {
                issue();
            }
            draw_pixels = gpu_pixels_end();
            // Run 114: sample-copy colour RT 0 after chosen draws, and read it directly, to find where the two views diverge.
            // LOTR console gameplay 6 crashed here: a capture with the host heap nearly full (2.83 of 3.09 GB) could not get this
            // block's 10.5 MB vector (std::bad_alloc, abort). The question it answered is closed; LSWTCS_GLDIVERGE=1 turns it back on.
            static const bool gldiverge = [] { const char* e = getenv("LSWTCS_GLDIVERGE"); return e && e[0] == '1'; }();
            if (g_capture_frame && gldiverge) {
                const uint32_t di = draw_i - 1;
                if (di == 121 || di == 122 || di == 123 || di == 124 || di == 125 || di == 130 || di == 160 || di == 200 || di == 230 || di == 289 || di == 290) {
                    auto ct = g_rts.find((uint64_t(g_rt_pool) << 56) | (uint64_t(0) << 40) | (uint64_t(1280) << 16) | uint64_t(kDxgiRGBA8));
                    if (ct != g_rts.end() && ct->second.t.tex) {
                        static HostTex tmp2; if (!tmp2.tex) tmp2 = host_tex_create(1280, 720, kDxgiRGBA8);
                        glFinish();
                        auto count = [&](GLuint fbo, uint32_t& rm) { std::vector<uint8_t> q(size_t(1280) * 720 * 4); glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo); glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadPixels(0, 0, 1280, 720, GL_RGBA, GL_UNSIGNED_BYTE, q.data()); uint32_t n = 0; rm = 0; for (size_t i = 0; i < q.size(); i += 4) if (q[i] | q[i + 1] | q[i + 2]) { ++n; rm = std::max<uint32_t>(rm, uint32_t((i / 4) % 1280)); } return n; };
                        uint32_t rm1 = 0, rm2 = 0; const uint32_t direct = count(single_fbo(ct->second.t), rm1);
                        { const float green[4] = {0.f, 1.f, 0.f, 1.f}; clear_color_tex(tmp2, green, nullptr); }   // Run 117: does the copy write at all?
                        const GLenum e0 = glGetError(); while (glGetError() != GL_NO_ERROR) {}
                        blit(ct->second.t, tmp2, 0, 0, 1280, 720, 0, 0, 0, 1, 1); const GLenum e1 = glGetError(); glFinish();
                        GLint fbst = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
                        { std::vector<uint8_t> q(size_t(1280) * 2048 * 4); glBindTexture(GL_TEXTURE_2D_ARRAY, ct->second.t.tex); glPixelStorei(GL_PACK_ALIGNMENT, 1); glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_UNSIGNED_BYTE, q.data());
                          uint32_t n = 0, rm = 0, nlow = 0; for (size_t i = 0; i < size_t(1280) * 720 * 4; i += 4) if (q[i] | q[i + 1] | q[i + 2]) { ++n; rm = std::max<uint32_t>(rm, uint32_t((i / 4) % 1280)); }
                          for (size_t i = size_t(1280) * 720 * 4; i < q.size(); i += 4) nlow += (q[i] | q[i + 1] | q[i + 2]) != 0;
                          printf("[GLDIVERGE]   glGetTexImage of RT0: rows 0-719 %u px (col %u), rows 720-2047 %u px" "%c", n, rm, nlow, 10); }
                        { GLint act = 0, b0 = 0, bs = 0, sm = 0, ps = 0, pr = 0; glGetIntegerv(GL_ACTIVE_TEXTURE, &act); glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &b0); glGetIntegerv(GL_SAMPLER_BINDING, &sm); glGetIntegerv(GL_CURRENT_PROGRAM, &pr);
                          GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp); GLint sc[4]; glGetIntegerv(GL_SCISSOR_BOX, sc); GLboolean cm[4]; glGetBooleanv(GL_COLOR_WRITEMASK, cm);
                          printf("[GLDIVERGE]   after blit: active unit %d, 2D-array binding %d (src %u, tmp %u), sampler %d, program %d, viewport %d,%d,%d,%d scissor %d,%d,%d,%d colour mask %d%d%d%d" "%c", act - GL_TEXTURE0, b0, ct->second.t.tex, tmp2.tex, sm, pr, vp[0], vp[1], vp[2], vp[3], sc[0], sc[1], sc[2], sc[3], cm[0], cm[1], cm[2], cm[3], 10); (void)bs; (void)ps; }
                        const uint32_t sampled = count(single_fbo(tmp2), rm2);
                        { std::vector<uint8_t> q(size_t(1280) * 720 * 4); glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(tmp2)); glReadPixels(0, 0, 1280, 720, GL_RGBA, GL_UNSIGNED_BYTE, q.data()); uint32_t g = 0, k = 0, o = 0; for (size_t i = 0; i < q.size(); i += 4) { if (q[i] == 0 && q[i + 1] == 255 && q[i + 2] == 0) ++g; else if ((q[i] | q[i + 1] | q[i + 2]) == 0) ++k; else ++o; }
                          printf("[GLDIVERGE]   tmp after clearing it green and copying: %u green (not written), %u black, %u other" "%c", g, k, o, 10); }
                        printf("[GLDIVERGE] after draw #%u: RT0 read directly %u px (col %u), sample-copied %u px (col %u); GL error before 0x%X, after blit 0x%X, draw fbo status 0x%X, discard %d" "%c", di, direct, rm1, sampled, rm2, e0, e1, fbst, int(glIsEnabled(GL_RASTERIZER_DISCARD)), 10); fflush(stdout);
                        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_sc.fbo); glBindFramebuffer(GL_READ_FRAMEBUFFER, g_sc.fbo);
                        g_sc.key_valid = false;
                    }
                }
            }
            if (g_capture_frame) {   // Run 149 (LOTR, diagnostic): LSWTCS_GLDUMPAT=auto|n,n,...: after those draws of a capture frame, read the draw framebuffer's colour 0 and print how much of it is not black
                static const std::unordered_set<uint32_t> dumpat = [] {
                    std::unordered_set<uint32_t> s; const char* e = getenv("LSWTCS_GLDUMPAT");
                    if (e && !strcmp(e, "auto")) { for (uint32_t v : {71u, 98u, 107u, 155u, 164u, 188u, 215u, 248u, 257u, 329u, 331u, 333u, 334u, 359u, 392u, 396u, 397u, 445u, 480u, 576u, 600u, 631u, 635u, 659u, 660u, 756u, 758u, 806u, 808u, 1000u}) s.insert(v); }
                    else if (e) { for (const char* c = e; *c;) { s.insert(uint32_t(strtoul(c, nullptr, 10))); while (*c && *c != ',') ++c; if (*c == ',') ++c; } }
                    return s; }();
                // LOTR console gameplay 6 (the grey band between sky and ground): LSWTCS_GLDUMPPS=auto|hash,hash,... also dumps colour 0 after
                // the first 2 draws per capture frame of each listed pixel shader. auto = the level's composite chain on frame 2881:
                // 1B9B267C (#3599, to 1256B000), 5E91DF66 and 4236C21C (#3602-3603), D61A30A1 (#3653+, geometry after the composite),
                // 651C7D6C (#3791). The dump shows which step adds the band.
                static const std::unordered_set<uint64_t> dumpps = [] {
                    std::unordered_set<uint64_t> s; const char* e = getenv("LSWTCS_GLDUMPPS");
                    if (e && !strcmp(e, "auto")) { for (uint64_t v : {0x1B9B267CB2F41E13ull, 0x5E91DF66D899256Cull, 0x4236C21C7F4543FBull, 0xD61A30A11657A11Aull, 0x651C7D6CBC7E9BEAull}) s.insert(v); }
                    else if (e) { for (const char* c = e; *c;) { s.insert(strtoull(c, nullptr, 16)); while (*c && *c != ',') ++c; if (*c == ',') ++c; } }
                    return s; }();
                static std::unordered_map<uint64_t, uint32_t> ps_dumped;   // per pixel shader, this capture frame
                static uint64_t ps_dumped_frame = ~0ull;
                if (ps_dumped_frame != g_replay_serial) { ps_dumped.clear(); ps_dumped_frame = g_replay_serial; }
                const uint64_t pskey = ps ? ps->key : 0;
                const bool by_ps = pskey && dumpps.count(pskey) && ps_dumped[pskey] < 2;
                static std::atomic<int> ndump{0};
                if (((!dumpat.empty() && dumpat.count(draw_i - 1)) || by_ps) && ndump < 400) {
                    ++ndump;
                    if (by_ps) ++ps_dumped[pskey];
                    std::vector<uint8_t> px(size_t(1280) * 720 * 4);
                    glFinish();
                    // A1: the target's 1280x720 corner, scaled up as shown when the scene is drawn smaller.
                    read_rgba8_shown(g_sc.fbo, uint32_t(sc_map(1280, dt.sn)), uint32_t(sc_map(720, dt.sn)), 1280, 720, px.data());
                    uint64_t sum = 0; uint32_t nz = 0, mx = 0;
                    for (size_t i = 0; i < px.size(); i += 4) { const uint32_t m = std::max({px[i], px[i + 1], px[i + 2]}); nz += m != 0; mx = std::max(mx, m); sum += px[i] + px[i + 1] + px[i + 2]; px[i + 3] = 255; }
                    char nm[64], path[160];
                    if (by_ps) snprintf(nm, sizeof nm, "dumpps_r%llu_%u_%08X.png", (unsigned long long)g_replay_serial, draw_i - 1, uint32_t(pskey >> 32));   // kept per capture
                    else snprintf(nm, sizeof nm, "dump_%u.png", draw_i - 1);
                    lsw_log_path(path, sizeof path, nm);
                    printf("[GLDUMPAT] draw #%u ps %016llX replay %llu: rt_w=%u msx=%u: %u of %u pixels not black, max channel %u, mean %.3f%c", draw_i - 1, (unsigned long long)pskey,
                           (unsigned long long)g_replay_serial, dt.rt_w, dt.msx, nz, 1280u * 720u, mx, double(sum) / (1280.0 * 720.0 * 3.0), 10); fflush(stdout);
                    save_png(path, std::move(px), 1280, 720);
                    // Build 210 (LOTR, the far blur PS 5E91DF66 softening the player): with a per-shader dump, also read the draw's depth and
                    // stencil (the quad writes neither, so this is what it was tested against). dumpz_*.png: depth 0...1 as grey, stencil
                    // in red; [GLDUMPZ] prints a histogram and a few points.
                    if (by_ps && (r.depthcontrol & 3) && dt.sn == 16) {   // full size only (reads 1280x720 storage pixels)
                        std::vector<float> z(size_t(1280) * 720); std::vector<uint8_t> st(size_t(1280) * 720);
                        read_depth_stencil(0, 0, 1280, 720, z.data(), st.data());
                        uint32_t hist[6] = {}, sth[4] = {};   // < 0.9, 0.9-0.95, 0.95-0.9598, 0.9598-0.99, 0.99-<1, 1
                        std::vector<uint8_t> zp(size_t(1280) * 720 * 4);
                        for (size_t i = 0; i < z.size(); ++i) {
                            const float d = z[i];
                            ++hist[d < 0.9f ? 0 : d < 0.95f ? 1 : d < 0.9598f ? 2 : d < 0.99f ? 3 : d < 1.0f ? 4 : 5];
                            ++sth[st[i] == 0 ? 0 : st[i] < 0x80 ? 1 : st[i] < 0xFF ? 2 : 3];
                            const float g = std::min(1.0f, std::max(0.0f, d));
                            zp[i * 4] = st[i]; zp[i * 4 + 1] = uint8_t(g * 255.0f); zp[i * 4 + 2] = uint8_t(g * 255.0f); zp[i * 4 + 3] = 255;
                        }
                        auto at = [&](int x, int y) { const size_t i = size_t(y) * 1280 + x; return std::make_pair(z[i], int(st[i])); };
                        const auto p0 = at(640, 360), p1 = at(640, 470), p2 = at(640, 600), p3 = at(200, 600), p4 = at(1000, 300), p5 = at(640, 150);
                        printf("[GLDUMPZ] draw #%u ps %016llX zctl %08X: depth <0.9 %u, 0.9-0.95 %u, 0.95-0.9598 %u, 0.9598-0.99 %u, 0.99-1 %u, 1.0 %u | "
                               "stencil 0 %u, 1-7F %u, 80-FE %u, FF %u | points (640,360) %.5f/%d (640,470) %.5f/%d (640,600) %.5f/%d (200,600) %.5f/%d "
                               "(1000,300) %.5f/%d (640,150) %.5f/%d (x,y as in the dump images)%c", draw_i - 1, (unsigned long long)pskey, r.depthcontrol,
                               hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], sth[0], sth[1], sth[2], sth[3], p0.first, p0.second, p1.first, p1.second,
                               p2.first, p2.second, p3.first, p3.second, p4.first, p4.second, p5.first, p5.second, 10); fflush(stdout);
                        char nz2[64], pz[160]; snprintf(nz2, sizeof nz2, "dumpz_r%llu_%u_%08X.png", (unsigned long long)g_replay_serial, draw_i - 1, uint32_t(pskey >> 32));
                        lsw_log_path(pz, sizeof pz, nz2); save_png(pz, std::move(zp), 1280, 720);
                    }
                }
            }
            if (g_capture_frame && (g_unit_log.find("fmt18 1024x1024") != std::string::npos || draw_i - 1 == 124 || draw_i - 1 == 160 || draw_i - 1 == 230 || draw_i - 1 == 289) && dt.rt_w >= 1280) {   // Run 102: the render target right after the picture draw
                static int dumped = 0;
                if (dumped < 12) { ++dumped;
                    std::vector<uint8_t> px(size_t(1280) * 720 * 4);
                    glFinish();
                    // A1: the target's 1280x720 corner, scaled up as shown when the scene is drawn smaller.
                    read_rgba8_shown(g_sc.fbo, uint32_t(sc_map(1280, dt.sn)), uint32_t(sc_map(720, dt.sn)), 1280, 720, px.data());
                    uint32_t nz = 0; for (size_t i = 0; i < px.size(); i += 4) { nz += (px[i] | px[i + 1] | px[i + 2]) != 0; px[i + 3] = 255; }
                    char nm[48], path[128]; snprintf(nm, sizeof nm, "rt_after_%u.png", draw_i - 1); lsw_log_path(path, sizeof path, nm);
                    printf("[GLRTDUMP] draw #%u: %u of %u pixels non-black, saved %s dt.rt_w=%u msx=%u\n", draw_i - 1, nz, 1280u * 720u, path, dt.rt_w, dt.msx); fflush(stdout);
                    save_png(path, std::move(px), 1280, 720);
                } }
        }
        if (g_capture_frame) { capture_probe(draw_i - 1, dt); zprobe(draw_i - 1, dt, r); }
        if (first_use) {
            glFinish();
            printf("[GLPROGT] program %u first draw: %llu ms (VS %zu KB, PS %zu KB)\n", prog,
                   (unsigned long long)((gp_now() - t_first) / 1000000), vs->glsl.size() / 1024, ps ? ps->glsl.size() / 1024 : 0);
            fflush(stdout);
        }
        ++by_gs[r.gs_type & 3];
        gpu_stamp(uint8_t(GK_PLAIN + (r.gs_type & 3)), prog, ps ? ps->key : 0, draw_pixels);
        maybe_flush_draws();
        static const bool gltest = env_on("LSWTCS_GLTEST", false);
        static bool first_done = false;
        if (gltest && !first_done) {
            first_done = true;
            glFinish();
            printf("[GLTEST] first game draw: ok (err 0x%X)\n", glGetError());
            fflush(stdout);
        }
        ++drawn;
    }
    if (!g_region_pending.empty()) region_copy_pending("replay end");   // build 235: nothing held past the replay
    rp_close(RP_LOOP, t_loop, t_loop_in);
    lsw_replay_textures_read(f.serial);   // log85: every texture of this frame has been read from guest memory
    inv_report();
    RpScope rp_tail(RP_TAIL);
    // Present source: the resolve target at the frontbuffer address, else colour RT 0 of pitch 1280.
    const char* shown = "scene";
    if (gpurt) {
        note_dest_used(f.swap_fb & 0x1FFFFFFFu);   // the presented frame is a use
        auto it = g_resolved.find(f.swap_fb & 0x1FFFFFFFu);
        if (f.swap_fb && it != g_resolved.end() && it->second.t.tex) {
            present = present_of(it->second.t, std::min<uint32_t>(it->second.t.w, kSceneW), std::min<uint32_t>(it->second.t.h, kSceneH));
            shown = "resolve";
        } else {
            auto ct = g_rts.find((uint64_t(g_rt_pool) << 56) | (uint64_t(0) << 40) | (uint64_t(1280) << 16) | uint64_t(kDxgiRGBA8));
            if (ct != g_rts.end() && ct->second.t.tex) { present = present_of(ct->second.t, kSceneW, kSceneH); shown = "RT0"; }
        }
        if (g_capture_frame) {   // Run 102: what the present shows
            printf("[GLPRESENT] replay %llu shown=%s swap_fb=%08X present fbo %u %ux%u; resolved targets:", (unsigned long long)g_replays, shown, f.swap_fb, present.fbo, present.w, present.h);
            for (const auto& kv : g_resolved) printf(" %08X(%ux%u)", kv.first, kv.second.t.w, kv.second.t.h);
            printf("\n"); fflush(stdout);
            {   // Run 104: the resolve target and colour RT 0 at the end of the frame, as PNG
                auto dump = [&](const PresentSrc& ps, const char* what) {   // A1: storage ps.sw x ps.sh, saved at 1280x720 as shown
                    std::vector<uint8_t> px(size_t(1280) * 720 * 4);
                    glFinish();
                    read_rgba8_shown(ps.fbo, ps.sw, ps.sh, 1280, 720, px.data());
                    uint32_t nz = 0, rmax = 0; for (size_t i = 0; i < px.size(); i += 4) { if (px[i] | px[i + 1] | px[i + 2]) { ++nz; rmax = std::max<uint32_t>(rmax, uint32_t((i / 4) % 1280)); } px[i + 3] = 255; }
                    char nm[64], path[128]; snprintf(nm, sizeof nm, "end_%s_%llu.png", what, (unsigned long long)g_replays); lsw_log_path(path, sizeof path, nm);
                    printf("[GLPRESENT] %s: %u non-black pixels, rightmost non-black column %u, saved %s\n", what, nz, rmax, path); fflush(stdout);
                    save_png(path, std::move(px), 1280, 720);
                };
                dump(present, "present");
                auto ct = g_rts.find((uint64_t(g_rt_pool) << 56) | (uint64_t(0) << 40) | (uint64_t(1280) << 16) | uint64_t(kDxgiRGBA8));
                if (ct != g_rts.end() && ct->second.t.tex) dump(present_of(ct->second.t, 1280, 720), "rt0");
                else { printf("[GLPRESENT] no RT0 with the present key\n"); }
            }
        }
        if (g_num_workers > 0 && !prog_wait_mode()) {   // keep this complete frame for frames held while programs compile
            if (!g_last_good.tex) g_last_good = host_tex_create(kSceneW, kSceneH, kDxgiRGBA8, g_res_sn);   // A1: at the scene's scale
            const GLuint lg = single_fbo(g_last_good);
            glDisable(GL_SCISSOR_TEST);
            glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, present.fbo);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, lg);
            glBlitFramebuffer(0, 0, GLint(present.sw), GLint(present.sh), 0, 0, GLint(present.sw), GLint(present.sh),
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glEnable(GL_SCISSOR_TEST);
        }
    }
    {   // DIAG: replays that stall, and draws skipped because their program is still compiling
        const uint64_t ms = (gp_now() - replay_t0) / 1000000;
        // log81: the pool's demand per replay, and storage made ahead in light replays (no new textures, no program wait).
        if (lsw_bo_pool_frame) lsw_bo_pool_frame(ms < 12 && g_tex_created == tex0 && !g_prog_pending_draws);
        // A captured replay is slow because of the capture (per-draw log): it must not re-arm the
        // post-stall captures (that looped: one 5 s capture every 60 replays on the Switch, 2026-10-08).
        if (ms >= 1000 && !g_capture_frame) g_stall_replay = g_replays;
        static const uint64_t stall_ms = [] { const char* e = getenv("LSWTCS_GLSTALLMS"); return uint64_t(e ? atoi(e) : 250); }();
        if (ms >= stall_ms || (g_prog_pending_draws && (g_replays % 60) == 0)) {
            size_t queued;
            { std::lock_guard<std::mutex> lk(g_prog_mtx); queued = g_prog_queue.size(); }
            // Split of this replay: leaf stages in ms, "other" = the rest of replay().
            char split[384];
            int n = 0;
            uint64_t staged = 0;
            for (int k = 0; k < RP_COUNT; ++k) {
                const uint64_t d = g_rp[k] - rp0[k];
                staged += d;
                if (d >= 1000000) n += snprintf(split + n, sizeof split - n, " %s=%llu", kRpName[k], (unsigned long long)(d / 1000000));
            }
            const uint64_t total = gp_now() - replay_t0;
            snprintf(split + n, sizeof split - n, " other=%llu", (unsigned long long)((total > staged ? total - staged : 0) / 1000000));
            uint64_t ml_ns, ml_cont, ml_calls;
            lsw_malloc_lock_stats(&ml_ns, &ml_cont, &ml_calls);
            char longs[320];
            int ln = 0;
            longs[0] = 0;
            for (uint32_t i = 0; i < g_long_sync_used && ln < int(sizeof longs) - 64; ++i)
                ln += snprintf(longs + ln, sizeof longs - ln, " %s %ux %llu ms", g_long_sync[i].func ? g_long_sync[i].func : "?",
                               g_long_sync[i].n, (unsigned long long)(g_long_sync[i].ns / 1000000));
            printf("[GLSTALL] replay %llu took %llu ms, %u draws, %u skipped (program compiling), %zu programs queued | "
                   "built %u programs, %u textures |%s | malloc lock: %llu ms waited, %llu of %llu contended | waits for Mesa's GL "
                   "thread %llu ms, of 5 ms or more:%s\n",
                   (unsigned long long)g_replays, (unsigned long long)ms, drawn, g_prog_pending_draws, queued,
                   g_prog_compiled - prog0, g_tex_created - tex0, split, (unsigned long long)((ml_ns - ml_ns0) / 1000000),
                   (unsigned long long)(ml_cont - ml_cont0), (unsigned long long)(ml_calls - ml_calls0),
                   (unsigned long long)((g_sync_wait_ns - sync0) / 1000000), g_long_sync_used ? longs : " none");
            fflush(stdout);
        }
    }
    {   // build 253: who holds the big heap blocks (LSWTCS_BIGSITES=1; =N prints the top N, default 25), at replay 150 and every 1500
        static const unsigned bigsites = [] { const char* e = getenv("LSWTCS_BIGSITES"); return e ? unsigned(atoi(e) > 1 ? atoi(e) : (atoi(e) == 1 ? 25 : 0)) : 0u; }();
        if (bigsites && lsw_big_sites_dump && (g_replays == 150 || g_replays % 1500 == 0)) {
            char tag[48]; snprintf(tag, sizeof tag, "replay %llu", (unsigned long long)g_replays);
            lsw_big_sites_dump(stdout, bigsites, tag);
            fflush(stdout);
        }
    }
    if (g_replays % 150 == 0) {   // log73: the host heap and what the render path keeps (run 73: std::bad_alloc after 592 s)
        uint64_t hs, hu, hf, ht;
        lsw_heap_stats(&hs, &hu, &hf, &ht);
        uint32_t bs, bt, bm, bc;
        lsw_bridge_counts(&bs, &bt, &bm, &bc);
        size_t entries, queued;
        uint32_t compiled, dropped;
        {
            std::lock_guard<std::mutex> lk(g_prog_mtx);
            entries = g_prog_entries.size(); queued = g_prog_queue.size(); compiled = g_prog_compiled; dropped = g_prog_dropped;
        }
        {
            std::lock_guard<std::mutex> lk(g_stage_mtx);
            size_t big_bytes = 0, big_count = 0;
            if (lsw_big_alloc_stats) lsw_big_alloc_stats(&big_bytes, &big_count);
            uint64_t ph = 0, pm = 0, pk = 0, pd = 0, pb = 0, pmade = 0; int ps = -1;
            if (lsw_bo_pool_stats) lsw_bo_pool_stats(&ph, &pm, &pk, &pd, &pb, &ps, &pmade);
            uint64_t kn = 0, kns = 0, kslow = 0, kmax = 0;
            if (lsw_gpu_kick_stats) lsw_gpu_kick_stats(&kn, &kns, &kslow, &kmax);
            printf("[HEAPGL] replay %llu: stages cached %zu (limit %zu, %u evicted, %u reused) | heap kept per stage compile %lld KB (%u), "
                   "per link %lld KB (%u) | big blocks from newlib %zu MB (%zu) | texture storage pool %s: reused %llu, new %llu, "
                   "kept %llu, freed %llu, %llu MB kept now, made ahead %llu | GPU submits %llu, %llu ms, %llu over 16 ms, longest %llu ms\n",
                   (unsigned long long)g_replays, g_stages.size(), stage_max(),
                   g_stage_evicted, g_stage_reused,
                   g_kept_compile_n ? (long long)(g_kept_compile / g_kept_compile_n / 1024) : 0LL, g_kept_compile_n,
                   g_kept_link_n ? (long long)(g_kept_link / g_kept_link_n / 1024) : 0LL, g_kept_link_n, big_bytes >> 20, big_count,
                   ps == 1 ? "on" : ps == 0 ? "OFF" : "unused", (unsigned long long)ph, (unsigned long long)pm, (unsigned long long)pk,
                   (unsigned long long)pd, (unsigned long long)(pb >> 20), (unsigned long long)pmade, (unsigned long long)kn,
                   (unsigned long long)(kns / 1000000), (unsigned long long)kslow, (unsigned long long)(kmax / 1000000));
        }
        printf("[HEAP] replay %llu: heap %llu MB, in use %llu MB, free %llu MB (inside %llu, top %llu) | programs %u compiled, %zu known, "
               "%zu queued, %u not compiled (low memory), %zu in use, %zu stages | textures %zu (%llu MB), memo %zu, samplers %zu, fbos %zu, "
               "RT %llu MB | guest shaders %u, translations %u, address memo %u (cleared %u)\n",
               (unsigned long long)g_replays, (unsigned long long)(hs >> 20), (unsigned long long)(hu >> 20),
               (unsigned long long)((hf + ht) >> 20), (unsigned long long)(hf >> 20), (unsigned long long)(ht >> 20),
               compiled, entries, queued, dropped, g_programs.size(), g_stages.size(), g_textures.size(),
               (unsigned long long)(g_tex_bytes >> 20), g_tex_memo.size(), g_samplers.size(), g_draw_fbos.size(),
               (unsigned long long)(g_rt_bytes >> 20), bs, bt, bm, bc);
        report_texture_cost();
        fflush(stdout);
    }
    if (gldiag_on() && (g_replays <= 5 || (g_replays % 120) == 0)) {
        {
            std::lock_guard<std::mutex> lk(g_prog_mtx);
            printf("[GLPROG] %u compiled (%llu ms of worker time), %u from binary cache, %u binaries written, %u boot-queued, "
                   "%zu still queued, %zu stages compiled, %u stage compiles saved by reuse\n", g_prog_compiled,
                   (unsigned long long)(g_prog_compile_ns / 1000000), g_prog_from_binary, g_prog_cache_written,
                   g_prog_boot_queued, g_prog_queue.size(), g_stages.size(), g_stage_reused);
        }
        if (lsw_nvc0_dedup_stats) {   // log103: nvc0 translations reused for identical stages
            unsigned hits = 0, misses = 0, checks = 0, mismatches = 0, kb = 0;
            lsw_nvc0_dedup_stats(&hits, &misses, &checks, &mismatches, &kb);
            printf("[NVC0DEDUP] stage translations: %u reused, %u made, %u reuses checked against a fresh one, %u differed, %u KB kept\n",
                   hits, misses, checks, mismatches, kb);
        }
        if (lsw_nvc0_disk_stats) {   // log116: the kept translations on the SD card
            unsigned loaded = 0, reused = 0, written = 0, checked = 0, differed = 0;
            lsw_nvc0_disk_stats(&loaded, &reused, &written, &checked, &differed);
            printf("[NVC0DISK] %u loaded at boot, %u of them used, %u saved this session, %u checked against a fresh "
                   "translation, %u differed\n", loaded, reused, written, checked, differed);
        }
        printf("[GLDRAW] replay %llu: %u drawn (plain %u / points %u / rects %u / quads %u), %u no program, %u no GS, %u no RT, "
               "%u resolves (%u copies skipped as dead), %u dead draws skipped, %u resolved-texture binds, %u swizzle patches, "
               "%u shm copies, arena %zu KB, shown %s (fb 0x%08X)\n",
               (unsigned long long)g_replays, drawn, by_gs[0], by_gs[1], by_gs[2], by_gs[3], no_prog, no_gs, no_rt, resolves,
               dead_resolves, dead_draws,
               g_res_tex_binds, patched, copies, f.arena.size() / 1024, shown, f.swap_fb);
        {   // DIAG: draws that repeat an earlier draw of this frame exactly (shaders, constants, geometry, render
            // target) apart from scissor/viewport: the signature of predicated tiling replayed once per tile
            // (cutscenes: ~7000 draws vs ~800 in gameplay, Switch 2026-10-09).
            std::unordered_map<uint64_t, uint32_t> seen;   // key -> first draw index
            uint32_t dups = 0, dups_other_scissor = 0;
            std::unordered_map<uint64_t, uint32_t> scissors;   // scissor rect -> draws
            for (uint32_t i = 0; i < f.draws.size(); ++i) {
                const LswGpuDrawRec& r = f.draws[i];
                if (r.kind != 0) continue;
                const uint64_t k = i < ut.key.size() ? ut.key[i] : 0;   // the plan's: hashing the frame again cost ~1 ms per replay
                const uint64_t sk = (uint64_t(r.scissor[0]) << 48) ^ (uint64_t(r.scissor[1]) << 32) ^ (uint64_t(r.scissor[2]) << 16) ^ r.scissor[3];
                ++scissors[sk];
                if (!k) continue;   // incomplete input is not a duplicate
                auto it = seen.find(k);
                if (it == seen.end()) { seen.emplace(k, i); continue; }
                ++dups;
                const LswGpuDrawRec& o = f.draws[it->second];
                if (memcmp(o.scissor, r.scissor, sizeof r.scissor) != 0) ++dups_other_scissor;
            }
            std::vector<std::pair<uint32_t, uint64_t>> top;
            for (const auto& kv : scissors) top.push_back({kv.second, kv.first});
            std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            char sc[256]; int len = 0;
            for (size_t q = 0; q < top.size() && q < 4; ++q)
                len += snprintf(sc + len, sizeof sc - len, " [%u,%u %ux%u]x%u", unsigned(top[q].second >> 48),
                                unsigned((top[q].second >> 32) & 0xFFFF), unsigned((top[q].second >> 16) & 0xFFFF),
                                unsigned(top[q].second & 0xFFFF), top[q].first);
            printf("[GLDRAW]   repeats: %u of %zu draws repeat an earlier draw (%u with a different scissor); "
                   "%zu scissor rects, top:%s | untiled: %u tile groups, %u tile repeats skipped\n", dups, f.draws.size(),
                   dups_other_scissor, scissors.size(), sc, ut.groups, ut.skipped);
            printf("[GLUNTILE] rejected since last report: uncheckable %u, content %u, tile state %u, bottom %u, order %u\n",
                   g_ut_rejects[UTR_UNCHECKABLE], g_ut_rejects[UTR_CONTENT], g_ut_rejects[UTR_TILE], g_ut_rejects[UTR_BOTTOM], g_ut_rejects[UTR_ORDER]);
            for (uint32_t& x : g_ut_rejects) x = 0;
        }
        printf("[GLDRAW]   %zu programs, %u shaders compiled (%u failed, %u link failed), %zu textures (%llu MB, %u evicted), "
               "%zu RTs + %zu resolve targets + %zu views + %zu composites = %llu MB, arena buffers %lld MB, err 0x%X\n",
               g_programs.size(), g_compiled, g_compile_failed, g_link_failed, g_textures.size(),
               (unsigned long long)(g_tex_bytes >> 20), g_tex_evicted, g_rts.size(), g_resolved.size(), g_views.size(),
               g_composed.size(), (unsigned long long)(g_rt_bytes >> 20), (long long)(g_arena_cap >> 20), glGetError());
        fflush(stdout);
    }
    g_inputcheck_rendered=true;
    if (!g_replay_same) frame_log(f, gp_now() - replay_t0);
    return present;
}

// ---- DIAG: scene capture ----------------------------------------------------------------------
// File "shot_now" in sdmc:/lswtcs (or automatically at replays 300 and 1500 with LSWTCS_GLTEST=1):
// the scene FBO -> shot_<replay>.png (rows top-down = the guest image) plus a count of pixels that
// differ from the clear colour, so the GL output can be inspected without Eden's window.
void write_png_rgba(const char* path, const uint8_t* rgba, int w, int h) {
    const size_t raw = (size_t(w) * 4 + 1) * size_t(h);
    const int fd = lsw_capture_open(path, raw / 4 * 3 + 4096);   // more than most images need, cut to size at the end
    if (fd < 0) return;
    size_t total = 0;
    const bool ok = lsw_png_encode(rgba, uint32_t(w), uint32_t(h), [&](const uint8_t* d, size_t n) { total += n; return lsw_capture_write(fd, d, n); });
    lsw_capture_close(fd, total);
    if (!ok) { remove(path); printf("[CAPSAVE] could not write %s\n", path); fflush(stdout); }
}
// The file work of a capture leaves the render thread: the game keeps running while the files reach the SD card.
void save_png(const char* path, std::vector<uint8_t>&& rgba, int w, int h) {
    const size_t bytes = rgba.size();
    auto job = [p = std::string(path), px = std::make_shared<std::vector<uint8_t>>(std::move(rgba)), w, h] {
        write_png_rgba(p.c_str(), px->data(), w, h);
    };
    // Never written here when the queue is full: that held the game for 14.5 s and 58.7 s in run 8.
    if (!lsw_bg_submit(bytes, job)) { printf("[CAPSAVE] skipped %s: %zu MB waiting for the SD card\n", path, lsw_bg_queued_bytes() >> 20); fflush(stdout); }
}
void maybe_capture(const PresentSrc& src) {
    if (!g_capture_frame) return;
    zprobe_end();
    const uint32_t w = src.w, h = src.h;
    std::vector<uint8_t> px;
    try { px.resize(size_t(w) * h * 4); }
    catch (const std::bad_alloc&) { printf("[GLSHOT] skipped: out of memory\n"); fflush(stdout); return; }
    read_rgba8_shown(src.fbo, src.sw, src.sh, w, h, px.data());   // A1: a scaled picture saved at its shown size
    uint32_t differ = 0;
    for (size_t i = 0; i < px.size(); i += 4) {
        px[i + 3] = 255;   // alpha as the window shows it (opaque)
        if (px[i] != 13 || px[i + 1] != 13 || px[i + 2] != 20) ++differ;
    }
    char name[32], path[96];
    snprintf(name, sizeof name, "shot_%llu.png", (unsigned long long)g_replays);
    lsw_log_path(path, sizeof path, name);
    save_png(path, std::move(px), int(w), int(h));
    printf("[GLSHOT] %s (%ux%u): %u pixels differ from the clear colour (err 0x%X)\n", path, w, h, differ, glGetError());
    fflush(stdout);
}

// ---- DIAG: frame history (LSWTCS_GLHISTORY=N, default 0 = off) ------------------------------------------------------
// A fault of one or two frames is gone before anyone can press a button (docs/ISSUES.md asks not to expect that), so
// the last N presented frames are always kept, at half size, and a capture combo saves them: hist_<replay>/<replay>_<m|u>
// .png, m = tile groups merged in that frame, u = none. Only a GPU downscale per frame until then.
constexpr uint32_t kHistW = 640, kHistH = 360;
struct HistFrame { HostTex t; uint64_t replay = 0; uint32_t groups = 0; };
std::vector<HistFrame> g_hist;
size_t g_hist_next = 0;
void hist_record(const PresentSrc& src) {
    static const size_t count = [] { const char* e = getenv("LSWTCS_GLHISTORY"); return size_t(e ? std::clamp(atoi(e), 0, 120) : 0); }();
    if (!count) return;
    if (g_hist.empty()) g_hist.resize(count);
    HistFrame& h = g_hist[g_hist_next];
    g_hist_next = (g_hist_next + 1) % count;
    if (!h.t.tex) h.t = host_tex_create(kHistW, kHistH, kDxgiRGBA8);
    const GLuint dst = single_fbo(h.t);
    glDisable(GL_SCISSOR_TEST);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst);
    glBlitFramebuffer(0, 0, GLint(src.sw), GLint(src.sh), 0, 0, GLint(kHistW), GLint(kHistH), GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    glEnable(GL_SCISSOR_TEST);
    ++g_gl_epoch;
    h.replay = g_replays;
    h.groups = g_frame_groups;
}
void hist_dump() {
    if (g_hist.empty()) return;
    char name[32], dir[96], path[128];
    snprintf(name, sizeof name, "hist_%llu", (unsigned long long)g_replays);
    lsw_log_path(dir, sizeof dir, name);
    mkdir(dir, 0777);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    uint32_t saved = 0;
    for (size_t i = 0; i < g_hist.size(); ++i) {   // oldest first
        const HistFrame& h = g_hist[(g_hist_next + i) % g_hist.size()];
        if (!h.t.tex || !h.replay) continue;
        std::vector<uint8_t> px;
        try { px.resize(size_t(kHistW) * kHistH * 4); }
        catch (const std::bad_alloc&) { printf("[GLHIST] stopped at %u frames: out of memory\n", saved); break; }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(h.t));
        glReadPixels(0, 0, GLsizei(kHistW), GLsizei(kHistH), GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (size_t k = 3; k < px.size(); k += 4) px[k] = 255;
        snprintf(path, sizeof path, "%s/%06llu_%c.png", dir, (unsigned long long)h.replay, h.groups ? 'm' : 'u');
        save_png(path, std::move(px), int(kHistW), int(kHistH));
        ++saved;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    ++g_gl_epoch;
    printf("[GLHIST] %u frames before replay %llu go to %s\n", saved, (unsigned long long)g_replays, dir);
    fflush(stdout);
}

// ---- DIAG: merged against unmerged (LSWTCS_GLUNTILECHECK=N, default 0 = off) ----------------------------------------
// Every N replays, on a heavy frame with a merged group: the frame just drawn merged is drawn again unmerged and once
// more merged, and the three images compared. So nobody has to catch anything: if merging changes the picture it shows
// here with the rows it touched. The second merged image is the noise floor, since an effect that reads the previous
// frame differs on any second draw. Holds the frame for three replays plus the readbacks, so with LSWTCS_ABCYCLE it only
// runs in states with a V.
struct ImageDiff { uint32_t pixels = 0, x0 = UINT32_MAX, y0 = UINT32_MAX, x1 = 0, y1 = 0, bands[3] = {}; };
ImageDiff image_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t w, uint32_t h) {
    constexpr int kTolerance = 12;   // out of 255, on any colour channel
    ImageDiff d;
    const uint8_t* pa = a.data();
    const uint8_t* pb = b.data();
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x, pa += 4, pb += 4) {
            if (std::abs(pa[0] - pb[0]) <= kTolerance && std::abs(pa[1] - pb[1]) <= kTolerance && std::abs(pa[2] - pb[2]) <= kTolerance) continue;
            ++d.pixels;
            d.x0 = std::min(d.x0, x); d.y0 = std::min(d.y0, y);
            d.x1 = std::max(d.x1, x); d.y1 = std::max(d.y1, y);
            ++d.bands[y < 320 ? 0 : y < 608 ? 1 : 2];   // the game's tile rows
        }
    return d;
}
// DIAG (LSWTCS_GPUBENCH=N seconds): at most every N s, a frame of 1300+ draws is drawn again with one change at a time, each GPU-timed
// ([GLGPU] ... BENCH <change>). The same frame each time, so scene differences, about +-10 % between A/B visits (run 39), drop out.
// The game holds for about nine replays. The last replay is the plain frame, and it is the one shown.
extern "C" volatile int lsw_nvc0_cb_dedupe;
void bench_dedupe_job(void* v) { lsw_nvc0_cb_dedupe = int(reinterpret_cast<uintptr_t>(v)); }
void zcull_job(void* v) { lsw_nvc0_zcull = int(reinterpret_cast<uintptr_t>(v)); }   // queued, so it applies between the replays' GL calls
PresentSrc gpu_bench(const PresentSrc& shown) {
    static const uint64_t every_s = [] { const char* e = getenv("LSWTCS_GPUBENCH"); return uint64_t(e ? atoi(e) : 0); }();
    static uint64_t next_ns = 0;
    g_bench_prewarm = every_s != 0;
    const LswGpuFrame& f = g_gpu_frame_render;
    if (!every_s || f.draws.size() < 1300 || g_capture_frame || g_frame_hold_ns || gp_now() < next_ns) return shown;
    // Build 218: LSWTCS_GPUBENCH_AFTER=S, rounds only once the input script has been over for S s (a session's A/B part first, then
    // the bench in the same still view; each round holds the game about a second).
    static const int64_t after_s = [] { const char* e = getenv("LSWTCS_GPUBENCH_AFTER"); return int64_t(e ? atoi(e) : -1); }();
    if (after_s >= 0) {
        static uint64_t over_ns = 0;
        if (!over_ns) { if (!lsw_script_over()) return shown; over_ns = gp_now(); }
        if (gp_now() - over_ns < uint64_t(after_s) * 1000000000ull) return shown;
    }
    // Build 267: LSWTCS_GPUBENCH_AT=S, rounds only from S seconds after the first heavy frame (a console session's A/B part first,
    // without the bench's 1 s holds; then the bench, which also stops LSWTCS_MIXAB in its default phase).
    static const int64_t at_s = [] { const char* e = getenv("LSWTCS_GPUBENCH_AT"); return int64_t(e ? atoi(e) : -1); }();
    if (at_s >= 0) {
        static uint64_t first_ns = 0;
        if (!first_ns) first_ns = gp_now();
        if (gp_now() - first_ns < uint64_t(at_s) * 1000000000ull) return shown;
        if (!g_bench_started.exchange(true)) {
            printf("[GPUBENCH] starting at %lld s after the first heavy frame (LSWTCS_GPUBENCH_AT), every %llu s\n", (long long)at_s,
                   (unsigned long long)every_s);
            fflush(stdout);
        }
    }
    // Build 277: LSWTCS_GPUBENCH_ONMARK=N, N rounds from the tester's first mark (ZL + ZR + left stick click, standing still where
    // the frame is heavy: the open world), then none. The rest of the session keeps its A/B windows free of the rounds' holds.
    static const int onmark = [] { const char* e = getenv("LSWTCS_GPUBENCH_ONMARK"); return e ? atoi(e) : 0; }();
    static int onmark_done = 0;
    if (onmark > 0) {
        // DIAG (emulator tests, where a script cannot press the mark combo): LSWTCS_GPUBENCH_FAKEMARK=S counts as a mark S s after the
        // first heavy frame.
        static const int64_t fake_s = [] { const char* e = getenv("LSWTCS_GPUBENCH_FAKEMARK"); return int64_t(e ? atoi(e) : -1); }();
        static uint64_t heavy0_ns = 0;
        if (!heavy0_ns) heavy0_ns = gp_now();
        const bool fake = fake_s >= 0 && gp_now() - heavy0_ns >= uint64_t(fake_s) * 1000000000ull;
        if ((g_frame_marks.load(std::memory_order_relaxed) == 0 && !fake) || onmark_done >= onmark) return shown;
        if (!g_bench_started.exchange(true)) {
            printf("[GPUBENCH] starting at the first mark (LSWTCS_GPUBENCH_ONMARK): %d rounds, every %llu s, state %s%c", onmark,
                   (unsigned long long)every_s, g_ab_state.c_str(), 10);
            fflush(stdout);
        }
        ++onmark_done;
    }
    next_ns = gp_now() + every_s * 1000000000ull;
    const bool early0 = g_early_z;
    const int dedupe0 = lsw_nvc0_cb_dedupe;
    struct Variant { const char* label; int kind; bool flip_early, flip_dedupe, noresolve; };
    const Variant variants[] = {
        {"plain", 0, false, false, false},
        {"resolves off", 0, false, false, true},
        {g_epi_ab ? "epilogues not specialised" : "epilogues specialised", 0, false, false, false},
        {g_epi_derived ? "fetch constants not specialised" : "fetch constants specialised", 0, false, false, false},
        {g_quad_tris ? "quads through the geometry shader" : "quads as triangles", 0, false, false, false},   // log63: state q
        {"plain without per-draw stamps", 0, false, false, false},   // log63: what the per-draw timestamps themselves cost
        {"trivial pixel shaders", 0, false, false, false},
        {"textures unbound", 0, false, false, false},
        {"resolve copies off", 0, false, false, false},
        {"copies with a clear after off", 0, false, false, false},
        {"dead clears off", 0, false, false, false},        // build 218: state 2's skip
        {"clear rectangles off", 0, false, false, false},   // build 218: every depth-stencil clear rectangle left out
        {"pixels off", 1, false, false, false},
        {"pixels+verts off", 2, false, false, false},
        {"pixels+verts+UBO off", 3, false, false, false},
        {"pixels+verts+UBO+tex off", 4, false, false, false},
        {"pixels+verts+UBO+tex+state off", 5, false, false, false},   // log61: what is left is per-draw cost, resolves and present
        {"plain again", 0, false, false, false},
    };
    const uint64_t replay_id = g_replays;
    gpu_prof_finish();   // the frame just drawn may be profiled: report it first, or its stamps join the first bench replay (log41)
    g_replay_same = true;
    PresentSrc last = shown;
    for (const Variant& v : variants) {
        g_early_z = v.flip_early ? !early0 : early0;
        lsw_glthread_call(bench_dedupe_job, reinterpret_cast<void*>(uintptr_t(v.flip_dedupe ? !dedupe0 : dedupe0)));
        g_quad_tris = (g_ab_state.find('q') != std::string::npos) !=
                      (!strcmp(v.label, "quads through the geometry shader") || !strcmp(v.label, "quads as triangles"));
        g_bench_nostamps = !strcmp(v.label, "plain without per-draw stamps");
        g_bench_noresolve = v.noresolve;
        g_bench_kind = v.kind;
        g_bench_label = v.label;
        g_early_force = !strcmp(v.label, "early-z forced");
        g_bench_nocopy = !strcmp(v.label, "resolve copies off");
        g_bench_nocopy_size = !strcmp(v.label, "full-size resolve copies off") ? 1 : !strcmp(v.label, "reduced-size resolve copies off") ? 2 : 0;
        g_bench_copy_quarter = false;
        g_bench_nocopy_cleared = !strcmp(v.label, "copies with a clear after off");
        g_bench_deadclear = !strcmp(v.label, "dead clears off");
        g_bench_noclear = !strcmp(v.label, "clear rectangles off");
        g_bench_trivial = !strcmp(v.label, "trivial pixel shaders");
        g_epi_ab = g_ab_state.find('e') != std::string::npos && strcmp(v.label, "epilogues not specialised") != 0;
        g_bench_epi = !strcmp(v.label, "epilogues specialised");
        g_prepass_ab = g_ab_state.find('p') != std::string::npos && strcmp(v.label, "depth pre-pass off") != 0;
        g_bench_prepass = false;
        g_epi_derived = (g_ab_state.find('d') != std::string::npos && strcmp(v.label, "fetch constants not specialised") != 0) ||
                        !strcmp(v.label, "fetch constants specialised");
        g_bench_texnone = !strcmp(v.label, "textures unbound");
        g_bench_noaniso = !strcmp(v.label, "anisotropic filtering off");
        const uint64_t trivial0 = g_bench_trivial_used;
        const uint64_t forced0 = g_early_forced;
        last = replay();
        if (g_early_force) printf("[GPUBENCH] early-z forced: %llu draws with the variant\n", (unsigned long long)(g_early_forced - forced0));
        if (g_bench_trivial) printf("[GPUBENCH] trivial pixel shaders: %llu draws with the variant\n", (unsigned long long)(g_bench_trivial_used - trivial0));
        g_early_force = false;
        arena_fence();
        gpu_prof_finish();
    }
    g_bench_kind = -1; g_bench_label = nullptr; g_bench_noresolve = false; g_bench_nocopy = false; g_bench_nocopy_size = 0; g_bench_copy_quarter = false; g_bench_nocopy_cleared = false; g_bench_trivial = false; g_bench_texnone = false; g_bench_noaniso = false;
    g_bench_deadclear = false; g_bench_noclear = false;
    g_bench_epi = false; g_epi_ab = g_ab_state.find('e') != std::string::npos;
    g_bench_prepass = false; g_prepass_ab = g_ab_state.find('p') != std::string::npos;
    g_epi_derived = g_ab_state.find('d') != std::string::npos;
    g_early_z = early0;
    lsw_glthread_call(bench_dedupe_job, reinterpret_cast<void*>(uintptr_t(dedupe0)));
    g_quad_tris = g_ab_state.find('q') != std::string::npos;
    g_bench_nostamps = false;
    g_replay_same = false;
    printf("[GPUBENCH] replay %llu, %zu records, state %s: the frame drawn %zu more times above (BENCH lines)\n", (unsigned long long)replay_id, f.draws.size(),
           g_ab_state.c_str(), sizeof variants / sizeof variants[0]);
    fflush(stdout);
    return last;
}
PresentSrc untile_check(const PresentSrc& shown) {
    static const uint64_t every = [] { const char* e = getenv("LSWTCS_GLUNTILECHECK"); return uint64_t(e ? atoi(e) : 0); }();
    static uint64_t next = 0;
    const LswGpuFrame& f = g_gpu_frame_render;
    if (!every || g_replays < next || f.draws.size() < 300 || !g_frame_groups || g_capture_frame || g_frame_hold_ns || !untile_on()) return shown;
    if (!g_ab_state.empty() && g_ab_state.find('V') == std::string::npos) return shown;
    next = g_replays + every;
    const uint64_t replay_id = g_replays;
    const uint32_t groups = g_frame_groups;
    const uint32_t w = shown.w, h = shown.h;
    std::vector<uint8_t> merged, unmerged, merged2;
    auto read = [w, h](const PresentSrc& src, std::vector<uint8_t>& px) {
        px.resize(size_t(w) * h * 4);
        read_rgba8_shown(src.fbo, src.sw, src.sh, w, h, px.data());
        for (size_t k = 3; k < px.size(); k += 4) px[k] = 255;
    };
    read(shown, merged);
    g_replay_same = true;
    g_ut_off_check = true;
    stitch_copy_back_all();   // the comparison pass resolves and composes the old way too, so this checks both
    g_stitch_suspended = true;
    const PresentSrc second = replay();
    arena_fence();
    read(second, unmerged);
    g_ut_off_check = false;
    g_stitch_suspended = false;
    const PresentSrc third = replay();
    arena_fence();
    read(third, merged2);
    g_replay_same = false;
    const ImageDiff diff = image_diff(merged, unmerged, w, h), noise = image_diff(merged, merged2, w, h);
    static uint32_t checks = 0, flagged = 0, saved = 0;
    ++checks;
    const bool flag = diff.pixels > 256 && diff.pixels > noise.pixels * 4;
    flagged += flag;
    printf("[UNTILECHECK] replay %llu, %zu records, %u groups: unmerged differs in %u px (noise %u), box %d,%d..%d,%d, tile rows %u/%u/%u%s (check %u, %u flagged)\n",
           (unsigned long long)replay_id, f.draws.size(), groups, diff.pixels, noise.pixels, diff.pixels ? int(diff.x0) : 0, diff.pixels ? int(diff.y0) : 0,
           int(diff.x1), int(diff.y1), diff.bands[0], diff.bands[1], diff.bands[2], flag ? " FLAGGED" : "", checks, flagged);
    fflush(stdout);
    if (flag && saved < 10) {
        ++saved;
        char name[48], path[128];
        const std::pair<const char*, std::vector<uint8_t>*> images[] = {{"merged", &merged}, {"unmerged", &unmerged}, {"merged2", &merged2}};
        for (const auto& image : images) {
            snprintf(name, sizeof name, "ucheck_%llu_%s.png", (unsigned long long)replay_id, image.first);
            lsw_log_path(path, sizeof path, name);
            save_png(path, std::move(*image.second), int(w), int(h));
        }
    }
    return third;
}

// DIAG (LSWTCS_EXACTCHECK=N replays, LSWTCS_EXACTWHAT=q or c; log62 for c, log63 for q): at most every N replays, a frame of 1300+
// draws is drawn again with the change off, on and off, whatever the A/B state. An exact change alters no pixel, so the frame with it
// must match the first frame without it as closely as the two frames without it match each other. Flagged frames keep their images.
void exact_set(char what, int on) {
    if (what == 'c') lsw_glthread_call(zcull_job, reinterpret_cast<void*>(uintptr_t(on)));   // queued between the replays' GL calls
    else if (what == 'q') g_quad_tris = on != 0;
}
uint64_t exact_count(char what) { return what == 'c' ? lsw_nvc0_zcull_binds : what == 'q' ? g_quad_as_tris : 0; }
PresentSrc exact_check(const PresentSrc& shown) {
    static const uint64_t every = [] { const char* e = getenv("LSWTCS_EXACTCHECK"); return uint64_t(e ? atoi(e) : 0); }();
    static const char what = [] { const char* e = getenv("LSWTCS_EXACTWHAT"); return e && e[0] ? e[0] : 'q'; }();
    static uint64_t next = 0;
    const LswGpuFrame& f = g_gpu_frame_render;
    if (!every || g_replays < next || f.draws.size() < 1300 || g_capture_frame || g_frame_hold_ns) return shown;
    next = g_replays + every;
    const uint64_t replay_id = g_replays;
    const int on0 = what == 'c' ? int(lsw_nvc0_zcull) : what == 'q' ? int(g_quad_tris) : 0;
    const uint32_t w = shown.w, h = shown.h;
    std::vector<uint8_t> off, on, off2;
    auto read = [w, h](const PresentSrc& src, std::vector<uint8_t>& px) {
        px.resize(size_t(w) * h * 4);
        read_rgba8_shown(src.fbo, src.sw, src.sh, w, h, px.data());
        for (size_t k = 3; k < px.size(); k += 4) px[k] = 255;
    };
    g_replay_same = true;
    exact_set(what, 0);
    const PresentSrc first = replay();
    arena_fence();
    read(first, off);
    const uint64_t count0 = exact_count(what);
    exact_set(what, 1);
    const PresentSrc second = replay();
    arena_fence();
    read(second, on);
    const uint64_t count_on = exact_count(what) - count0;
    exact_set(what, 0);
    const PresentSrc third = replay();
    arena_fence();
    read(third, off2);
    exact_set(what, on0);
    g_replay_same = false;
    const ImageDiff diff = image_diff(off, on, w, h), noise = image_diff(off, off2, w, h);
    static uint32_t checks = 0, flagged = 0, saved = 0;
    ++checks;
    const bool flag = diff.pixels > 256 && diff.pixels > noise.pixels * 4;
    flagged += flag;
    printf("[EXACTCHECK] replay %llu, %zu records, state %s, change %c: differs in %u px (noise %u), box %d,%d..%d,%d, "
           "%s %llu%s (check %u, %u flagged)\n",
           (unsigned long long)replay_id, f.draws.size(), g_ab_state.c_str(), what, diff.pixels, noise.pixels, diff.pixels ? int(diff.x0) : 0,
           diff.pixels ? int(diff.y0) : 0, int(diff.x1), int(diff.y1), what == 'c' ? "framebuffers with ZCULL" : "quad draws as triangles",
           (unsigned long long)count_on, flag ? " FLAGGED" : "", checks, flagged);
    fflush(stdout);
    if (flag && saved < 10) {
        ++saved;
        char name[48], path[128];
        const std::pair<const char*, std::vector<uint8_t>*> images[] = {{"off", &off}, {"on", &on}, {"off2", &off2}};
        for (const auto& image : images) {
            snprintf(name, sizeof name, "xcheck_%c_%llu_%s.png", what, (unsigned long long)replay_id, image.first);
            lsw_log_path(path, sizeof path, name);
            save_png(path, std::move(*image.second), int(w), int(h));
        }
    }
    return third;
}

// DIAG: file "resdump_now" in sdmc:/lswtcs -> every resolve target and colour render target of this
// replay as res_<dest>_<w>x<h>.png, named and normalised as the PC's resdump_now (gpu_xedraw.inc
// xd_dump_queue): render targets as 0xEE000000 | base << 12 | width, first 720 rows; R32F (depth
// resolves) min..max normalised.
void maybe_resdump() {
    // LSWTCS_RESDUMPAT=N: dump at replay N without the trigger file (Switch hardware).
    static const uint64_t dump_at = [] { const char* e = getenv("LSWTCS_RESDUMPAT"); return uint64_t(e ? atoll(e) : 0); }();
    if (g_resdump_requested) {
        g_resdump_requested = false;
    } else if (!(dump_at && g_replays == dump_at)) {
        static const bool file_trigger = env_on("LSWTCS_TRIGGERS", false);
        if (!file_trigger || g_replays % 30) return;
        FILE* t = fopen("resdump_now", "rb");
        if (!t) return;
        fclose(t);
        remove("resdump_now");
    }
    // A capture's targets are about 130 MB. While an earlier capture is still being written, this one keeps its screenshot,
    // draw log and history: the targets would overflow the queue and hold the game for 2 s only to be skipped.
    if (const size_t queued = lsw_bg_queued_bytes(); queued > (size_t(60) << 20)) {
        printf("[RESDUMP] targets of replay %llu skipped: %zu MB of earlier captures still waiting for the SD card\n", (unsigned long long)g_replays, queued >> 20);
        fflush(stdout);
        return;
    }
    // Depth images share one scale (LSWTCS_RESDUMPZ=lo,hi, default 0.95..1.0) so values compare across images;
    // the per-image min..max normalisation made tile seams look like depth jumps.
    static const std::pair<float, float> zr = [] {
        float lo = 0.95f, hi = 1.0f;
        if (const char* e = getenv("LSWTCS_RESDUMPZ")) sscanf(e, "%f,%f", &lo, &hi);
        return std::make_pair(lo, hi);
    }();
    stitch_copy_back_all();   // the dump shows each resolve target as itself
    // Read back in strips of 64 rows: a whole target as floats was 15-21 MB in one block, and after a long session the
    // console's heap had no such block (Switch 2026-10-09: std::bad_alloc in a capture aborted the game). A target that
    // still does not fit is skipped and logged.
    char res_dir[80], res_name[32];
    snprintf(res_name, sizeof res_name, "res_%llu", (unsigned long long)g_replays);
    lsw_log_path(res_dir, sizeof res_dir, res_name);
    mkdir(res_dir, 0777);
    auto dump = [&res_dir](const HostTex& tex, uint32_t name, uint32_t rows, const char* prefix = "res") {
        const uint32_t w = tex.sw(), h = std::min(tex.sh(), uint32_t(std::max(1, sc_map(int32_t(rows), tex.sn))));   // A1: storage pixels
        constexpr uint32_t kStrip = 64;
        const bool depth = tex.fmt == kDxgiR32F;
        const float zlo = zr.first, zhi = zr.second;
        float zmin = 1e30f, zmax = -1e30f;
        std::vector<float> seam;   // depth composites: centre column rows 308..332
        std::vector<float> f;
        std::vector<uint8_t> px;
        try {
            f.resize(size_t(w) * kStrip * 4);
            px.resize(size_t(w) * h * 4);
        } catch (const std::bad_alloc&) {
            printf("[RESDUMP] %s_%08X_%ux%u skipped: out of memory\n", prefix, name, w, h);
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(tex));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        for (uint32_t y0 = 0; y0 < h; y0 += kStrip) {
            const uint32_t sh = std::min(kStrip, h - y0);
            glReadPixels(0, GLint(y0), GLsizei(w), GLsizei(sh), GL_RGBA, GL_FLOAT, f.data());
            const size_t n = size_t(w) * sh * 4;
            if (depth) {
                for (size_t i = 0; i < n; i += 4) { zmin = std::min(zmin, f[i]); zmax = std::max(zmax, f[i]); }
                if (prefix[0] == 'c')
                    for (uint32_t y = std::max(y0, 308u); y <= 332 && y < y0 + sh; ++y) seam.push_back(f[(size_t(y - y0) * w + w / 2) * 4]);
            }
            uint8_t* out = px.data() + size_t(y0) * w * 4;
            for (size_t i = 0; i < n; i += 4) {
                for (int c = 0; c < 3; ++c) {
                    float v = depth ? (zhi > zlo ? (f[i] - zlo) / (zhi - zlo) : 0.0f) : f[i + c];
                    if ((tex.fmt == kDxgiR8) && c) v = f[i];
                    if (tex.fmt == kDxgiRG8 && c == 2) v = 0.0f;
                    out[i + c] = uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
                out[i + 3] = 255;
            }
        }
        char path[128];
        snprintf(path, sizeof path, "%s/%s_%08X_%ux%u.png", res_dir, prefix, name, w, h);
        save_png(path, std::move(px), int(w), int(h));
        printf("[RESDUMP] %s fmt=%u%s", path, tex.fmt, depth ? " (depth, normalized)" : "");
        if (depth) printf(" range %.6f .. %.6f (png scale %.3f..%.3f)", zmin, zmax, zlo, zhi);
        printf("\n");
        if (seam.size() == 25) {   // raw values of the centre column around the first tile seam, for depth composites
            printf("[RESDUMP]   %s centre column rows 308..332:", path);
            for (uint32_t y = 0; y < 25; ++y) printf(" %u=%.6f", 308 + y, seam[y]);
            printf("\n");
        }
    };
    for (const auto& kv : g_resolved)
        if (kv.second.t.tex) dump(kv.second.t, kv.first, kv.second.t.h);
    for (const auto& kv : g_composed)   // what the post passes actually sample (tiles stitched)
        if (kv.second.t.tex) dump(kv.second.t, kv.first, kv.second.t.h, "cmp");
    for (const auto& kv : g_rts)
        if (kv.second.t.tex && !kv.second.depth)
            dump(kv.second.t, 0xEE000000u | uint32_t((kv.first >> 40) & 0xFFF) << 12 | kv.second.t.w, 720);
    printf("[RESDUMP] done at replay %llu (err 0x%X)\n", (unsigned long long)g_replays, glGetError());
    fflush(stdout);
}

void present_frame(const PresentSrc& src) {
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (src.w < kSceneW || src.h < kSceneH) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    // Source rows are top-down; the window's are bottom-up.
    // A1: a scaled picture (sw x sh of storage) is drawn up to w x h here, bilinear.
    glBlitFramebuffer(0, 0, GLint(src.sw), GLint(src.sh), 0, kSceneH, GLint(src.w), GLint(kSceneH - src.h),
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    glEnable(GL_SCISSOR_TEST);
}

// DIAG (LSWTCS_GLTEST=1): before the game draws, run a ladder of small programs, one shader feature of
// the translated shaders at a time. Each step clears a 64x64 corner of the scene, draws a triangle
// covering it, and counts the pixels that changed: Eden runs some programs but silently drops draws
// whose mesa-compiled shader its recompiler cannot decode ("Invalid insn" in Eden's log), and an
// early `return` in a geometry shader hangs it outright (do/while(false) form used instead).
// Expected per step: 4096 pixels.
void gl_self_test() {
    static const char* const kVs =
        "#version 430\n"
        "void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "  gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0); }\n";
    static const char* const kFs =
        "#version 430\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(1.0, 0.0, 1.0, 1.0); }\n";
    static const char* const kUbo = "layout(binding = 0, std140) uniform U { vec4 c[4]; uint k; } u;\n";
    static const char* const kSsbo = "layout(binding = 0, std430) restrict readonly buffer S { uint m[]; } s[4];\n";
    struct Step { const char* name; std::string vs, gs, fs; };
    const std::string vhead = "#version 430\n", fhead = "#version 430\nlayout(location = 0) out vec4 o;\n";
    const std::string vpos = "  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n";
    const std::string vend = "  gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);\n}\n";
    const Step steps[] = {
        {"baseline", kVs, "", kFs},
        // Pixel shader features.
        {"PS uniform block", kVs, "", fhead + kUbo + "void main() { o = u.c[u.k & 3u] + vec4(1.0, 0.0, 1.0, 1.0); }\n"},
        {"PS storage buffer array", kVs, "", fhead + kSsbo +
            "void main() { uint a = uint(gl_FragCoord.x); o = unpackUnorm4x8(s[(a >> 5) & 3u].m[a & 31u]) + vec4(1, 0, 1, 1); }\n"},
        {"PS storage buffer const index", kVs, "", fhead + kSsbo +
            "void main() { uint a = uint(gl_FragCoord.x); o = unpackUnorm4x8(s[1].m[a & 31u]) + vec4(1, 0, 1, 1); }\n"},
        {"PS storage buffer via switch", kVs, "", fhead + kSsbo +
            "uint ld(uint i, uint j) { switch (i) { case 0u: return s[0].m[j]; case 1u: return s[1].m[j];\n"
            "  case 2u: return s[2].m[j]; default: return s[3].m[j]; } }\n"
            "void main() { uint a = uint(gl_FragCoord.x); o = unpackUnorm4x8(ld((a >> 5) & 3u, a & 31u)) + vec4(1, 0, 1, 1); }\n"},
        {"VS storage buffer dyn, used", vhead + kSsbo + "void main() {\n" + vpos +
            "  uint x = s[uint(gl_VertexID) & 3u].m[uint(gl_VertexID) * 7u]; if (x == 0xDEADBEEFu) p = vec2(-5.0);\n" + vend, "", kFs},
        {"VS storage buffer switch, used", vhead + kSsbo +
            "uint ld(uint i, uint j) { switch (i) { case 0u: return s[0].m[j]; case 1u: return s[1].m[j];\n"
            "  case 2u: return s[2].m[j]; default: return s[3].m[j]; } }\n"
            "void main() {\n" + vpos +
            "  uint x = ld(uint(gl_VertexID) & 3u, uint(gl_VertexID) * 7u); if (x == 0xDEADBEEFu) p = vec2(-5.0);\n" + vend, "", kFs},
        {"PS small storage buffer", kVs, "", fhead +
            "layout(binding = 7, std430) restrict readonly buffer T { uint m[]; } t7;\n"
            "void main() { uint a = uint(gl_FragCoord.x); o = unpackUnorm4x8(t7.m[a & 31u]) + vec4(1, 0, 1, 1); }\n"},
        {"PS texel buffer (shared mem)", kVs, "", fhead + "layout(binding = 9) uniform usamplerBuffer tb;\n"
            "void main() { uint a = uint(gl_FragCoord.x) * 4099u; o = unpackUnorm4x8(texelFetch(tb, int(a)).x) + vec4(1, 0, 1, 1); }\n"},
        {"VS texel buffer (shared mem)", vhead + "layout(binding = 9) uniform usamplerBuffer tb;\n" + "void main() {\n" + vpos +
            "  uint x = texelFetch(tb, gl_VertexID * 4099 + 100000000).x; if (x == 0xDEADBEEFu) p = vec2(-5.0);\n" + vend, "", kFs},
        {"PS loop + switch", kVs, "", fhead +
            "void main() { vec4 r = vec4(0.0); uint pc = 0u;\n"
            "  while (true) { switch (pc) { case 0u: r.x += 0.25; pc = (gl_FragCoord.x > 9.0) ? 1u : 2u; break;\n"
            "    case 1u: r.y += 0.5; pc = 2u; break; default: pc = 99u; break; }\n"
            "    if (pc == 99u) break; }\n  o = r + vec4(0.5, 0.0, 0.5, 1.0); }\n"},
        {"PS texture array", kVs, "", fhead + "layout(binding = 0) uniform sampler2DArray t;\n"
            "void main() { o = texture(t, vec3(gl_FragCoord.xy / 64.0, 0.0)) + vec4(1, 0, 1, 1); }\n"},
        {"PS precise", kVs, "", fhead +
            "void main() { precise float a = gl_FragCoord.x * 0.5 + gl_FragCoord.y; o = vec4(fract(a), 0.0, 1.0, 1.0); }\n"},
        // Vertex shader features (the game's VS draws were dropped).
        {"VS uniform dynamic index", vhead + kUbo + "void main() {\n" + vpos +
            "  p += u.c[uint(gl_VertexID) & 3u].xy;\n" + vend, "", kFs},
        {"VS storage buffer array", vhead + kSsbo + "void main() {\n" + vpos +
            "  p += vec2(float(s[uint(gl_VertexID) & 3u].m[uint(gl_VertexID) * 7u]) * 0.0);\n" + vend, "", kFs},
        {"VS bitfieldInsert + shifts", vhead + "void main() {\n" + vpos +
            "  uint x = uint(gl_VertexID); uint y = ((x >> 8u) & 16711935u) | ((x & 16711935u) << 8u);\n"
            "  y = bitfieldInsert(y >> 16u, y, 16, 16); p += vec2(float(y == 0xFFFFFFFFu));\n" + vend, "", kFs},
        {"VS for(;;) break", vhead + "void main() {\n" + vpos +
            "  for (;;) { p *= 1.0; break; }\n" + vend, "", kFs},
        {"VS precise + reciprocal", vhead + "void main() {\n" + vpos +
            "  precise float w = 1.0 / (1.0 + float(gl_VertexID) * 0.0); precise vec2 q = p * w;\n"
            "  gl_Position = vec4(q * 2.0 - 1.0, 0.5, w);\n}\n", "", kFs},
        {"VS local array dynamic index", vhead + "void main() {\n" + vpos +
            "  vec4 r[4]; r[0] = vec4(0.0); r[1] = vec4(0.0); r[2] = vec4(0.0); r[3] = vec4(0.0);\n"
            "  r[gl_VertexID & 3].x = 0.0; p += r[(gl_VertexID + 1) & 3].xy;\n" + vend, "", kFs},
        // Geometry shaders.
        {"GS triangles -> strip", kVs,
            "#version 430\nlayout(triangles) in;\nlayout(triangle_strip, max_vertices = 4) out;\n"
            "void main() { for (int i = 0; i < 3; ++i) { gl_Position = gl_in[i].gl_Position; EmitVertex(); }\n"
            "  gl_Position = gl_in[0].gl_Position + gl_in[2].gl_Position - gl_in[1].gl_Position; EmitVertex();\n"
            "  EndPrimitive(); }\n", kFs},
        {"GS do/break exit", kVs,
            "#version 430\nlayout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\n"
            "void main() { do { if (any(isnan(gl_in[0].gl_Position))) { break; }\n"
            "  for (int i = 0; i < 3; ++i) { gl_Position = gl_in[i].gl_Position; EmitVertex(); }\n"
            "  EndPrimitive(); } while (false); }\n", kFs},
    };
    GLuint ubo;
    glGenBuffers(1, &ubo);
    const uint32_t ubo_data[20] = {};
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof ubo_data, ubo_data, GL_STATIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo);
    GLuint small_ssbo;   // binding 7: a 4 KB storage buffer
    glGenBuffers(1, &small_ssbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, small_ssbo);
    std::vector<uint32_t> small(1024, 0x11223344u);
    glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(small.size() * 4), small.data(), GL_STATIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, small_ssbo);
    GLint tbo_max = 0;   // unit 9: R32UI buffer texture over the shared-memory buffer
    glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE, &tbo_max);
    GLuint tbo;
    glGenTextures(1, &tbo);
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_BUFFER, tbo);
    const GLsizeiptr tbo_bytes = std::min<GLsizeiptr>(kShmSize, GLsizeiptr(tbo_max) * 4);
    glTexBufferRange(GL_TEXTURE_BUFFER, GL_R32UI, g_shm, 0, tbo_bytes);
    printf("[GLTEST] max texture buffer %d texels (%lld MB as R32UI), bound %lld MB (err 0x%X)\n", tbo_max,
           (long long)(GLsizeiptr(tbo_max) * 4 >> 20), (long long)(tbo_bytes >> 20), glGetError());
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_dummy[0]);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
    glViewport(0, 0, 64, 64);
    glScissor(0, 0, 64, 64);
    glEnable(GL_SCISSOR_TEST);
    std::vector<uint8_t> px(64 * 64 * 4);
    auto compile = [](GLenum type, const std::string& src) {
        GLuint s = glCreateShader(type);
        const char* c = src.c_str();
        glShaderSource(s, 1, &c, nullptr);
        glCompileShader(s);
        return s;
    };
    for (const Step& s : steps) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        GLuint p = glCreateProgram();
        GLuint v = compile(GL_VERTEX_SHADER, s.vs), f = compile(GL_FRAGMENT_SHADER, s.fs);
        GLuint g = s.gs.empty() ? 0 : compile(GL_GEOMETRY_SHADER, s.gs);
        glAttachShader(p, v); glAttachShader(p, f);
        if (g) glAttachShader(p, g);
        glLinkProgram(p);
        GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
        uint32_t changed = 0;
        if (ok) {
            glUseProgram(p);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glFinish();
            glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            for (size_t i = 0; i < px.size(); i += 4)
                if (px[i] != 13 || px[i + 1] != 13 || px[i + 2] != 20) ++changed;
        }
        printf("[GLTEST] %-28s %s %4u/4096 pixels (err 0x%X)\n", s.name, ok ? "drawn" : "LINK FAILED", changed, glGetError());
        fflush(stdout);
        glDeleteProgram(p); glDeleteShader(v); glDeleteShader(f);
        if (g) glDeleteShader(g);
    }
    glUseProgram(0);
    glDeleteBuffers(1, &ubo);
    // The shared-memory bindings 0-3 were not touched (the S block above reads the real buffer).
}

// DIAG (LSWTCS_GLTEST=1 too): the GLSL of the first linked game program -> sdmc:/lswtcs/gl_first.*
void dump_first_program(const LswGlShader* vs, const LswGlShader* ps, const LswGlShader* gs) {
    static bool done = false;
    if (done) return;
    done = true;
    const LswGlShader* all[3] = {vs, ps, gs};
    static const char* const kNames[3] = {"gl_first.vert", "gl_first.frag", "gl_first.geom"};
    for (int i = 0; i < 3; ++i)
        if (all[i])
            if (FILE* f = fopen(kNames[i], "w")) { fputs(all[i]->glsl.c_str(), f); fclose(f); }
    printf("[GLTEST] first game program written to gl_first.*\n");
    fflush(stdout);
    // Split it: game VS + trivial FS, then trivial VS + game GS + trivial FS.
    static const char* const kVs =
        "#version 430\nvoid main() { gl_Position = vec4(float(gl_VertexID) * 0.1, 0.0, 0.0, 1.0); }\n";
    static const char* const kFs =
        "#version 430\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(1.0); }\n";
    for (int variant = 0; variant < 2; ++variant) {
        if (variant == 1 && !gs) break;
        const char* name = variant == 0 ? "game VS alone" : "game GS alone";
        printf("[GLTEST] %s: drawing...\n", name);
        fflush(stdout);
        GLuint p = glCreateProgram();
        GLuint tv = 0, tf = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(tf, 1, &kFs, nullptr); glCompileShader(tf); glAttachShader(p, tf);
        if (variant == 0) {
            glAttachShader(p, shader_object(vs));
        } else {
            tv = glCreateShader(GL_VERTEX_SHADER);
            glShaderSource(tv, 1, &kVs, nullptr); glCompileShader(tv); glAttachShader(p, tv);
            glAttachShader(p, shader_object(gs));
        }
        glLinkProgram(p);
        GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (ok) { glUseProgram(p); glDrawArrays(variant == 0 ? GL_TRIANGLES : GL_POINTS, 0, 3); glFinish(); }
        printf("[GLTEST] %s: %s (err 0x%X)\n", name, ok ? "ok" : "LINK FAILED", glGetError());
        fflush(stdout);
        glDeleteProgram(p); glDeleteShader(tf);
        if (tv) glDeleteShader(tv);
    }
    printf("[GLTEST] drawing the whole first game program...\n");
    fflush(stdout);
}

// DIAG (LSWTCS_GLBENCH=1): shader-pipeline benchmark on the real switch-mesa, before the game draws.
// Every sdmc:/lswtcs/bench/<variant>/<name>.{vert,frag}.glsl (switch/tools/spirv_glsl_test.sh output,
// copied by switch/tools/glbench.sh) is compiled, linked with a stub for the other stage and drawn
// once (1 point, 1x1 scissor, glFinish), which includes nouveau's lazy backend. Mesa's disk cache is
// off in this mode (egl_init). Prints [GLBENCH] per shader and per variant, then "[GLBENCH] done".
void gl_bench() {
    DIR* top = opendir("sdmc:/lswtcs/bench");
    if (!top) { printf("[GLBENCH] no sdmc:/lswtcs/bench\n"); return; }
    std::vector<std::string> variants;
    while (dirent* e = readdir(top)) if (e->d_name[0] != '.') variants.push_back(e->d_name);
    closedir(top);
    std::sort(variants.begin(), variants.end());
    // Zero uniform blocks on the translator's bindings (system, VS floats, PS floats, bool/loop, fetch,
    // clip planes): the shaders run once on zero constants.
    GLuint ubo;
    glGenBuffers(1, &ubo);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    std::vector<uint8_t> zeros(size_t(64) << 10);
    glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(zeros.size()), zeros.data(), GL_STATIC_DRAW);
    for (GLuint i = 0; i < 6; ++i) glBindBufferBase(GL_UNIFORM_BUFFER, i, ubo);
    glBindVertexArray(g_vao);
    glBindFramebuffer(GL_FRAMEBUFFER, g_scene_fbo);
    glViewport(0, 0, 1, 1);
    glScissor(0, 0, 1, 1);
    auto read_file = [](const std::string& path, std::string& out) {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        char buf[16384];
        size_t n;
        out.clear();
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        fclose(f);
        return true;
    };
    auto compile = [](GLenum type, const std::string& src, bool& ok) {
        GLuint sh = glCreateShader(type);
        const char* c = src.c_str();
        glShaderSource(sh, 1, &c, nullptr);
        glCompileShader(sh);
        GLint st = 0;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &st);
        if (!st) {
            char log[512] = {};
            glGetShaderInfoLog(sh, sizeof log, nullptr, log);
            printf("[GLBENCH]   compile FAILED: %s\n", log);
            ok = false;
        }
        return sh;
    };
    static const std::string kEmptyFs = "#version 430\nvoid main() {}\n";
    for (const std::string& v : variants) {
        const std::string dir = "sdmc:/lswtcs/bench/" + v;
        DIR* d = opendir(dir.c_str());
        if (!d) continue;
        std::vector<std::string> files;
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 10 && (n.compare(n.size() - 10, 10, ".vert.glsl") == 0 || n.compare(n.size() - 10, 10, ".frag.glsl") == 0))
                files.push_back(n);
        }
        closedir(d);
        std::sort(files.begin(), files.end());
        uint64_t sum_c = 0, sum_l = 0, sum_d = 0, bytes = 0;
        uint32_t failed = 0;
        for (const std::string& n : files) {
            std::string src;
            if (!read_file(dir + "/" + n, src)) continue;
            const bool is_ps = n.compare(n.size() - 10, 10, ".frag.glsl") == 0;
            // The other stage: an empty fragment shader for a VS; for a PS, a VS declaring the PS's
            // `layout(location = N) ... in` variables as outputs.
            std::string partner = kEmptyFs;
            if (is_ps) {
                partner = "#version 430\n";
                for (size_t p = 0; p < src.size();) {
                    size_t e = src.find('\n', p);
                    if (e == std::string::npos) e = src.size();
                    std::string line = src.substr(p, e - p);
                    const size_t in = line.find(" in ");
                    if (line.compare(0, 16, "layout(location ") == 0 && in != std::string::npos) {
                        line.replace(in, 4, " out ");
                        partner += line + "\n";
                    }
                    p = e + 1;
                }
                partner += "void main() { gl_Position = vec4(0.0, 0.0, 0.5, 1.0); }\n";
            }
            bool ok = true;
            const uint64_t t0 = gp_now();
            const GLuint a = compile(GL_VERTEX_SHADER, is_ps ? partner : src, ok);
            const GLuint b = compile(GL_FRAGMENT_SHADER, is_ps ? src : partner, ok);
            const uint64_t t1 = gp_now();
            GLuint prog = 0;
            if (ok) {
                prog = glCreateProgram();
                glAttachShader(prog, a);
                glAttachShader(prog, b);
                glLinkProgram(prog);
                GLint st = 0;
                glGetProgramiv(prog, GL_LINK_STATUS, &st);
                if (!st) {
                    char log[512] = {};
                    glGetProgramInfoLog(prog, sizeof log, nullptr, log);
                    printf("[GLBENCH]   link FAILED: %s\n", log);
                    ok = false;
                }
            }
            const uint64_t t2 = gp_now();
            if (ok) {
                glUseProgram(prog);
                glDrawArrays(GL_POINTS, 0, 1);
                glFinish();
            }
            const uint64_t t3 = gp_now();
            glUseProgram(0);
            if (prog) glDeleteProgram(prog);
            glDeleteShader(a);
            glDeleteShader(b);
            if (!ok) ++failed;
            sum_c += t1 - t0; sum_l += t2 - t1; sum_d += t3 - t2; bytes += src.size();
            printf("[GLBENCH] %s %s %zu B: compile %.1f link %.1f draw %.1f ms%s\n", v.c_str(), n.c_str(), src.size(),
                   (t1 - t0) / 1e6, (t2 - t1) / 1e6, (t3 - t2) / 1e6, ok ? "" : " FAILED");
            fflush(stdout);
        }
        printf("[GLBENCH] TOTAL %s: %zu shaders, %llu KB, compile %.0f link %.0f draw %.0f = %.0f ms, %u failed\n", v.c_str(),
               files.size(), (unsigned long long)(bytes >> 10), sum_c / 1e6, sum_l / 1e6, sum_d / 1e6,
               (sum_c + sum_l + sum_d) / 1e6, failed);
        fflush(stdout);
    }
    glDeleteBuffers(1, &ubo);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    printf("[GLBENCH] done\n");
    fflush(stdout);
}

// DIAG (LSWTCS_GLDEPTHPROBE=1): does a depth render target survive the resolve blit (depth texture
// sampled into R32F)? Clears depth to 0.5 (and draws z = 0.25 into the left half), blits, reads back.
void gl_depth_probe() {
    const GLenum fmts[3] = {GL_DEPTH32F_STENCIL8, GL_DEPTH_COMPONENT32F, GL_DEPTH24_STENCIL8};
    const char* const names[3] = {"D32F_S8", "D32F", "D24_S8"};
    HostTex dst = host_tex_create(64, 64, kDxgiR32F);
    for (int i = 0; i < 3; ++i) {
        HostTex src{0, 64, 64, kDxgiD32S8};
        glGenTextures(1, &src.tex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, src.tex);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, fmts[i], 64, 64, 1);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        if (fmts[i] != GL_DEPTH_COMPONENT32F)
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
        GLuint fbo;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, fmts[i] == GL_DEPTH_COMPONENT32F ? GL_DEPTH_ATTACHMENT : GL_DEPTH_STENCIL_ATTACHMENT,
                                  src.tex, 0, 0);
        glDrawBuffer(GL_NONE);
        const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glClearDepthf(0.5f);
        glClear(GL_DEPTH_BUFFER_BIT);
        const float z[4] = {};
        clear_color_tex(dst, z, nullptr);
        blit(src, dst, 0, 0, 64, 64, 0, 0, 0, 1, 1);
        float px[4] = {-1, -1, -1, -1};
        glBindFramebuffer(GL_READ_FRAMEBUFFER, single_fbo(dst));
        glReadPixels(10, 10, 1, 1, GL_RGBA, GL_FLOAT, px);
        printf("[GLDEPTHPROBE] %s: fbo 0x%X, cleared 0.5 -> resolve reads %.4f %.4f %.4f %.4f (err 0x%X)\n", names[i], st,
               px[0], px[1], px[2], px[3], glGetError());
        fflush(stdout);
        glDeleteFramebuffers(1, &fbo);
        forget_fbos_of(src.tex);
        glDeleteTextures(1, &src.tex);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glEnable(GL_SCISSOR_TEST);
}

// Render thread: guest swap `n` is replayed and presented (releases a guest waiting in gpu_d3d12_present).
// log111: [CHAIN] the timeline of each heavy frame from the game's VdSwap to the present, to find which link of the chain
// from the game's frame to the GPU sets the docked frame rate (CPU_ROADMAP.md, "State on 8 November 2026": no single
// thread is the limit). Stages, CPU clock (gp_now), keyed by the guest swap serial the frame is posted as:
//   swap     the guest enters VdSwap (kernel_stubs.cpp)          walked   VdSwap's ring walk is done (kernel_stubs.cpp)
//   present  VdSwap reaches the present                          posted   the previous frame is presented, this one posted
//   picked   the render thread takes it                          start    replay starts (after the pipe wait)
//   replayed replay and arena fence done                         done     presented and swapped (frame_done)
// Every 60 frames of LSWTCS_CHAINDRAWS (default 1300) draws or more, [CHAIN] gives p50/p90 of each step. The GPU's own
// time is in [GLSPAN]. LSWTCS_CHAIN=0 turns it off; on by default with the GL diagnostics (testing profile).
namespace {
enum { CH_SWAP, CH_WALKED, CH_PRESENT, CH_POSTED, CH_PICKED, CH_START, CH_REPLAYED, CH_DONE, CH_N };
struct ChainRec { uint64_t serial = 0; uint64_t t[CH_N] = {}; uint32_t draws = 0; };
ChainRec g_chain[64];
std::mutex g_chain_mtx;
std::atomic<uint64_t> g_chain_posted{0};
bool chain_on() {
    static const bool on = gldiag_on() && env_on("LSWTCS_CHAIN", true);
    return on;
}
void chain_set(uint64_t serial, int stage, uint64_t t, uint32_t draws = 0) {
    std::lock_guard<std::mutex> lk(g_chain_mtx);
    ChainRec& r = g_chain[serial % 64];
    if (r.serial != serial) { r = ChainRec{}; r.serial = serial; }
    r.t[stage] = t;
    if (draws) r.draws = draws;
}
void chain_report(uint64_t serial) {
    static const uint32_t min_draws = [] { const char* e = getenv("LSWTCS_CHAINDRAWS"); return e && *e ? uint32_t(atoi(e)) : 1300u; }();
    static uint64_t prev_swap = 0, prev_posted = 0, prev_serial = 0;
    ChainRec r;
    { std::lock_guard<std::mutex> lk(g_chain_mtx); r = g_chain[serial % 64]; }
    if (r.serial != serial) return;
    const bool consecutive = prev_serial + 1 == serial;
    const uint64_t last_swap = prev_swap, last_posted = prev_posted;
    prev_swap = r.t[CH_SWAP]; prev_posted = r.t[CH_POSTED]; prev_serial = serial;
    bool complete = true;
    for (int k = 0; k < CH_N; ++k) if (k != CH_WALKED && !r.t[k]) complete = false;
    if (!complete || !consecutive || !last_swap || r.draws < min_draws) return;
    if (!r.t[CH_WALKED]) r.t[CH_WALKED] = r.t[CH_SWAP];   // VdSwap left the walk to the off-turn walker
    enum { I_PERIOD, I_GUEST, I_WALK, I_TOPRESENT, I_RTWAIT, I_PICKUP, I_PIPE, I_REPLAY, I_TAIL, I_TOTAL, I_N };
    static const char* const kName[I_N] = {"swap-to-swap", "game (posted..next swap)", "VdSwap walk", "walk..present",
                                           "wait for previous frame", "render pickup", "pipe wait", "replay", "present+swap",
                                           "swap..done"};
    static std::vector<float> v[I_N];
    static uint32_t idle_pickups = 0;
    auto ms = [](uint64_t a, uint64_t b) { return b > a ? float((b - a) / 1e6) : 0.0f; };
    v[I_PERIOD].push_back(ms(last_swap, r.t[CH_SWAP]));
    v[I_GUEST].push_back(ms(last_posted, r.t[CH_SWAP]));
    v[I_WALK].push_back(ms(r.t[CH_SWAP], r.t[CH_WALKED]));
    v[I_TOPRESENT].push_back(ms(r.t[CH_WALKED], r.t[CH_PRESENT]));
    v[I_RTWAIT].push_back(ms(r.t[CH_PRESENT], r.t[CH_POSTED]));
    v[I_PICKUP].push_back(ms(r.t[CH_POSTED], r.t[CH_PICKED]));
    v[I_PIPE].push_back(ms(r.t[CH_PICKED], r.t[CH_START]));
    v[I_REPLAY].push_back(ms(r.t[CH_START], r.t[CH_REPLAYED]));
    v[I_TAIL].push_back(ms(r.t[CH_REPLAYED], r.t[CH_DONE]));
    v[I_TOTAL].push_back(ms(r.t[CH_SWAP], r.t[CH_DONE]));
    if (ms(r.t[CH_POSTED], r.t[CH_PICKED]) < 0.5f) ++idle_pickups;
    if (v[0].size() < 60) return;
    char b[1400];
    int k = snprintf(b, sizeof b, "[CHAIN] %zu frames of %u+ draws, ms p50/p90:", v[0].size(), min_draws);
    for (int i = 0; i < I_N; ++i) {
        std::vector<float>& x = v[i];
        std::sort(x.begin(), x.end());
        k += snprintf(b + k, sizeof b - k, "%s %s %.1f/%.1f", i ? ";" : "", kName[i], x[x.size() / 2], x[x.size() * 9 / 10]);
        x.clear();
    }
    snprintf(b + k, sizeof b - k, " | render idle when posted %u/60 | ab=%s", idle_pickups, g_ab_state.empty() ? "-" : g_ab_state.c_str());
    idle_pickups = 0;
    puts(b);
    fflush(stdout);
}
}  // namespace
extern "C" void lsw_chain_mark(int stage) {   // kernel_stubs.cpp: the frame the main thread is building (posted next)
    if (!chain_on()) return;
    chain_set(g_chain_posted.load(std::memory_order_relaxed) + 1, stage, gp_now());
}

void frame_done(uint64_t n) {
    { std::lock_guard<std::mutex> lk(g_mtx); g_frames_done = n; }
    g_cv.notify_all();
}

// LSWTCS_GLTHREAD (default ON; =0 turns it off): Mesa's glthread on the render context. GL calls on the render thread are
// only recorded; a Mesa worker thread (pinned to core 2) runs the driver work: on hardware the render thread spent
// ~13 ms of its ~32 ms per heavy frame inside Mesa's draw calls (3200 draws, max clocks, 2026-10-09). switch-mesa
// contains glthread but never enables it (no driconf on this EGL platform), so it is switched on directly. Success =
// glapi's dispatch table changed to Mesa's marshal table.
extern "C" void* _glapi_get_context(void);
extern "C" void* _glapi_get_dispatch(void);
extern "C" void _mesa_glthread_init(void* ctx);
extern "C" void* _mesa_get_dispatch(void* ctx);
extern "C" void _glapi_set_dispatch(void* table);
extern "C" void lsw_set_new_thread_core(int core);   // platform_switch.cpp
extern "C" void lsw_core_load_start();               // platform_switch.cpp: [CPULOAD] samplers
extern "C" void lsw_core_load(float out[4]);
// DIAG (LSWTCS_GLSYNCLOG=1, glthread on): GL calls glthread cannot queue make the render thread wait for the worker.
// switch-mesa's _mesa_glthread_finish_before reports each one (mesa_glthread_edits.py); [GLSYNC] lists the top
// waits per replay next to [GLPROF]. Only the render context runs glthread, so only the render thread calls this.
// asm label: inside this anonymous namespace an extern "C" *variable* would still get namespaced linkage.
extern "C" void (*lsw_glthread_sync_hook)(const char* func, uint64_t wait_ns) __asm__("lsw_glthread_sync_hook");
struct GlSyncStat { const char* func; uint64_t n, ns; };
GlSyncStat g_glsync[64];
uint32_t g_glsync_used = 0;
void glsync_hook(const char* func, uint64_t wait_ns) {
    for (uint32_t i = 0; i < g_glsync_used; ++i)
        if (g_glsync[i].func == func) { ++g_glsync[i].n; g_glsync[i].ns += wait_ns; return; }
    if (g_glsync_used < 64) g_glsync[g_glsync_used++] = {func, 1, wait_ns};
}
bool g_glsync_log = false;
void glsync_count(const char* func, uint64_t wait_ns) {   // log80: always, with glthread on
    note_sync_wait(func, wait_ns);
    if (g_glsync_log) glsync_hook(func, wait_ns);
}
void glsync_report(uint32_t replays) {
    if (!g_glsync_used) return;
    std::sort(g_glsync, g_glsync + g_glsync_used, [](const GlSyncStat& a, const GlSyncStat& b) { return a.ns > b.ns; });
    char line[512];
    int len = 0;
    for (uint32_t i = 0; i < g_glsync_used && i < 8; ++i)
        len += snprintf(line + len, sizeof line - len, " %s %.1fx %.2fms", g_glsync[i].func,
                        double(g_glsync[i].n) / replays, g_glsync[i].ns / 1e6 / replays);
    printf("[GLSYNC] per replay:%s\n", line);
    g_glsync_used = 0;
}
void enable_glthread() {
    // Default ON since the 2026-10-09 hardware run (render thread median 22.8 -> 15.1 ms, p90 43.9 -> 22.0 ms per
    // in-game frame; less stutter). LSWTCS_GLTHREAD=0 turns it off. Needs switch-mesa built with
    // switch/mesa/mesa_glthread_edits.py: stock switch-mesa has no st_manager::set_background_context, so the
    // worker's start-up job called address 0 and _mesa_glthread_init never returned (black screen, Eden 2026-10-09).
    if (!env_on("LSWTCS_GLTHREAD", true)) { printf("[GL] glthread off (LSWTCS_GLTHREAD=0)\n"); return; }
    void* ctx = _glapi_get_context();
    void* before = _glapi_get_dispatch();
    if (!ctx) { printf("[GL] glthread: no current context\n"); return; }
    void* ctx_disp0 = _mesa_get_dispatch(ctx);
    lsw_set_new_thread_core(2);
    _mesa_glthread_init(ctx);
    lsw_set_new_thread_core(-1);
    printf("[GL] glthread: ctx %p, context dispatch %p -> %p, glapi dispatch %p\n", ctx, ctx_disp0, _mesa_get_dispatch(ctx), before);
    // _mesa_glthread_init points the context's CurrentClientDispatch at the marshal table; glapi only picks that up
    // in _mesa_make_current, which re-binding through this EGL platform does not reach. Apply it directly
    // (Mesa 20.1 context.c: _mesa_get_dispatch returns CurrentClientDispatch).
    _glapi_set_dispatch(_mesa_get_dispatch(ctx));
    void* after = _glapi_get_dispatch();
    printf("[GL] glthread %s (dispatch %p -> %p)\n", after != before ? "ON" : "did not engage", before, after);
    if (after != before) {
        g_glsync_log = env_on("LSWTCS_GLSYNCLOG", false);
        lsw_glthread_sync_hook = glsync_count;
    }
    g_glpipe_ok = after != before;
    g_glpipe_env = env_on("LSWTCS_GLPIPE", false);
    g_glpipe = g_glpipe_ok && g_glpipe_env;
    if (g_glpipe) printf("[GL] glthread pipeline ON: fences, arena upload and swap run on the worker (LSWTCS_GLPIPE=1)\n");
}

// Frames queued on the GPU (LSWTCS_GLMAXQUEUE, default 1; 0 = no limit): wait until the GPU has finished the
// previous frame before presenting this one. On the Switch the GPU took 60-80 ms per hub frame and up to three window
// buffers queued behind it: 250-400 ms from a button press to the screen (2026-10-08). [GLPROF] gpuwait = time the
// GPU is behind (with LSWTCS_GLPIPE: measured on the glthread worker, as is swap).
bool cap_queue() {
    static const bool on = [] { const char* e = getenv("LSWTCS_GLMAXQUEUE"); return !(e && e[0] == '0'); }();
    return on;
}
std::atomic<uint64_t> g_swap_fail{0};

// glthread worker (LSWTCS_GLPIPE): GPU-queue cap, swap, fence for the next cap, then report the swap done.
void swap_job(void*) {
    static GLsync prev_frame = nullptr;
    if (cap_queue() && prev_frame) {
        RpScope rp(RP_GPUWAIT);
        glClientWaitSync(prev_frame, GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(2000000000));
        glDeleteSync(prev_frame);
        prev_frame = nullptr;
    }
    bool swapped;
    { RpScope rp(RP_SWAP); swapped = lsw_egl_swap_buffers_worker(g_display, g_surface); }   // blocks for vsync
    if (cap_queue()) prev_frame = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!swapped) ++g_swap_fail;
    { std::lock_guard<std::mutex> lk(g_pipe_mtx); ++g_pipe_swap_done; }
    g_pipe_cv.notify_all();
}

void render_thread_main() {
    pin_to_core(1, "render thread");
    { s32 p = 0; if (R_SUCCEEDED(svcGetThreadPriority(&p, CUR_THREAD_HANDLE))) g_render_prio_start = p; }
    lsw_prof_register("render", -1);
    lsw_core_load_start();
    lsw_boot_mark("render thread start");
    g_gl_ok = egl_init();
    lsw_boot_mark("EGL and Mesa up");
    if (g_gl_ok) resources_init();
    lsw_boot_mark("GL resources");
    if (g_gl_ok) program_cache_init();
    lsw_boot_mark("program cache started");
    if (g_gl_ok && env_on("LSWTCS_GLTEST", false)) gl_self_test();
    if (g_gl_ok && env_on("LSWTCS_GLBENCH", false)) gl_bench();
    if (g_gl_ok && env_on("LSWTCS_GLDEPTHPROBE", false)) gl_depth_probe();
    if (g_gl_ok) enable_glthread();
    lsw_boot_mark("render thread ready");
    fflush(stdout);
    uint64_t presented = 0, swaps = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(g_mtx);
            g_cv.wait(lk, [&] { return g_frames_posted != presented; });
            presented = g_frames_posted;
        }
        if (chain_on()) chain_set(presented, CH_PICKED, gp_now());
        if (!g_gl_ok) { frame_done(presented); continue; }
        if (g_glpipe) {   // the worker must be done with the previous upload (f.arena goes back to the guest in
                          // replay's gpu_frame_take) and may have at most one swap outstanding
            RpScope rp(RP_PIPE);
            std::unique_lock<std::mutex> lk(g_pipe_mtx);
            g_pipe_cv.wait(lk, [] { return g_pipe_up_done == g_pipe_up_queued && g_pipe_swap_done + 1 >= g_pipe_swap_queued; });
        }
        ab_cycle_tick();
        core3ab_tick();
        mixab_tick();
        lsw_sdstress_tick();   // build 269: LSWTCS_SDSTRESS (log_async.cpp)
        lsw_pack_tick();       // build 270: LSWTCS_SDPACK (sd_pack.cpp)
        lsw_sdio_tick();       // build 272: LSWTCS_SDIO (sd_io.cpp)
        if (const bool want_pipe = g_glpipe_ok && (g_glpipe_env || g_glpipe_ab); want_pipe != g_glpipe) {   // $ (build 234)
            if (g_glpipe) {   // off: the worker runs everything queued first (uploads, fences, swaps), so only this thread uses them after
                RpScope rp(RP_PIPE);
                std::unique_lock<std::mutex> lk(g_pipe_mtx);
                g_pipe_cv.wait(lk, [] { return g_pipe_up_done == g_pipe_up_queued && g_pipe_swap_done == g_pipe_swap_queued; });
            }
            g_glpipe = want_pipe;
            static int logs = 0;
            if (++logs <= 6) { printf("[GL] glthread pipeline %s from replay %llu (A/B state $)\n", g_glpipe ? "on" : "off", (unsigned long long)g_replays); fflush(stdout); }
        }
        res_scale_tick();   // A1: the scene's scale for this replay (between frames)
        const uint64_t t0 = gp_now();
        if (!g_glpipe) span_begin();
        PresentSrc shown = replay();
        { RpScope rp(RP_FENCE); arena_fence(); }
        const uint64_t t_replay = gp_now() - t0;
        g_gpuprof[GP_REPLAY] += t_replay;
        if (chain_on()) { chain_set(presented, CH_START, t0); chain_set(presented, CH_REPLAYED, t0 + t_replay, g_chain_draws); }
        { RpScope rp(RP_PRESENT); hist_record(shown); }
        const bool captured = g_capture_frame;
        const uint64_t t_capture = gp_now();
        maybe_capture(shown);
        if (g_hist_dump_requested) { g_hist_dump_requested = false; hist_dump(); }
        const uint64_t t_targets = gp_now();
        if(g_gpu_frame_render.input_mismatch.difference && g_gpu_frame_render.serial!=g_inputcheck_captured_serial) {
            g_inputcheck_captured_serial=g_gpu_frame_render.serial;
            ++g_inputcheck_capture_count;
            printf("[INPUTCHECK] replay processed serial=%llu rendered=%u; automatic checking stopped (PNG success is reported by GLSHOT)\n",
                (unsigned long long)g_gpu_frame_render.serial,g_inputcheck_rendered?1u:0u);
            fflush(stdout);
            lswtcs_inputcheck_captured(g_gpu_frame_render.serial);
        }
        maybe_resdump();
        if (captured) {
            printf("[CAPTIME] replay %llu held the game: draw log %.0f ms, screenshot and history %.0f ms, targets %.0f ms\n",
                   (unsigned long long)g_replays, t_replay / 1e6, (t_targets - t_capture) / 1e6, (gp_now() - t_targets) / 1e6);
            fflush(stdout);
        }
        shown = gpu_bench(shown);
        shown = untile_check(shown);
        shown = exact_check(shown);
        { RpScope rp(RP_EVICT); evict_textures(); evict_programs(); }
        if (g_glpipe) {   // present blit recorded here; GPU-queue cap, swap and fence run on the worker (swap_job)
            { RpScope rp(RP_PRESENT); present_frame(shown); }
            gpu_prof_finish();
            ++g_pipe_swap_queued;
            lsw_glthread_call(swap_job, nullptr);
        } else {
            static GLsync prev_frame = nullptr;
            if (cap_queue() && prev_frame) {
                RpScope rp(RP_GPUWAIT);
                glClientWaitSync(prev_frame, GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(2000000000));
                glDeleteSync(prev_frame);
                prev_frame = nullptr;
            }
            span_collect();
            { RpScope rp(RP_PRESENT); present_frame(shown); }
            gpu_prof_finish();
            span_stamp(SPAN_PRESENT);
            bool swapped;
            { RpScope rp(RP_SWAP); swapped = eglSwapBuffers(g_display, g_surface); }   // blocks for vsync
            span_end();
            if (cap_queue()) prev_frame = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (!swapped) ++g_swap_fail;
        }
        frame_done(presented);
        if (chain_on()) { chain_set(presented, CH_DONE, gp_now()); chain_report(presented); }
        if (gldiag_on()) {   // DIAG: [GLPROF] render-thread stages, average per replay over the last 60
            static uint64_t last[RP_COUNT], replay_ns = 0, max_ns = 0, t_last = 0;
            static uint32_t n = 0;
            replay_ns += t_replay;
            max_ns = std::max(max_ns, t_replay);
            if (++n == 60) {
                const uint64_t now = gp_now();
                char line[512];
                int len = 0;
                uint64_t staged = 0;
                for (int k = 0; k < RP_COUNT; ++k) {
                    const uint64_t d = g_rp[k] - last[k];
                    last[k] = g_rp[k];
                    if (k < RP_PRESENT) staged += d;
                    len += snprintf(line + len, sizeof line - len, " %s=%.2f", kRpName[k], d / 1e6 / n);
                }
                printf("[GLPROF] per replay (%u): wall=%.2fms replay=%.2f (max %.1f, other=%.2f) |%s ab=%s\n", n,
                       t_last ? (now - t_last) / 1e6 / n : 0.0, replay_ns / 1e6 / n, max_ns / 1e6,
                       replay_ns > staged ? (replay_ns - staged) / 1e6 / n : 0.0, line, g_ab_state.empty() ? "-" : g_ab_state.c_str());
                static uint64_t sc_last[SC_N];
                double ch[SC_N];
                for (int k = 0; k < SC_N; ++k) { ch[k] = double(g_sc_changes[k] - sc_last[k]) / n; sc_last[k] = g_sc_changes[k]; }
                static uint64_t bl_last = 0, px_last = 0;
                printf("[GLPROF]   changes per replay: program %.0f, fbo %.0f, ubo %.0f, texture %.0f, swizzle %.0f, sampler %.0f, "
                       "state %.0f, cache resets %.0f | blits %.1f (%.2f Mpx)\n", ch[SC_PROG], ch[SC_FBO], ch[SC_UBO],
                       ch[SC_TEX], ch[SC_SWZ], ch[SC_SMP], ch[SC_STATE], ch[SC_RESET], double(g_blit_count - bl_last) / n,
                       double(g_blit_px - px_last) / n / 1e6);
                bl_last = g_blit_count; px_last = g_blit_px;
                {   // log111: [WORK] work done per replay, the same on any host (console or emulator), for comparing builds
                    // (tools/work_compare.py). Pixel-program bytes x draws stands in for shading work; pixels are not counted.
                    static unsigned long long w_last[4] = {};
                    static unsigned calls_last = 0;
                    unsigned long long w[4] = {};
                    if (lsw_nvc0_work_stats) lsw_nvc0_work_stats(&w[0], &w[1], &w[2], &w[3]);
                    const unsigned calls_now = lswtcs_gil_ctr;
                    const double d = double(n);
                    printf("[WORK] per replay (%u): nvc0 draws %.0f, vertices %.1f k, vertex program %.1f KB, pixel program %.1f KB "
                           "(bytes of bound code summed over draws) | guest calls %.0f k | ab=%s\n", n,
                           (w[0] - w_last[0]) / d, (w[1] - w_last[1]) / d / 1e3, (w[2] - w_last[2]) / d / 1024.0,
                           (w[3] - w_last[3]) / d / 1024.0, (calls_now - calls_last) / d / 1e3,
                           g_ab_state.empty() ? "-" : g_ab_state.c_str());
                    for (int k = 0; k < 4; ++k) w_last[k] = w[k];
                    calls_last = calls_now;
                }
                float load[4];
                lsw_core_load(load);
                printf("[CPULOAD] busy %%: core0 %.0f, core1 %.0f, core2 %.0f, core3 %.0f (-1 = no sampler)\n", load[0], load[1],
                       load[2], load[3]);
                glsync_report(n);
                fflush(stdout);
                t_last = now; replay_ns = 0; max_ns = 0; n = 0;
            }
        }
        if ((++swaps % 600) == 0) {
            lsw_bo_check_progress(swaps);
            printf("[GL] render thread: %llu swaps (%llu failed), guest swaps %llu\n", (unsigned long long)swaps,
                   (unsigned long long)g_swap_fail.load(), (unsigned long long)presented);
            fflush(stdout);
        }
    }
}
}  // namespace

// ---- presentation (gpu_d3d12.h) ---------------------------------------------------------------
void gpu_d3d12_init() {
    printf("[NX] GPU: OpenGL backend stage 2 (draw replay to one 1280x720 target, no EDRAM RTs)\n");
    std::thread(render_thread_main).detach();
}
void gpu_d3d12_present(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t) {
    static uint64_t frames = 0;
    if ((++frames % 300) == 0) printf("[NX] present #%llu\n", (unsigned long long)frames);
    // One frame in flight, as on the PC (gpu_d3d12.cpp): the guest waits, off the GIL scheduler, until the
    // previous swap is replayed and presented. Without it the game ran on through a multi-second first
    // replay of a new scene (shader builds) and its transitions (the wipe into the Cantina) played out
    // unseen; with it the game is held while the renderer catches up, like a console waiting on its GPU.
    // LSWTCS_RTSYNC=0: no wait (the renderer drops frames instead).
    static const bool sync = env_on("LSWTCS_RTSYNC", true);
    const uint64_t t0 = gp_now();
    if (chain_on()) chain_set(g_chain_posted.load(std::memory_order_relaxed) + 1, CH_PRESENT, t0);
    if (sync) {
        bool behind;
        { std::lock_guard<std::mutex> lk(g_mtx); behind = g_frames_done != g_frames_posted; }
        if (behind)
            lswtcs_gil_blocking([](void*) {
                std::unique_lock<std::mutex> lk(g_mtx);
                g_cv.wait(lk, [] { return g_frames_done == g_frames_posted; });
            }, nullptr);
    }
    uint64_t posted;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        posted = ++g_frames_posted;
    }
    if (chain_on()) { chain_set(posted, CH_POSTED, gp_now()); }
    g_chain_posted.store(posted, std::memory_order_relaxed);
    g_cv.notify_all();
    g_gpuprof[GP_RTWAIT] += gp_now() - t0;
    appletMainLoop();   // HOME / exit requests
}
bool gpu_d3d12_poll() { return appletMainLoop(); }
// log86 (kernel_stubs.cpp): one more replay without a guest swap, so a frame published while GPU interrupts wait for it is read.
// The game's next present waits for it like any other (LSWTCS_RTSYNC).
extern "C" void lsw_gpu_replay_request() {
    { std::lock_guard<std::mutex> lk(g_mtx); g_chain_posted.store(++g_frames_posted, std::memory_order_relaxed); }
    g_cv.notify_all();
}
extern "C" void lswtcs_set_pending_shad(const char*) {}
extern "C" int lswtcs_pathb_compile(const char*, uint32_t) { return 0; }   // Path-B HLSL compile (D3D12 only)
