// Gridline - K-475: accessibility dev checks (see A11yDev.h).
#include "A11yDev.h"
#include "CollabUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "imgui.h"

namespace gl::a11ydev {

namespace {
bool gMotionCheck = false;
}

void showMotionCheck(bool on) { gMotionCheck = on; }

void drawMotionCheck() {
  if (!gMotionCheck) return;
  const auto& P = theme::pal();
  const float k = ImGui::GetFontSize() / theme::kFontBody;  // the interface scale (1 at 100%)
  ImGui::SetNextWindowPos(ImVec2(40, 120), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(320 * k, 140 * k), ImGuiCond_Always);
  if (ImGui::Begin("Motion check##k475", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
    ui::StatusDot(P.accent, true);
    ImGui::TextUnformatted("Pulsing status");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ui::Spinner(dl, ImVec2(p.x + 12 * k, p.y + 12 * k), 8.0f * k, P.accent);
    ImGui::Dummy(ImVec2(24 * k, 24 * k));
    const ImVec2 q = ImGui::GetCursorScreenPos();
    collabui::drawLoading(dl, q, ImVec2(q.x + 280 * k, q.y + 40 * k), 0.5f, false);
    ImGui::Dummy(ImVec2(280 * k, 40 * k));
  }
  ImGui::End();
}

}  // namespace gl::a11ydev
