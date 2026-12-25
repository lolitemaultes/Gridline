// Gridline (GSF, K-476 M9 report): a tooltip shown during a drag (the "Drop: LFO 2 moves Pad · Volume" hint over the
// channel rack) is as opaque as every other tooltip. Stock ImGui draws drag-and-drop tooltips at 60 % of the popup
// colour, so the rack's "+" row showed through the tooltip's padding. Headless: no GL context.
#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/imgui_internal.h"
#include "Check.h"

namespace {
// The first vertex's alpha of the tooltip window's draw list (its background), drawn with `drag` set or not.
int tooltipBgAlpha(bool source, bool target) {
  ImGuiIO& io = ImGui::GetIO();
  io.MousePos = ImVec2(300, 300);
  ImGui::NewFrame();
  ImGuiContext& g = *GImGui;
  g.DragDropWithinSource = source;
  g.DragDropWithinTarget = target;
  ImDrawList* dl = nullptr;
  if (ImGui::BeginTooltip()) {
    dl = ImGui::GetWindowDrawList();
    ImGui::Dummy(ImVec2(120, 20));
    ImGui::EndTooltip();
  }
  g.DragDropWithinSource = g.DragDropWithinTarget = false;
  ImGui::Render();
  if (!dl || dl->VtxBuffer.Size == 0) return -1;
  return static_cast<int>((dl->VtxBuffer[0].col >> IM_COL32_A_SHIFT) & 0xFF);
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // headless: textures are never uploaded
  io.DisplaySize = ImVec2(1600, 1000);
  io.DeltaTime = 1.0f / 60.0f;
  ImGui::GetStyle().Colors[ImGuiCol_PopupBg] = ImVec4(0.2f, 0.22f, 0.24f, 1.0f);  // Gridline's popup colour is opaque
  const int plain = tooltipBgAlpha(false, false), overTarget = tooltipBgAlpha(false, true), fromSource = tooltipBgAlpha(true, false);
  expect(plain == 255, "a plain tooltip's background is opaque");
  expect(overTarget == 255, "a tooltip shown over a drop target during a drag is opaque (nothing shows through)");
  expect(fromSource == 255, "a drag source's tooltip is opaque");
  ImGui::DestroyContext();
  return finish();
}
