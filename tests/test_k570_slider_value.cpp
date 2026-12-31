// Gridline - K-570 g: a slider's handle never touches its number. Real ImGui frames without a window or GPU: at 101
// positions of sliders of every kind the app uses (percent, signed, whole numbers, units, a word before the number; wide
// and narrow) the drawn grab and the drawn glyphs do not meet (fail-first: the number was centred on the track). Also:
// sliders of one form have equal tracks, a track keeps its width while dragged, a press on the number changes nothing.
#include <algorithm>
#include <string>
#include <vector>
#include "imgui.h"
#include "Check.h"

namespace {
constexpr ImU32 kGrab = IM_COL32(255, 0, 255, 255), kText = IM_COL32(0, 255, 0, 255), kFrame = IM_COL32(0, 0, 255, 255);
struct Span {
  float x0 = 1e9f, x1 = -1e9f;
  bool any() const { return x1 > x0; }
};
// The x span of everything drawn in this colour.
Span span(ImU32 col, float y0, float y1) {
  Span s;
  const ImDrawData* dd = ImGui::GetDrawData();
  for (int n = 0; n < dd->CmdListsCount; ++n)
    for (const ImDrawVert& v : dd->CmdLists[n]->VtxBuffer)
      if (v.col == col && v.pos.y >= y0 - 1 && v.pos.y <= y1 + 1) s.x0 = std::min(s.x0, v.pos.x), s.x1 = std::max(s.x1, v.pos.x);
  return s;
}
struct Case {
  const char* fmt;
  float lo, hi, width;
};
struct Drawn {
  ImVec2 r0, r1;
};
std::vector<Drawn> frame(const std::vector<Case>& cases, std::vector<float>& v, ImVec2 mouse = ImVec2(-100, -100), bool down = false) {
  ImGuiIO& io = ImGui::GetIO();
  io.AddMousePosEvent(mouse.x, mouse.y);
  io.AddMouseButtonEvent(0, down);
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(ImVec2(700, 700));
  ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoTitleBar);
  std::vector<Drawn> out;
  for (size_t i = 0; i < cases.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    ImGui::SetNextItemWidth(cases[i].width);
    ImGui::SliderFloat("##s", &v[i], cases[i].lo, cases[i].hi, cases[i].fmt);
    out.push_back({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
    ImGui::PopID();
  }
  ImGui::End();
  ImGui::Render();
  return out;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2(720, 720);
  io.DeltaTime = 1.0f / 60.0f;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  ImGuiStyle& st = ImGui::GetStyle();
  for (ImGuiCol c : {ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive}) st.Colors[c] = ImGui::ColorConvertU32ToFloat4(kGrab);
  for (ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive}) st.Colors[c] = ImGui::ColorConvertU32ToFloat4(kFrame);
  st.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kText);

  const std::vector<Case> cases{{"%.0f%%", 75, 200, 260},      {"%+.0f%%", -100, 100, 160},       {"%.0f", 1, 127, 120},
                                {"%.0f ms", 0, 500, 180},      {"%.1f s per run", 0.1f, 10, 220}, {"Multiplier  %.0f%%", -200, 200, 300},
                                {"%.0f million", 1, 500, 220}, {"%+.1f dB", -60, 12, 140},
                                {"step x%.2f", 0.05f, 8, 60}};
  std::vector<float> v(cases.size());
  std::vector<int> touch(cases.size(), 0), missing(cases.size(), 0), cut(cases.size(), 0), brief(cases.size(), 0);
  for (int p = 0; p <= 100; ++p) {
    for (size_t i = 0; i < cases.size(); ++i) v[i] = cases[i].lo + (cases[i].hi - cases[i].lo) * static_cast<float>(p) / 100.0f;
    const std::vector<Drawn> d = frame(cases, v);
    if (p == 0) continue;  // (the first frame lays the window out)
    for (size_t i = 0; i < cases.size(); ++i) {
      const Span g = span(kGrab, d[i].r0.y, d[i].r1.y), t = span(kText, d[i].r0.y, d[i].r1.y);
      if (!g.any() || !t.any()) ++missing[i];
      if (t.x0 < d[i].r0.x || t.x1 > d[i].r1.x + 0.5f) ++cut[i];
      const Span tr = span(kFrame, d[i].r0.y, d[i].r1.y);
      if (tr.x1 - tr.x0 < 6 * ImGui::GetStyle().GrabMinSize - 1.0f) ++brief[i];
      if (g.any() && t.any() && g.x1 + 2.0f > t.x0 && t.x1 + 2.0f > g.x0) ++touch[i];
    }
  }
  for (size_t i = 0; i < cases.size(); ++i) {
    expect(missing[i] == 0, (std::string("handle and number drawn: ") + cases[i].fmt).c_str());
    expect(touch[i] == 0, (std::string("the handle never touches the number: ") + cases[i].fmt + " (" + std::to_string(touch[i]) + " of 100 positions do)").c_str());
    expect(cut[i] == 0 && brief[i] == 0, (std::string("the number is whole and the track at least six handles long: ") + cases[i].fmt).c_str());
  }

  // a value's own text as the format, with a bare % at its end ("50%"): its column is as wide as the text, not as the
  // 63 letters the failed format reports
  {
    const std::vector<Case> bare{{"50%", 0, 1, 208}};
    std::vector<float> b{0.5f};
    std::vector<Drawn> r;
    for (int k = 0; k < 3; ++k) r = frame(bare, b);
    expect(r[0].r1.x - r[0].r0.x < 208.5f, "a bare % in the format: the slider keeps its width");
  }

  // one form: three rows of one width, a long and a short number: equal tracks
  const std::vector<Case> form{{"%.0f%%", 0, 100, 260}, {"%.0f semitones", 1, 12, 260}, {"%.1f s", 0, 2, 260}};
  std::vector<float> f{50, 6, 1};
  std::vector<Drawn> d;
  for (int k = 0; k < 3; ++k) d = frame(form, f);
  auto track = [&](size_t i) { return span(kFrame, d[i].r0.y, d[i].r1.y); };
  const float w0 = track(0).x1 - track(0).x0;
  expect(track(0).any() && w0 > 72.0f, "the track is drawn");
  expect(std::abs(track(1).x1 - track(0).x1) < 0.6f && std::abs(track(2).x1 - track(0).x1) < 0.6f, "rows of one form have equal tracks");
  // dragged to its end and back: the track keeps its width
  const float y = (d[0].r0.y + d[0].r1.y) * 0.5f, x0 = d[0].r0.x;
  frame(form, f, ImVec2(x0 + 40, y));
  frame(form, f, ImVec2(x0 + 40, y), true);
  bool same = true;
  for (float x = 40; x < 400; x += 20) {
    d = frame(form, f, ImVec2(x0 + x, y), true);
    same = same && std::abs((track(0).x1 - track(0).x0) - w0) < 0.6f;
  }
  expect(f[0] == 100.0f, "dragged past the end: the highest value");
  expect(same, "the track keeps its width while dragged");
  frame(form, f, ImVec2(x0 + 400, y));
  // a press on the number changes nothing
  f[0] = 30;
  d = frame(form, f, ImVec2(d[0].r1.x - 6, y));
  frame(form, f, ImVec2(d[0].r1.x - 6, y), true);
  frame(form, f, ImVec2(d[0].r1.x - 6, y), true);
  frame(form, f, ImVec2(d[0].r1.x - 6, y));
  expect(f[0] == 30.0f, "a press on the number changes nothing");
  // a double-click on it types, as Ctrl+click does
  const float nx = d[0].r1.x - 6;
  for (int k = 0; k < 40; ++k) frame(form, f, ImVec2(nx, y));
  for (const bool down : {true, false, true, false}) frame(form, f, ImVec2(nx, y), down);
  expect(ImGui::GetIO().WantTextInput, "a double-click on the number opens it for typing");
  ImGui::DestroyContext();
  return finish();
}
