// Copied from the TCS port (lswtcs-nx), source/switch/third_party/rpmalloc/rpmalloc_switch.c, on 27 November 2026.
/* rpmalloc as the process allocator on Horizon (switch/CMakeLists.txt LSW_RPMALLOC, default ON).
 *
 * newlib's malloc has one global lock. Mesa's shader compiler allocates millions of small blocks, so
 * shader builds on two or three threads at once spent most of their time waiting on it: 50-70% of
 * acquisitions contended, 9-12 s lost per stalled frame, a 12-program title build took 20.6 s on 3
 * threads vs 0.93 s on one (Eden, 2026-10-08, [GLSTALL] "malloc lock"). rpmalloc keeps per-thread
 * caches, so small allocations take no shared lock.
 *
 * Every newlib entry point (-Wl,--wrap=_malloc_r etc.; malloc / free / new / strdup / stdio all end
 * there) is redirected to rpmalloc. rpmalloc gets its memory in 64 KB-aligned spans from the real
 * newlib allocator: span-sized requests are rare, so the old lock stays cold. Spans come from the real
 * _malloc_r, aligned here: newlib's _memalign_r calls _malloc_r itself, which is wrapped, so taking spans
 * from it recursed into rpmalloc before the first thread heap existed (hang at boot, 2026-10-08). */
#include <unistd.h>
#include <reent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define sysconf(name) 4096L   /* page size: rpmalloc's only sysconf use (_SC_PAGESIZE) */
#define LSW_RPMALLOC_TID_TPIDRRO 1   /* thread id = tpidrro_el0 (tpidr_el0 is the same on every thread) */
#include "rpmalloc.c"
#undef sysconf

extern void* __real__malloc_r(struct _reent*, size_t);
extern void __real__free_r(struct _reent*, void*);

#define LSW_SPAN_ALIGN ((size_t)64 * 1024)   /* rpmalloc's span size */
static void* lsw_span_map(size_t size, size_t* offset) {
    char* p = (char*)__real__malloc_r(_REENT, size + LSW_SPAN_ALIGN);
    if (!p) { *offset = 0; return 0; }
    char* a = (char*)(((uintptr_t)p + LSW_SPAN_ALIGN - 1) & ~(uintptr_t)(LSW_SPAN_ALIGN - 1));
    *offset = (size_t)(a - p);   /* handed back to lsw_span_unmap */
    return a;
}
static void lsw_span_unmap(void* address, size_t size, size_t offset, size_t release) {
    (void)size;
    if (release) __real__free_r(_REENT, (char*)address - offset);   /* partial decommit: nothing to do */
}

static void lsw_rp_ensure(void) {
    if (rpmalloc_is_thread_initialized()) return;
    if (!_rpmalloc_initialized) {   /* first allocation of the process (crt0, single-threaded) */
        rpmalloc_config_t cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.memory_map = lsw_span_map;
        cfg.memory_unmap = lsw_span_unmap;
        cfg.page_size = 4096;
        rpmalloc_initialize_config(&cfg);
        return;
    }
    rpmalloc_thread_initialize();
}

#ifdef LSW_BO_CHECK_HOOKS
int lsw_bo_check_allocator_observed(void) { return 1; }
extern void lsw_bo_check_allocated(void*, uintptr_t);
extern void lsw_bo_check_before_free(void*, uintptr_t);
extern void lsw_bo_check_before_realloc(void*, uintptr_t);
#define BO_ALLOCATED(p) lsw_bo_check_allocated(p, (uintptr_t)__builtin_return_address(0))
#define BO_FREE(p) lsw_bo_check_before_free(p, (uintptr_t)__builtin_return_address(0))
#define BO_REALLOC(p) lsw_bo_check_before_realloc(p, (uintptr_t)__builtin_return_address(0))
#else
#define BO_ALLOCATED(p) ((void)0)
#define BO_FREE(p) ((void)0)
#define BO_REALLOC(p) ((void)0)
#endif
/* Big blocks straight from newlib (log75). rpmalloc keeps freed blocks of up to ~4 MB in per-thread and global caches, one list
 * per size class, and never hands them back: per thread up to 400 single spans and up to ~100 blocks in each larger class, the
 * global cache 8 times that. Run 75: entering a level deleted ~180 MB of textures (Mesa's buffer objects are memalign'd here) and
 * loaded 139 MB of new ones, and the heap grew 193 MB instead of shrinking, then std::bad_alloc; runs 73-74 ended the same way.
 * Blocks of lsw_big_alloc_min bytes or more (64 KB by default; 0 = off, platform_switch.cpp sets it from LSWTCS_BIGALLOC) now come
 * from newlib's allocator, which merges freed blocks. They are rare (buffer objects, staging copies, big arrays), so newlib's one
 * lock stays cold; the small blocks Mesa's compiler makes by the million stay in rpmalloc. Each big block carries a header just
 * before the pointer, so free / realloc / usable_size can tell the two apart whatever the setting was when it was allocated. */
size_t lsw_big_alloc_min = (size_t)64 * 1024;
#define LSW_BIG_MAGIC ((uint64_t)0x4C5357424947414CULL)   /* "LSWBIGAL" */
typedef struct { uint64_t raw; uint64_t size; uint64_t site; uint64_t pad; uint64_t check; uint64_t magic; } lsw_big_hdr;   /* 48 bytes, just before the block */
static volatile size_t lsw_big_live_bytes = 0, lsw_big_live_count = 0;
static lsw_big_hdr* lsw_big_header(void* p) {
    if (!p || ((uintptr_t)p & 15)) return 0;
    lsw_big_hdr* h = (lsw_big_hdr*)p - 1;
    return (h->magic == LSW_BIG_MAGIC && h->check == (h->raw ^ h->size ^ LSW_BIG_MAGIC)) ? h : 0;
}

/* Build 253: who holds the big blocks. Each big block remembers its call site: the first return addresses of the frame-record
 * chain (x29) above the allocator, read only inside this thread's stack mapping. Sites keep live bytes / blocks and totals;
 * lsw_big_sites_dump prints the top ones as offsets from _start (symbolise with addr2line). Run 251p's play session: 2,006 MB in
 * 865 big blocks already at replay 150, 2,331 MB at the end, of ~2,940 MB in use; which code holds them was not known. */
typedef struct { uint64_t addr, size; uint32_t type, attr, perm, ipc, dev, pad; } lsw_meminfo;
extern uint32_t svcQueryMemory(lsw_meminfo* info, uint32_t* page, uint64_t addr);
extern void _start(void);
#define LSW_SITE_DEPTH 7
#define LSW_SITES 4096
typedef struct { uint64_t ret[LSW_SITE_DEPTH]; uint64_t key, live_bytes, live_n, total_n, total_bytes, peak_bytes; } lsw_site;
static lsw_site lsw_sites[LSW_SITES];
static lsw_site lsw_sites_snap[LSW_SITES];
static volatile uint32_t lsw_sites_used = 0, lsw_sites_full = 0;
static volatile char lsw_sites_lock = 0;
static _Thread_local uintptr_t lsw_stk_lo = 0, lsw_stk_hi = 0;
static void lsw_site_lock(void) { while (__atomic_test_and_set(&lsw_sites_lock, __ATOMIC_ACQUIRE)) {} }
static void lsw_site_unlock(void) { __atomic_clear(&lsw_sites_lock, __ATOMIC_RELEASE); }
static uint64_t lsw_site_of(uintptr_t fp, uint64_t n) {   /* index + 1 into lsw_sites, 0 = none */
    if (!lsw_stk_hi) {
        lsw_meminfo mi; uint32_t pg = 0;
        if (svcQueryMemory(&mi, &pg, fp) == 0 && (mi.perm & 1)) { lsw_stk_lo = mi.addr; lsw_stk_hi = mi.addr + mi.size; }
        else lsw_stk_hi = 1;
    }
    uint64_t ret[LSW_SITE_DEPTH] = {0};
    const uintptr_t b = (uintptr_t)&_start;
    for (int d = 0; d < LSW_SITE_DEPTH; ++d) {
        if (!fp || (fp & 15) || fp < lsw_stk_lo || fp + 16 > lsw_stk_hi) break;
        const uintptr_t next = ((const uintptr_t*)fp)[0];
        const uintptr_t lr = ((const uintptr_t*)fp)[1];
        ret[d] = lr >= b ? lr - b : 0;
        if (next <= fp) break;
        fp = next;
    }
    uint64_t key = 1469598103934665603ULL;
    for (int d = 0; d < LSW_SITE_DEPTH; ++d) { key ^= ret[d]; key *= 1099511628211ULL; }
    lsw_site_lock();
    uint32_t i = (uint32_t)(key % LSW_SITES), tries = 0;
    while (lsw_sites[i].key && lsw_sites[i].key != key && ++tries < LSW_SITES) i = (i + 1) % LSW_SITES;
    uint64_t idx = 0;
    if (tries < LSW_SITES) {
        lsw_site* s = &lsw_sites[i];
        if (!s->key) { s->key = key; memcpy(s->ret, ret, sizeof ret); ++lsw_sites_used; }
        s->live_bytes += n; ++s->live_n; ++s->total_n; s->total_bytes += n;
        if (s->live_bytes > s->peak_bytes) s->peak_bytes = s->live_bytes;
        idx = i + 1;
    } else ++lsw_sites_full;
    lsw_site_unlock();
    return idx;
}
static void lsw_site_free(uint64_t idx, uint64_t n) {
    if (!idx || idx > LSW_SITES) return;
    lsw_site_lock();
    lsw_site* s = &lsw_sites[idx - 1];
    if (s->live_n) { --s->live_n; s->live_bytes -= n <= s->live_bytes ? n : s->live_bytes; }
    lsw_site_unlock();
}
/* Prints the top sites by live bytes (copied under the lock first: printing may allocate). */
void lsw_big_sites_dump(FILE* out, unsigned top, const char* tag) {
    lsw_site_lock();
    memcpy(lsw_sites_snap, lsw_sites, sizeof lsw_sites);
    const uint32_t used = lsw_sites_used, full = lsw_sites_full;
    lsw_site_unlock();
    uint64_t live = 0;
    for (uint32_t i = 0; i < LSW_SITES; ++i) live += lsw_sites_snap[i].live_bytes;
    fprintf(out, "[BIGSITES] %s: %u sites, %llu MB live in big blocks (%u allocations not placed)\n", tag, used,
            (unsigned long long)(live >> 20), full);
    for (unsigned k = 0; k < top; ++k) {
        uint32_t best = LSW_SITES;
        for (uint32_t i = 0; i < LSW_SITES; ++i)
            if (lsw_sites_snap[i].key && (best == LSW_SITES || lsw_sites_snap[i].live_bytes > lsw_sites_snap[best].live_bytes)) best = i;
        if (best == LSW_SITES || !lsw_sites_snap[best].live_bytes) break;
        lsw_site* s = &lsw_sites_snap[best];
        fprintf(out, "[BIGSITES]   #%u %llu MB live in %llu blocks (peak %llu MB; %llu made, %llu MB) at +%llX +%llX +%llX +%llX +%llX +%llX +%llX\n",
                k + 1, (unsigned long long)(s->live_bytes >> 20), (unsigned long long)s->live_n,
                (unsigned long long)(s->peak_bytes >> 20), (unsigned long long)s->total_n, (unsigned long long)(s->total_bytes >> 20),
                (unsigned long long)s->ret[0], (unsigned long long)s->ret[1], (unsigned long long)s->ret[2], (unsigned long long)s->ret[3],
                (unsigned long long)s->ret[4], (unsigned long long)s->ret[5], (unsigned long long)s->ret[6]);
        s->live_bytes = 0;   /* taken */
    }
}
static void* lsw_big_alloc(size_t align, size_t n) {
    if (align < 16) align = 16;
    const size_t extra = sizeof(lsw_big_hdr) + align;
    if (n > (size_t)-1 - extra) return 0;
    char* raw = (char*)__real__malloc_r(_REENT, n + extra);
    if (!raw) return 0;
    char* p = (char*)(((uintptr_t)raw + sizeof(lsw_big_hdr) + align - 1) & ~(uintptr_t)(align - 1));
    lsw_big_hdr* h = (lsw_big_hdr*)p - 1;
    h->raw = (uint64_t)(uintptr_t)raw; h->size = n; h->magic = LSW_BIG_MAGIC; h->check = h->raw ^ h->size ^ LSW_BIG_MAGIC;
    h->site = lsw_site_of((uintptr_t)__builtin_frame_address(0), n); h->pad = 0;
    __atomic_add_fetch(&lsw_big_live_bytes, n, __ATOMIC_RELAXED);
    __atomic_add_fetch(&lsw_big_live_count, 1, __ATOMIC_RELAXED);
    return p;
}
static void lsw_big_free(lsw_big_hdr* h) {
    void* raw = (void*)(uintptr_t)h->raw;
    lsw_site_free(h->site, h->size);
    __atomic_sub_fetch(&lsw_big_live_bytes, h->size, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&lsw_big_live_count, 1, __ATOMIC_RELAXED);
    h->magic = 0; h->check = 0;
    __real__free_r(_REENT, raw);
}
/* [HEAP] (platform_switch.cpp): big blocks alive now. */
void lsw_big_alloc_stats(size_t* bytes, size_t* count) { *bytes = lsw_big_live_bytes; *count = lsw_big_live_count; }
static int lsw_is_big(size_t n) { const size_t m = lsw_big_alloc_min; return m && n >= m; }

void* __wrap__malloc_r(struct _reent* r, size_t n) {
    (void)r;
    void* p;
    if (lsw_is_big(n)) p = lsw_big_alloc(16, n);
    else { lsw_rp_ensure(); p = rpmalloc(n); }
    BO_ALLOCATED(p);
    return p;
}
void __wrap__free_r(struct _reent* r, void* p) {
    (void)r;
    if (!p) return;
    BO_FREE(p);
    lsw_big_hdr* h = lsw_big_header(p);
    if (h) { lsw_big_free(h); return; }
    lsw_rp_ensure();
    rpfree(p);
}
void* __wrap__realloc_r(struct _reent* r, void* p, size_t n) {
    (void)r;
    BO_REALLOC(p);
    lsw_big_hdr* h = lsw_big_header(p);
    if (!h && !lsw_is_big(n)) {   /* small to small: rpmalloc's own realloc */
        lsw_rp_ensure();
        void* q = rprealloc(p, n);
        BO_ALLOCATED(q);
        return q;
    }
    if (n == 0) { __wrap__free_r(r, p); return 0; }
    void* q;
    if (lsw_is_big(n)) q = lsw_big_alloc(16, n);
    else { lsw_rp_ensure(); q = rpmalloc(n); }
    if (!q) return 0;   /* the old block stays valid */
    if (p) {
        const size_t old = h ? (size_t)h->size : rpmalloc_usable_size(p);
        memcpy(q, p, old < n ? old : n);
        if (h) lsw_big_free(h); else rpfree(p);
    }
    BO_ALLOCATED(q);
    return q;
}
void* __wrap__calloc_r(struct _reent* r, size_t a, size_t b) {
    (void)r;
    if (b && a > (size_t)-1 / b) return 0;
    const size_t n = a * b;
    void* p;
    if (lsw_is_big(n)) { p = lsw_big_alloc(16, n); if (p) memset(p, 0, n); }
    else { lsw_rp_ensure(); p = rpcalloc(a, b); }
    BO_ALLOCATED(p);
    return p;
}
void* __wrap__memalign_r(struct _reent* r, size_t align, size_t n) {
    (void)r;
    void* p;
    if (lsw_is_big(n) && align <= (size_t)64 * 1024 && (align & (align - 1)) == 0) p = lsw_big_alloc(align, n);
    else { lsw_rp_ensure(); p = rpaligned_alloc(align, n); }
    BO_ALLOCATED(p);
    return p;
}
size_t __wrap__malloc_usable_size_r(struct _reent* r, void* p) {
    (void)r;
    lsw_big_hdr* h = lsw_big_header(p);
    return h ? (size_t)h->size : rpmalloc_usable_size(p);
}
