// Copied from the TCS port (lswtcs-nx), source/switch/source/hw_monitor.cpp, on 27 November 2026.
// [CLOCK] lines (LSWTCS_CLOCKLOG, seconds between samples, default 5, 0 = off): the clocks the console really runs at,
// GPU load, temperature and power. Read-only: nothing here sets a clock. Every number so far was taken under an unknown
// clock, and whether a heavy frame is limited by the GPU depends on it. Services that do not answer are logged once and
// their fields stay empty.
#include <switch.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace {
struct ClockSource {
    const char* name;
    PcvModule pcv;
    PcvModuleId id;
    ClkrstSession session;
    bool open;
};
ClockSource g_clocks[3] = {{"cpu", PcvModule_CpuBus, PcvModuleId_CpuBus, {}, false},
                           {"gpu", PcvModule_GPU, PcvModuleId_GPU, {}, false},
                           {"emc", PcvModule_EMC, PcvModuleId_EMC, {}, false}};
int g_period_s = 5;
bool g_use_clkrst, g_have_clocks, g_have_ts, g_have_psm, g_have_apm;
u32 g_gpu_fd;
bool g_have_gpu_load;
TsSession g_ts_soc, g_ts_pcb;
bool g_ts_sessions;
// log93: the official handheld configuration 0x92220008 (GPU 460.8 MHz) by default (run 94: +9.7 % in heavy frames, +27 % in
// medium ones). LSWTCS_GPUBOOST=0 keeps the default 307.2 MHz. Reverted for good if the memory clock is seen to move (renut-nx's
// check, technique only): in handheld, at 460.8 MHz the memory must stay at 1331.2 MHz.
bool g_boost_default;
bool g_boost_reverted;

void init_services() {
    g_use_clkrst = hosversionAtLeast(8, 0, 0);
    const Result clocks = g_use_clkrst ? clkrstInitialize() : pcvInitialize();
    g_have_clocks = R_SUCCEEDED(clocks);
    if (g_have_clocks && g_use_clkrst)
        for (ClockSource& c : g_clocks) c.open = R_SUCCEEDED(clkrstOpenSession(&c.session, c.id, 3));
    const Result ts = tsInitialize();
    g_have_ts = R_SUCCEEDED(ts);
    // Session API from 10.0.0; the older call stops at 13.2.1. TMP451: external = SoC, internal = PCB (ts.h).
    if (g_have_ts && hosversionAtLeast(10, 0, 0))
        g_ts_sessions = R_SUCCEEDED(tsOpenSession(&g_ts_soc, TsDeviceCode_LocationExternal)) &&
                        R_SUCCEEDED(tsOpenSession(&g_ts_pcb, TsDeviceCode_LocationInternal));
    const Result psm = psmInitialize();
    g_have_psm = R_SUCCEEDED(psm);
    const Result apm = apmInitialize();
    g_have_apm = R_SUCCEEDED(apm);
    Result gpu = nvInitialize();
    if (R_SUCCEEDED(gpu)) gpu = nvOpen(&g_gpu_fd, "/dev/nvhost-ctrl-gpu");
    g_have_gpu_load = R_SUCCEEDED(gpu);
    printf("[CLOCK] services: clocks 0x%X (%s), temperature 0x%X, power 0x%X, apm 0x%X, gpu load 0x%X, firmware %u.%u.%u\n", clocks,
           g_use_clkrst ? "clkrst" : "pcv", ts, psm, apm, gpu, HOSVER_MAJOR(hosversionGet()), HOSVER_MINOR(hosversionGet()),
           HOSVER_MICRO(hosversionGet()));
    fflush(stdout);
}

double clock_mhz(ClockSource& c);
}  // namespace
extern "C" void lsw_gpu_boost_set(bool on);
namespace {

double clock_mhz(ClockSource& c) {
    u32 hz = 0;
    if (!g_have_clocks) return -1;
    const Result rc = g_use_clkrst ? (c.open ? clkrstGetClockRate(&c.session, &hz) : 1) : pcvGetClockRate(c.pcv, &hz);
    return R_SUCCEEDED(rc) ? hz / 1e6 : -1;
}

void boost_check(double gpu, double emc, bool handheld);
void cpu_clock_check(double cpu, float soc);   // build 234 (below)
void gpu_clock_check(double gpu);              // build 247 (below)

void sample() {
    const double cpu = clock_mhz(g_clocks[0]), gpu = clock_mhz(g_clocks[1]), emc = clock_mhz(g_clocks[2]);
    u32 load = 0;   // NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD: per mille, as read by sys-clk's and Status Monitor's overlays
    const bool have_load = g_have_gpu_load && R_SUCCEEDED(nvIoctl(g_gpu_fd, 0x80044715, &load));
    float soc = -1, pcb = -1;
    if (g_ts_sessions) {
        if (R_FAILED(tsSessionGetTemperature(&g_ts_soc, &soc))) soc = -1;
        if (R_FAILED(tsSessionGetTemperature(&g_ts_pcb, &pcb))) pcb = -1;
    } else if (g_have_ts) {
        s32 v = 0;
        if (R_SUCCEEDED(tsGetTemperatureMilliC(TsLocation_External, &v))) soc = v / 1000.0f;
        if (R_SUCCEEDED(tsGetTemperatureMilliC(TsLocation_Internal, &v))) pcb = v / 1000.0f;
    }
    u32 battery = 0;
    PsmChargerType charger = PsmChargerType_Unconnected;
    if (g_have_psm) { psmGetBatteryChargePercentage(&battery); psmGetChargerType(&charger); }
    boost_check(gpu, emc, appletGetOperationMode() == AppletOperationMode_Handheld);
    cpu_clock_check(cpu, soc);
    gpu_clock_check(gpu);
    ApmPerformanceMode mode = ApmPerformanceMode_Invalid;
    u32 config = 0;
    if (g_have_apm) {
        apmGetPerformanceMode(&mode);
        apmGetPerformanceConfiguration(mode, &config);
    }
    printf("[CLOCK] t=%llums cpu=%.1f gpu=%.1f emc=%.1f MHz gpu_load=%.1f%% soc=%.1fC pcb=%.1fC battery=%u%% charger=%d "
           "op=%s apm_mode=%d apm_config=0x%08X\n", (unsigned long long)(armTicksToNs(armGetSystemTick()) / 1000000ull), cpu, gpu, emc,
           have_load ? load / 10.0 : -1.0, soc, pcb, battery, int(charger),
           appletGetOperationMode() == AppletOperationMode_Handheld ? "handheld" : "docked", int(mode), config);
    fflush(stdout);
}

// Build 217: once state 7 has asked for 0x92220007, memory at 1600 MHz is expected too (the clocks follow a change a little later,
// so a sample may see either while the configuration changes).
bool g_mem1600, g_mem1600_used;
void boost_check(double gpu, double emc, bool handheld) {
    if (!g_boost_default || g_boost_reverted || !handheld || gpu < 460.0) return;
    if (emc > 1330.0 && emc < 1333.0) return;
    if (g_mem1600_used && emc > 1599.0 && emc < 1601.0) return;
    g_boost_reverted = true;
    g_boost_default = false;
    lsw_gpu_boost_set(false);
    printf("[GPUCLK] memory at %.1f MHz with the GPU at %.1f: configuration reverted to the original for this launch\n", emc, gpu);
}

void monitor_main(void*) {
    init_services();
    {
        const char* e = getenv("LSWTCS_GPUBOOST");
        g_boost_default = !(e && e[0] == '0');
    }
    printf("[GPUCLK] default: %s (LSWTCS_GPUBOOST)\n", g_boost_default ? "official handheld configuration 0x92220008, GPU 460.8 MHz" : "system default");
    if (g_boost_default) {
        lsw_gpu_boost_set(false);   // applies the default (see lsw_gpu_boost_set)
        svcSleepThread(1500000000ll);   // the call returns before the clocks change
        boost_check(clock_mhz(g_clocks[1]), clock_mhz(g_clocks[2]), appletGetOperationMode() == AppletOperationMode_Handheld);
    }
    for (;;) {
        sample();
        svcSleepThread(int64_t(g_period_s) * 1000000000ll);
    }
}
}  // namespace

// log92, A/B state v: the official handheld performance configuration 0x92220008 (GPU 460.8 MHz, memory 1331.2 MHz), the one
// nfsmw-nx asks for (technique only; not an overclock). Homebrew starts at the default (run 91: 0x00020003, GPU 307.2 MHz). Set
// for the handheld mode only (ApmPerformanceMode_Normal); docked keeps its own configuration. The original goes back when the
// state ends. apmSetPerformanceConfiguration returns before the clocks change, so [CLOCK] shows the new clock a little later.
// Until the monitor thread has opened apm the call does nothing and is retried at the next state change.
// Build 217, A/B state 7 (lsw_gpu_mem_set, before lsw_gpu_boost_set): 0x92220007 instead of 0x92220008, the official handheld
// configuration with the same GPU clock (460.8 MHz) and the memory at 1600 MHz instead of 1331.2 (the docked memory clock). Console
// gameplay 13: handheld is GPU-bound (45 ms a level frame); TCS estimated about half of its handheld GPU time scales with the memory
// clock (its progress log, before log39). Costs battery. Handheld only, as the configuration above; nothing changes when docked.
extern "C" void lsw_gpu_mem_set(bool m1600) {
    g_mem1600 = m1600;
    if (m1600) g_mem1600_used = true;
}
extern "C" void lsw_gpu_boost_set(bool on) {
    static bool set = false;
    static u32 current = 0, original = 0;
    on = on || g_boost_default;   // log93: on by default; state v only matters with LSWTCS_GPUBOOST=0
    if (!g_have_apm) return;
    if (!set && R_FAILED(apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &original))) original = 0;
    const u32 want = on ? (g_mem1600 ? 0x92220007u : 0x92220008u) : (original ? original : 0x00020003u);
    if (set && current == want) return;
    const Result rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
    set = true;
    current = want;
    printf("[GPUCLK] state v %s%s: handheld configuration 0x%08X (original 0x%08X) rc=0x%X\n", on ? "on" : "off",
           on && g_mem1600 ? ", state 7 (memory 1600 MHz)" : "", want, original, rc);
}

// Build 234, A/B states '<' (CPU 1224 MHz) and '>' (CPU 1785 MHz; LSWTCS_CPUMHZ picks another of 1224/1428/1581/1785 for '>'):
// the CPU clock set through clkrst (pcv before 8.0), as sys-clk does. Off by default and in every state without the letter: an
// overclock against the handheld configurations (1020 MHz in all of them that keep the GPU at 460.8), so the maintainer's call per
// session. Gameplay 24 (233p): the main thread's 40 ms of CPU a frame is the frame's longest chain with the GPU, and its profile
// is flat (no function over 2.4 %). Leaving the letter puts 1020 MHz back. The monitor thread re-applies a clock the system
// changed (logged), and drops to 1020 MHz for the rest of the launch if the SoC passes LSWTCS_CPUCLK_MAXC (default 70 C).
namespace {
std::atomic<unsigned> g_cpu_want{0};       // MHz the A/B state asks for; 0 = the system's 1020
std::atomic<bool> g_cpu_set_by_us{false};  // a clock of ours is (or was) in place: 0 puts 1020 back
std::atomic<bool> g_cpu_thermal_off{false};
bool cpu_clock_apply(unsigned mhz, const char* why) {
    if (!g_have_clocks) return false;
    const u32 hz = mhz * 1000000u;
    const Result rc = g_use_clkrst ? (g_clocks[0].open ? clkrstSetClockRate(&g_clocks[0].session, hz) : 1)
                                   : pcvSetClockRate(PcvModule_CpuBus, hz);
    printf("[CPUCLK] %s: %u MHz rc=0x%X, now %.1f MHz\n", why, mhz, rc, clock_mhz(g_clocks[0]));
    fflush(stdout);
    return R_SUCCEEDED(rc);
}
// Build 247, A/B state ' (the maintainer, 7 December 2026: a higher overclock is approved now, but only if it reaches 30 frames/s): the GPU at
// 768 MHz in handheld, the docked clock (LSWTCS_GPUMHZ picks 537, 614, 691 or 768), set through clkrst like the CPU's, after the
// apm configuration (which sets 460.8). Handheld only: docked already runs 768. The monitor thread re-applies it if the system
// changes it, and the CPU's thermal guard (LSWTCS_CPUCLK_MAXC) drops it with the CPU's for the rest of the launch. Leaving the
// letter puts back the clock read before the first change.
std::atomic<u32> g_gpu_want_hz{0};          // Hz the A/B state asks for; 0 = the configuration's own
std::atomic<u32> g_gpu_orig_hz{0};          // the clock before our first change
std::atomic<bool> g_gpu_thermal_off{false};
bool gpu_clock_apply(u32 hz, const char* why) {
    if (!g_have_clocks) return false;
    const Result rc = g_use_clkrst ? (g_clocks[1].open ? clkrstSetClockRate(&g_clocks[1].session, hz) : 1)
                                   : pcvSetClockRate(PcvModule_GPU, hz);
    printf("[GPUCLK] %s: %.1f MHz rc=0x%X, now %.1f MHz\n", why, hz / 1e6, rc, clock_mhz(g_clocks[1]));
    fflush(stdout);
    return R_SUCCEEDED(rc);
}
void cpu_clock_check(double cpu, float soc) {
    static const float max_c = [] { const char* e = getenv("LSWTCS_CPUCLK_MAXC"); return e ? float(atof(e)) : 70.0f; }();
    const unsigned want = g_cpu_want.load();
    const u32 gwant = g_gpu_want_hz.load();
    if ((want || gwant) && !g_cpu_thermal_off.load() && soc > max_c) {
        g_cpu_thermal_off.store(true);
        g_gpu_thermal_off.store(true);
        printf("[CPUCLK] SoC at %.1f C (limit %.1f): back to 1020 MHz (and the GPU to its configuration's clock) for the rest of this launch\n",
               soc, max_c);
        if (want) cpu_clock_apply(1020, "thermal");
        if (gwant && g_gpu_orig_hz.load()) gpu_clock_apply(g_gpu_orig_hz.load(), "thermal");
        g_gpu_want_hz.store(0);
        return;
    }
    if (want && !g_cpu_thermal_off.load() && (cpu < want - 5.0 || cpu > want + 5.0)) cpu_clock_apply(want, "re-applied (the system changed it)");
}
void gpu_clock_check(double gpu) {
    const u32 want = g_gpu_want_hz.load();
    if (!want || g_gpu_thermal_off.load() || appletGetOperationMode() != AppletOperationMode_Handheld) return;
    if (gpu < want / 1e6 - 5.0 || gpu > want / 1e6 + 5.0) gpu_clock_apply(want, "re-applied (the system changed it)");
}
}  // namespace
extern "C" void lsw_cpu_clock_set(unsigned mhz) {
    if (mhz == 1785u) {
        if (const char* e = getenv("LSWTCS_CPUMHZ")) {
            const unsigned v = unsigned(atoi(e));
            if (v == 1224u || v == 1428u || v == 1581u || v == 1785u) mhz = v;
        }
    }
    if (g_cpu_thermal_off.load()) mhz = 0;
    if (g_cpu_want.exchange(mhz) == mhz) return;
    if (mhz) {
        if (cpu_clock_apply(mhz, "A/B state")) g_cpu_set_by_us.store(true);
    } else if (g_cpu_set_by_us.load()) {
        cpu_clock_apply(1020, "A/B state without the letter");
    }
}

extern "C" void lsw_gpu_clock_set(unsigned mhz) {   // state ' (build 247): 768, or 0 = the configuration's clock
    u32 hz = 0;
    if (mhz) {
        hz = 768000000u;
        if (const char* e = getenv("LSWTCS_GPUMHZ")) {
            const unsigned v = unsigned(atoi(e));
            if (v == 537u) hz = 537600000u; else if (v == 614u) hz = 614400000u; else if (v == 691u) hz = 691200000u;
        }
    }
    if (g_gpu_thermal_off.load()) hz = 0;
    if (g_gpu_want_hz.exchange(hz) == hz) return;
    if (appletGetOperationMode() != AppletOperationMode_Handheld) return;   // docked: 768 already
    if (hz) {
        if (!g_gpu_orig_hz.load()) {
            const double now = clock_mhz(g_clocks[1]);
            g_gpu_orig_hz.store(now > 0 ? u32(now * 1e6 + 0.5) : 460800000u);
        }
        gpu_clock_apply(hz, "A/B state");
    } else if (g_gpu_orig_hz.load()) {
        gpu_clock_apply(g_gpu_orig_hz.load(), "A/B state without the letter");
    }
}

extern "C" void lsw_hw_monitor_start() {
    if (const char* e = getenv("LSWTCS_CLOCKLOG")) g_period_s = atoi(e);
    if (g_period_s <= 0) return;
    static Thread t;
    // Lowest priority in normal use, on the core with the most room.
    if (R_SUCCEEDED(threadCreate(&t, monitor_main, nullptr, nullptr, 0x10000, 0x3A, 2))) threadStart(&t);
}
