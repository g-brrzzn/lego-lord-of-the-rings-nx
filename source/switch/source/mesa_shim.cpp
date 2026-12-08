// Copied from the TCS port (lswtcs-nx), source/switch/source/mesa_shim.cpp, on 27 November 2026.
// POSIX calls Mesa's shader disk cache (src/util/disk_cache.c, rebuilt by tools/build_mesa.sh) needs
// that newlib/libnx do not implement.
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {
std::mutex g_pwrite_mtx;   // lseek + write must not interleave between the cache's threads
}

extern "C" {

// Positional write (the cache index write-back): seek, write, restore the file position.
ssize_t pwrite(int fd, const void* buf, size_t n, off_t off) {
    std::lock_guard<std::mutex> lk(g_pwrite_mtx);
    const off_t old = lseek(fd, 0, SEEK_CUR);
    if (lseek(fd, off, SEEK_SET) == off_t(-1)) return -1;
    const ssize_t w = write(fd, buf, n);
    lseek(fd, old, SEEK_SET);
    return w;
}

// Only used to evict least-recently-used entries once the cache exceeds its size limit (1 GB by
// default): failing here makes eviction skip files, nothing else.
int dirfd(DIR*) { errno = ENOSYS; return -1; }
int fstatat(int, const char*, struct stat*, int) { errno = ENOSYS; return -1; }

// Setuid check in disk_cache_create: a single-user console.
uid_t getuid(void) { return 0; }
uid_t geteuid(void) { return 0; }

// LOTR build 262: nvc0 answers PIPE_CAP_GLSL_OPTIMIZE_CONSERVATIVELY with 0, so Mesa's GLSL front end runs
// do_common_optimization until it stops making changes, three times per stage (compile, link, glsl_to_tgsi). Our
// translated shaders are large (median 36 KB of GLSL a program) and nv50_ir optimises again behind it. With the cap
// on, each of those runs once (what NIR drivers use). The screen's get_param is wrapped after nvc0_screen_create
// (-Wl,--wrap=nvc0_screen_create); the state tracker reads the cap when the context is made.
// Mesa 20.1.0-rc3 (p_screen.h, p_defines.h): get_param is pipe_screen's 6th pointer; the caps are counted from
// enum pipe_cap. The offset is checked against PIPE_CAP_GLSL_FEATURE_LEVEL (430 on nvc0) before anything changes.
// LSWTCS_GLSLONCE=0 keeps Mesa's loop.
struct nouveau_device;
void* __real_nvc0_screen_create(nouveau_device* dev);
}  // extern "C"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int kCapGlslFeatureLevel = 43;
constexpr int kCapGlslOptimizeConservatively = 141;
constexpr size_t kGetParamSlot = 5;   // transfer_helper, destroy, get_name, get_vendor, get_device_vendor, get_param
using GetParam = int (*)(void*, int);
GetParam g_nvc0_get_param = nullptr;

int glsl_once_get_param(void* screen, int cap) {
    if (cap == kCapGlslOptimizeConservatively) return 1;
    return g_nvc0_get_param(screen, cap);
}

bool glsl_once_on() {
    const char* v = getenv("LSWTCS_GLSLONCE");
    return !v || strcmp(v, "0") != 0;
}
}  // namespace

extern "C" void* __wrap_nvc0_screen_create(nouveau_device* dev) {
    void* screen = __real_nvc0_screen_create(dev);
    if (!screen) return screen;
    GetParam* slot = reinterpret_cast<GetParam*>(screen) + kGetParamSlot;
    if (!glsl_once_on()) {
        printf("[GLSLONCE] off (LSWTCS_GLSLONCE=0): Mesa optimises each stage until nothing changes\n");
        return screen;
    }
    if (!*slot || (*slot)(screen, kCapGlslFeatureLevel) != 430) {
        printf("[GLSLONCE] not applied: the screen's get_param is not where Mesa 20.1 has it\n");
        return screen;
    }
    g_nvc0_get_param = *slot;
    *slot = glsl_once_get_param;
    printf("[GLSLONCE] on: Mesa's GLSL optimisation runs once per step (PIPE_CAP_GLSL_OPTIMIZE_CONSERVATIVELY)\n");
    return screen;
}
