// Gridline - K-525 polish: scrolling edges fade. See EdgeFade.h.
#include "EdgeFade.h"
#include <algorithm>
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::edgefade {

namespace {
ImU32 clearOf(ImU32 c) { return c & ~IM_COL32_A_MASK; }
// Kept in the window's own storage, so a pane that draws no fade has no reach.
ImGuiID keyV() { return ImHashStr("##edgefade.v"); }
ImGuiID keyH() { return ImHashStr("##edgefade.h"); }
}  // namespace

void vertical(ImU32 bg, float size) {
  const float sy = ImGui::GetScrollY(), my = ImGui::GetScrollMaxY();
  if (my <= 0.5f) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 w0 = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
  const float x1 = w0.x + ws.x - ImGui::GetStyle().ScrollbarSize, h = std::min(size, ws.y * 0.25f);
  ImGui::GetStateStorage()->SetFloat(keyV(), h);
  const ImU32 clear = clearOf(bg);
  dl->PushClipRect(w0, ImVec2(w0.x + ws.x, w0.y + ws.y), false);
  if (my - sy > 0.5f) dl->AddRectFilledMultiColor(ImVec2(w0.x, w0.y + ws.y - h), ImVec2(x1, w0.y + ws.y), clear, clear, bg, bg);
  if (sy > 0.5f) dl->AddRectFilledMultiColor(ImVec2(w0.x, w0.y), ImVec2(x1, w0.y + h), bg, bg, clear, clear);
  dl->PopClipRect();
}

void horizontal(ImU32 bg, float size) {
  const float sx = ImGui::GetScrollX(), mx = ImGui::GetScrollMaxX();
  if (mx <= 0.5f) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 w0 = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
  const float y1 = w0.y + ws.y - ImGui::GetStyle().ScrollbarSize, w = std::min(size, ws.x * 0.25f);
  ImGui::GetStateStorage()->SetFloat(keyH(), w);
  const ImU32 clear = clearOf(bg);
  dl->PushClipRect(w0, ImVec2(w0.x + ws.x, w0.y + ws.y), false);
  if (mx - sx > 0.5f) dl->AddRectFilledMultiColor(ImVec2(w0.x + ws.x - w, w0.y), ImVec2(w0.x + ws.x, y1), clear, bg, bg, clear);
  if (sx > 0.5f) dl->AddRectFilledMultiColor(ImVec2(w0.x, w0.y), ImVec2(w0.x + w, y1), bg, clear, clear, bg);
  dl->PopClipRect();
}

float verticalReach(const ImGuiWindow* w) { return w ? w->StateStorage.GetFloat(keyV(), 0.0f) : 0.0f; }
float horizontalReach(const ImGuiWindow* w) { return w ? w->StateStorage.GetFloat(keyH(), 0.0f) : 0.0f; }

}  // namespace gl::edgefade
