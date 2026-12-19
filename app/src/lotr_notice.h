#pragma once
// LOTR (2026-12-18): a line of text at the top of the screen for a few seconds, for a change the player makes with a
// button combination (L + R + Minus, the face buttons' layout): the change itself shows nothing in play, where the
// automatic mode already reads the buttons by position. ImGui draws only while a notice shows (WantsFrame).
#include <rex/ui/imgui_dialog.h>
#include "imgui.h"
#include "renut_engine/overlays/app_imgui.h"
#include <atomic>
#include <chrono>

namespace lotr {

inline std::atomic<const char*> g_notice_text{nullptr};
inline std::atomic<int64_t> g_notice_until_ms{0};

inline int64_t NoticeNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// 'text' must outlive the notice (a string literal).
inline void ShowNotice(const char* text, int64_t ms = 2500) {
  g_notice_text.store(text, std::memory_order_relaxed);
  g_notice_until_ms.store(NoticeNowMs() + ms, std::memory_order_release);
}

class NoticeDialog : public rex::ui::ImGuiDialog {
 public:
  explicit NoticeDialog(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}

  bool WantsFrame() const override {
    return NoticeNowMs() < g_notice_until_ms.load(std::memory_order_acquire);
  }

  void OnDraw(ImGuiIO& io) override {
    if (!WantsFrame() || !AppImGuiReady()) return;
    const char* text = g_notice_text.load(std::memory_order_relaxed);
    if (!text) return;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.08f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.7f);
    ImGui::Begin("##lotr_notice", nullptr, flags);
    ImGui::TextUnformatted(text);
    ImGui::End();
  }
};

}  // namespace lotr
