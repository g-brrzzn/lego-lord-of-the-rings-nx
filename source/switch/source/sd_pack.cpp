// Build 270: shader caches packed into one append-only file each (LSWTCS_SDPACK).
//
// Why: console 268p and 269p. While a GPU submit hangs (up to 22 s in handheld), the GPU service stops answering. Per minute, the
// stuck seconds followed our SD card writes. In 269p's play, LSWTCS_SDSTRESS's small files (10 a second, each a .tmp written then
// renamed, as the shader caches do) came with ~5 s stuck a minute, appends to one file at 1 MB/s with ~2.8 s, and no test writes
// with ~1.5 s (one round each: not shown). One 32 KB file took up to 4 s to write. Every new program cost two such files: Mesa's
// GLSL cache entry (written on the compiling thread, ~7 KB) and our glprogs2 source file (~49 KB, background thread), each a
// create, a write, a rename and directory updates.
//
// What: each cache gets one file that only grows (mesacache/lsw_glsl.pack, glprogs2/progs.pack). New entries are compressed
// (zlib level 1) into RAM; the bg_files thread appends them in one write when 256 KB are waiting, every 15 s, and when the game
// loses focus (HOME). Entries not yet written are served from RAM. The old folders stay readable: nothing is compiled again, and
// LSWTCS_SDPACK=0 goes back to files. A crash loses at most the unwritten entries (compiled again next time). A record torn by a
// crash at the end of a pack is cut at the next boot.
//
// Record: magic "LSWK", key length, stored size, raw size, CRC-32 of the stored bytes (5 x u32), then the key, then the bytes
// (zlib when stored < raw, else raw). The CRC is checked on every read; a bad record reads as a miss.
//
// LSWTCS_SDPACK: 0 off (files as before), 1 on. LSWTCS_SDPACK_AB=seconds: in-session A/B, new entries going to the packs in phase A
// and to files in phase B (both read either way); each phase's end prints [SDPACK] with what was written each way and the GPU
// submits of 100 ms+ (bo_check.cpp's counters).
#include <switch.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

bool lsw_bg_submit_other(size_t bytes, std::function<void()> run);   // log_async.cpp
extern "C" void lsw_gpu_kick_long_stats(uint64_t* n, uint64_t* ns) __attribute__((weak));   // bo_check.cpp

namespace {
inline uint64_t now_ns() { return armTicksToNs(armGetSystemTick()); }

int env_int(const char* name, int def) { const char* e = getenv(name); return e && *e ? atoi(e) : def; }
// Build 270: off by default until a console session measures it (LSWTCS_SDPACK=1 turns it on). Read on first use: env.txt is
// applied after static initialisation.
int sdpack_mode() { static const int v = env_int("LSWTCS_SDPACK", 0); return v; }
uint64_t sdpack_ab_ns() { static const uint64_t v = uint64_t(env_int("LSWTCS_SDPACK_AB", 0)) * 1000000000ull; return v; }
std::atomic<bool> g_phase_files{false};   // A/B phase B: new entries go to files

constexpr uint32_t kMagic = 0x4B57534Cu;   // "LSWK"
constexpr size_t kHdr = 20;
constexpr size_t kFlushBytes = size_t(256) << 10;
constexpr size_t kChunk = size_t(64) << 10;

// Per-phase counters (reset by the tick at each phase end).
struct Counts {
    std::atomic<uint64_t> pack_n{0}, pack_raw{0}, pack_stored{0};
    std::atomic<uint64_t> flush_n{0}, flush_bytes{0}, flush_ns{0}, flush_longest{0};
    std::atomic<uint64_t> file_n{0}, file_ns{0}, file_longest{0};
    std::atomic<uint64_t> read_n{0}, read_ns{0};
};
Counts g_c;
void note_max(std::atomic<uint64_t>& m, uint64_t v) {
    uint64_t l = m.load();
    while (v > l && !m.compare_exchange_weak(l, v)) {}
}

class Pack {
public:
    explicit Pack(const char* tag) : tag_(tag) {}

    // Opens (creates) the file and reads the record headers. Called once, from the first user.
    void open(const std::string& path, uint64_t max_bytes) {
        std::lock_guard<std::mutex> lk(mx_);
        if (opened_) return;
        opened_ = true;
        max_ = max_bytes;
        const uint64_t t0 = now_ns();
        fd_ = ::open(path.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd_ < 0) { printf("[SDPACK] %s: cannot open %s (errno %d): files as before\n", tag_, path.c_str(), errno); fflush(stdout); return; }
        struct stat st;
        const uint64_t size = fstat(fd_, &st) == 0 ? uint64_t(st.st_size) : 0;
        uint64_t off = 0;
        uint32_t bad = 0;
        while (off + kHdr <= size) {
            uint32_t h[5];
            if (lseek(fd_, off_t(off), SEEK_SET) < 0 || read(fd_, h, sizeof h) != ssize_t(sizeof h)) break;
            if (h[0] != kMagic || (h[1] != 8 && h[1] != 20) || h[2] > (16u << 20) || h[3] > (64u << 20) || h[2] > h[3]) { ++bad; break; }
            const uint64_t end = off + kHdr + h[1] + h[2];
            if (end > size) { ++bad; break; }   // torn at the end
            std::string key(h[1], '\0');
            if (read(fd_, &key[0], h[1]) != ssize_t(h[1])) break;
            if (!idx_.count(key)) { idx_[key] = Ent{off + kHdr + h[1], h[2], h[3], h[4], nullptr}; order_.push_back(key); }
            off = end;
        }
        if (off < size) {
            printf("[SDPACK] %s: cut at %llu of %llu bytes (%s)\n", tag_, (unsigned long long)off, (unsigned long long)size, bad ? "bad record" : "read error");
            (void)!ftruncate(fd_, off_t(off));
        }
        end_ = off;
        ok_ = true;
        printf("[SDPACK] %s: %zu entries, %.1f MB, headers read in %llu ms\n", tag_, idx_.size(), end_ / 1048576.0,
               (unsigned long long)((now_ns() - t0) / 1000000));
        fflush(stdout);
    }

    bool ok() const { return ok_; }

    bool has(const std::string& key) {
        std::lock_guard<std::mutex> lk(mx_);
        return idx_.count(key) != 0;
    }

    std::vector<std::string> keys() {
        std::lock_guard<std::mutex> lk(mx_);
        return order_;
    }

    // Compresses and queues an entry. False: the pack is not usable or full (the caller writes a file as before).
    bool put(const std::string& key, const void* data, size_t size) {
        if (!ok_ || size > (64u << 20)) return false;
        uLongf cap = compressBound(uLong(size));
        auto stored = std::make_shared<std::vector<uint8_t>>(cap);
        if (compress2(stored->data(), &cap, static_cast<const Bytef*>(data), uLong(size), 1) != Z_OK || cap >= size) {
            stored->assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        } else {
            stored->resize(cap);
        }
        const uint32_t crc = uint32_t(crc32(0, stored->data(), uInt(stored->size())));
        std::lock_guard<std::mutex> lk(mx_);
        if (idx_.count(key)) return true;
        if (end_ + pend_.size() + kHdr + key.size() + stored->size() > max_) return false;
        const uint32_t h[5] = {kMagic, uint32_t(key.size()), uint32_t(stored->size()), uint32_t(size), crc};
        const size_t rel = pend_.size();
        pend_.insert(pend_.end(), reinterpret_cast<const uint8_t*>(h), reinterpret_cast<const uint8_t*>(h) + kHdr);
        pend_.insert(pend_.end(), key.begin(), key.end());
        pend_.insert(pend_.end(), stored->begin(), stored->end());
        pend_keys_.emplace_back(key, rel + kHdr + key.size());
        idx_[key] = Ent{0, uint32_t(stored->size()), uint32_t(size), crc, stored};
        order_.push_back(key);
        ++g_c.pack_n; g_c.pack_raw += size; g_c.pack_stored += stored->size();
        return true;
    }

    // The raw bytes of an entry. False: not in the pack, or unreadable.
    bool get(const std::string& key, std::vector<uint8_t>& raw) {
        Ent e;
        {
            std::lock_guard<std::mutex> lk(mx_);
            auto it = idx_.find(key);
            if (it == idx_.end()) return false;
            e = it->second;
        }
        const uint64_t t0 = now_ns();
        std::vector<uint8_t> local;
        const std::vector<uint8_t>* stored = e.mem.get();
        if (!stored) {
            local.resize(e.stored);
            std::lock_guard<std::mutex> io(io_);
            if (lseek(fd_, off_t(e.off), SEEK_SET) < 0 || read(fd_, local.data(), e.stored) != ssize_t(e.stored)) return false;
            stored = &local;
        }
        if (uint32_t(crc32(0, stored->data(), uInt(stored->size()))) != e.crc) {
            printf("[SDPACK] %s: bad CRC at %llu, read as a miss\n", tag_, (unsigned long long)e.off);
            return false;
        }
        if (e.stored == e.raw) {
            raw = *stored;
        } else {
            raw.resize(e.raw);
            uLongf n = e.raw;
            if (uncompress(raw.data(), &n, stored->data(), uLong(stored->size())) != Z_OK || n != e.raw) return false;
        }
        ++g_c.read_n; g_c.read_ns += now_ns() - t0;
        return true;
    }

    size_t pending() {
        std::lock_guard<std::mutex> lk(mx_);
        return pend_.size();
    }

    // Appends what is waiting (bg_files thread). Reads wait at most one 64 KB chunk.
    void flush() {
        std::vector<uint8_t> buf;
        std::vector<std::pair<std::string, size_t>> keys;
        uint64_t base;
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (pend_.empty() || !ok_) return;
            buf.swap(pend_);
            keys.swap(pend_keys_);
            base = end_;
            end_ += buf.size();   // reserve: later puts land after this batch
        }
        const uint64_t t0 = now_ns();
        bool good = true;
        for (size_t at = 0; at < buf.size() && good;) {
            const size_t n = std::min(kChunk, buf.size() - at);
            std::lock_guard<std::mutex> io(io_);
            good = lseek(fd_, off_t(base + at), SEEK_SET) >= 0 && write(fd_, buf.data() + at, n) == ssize_t(n);
            at += n;
        }
        const uint64_t took = now_ns() - t0;
        ++g_c.flush_n; g_c.flush_bytes += buf.size(); g_c.flush_ns += took; note_max(g_c.flush_longest, took);
        std::lock_guard<std::mutex> lk(mx_);
        if (!good) {
            // Card full or gone: stop packing this session; what was queued stays in RAM only (compiled again next boot).
            printf("[SDPACK] %s: write failed at %llu (errno %d): no more packing this session\n", tag_, (unsigned long long)base, errno);
            fflush(stdout);
            ok_ = false;
            return;
        }
        for (auto& k : keys) {
            auto it = idx_.find(k.first);
            if (it != idx_.end()) { it->second.off = base + k.second; it->second.mem.reset(); }
        }
    }

private:
    struct Ent { uint64_t off; uint32_t stored, raw, crc; std::shared_ptr<std::vector<uint8_t>> mem; };
    const char* tag_;
    std::mutex mx_;   // index, pending bytes, end
    std::mutex io_;   // the file position
    int fd_ = -1;
    bool opened_ = false;
    std::atomic<bool> ok_{false};
    uint64_t end_ = 0, max_ = 0;
    std::unordered_map<std::string, Ent> idx_;
    std::vector<std::string> order_;
    std::vector<uint8_t> pend_;
    std::vector<std::pair<std::string, size_t>> pend_keys_;
};

Pack g_glsl("lsw_glsl.pack"), g_progs("progs.pack");
std::once_flag g_glsl_once, g_progs_once;
std::string g_progs_path;

Pack& glsl_pack() {
    std::call_once(g_glsl_once, [] {
        const char* dir = getenv("MESA_GLSL_CACHE_DIR");
        if (sdpack_mode() && dir) g_glsl.open(std::string(dir) + "/lsw_glsl.pack", uint64_t(256) << 20);
    });
    return g_glsl;
}
Pack& progs_pack() {
    std::call_once(g_progs_once, [] { if (sdpack_mode() && !g_progs_path.empty()) g_progs.open(g_progs_path, uint64_t(256) << 20); });
    return g_progs;
}
bool writes_to_pack() { return sdpack_mode() && !g_phase_files.load(std::memory_order_relaxed); }

std::string prog_key(uint64_t k) { return std::string(reinterpret_cast<const char*>(&k), 8); }

std::atomic<bool> g_flush_queued{false};
void queue_flush() {
    if (g_flush_queued.exchange(true)) return;
    if (!lsw_bg_submit_other(1, [] { g_glsl.flush(); g_progs.flush(); g_flush_queued.store(false); })) g_flush_queued.store(false);
}
}  // namespace

// ── glprogs2 (gl_backend.cpp) ───────────────────────────────────────────────────────────────────────────────────────────────────
void lsw_pack_set_progs_path(const std::string& path) { g_progs_path = path; }
bool lsw_pack_on() { return sdpack_mode() != 0; }
bool lsw_pack_prog_has(uint64_t key) { return sdpack_mode() && progs_pack().has(prog_key(key)); }
bool lsw_pack_prog_get(uint64_t key, std::vector<uint8_t>& raw) { return sdpack_mode() && progs_pack().get(prog_key(key), raw); }
// False: this phase (or a failure) wants the file written as before.
bool lsw_pack_prog_put(uint64_t key, const void* data, size_t size) {
    if (!writes_to_pack()) return false;
    Pack& p = progs_pack();
    if (!p.put(prog_key(key), data, size)) return false;
    if (p.pending() >= kFlushBytes) queue_flush();
    return true;
}
std::vector<uint64_t> lsw_pack_prog_keys() {
    std::vector<uint64_t> out;
    if (!sdpack_mode()) return out;
    for (const std::string& k : progs_pack().keys()) { uint64_t v; memcpy(&v, k.data(), 8); out.push_back(v); }
    return out;
}
// The old way's cost, for the A/B lines.
void lsw_pack_note_file_write(uint64_t ns) { ++g_c.file_n; g_c.file_ns += ns; note_max(g_c.file_longest, ns); }

// ── Mesa's GLSL disk cache (link wrap: -Wl,--wrap=disk_cache_put,--wrap=disk_cache_get; only shader_cache.cpp calls them) ───
#ifdef LSW_MESA_DISK_CACHE_WRAP
struct disk_cache;
extern "C" void __real_disk_cache_put(disk_cache* cache, const uint8_t* key, const void* data, size_t size, void* metadata);
extern "C" void* __real_disk_cache_get(disk_cache* cache, const uint8_t* key, size_t* size);
extern "C" void __wrap_disk_cache_put(disk_cache* cache, const uint8_t* key, const void* data, size_t size, void* metadata) {
    if (writes_to_pack()) {
        Pack& p = glsl_pack();
        if (p.put(std::string(reinterpret_cast<const char*>(key), 20), data, size)) {
            if (p.pending() >= kFlushBytes) queue_flush();
            return;
        }
    }
    const uint64_t t0 = now_ns();
    __real_disk_cache_put(cache, key, data, size, metadata);
    lsw_pack_note_file_write(now_ns() - t0);
}
extern "C" void* __wrap_disk_cache_get(disk_cache* cache, const uint8_t* key, size_t* size) {
    if (sdpack_mode()) {
        std::vector<uint8_t> raw;
        if (glsl_pack().get(std::string(reinterpret_cast<const char*>(key), 20), raw)) {
            void* out = malloc(raw.size() ? raw.size() : 1);
            if (out) {
                memcpy(out, raw.data(), raw.size());
                if (size) *size = raw.size();
                return out;
            }
        }
    }
    return __real_disk_cache_get(cache, key, size);
}
#endif

// ── Render thread, once a frame (gl_backend.cpp, beside lsw_sdstress_tick) ──────────────────────────────────────────────────────
extern "C" void lsw_pack_tick() {
    if (!sdpack_mode()) return;
    static uint64_t last_flush = 0, t_start = 0, phase_t0 = 0, n0 = 0, ns0 = 0;
    static bool phase_files = false;
    const uint64_t now = now_ns();
    if (!t_start) {
        t_start = phase_t0 = last_flush = now;
        if (lsw_gpu_kick_long_stats) lsw_gpu_kick_long_stats(&n0, &ns0);
        printf("[SDPACK] on: new shader-cache entries packed%s\n", sdpack_ab_ns() ? " in phase A, written as files in phase B (A/B)" : "");
        fflush(stdout);
    }
    // Every 15 s, or now when the game is left (HOME: the console may close it from there).
    const bool away = appletGetFocusState() != AppletFocusState_InFocus;
    if ((away || now - last_flush > 15000000000ull) && (g_glsl.pending() || g_progs.pending())) {
        queue_flush();
        last_flush = now;
    }
    // A/B: a line per phase. Without it: a line per minute that had any cache traffic.
    const uint64_t period = sdpack_ab_ns() ? sdpack_ab_ns() : 60000000000ull;
    if (now - phase_t0 < period) return;
    uint64_t n = 0, ns = 0;
    if (lsw_gpu_kick_long_stats) lsw_gpu_kick_long_stats(&n, &ns);
    if (!sdpack_ab_ns() && !g_c.pack_n && !g_c.flush_n && !g_c.file_n && !g_c.read_n) { phase_t0 = now; n0 = n; ns0 = ns; return; }
    printf("[SDPACK] %s ended: %.0f to %.0f s | packed %llu (%.1f MB raw, %.1f MB stored), %llu appends %.1f MB in %.2f s (longest %.0f ms) "
           "| files %llu in %.2f s (longest %.0f ms) | pack reads %llu (%.0f ms) | submits of 100 ms+ %llu (%.0f ms)\n",
           !sdpack_ab_ns() ? "minute" : phase_files ? "phase B files" : "phase A pack", (phase_t0 - t_start) / 1e9, (now - t_start) / 1e9,
           (unsigned long long)g_c.pack_n.load(), g_c.pack_raw.load() / 1048576.0, g_c.pack_stored.load() / 1048576.0,
           (unsigned long long)g_c.flush_n.load(), g_c.flush_bytes.load() / 1048576.0, g_c.flush_ns.load() / 1e9, g_c.flush_longest.load() / 1e6,
           (unsigned long long)g_c.file_n.load(), g_c.file_ns.load() / 1e9, g_c.file_longest.load() / 1e6,
           (unsigned long long)g_c.read_n.load(), g_c.read_ns.load() / 1e6, (unsigned long long)(n - n0), (ns - ns0) / 1e6);
    fflush(stdout);
    g_c.pack_n = 0; g_c.pack_raw = 0; g_c.pack_stored = 0; g_c.flush_n = 0; g_c.flush_bytes = 0; g_c.flush_ns = 0; g_c.flush_longest = 0;
    g_c.file_n = 0; g_c.file_ns = 0; g_c.file_longest = 0; g_c.read_n = 0; g_c.read_ns = 0;
    if (sdpack_ab_ns()) {
        phase_files = !phase_files;
        g_phase_files.store(phase_files, std::memory_order_relaxed);
    }
    phase_t0 = now; n0 = n; ns0 = ns;
}
