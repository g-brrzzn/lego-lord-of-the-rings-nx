// LOTR: the main menu without its Xbox LIVE Marketplace entry (lotr_hide_marketplace, on by default).
//
// The main menu's screen object (built by sub_8275E7D8, read from the executable) finds its entries by name in the
// "MainMenu" layout: +88 MainMenu_NewGame, +92 MainMenu_FreePlay, +96 MainMenu_LevelSelect, +100 MainMenu_ShowControls,
// +104 MainMenu_Marketplace, +108 MainMenu_QuitGame, +112 MainMenu_LoadGame, +116 MainMenu_NetworkGame, +120
// MainMenu_Options ... and +132 the "NewMarketContent" label ("* New Content Available"). Its setup, sub_82755DC8,
// hides the entries the console does not offer with sub_8267FBC0(entry, 0) (a 0 in the entry's byte +360):
// MainMenu_NetworkGame always, the quit and trailer entries by state; the menu's cursor then skips them. The Marketplace entry opened the console's store
// (sub_82766B90 -> XamShowMarketplaceUI), which the Switch does not have; after the setup it is hidden the same way,
// and so is the new-content label.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_BOOL(lotr_hide_marketplace, true, "LOTR",
                    "The main menu without the Xbox LIVE Marketplace entry and its new-content label (the console's "
                    "store; the Switch has none). false: the entry as on the Xbox 360, opening nothing")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

uint32_t Load32(uint32_t a) {
  uint32_t v;
  __builtin_memcpy(&v, rex::Runtime::instance()->memory()->TranslateVirtual(a), 4);
  return __builtin_bswap32(v);
}

std::atomic<bool> g_logged{false};

}  // namespace

REX_EXTERN(__imp__sub_82755DC8);

REX_HOOK_RAW(sub_82755DC8) {
  static const bool on = REXCVAR_GET(lotr_hide_marketplace);
  const uint32_t menu = ctx.r3.u32;
  __imp__sub_82755DC8(ctx, base);
  if (!on || menu < 0x40000000u) return;
  uint32_t hidden = 0;
  for (const uint32_t at : {104u, 132u}) {
    const uint32_t entry = Load32(menu + at);
    if (entry < 0x40000000u) continue;
    *rex::Runtime::instance()->memory()->TranslateVirtual<uint8_t*>(entry + 360) = 0;  // sub_8267FBC0(entry, 0)
    ++hidden;
  }
  if (!g_logged.exchange(true))
    REXLOG_INFO("[main-menu] Xbox LIVE Marketplace entry hidden ({} items, menu {:08X})", hidden, menu);
}
