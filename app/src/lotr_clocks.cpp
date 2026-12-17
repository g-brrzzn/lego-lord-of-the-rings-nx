// LOTR: the CPU at 1785 MHz and the handheld memory at 1600 MHz, as options (off by default: the system's clocks). The
// earlier Switch build had both by default (its builds 217 and 249: CPU 1785 +27.5 % frames/s in the open world).
//
// The CPU clock is set through clkrst (as sys-clk does), handheld and docked (the system runs 1020 MHz in both modes).
// A thread reads lotr_cpu_mhz once a second, so the game menu's CPU row takes effect while playing: a clock the system
// changed (sleep, a mode change) is set again, 0 puts 1020 MHz back, and above lotr_cpu_max_c on the SoC the CPU goes
// back to 1020 MHz for the rest of the launch. At exit 1020 MHz is put back.
// The memory: the handheld GPU configuration with the memory at 1600 MHz (0x92220007) is asked for before the one at
// 1331.2 MHz (sdk/src/ui/switch_apm.cpp, RexSwitchApmPreferRam1600); docked already runs 1600.
// lotr_cpu_mhz = 0 leaves the CPU to the system; lotr_ram_1600 = false keeps the memory at 1331.2 MHz.

#include <rex/cvar.h>
#include <rex/logging.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

REXCVAR_DEFINE_INT32(lotr_cpu_mhz, 0, "LOTR",
                     "The CPU clock in MHz (1224, 1428, 1581 or 1785; 0 = the system's 1020), set again when the "
                     "system changes it; read once a second (the game menu's CPU row)");
REXCVAR_DEFINE_DOUBLE(lotr_cpu_max_c, 70.0, "LOTR",
                      "lotr_cpu_mhz: above this SoC temperature (C) the CPU goes back to 1020 MHz for the rest of the "
                      "launch")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(lotr_ram_1600, false, "LOTR",
                    "Handheld: the GPU configuration with the memory at 1600 MHz (more battery, faster GPU work); "
                    "false: the memory stays at 1331.2 MHz")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if REX_PLATFORM_SWITCH
#include <switch.h>

extern "C" void RexSwitchApmPreferRam1600(int prefer);  // sdk/src/ui/switch_apm.cpp

namespace lotr {
namespace {

std::thread g_thread;
std::mutex g_mutex;
std::condition_variable g_wake;
bool g_stop = false;

bool SetCpu(ClkrstSession& s, unsigned mhz, const char* why) {
  const Result rc = clkrstSetClockRate(&s, mhz * 1000000u);
  u32 now = 0;
  clkrstGetClockRate(&s, &now);
  std::fprintf(stderr, "[lotr] CPU clock %s: %u MHz, rc 0x%X, now %.1f MHz\n", why, mhz, rc, now / 1e6);
  return R_SUCCEEDED(rc);
}

unsigned Wanted() {
  const int mhz = REXCVAR_GET(lotr_cpu_mhz);
  return (mhz == 1224 || mhz == 1428 || mhz == 1581 || mhz == 1785) ? unsigned(mhz) : 0u;
}

void Run() {
  if (R_FAILED(clkrstInitialize())) {
    std::fprintf(stderr, "[lotr] CPU clock: clkrst unavailable, the system's clock stays\n");
    return;
  }
  ClkrstSession cpu{};
  if (R_FAILED(clkrstOpenSession(&cpu, PcvModuleId_CpuBus, 3))) {
    std::fprintf(stderr, "[lotr] CPU clock: no clkrst session for the CPU, the system's clock stays\n");
    clkrstExit();
    return;
  }
  bool have_ts = R_SUCCEEDED(tsInitialize());
  TsSession soc{};
  if (have_ts && R_FAILED(tsOpenSession(&soc, TsDeviceCode_LocationExternal))) {
    tsExit();
    have_ts = false;
  }
  const float max_c = float(REXCVAR_GET(lotr_cpu_max_c));
  unsigned applied = 0;  // the clock last set here (0: the system's)
  bool set_by_us = false;
  bool thermal_off = false;
  unsigned reapplied = 0;
  for (bool first = true;; first = false) {
    if (!first) {
      std::unique_lock<std::mutex> lock(g_mutex);
      if (g_wake.wait_for(lock, std::chrono::seconds(1), [] { return g_stop; })) break;
    }
    if (thermal_off) continue;
    const unsigned want = Wanted();
    if (want != applied) {  // a new choice (the toml at start, the game menu later)
      if (want) {
        set_by_us = SetCpu(cpu, want, first ? "at start" : "chosen") || set_by_us;
      } else if (set_by_us) {
        SetCpu(cpu, 1020, "back to the system's");
        set_by_us = false;
      }
      applied = want;
      reapplied = 0;
      continue;
    }
    if (!want) continue;
    float c = 0;
    if (have_ts && R_SUCCEEDED(tsSessionGetTemperature(&soc, &c)) && c > max_c) {
      std::fprintf(stderr, "[lotr] SoC at %.1f C (limit %.1f): the CPU back to 1020 MHz for the rest of this launch\n",
                   c, max_c);
      SetCpu(cpu, 1020, "thermal");
      thermal_off = true;
      set_by_us = false;
      continue;
    }
    u32 hz = 0;
    if (R_FAILED(clkrstGetClockRate(&cpu, &hz)) || hz == 0) continue;  // an emulator's pcv reads 0: nothing to check
    const double mhz = hz / 1e6;
    if (mhz < want - 5.0 || mhz > want + 5.0) {
      const bool ok = ++reapplied <= 16 ? SetCpu(cpu, want, "set again (the system changed it)")
                                        : R_SUCCEEDED(clkrstSetClockRate(&cpu, want * 1000000u));
      set_by_us = set_by_us || ok;
    }
  }
  if (set_by_us) SetCpu(cpu, 1020, "at exit");
  if (have_ts) {
    tsSessionClose(&soc);
    tsExit();
  }
  clkrstCloseSession(&cpu);
  clkrstExit();
}

}  // namespace

// renut_app.h, before the handheld GPU configuration is asked for.
void StartClocks() {
  if (REXCVAR_GET(lotr_ram_1600)) RexSwitchApmPreferRam1600(1);
  g_thread = std::thread(Run);  // also with lotr_cpu_mhz = 0: the game menu may choose a clock later
}

// renut_app.h's shutdown.
void StopClocks() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stop = true;
  }
  g_wake.notify_all();
  if (g_thread.joinable()) g_thread.join();
}

}  // namespace lotr
#else
namespace lotr {
void StartClocks() {}
void StopClocks() {}
}  // namespace lotr
#endif
