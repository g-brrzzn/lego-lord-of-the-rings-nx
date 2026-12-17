// LOTR: face buttons by letter in the menus, by position in play, as the earlier Switch build did (its build 269).
//
// With input_xbox_layout = false (the player's default here), the Switch's A confirms and B goes back in the menus,
// and in play the buttons keep the Xbox 360 pad's places (the bottom button jumps, as A does there), so the game's
// controls sit where they were made for. A frame of fewer than lotr_menu_draws draws is a menu frame (the title, the
// load screens and the pause menu draw 33-51; play 1,000-2,500, the intro cutscenes 350-800); the layout follows
// after 10 frames in a row of the other kind, and the input driver changes it only while no face button is held.
// input_xbox_layout = true keeps the buttons by position everywhere; lotr_menu_layout = false keeps the old rule
// (input_xbox_layout alone, all the time).

#include <rex/cvar.h>
#include <rex/logging.h>

#include <cstdint>

REXCVAR_DEFINE_BOOL(lotr_menu_layout, true, "LOTR",
                    "With input_xbox_layout = false: face buttons by letter (A confirms) only in the menus, by "
                    "position (as on the Xbox 360 pad) in play. false: input_xbox_layout everywhere")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(lotr_menu_draws, 120, "LOTR",
                     "lotr_menu_layout: a frame with fewer draws than this is a menu frame")
    .range(1, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if REX_PLATFORM_SWITCH
extern "C" void RexInputSetLayoutHint(int by_position);
#endif

namespace lotr {

// The renderer's draw entry counts the guest frame's draws (render thread).
uint32_t g_frame_draws = 0;

// The present of a guest frame (render thread).
void NoteFrameDraws() {
  const uint32_t draws = g_frame_draws;
  g_frame_draws = 0;
#if REX_PLATFORM_SWITCH
  static const bool on = REXCVAR_GET(lotr_menu_layout) && rex::cvar::GetFlagByName("input_xbox_layout") != "true";
  if (!on) return;
  static const uint32_t menu_below = uint32_t(REXCVAR_GET(lotr_menu_draws));
  static int state = -1;  // the hint given: 0 by letter (menu), 1 by position (play)
  static uint32_t run = 0;
  const int kind = draws < menu_below ? 0 : 1;
  if (kind == state) {
    run = 0;
    return;
  }
  if (++run < 10 && state >= 0) return;
  run = 0;
  state = kind;
  RexInputSetLayoutHint(kind);
  static uint32_t logged = 0;
  if (logged < 64 && ++logged)
    REXSYS_INFO("[lotr] face buttons {} ({} draws a frame)", kind ? "by position (play)" : "by letter (menu)", draws);
#else
  (void)draws;
#endif
}

}  // namespace lotr
