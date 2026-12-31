// Gridline (K-631): no line under a floating window's title bar. The title bar and the window's ground are two
// rounded shapes that meet on one line; above 100 % their soft edges cover several screen rows, and with both
// half-covered there what lies behind the window showed through. The window's own triangles are drawn here in
// software at one column: whatever is left of the backdrop there shows through. No GL context.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/imgui_internal.h"
#include "Check.h"

namespace {
// How much of the backdrop (0-255) is left at (x, y) after every triangle of the list, in drawing order.
float backdropLeft(const ImDrawList& dl, float x, float y) {
  float left = 255.0f;
  for (const ImDrawCmd& c : dl.CmdBuffer) {
    for (unsigned int i = 0; i + 2 < c.ElemCount; i += 3) {
      const ImDrawVert* v[3];
      for (unsigned int k = 0; k < 3; ++k) v[k] = &dl.VtxBuffer[static_cast<int>(c.VtxOffset + dl.IdxBuffer[static_cast<int>(c.IdxOffset + i + k)])];
      const ImVec2 a = v[0]->pos, b = v[1]->pos, d = v[2]->pos;
      const float area = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
      if (std::fabs(area) < 1e-6f) continue;
      const float w1 = ((x - a.x) * (d.y - a.y) - (y - a.y) * (d.x - a.x)) / area;
      const float w2 = ((b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x)) / area;
      const float w0 = 1.0f - w1 - w2;
      if (w0 < 0 || w1 < 0 || w2 < 0) continue;
      const auto alpha = [](const ImDrawVert* p) { return static_cast<float>((p->col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f; };
      left *= 1.0f - (w0 * alpha(v[0]) + w1 * alpha(v[1]) + w2 * alpha(v[2]));
    }
  }
  return left;
}

// The most (or the least) that shows through on any screen row around the title bar's lower edge.
float seam(float scale, float padY, bool least = false) {
  ImGui::GetStyle().FramePadding = ImVec2(8.0f, padY);
  ImGui::GetStyle().WindowRounding = 4.0f;
  float most = 0;
  for (int frame = 0; frame < 3; ++frame) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(100, 100));
    ImGui::SetNextWindowSize(ImVec2(400, 300));
    ImGui::Begin("Window");
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float edge = w->Pos.y + w->TitleBarHeight, x = w->Pos.x + 300.3f;
    ImGui::End();
    ImGui::Render();
    most = least ? 255.0f : 0.0f;
    for (int row = static_cast<int>((edge - 4.0f) * scale); row < static_cast<int>((edge + 4.0f) * scale); ++row) {
      // A point exactly on the edge two triangles share would count twice where they are see-through: a hair beside it.
      const float left = backdropLeft(*w->DrawList, x, (static_cast<float>(row) + (least ? 0.52f : 0.5f)) / scale);
      most = least ? std::min(most, left) : std::max(most, left);
    }
  }
  return most;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // headless: textures are never uploaded
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2(1600, 1000);
  io.DeltaTime = 1.0f / 60.0f;
  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowBorderSize = 0.0f;
  st.Colors[ImGuiCol_WindowBg].w = st.Colors[ImGuiCol_TitleBg].w = st.Colors[ImGuiCol_TitleBgActive].w = 1.0f;
  for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f})
    for (const float pad : {4.0f, 5.5f}) {
      const float s = seam(scale, pad);
      char name[120];
      std::snprintf(name, sizeof name, "%.0f %%, padding %.1f: nothing shows through under the title bar (%.0f of 255)", static_cast<double>(scale) * 100.0, static_cast<double>(pad), static_cast<double>(s));
      expect(s < 1.0f, name);
    }
  // GSF: with a see-through title bar the ground may not reach up behind it: both would lie over each other there, a
  // strip two pixels high that is darker than the title bar and the window.
  st.Colors[ImGuiCol_WindowBg].w = st.Colors[ImGuiCol_TitleBg].w = st.Colors[ImGuiCol_TitleBgActive].w = 0.5f;
  for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
    const float s = seam(scale, 4.0f, true);
    char name[120];
    std::snprintf(name, sizeof name, "%.0f %%, half see-through: no darker strip under the title bar (%.0f of 255 left)", static_cast<double>(scale) * 100.0, static_cast<double>(s));
    expect(s > 120.0f, name);
  }
  ImGui::DestroyContext();
  return finish();
}
