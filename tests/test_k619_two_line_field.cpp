// Gridline - K-619: the two-line field (TwoLineField.h): two lists in one field, for the modulation slots of Hex Synth and DCO
// Synth. Every source and target name of both fits whole in the approved widths with the app's own font at 100, 125 and
// 200 %; each line opens, picks and steps its own list and nothing else; the lines stand level in their halves.
// Headless Dear ImGui (no window, no renderer).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Check.h"
#include "../third_party/imgui/imgui_internal.h"
#include "app/TwoLineField.h"
#include "core/PluginInfo.h"

using namespace gl;

namespace {
std::vector<std::string> spoken;  // what the screen reader gets
int arrows = 0;
}  // namespace

// What the drawing asks of the app.
namespace gl {
App& app() {
  alignas(App) static unsigned char none[sizeof(App)] = {};
  return *reinterpret_cast<App*>(none);
}
namespace a11ytree {
bool collecting() { return true; }
void node(a11y::Role, const std::string& name, const std::string& value) { spoken.push_back(name + "=" + value); }
void states(uint16_t) {}
}  // namespace a11ytree
namespace audit {
void nextJoined() {}
void track(ImVec2, ImVec2) {}
}  // namespace audit
namespace ui {
void drawIcon(ImDrawList*, Icon, ImVec2, float, ImU32) { ++arrows; }
}  // namespace ui
}  // namespace gl

namespace {
constexpr float kX = 20, kY = 30, kW = 153, kH = 34;
const std::vector<std::string>* gTop = nullptr;
const std::vector<std::string>* gBottom = nullptr;
int gCur[2] = {1, 2};
ImVec2 gPopup;  // the open list, its first row

twoline::Result frame(float scale = 1.0f) {
  spoken.clear(), arrows = 0;
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(ImVec2(900, 600));
  ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
  dusk::Canvas cv;
  cv.dl = ImGui::GetWindowDrawList(), cv.s = scale, cv.c = dusk::colors();
  const twoline::Line l[2] = {{"Mod 1 source", gTop, gCur[0]}, {"Mod 1 target", gBottom, gCur[1]}};
  const twoline::Result r = twoline::draw(cv, "slot", kX, kY, kW, kH, l);
  ImGui::End();
  if (ImGuiPopupData* p = GImGui->OpenPopupStack.empty() ? nullptr : &GImGui->OpenPopupStack[0])
    if (p->Window) gPopup = p->Window->ContentRegionRect.Min;
  ImGui::Render();
  if (r.line >= 0) gCur[r.line] = r.value;
  return r;
}
void point(float x, float y) { ImGui::GetIO().AddMousePosEvent(x, y); }
// A click at the place: pressed one frame, released the next. The pick, if one of the frames made one.
twoline::Result click(float x, float y) {
  twoline::Result got;
  point(x, y), frame();
  for (const bool down : {true, false}) {
    ImGui::GetIO().AddMouseButtonEvent(0, down);
    const auto r = frame();
    if (r.line >= 0) got = r;
  }
  const auto r = frame();
  return r.line >= 0 ? r : got;
}
bool open() { return !GImGui->OpenPopupStack.empty(); }
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1000, 1400);
  io.DeltaTime = 1.0f / 60.0f;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  expect(io.Fonts->AddFontFromFileTTF("assets/fonts/Inter-Regular.ttf", 16.0f) != nullptr, "the interface font is there");

  // ---- the names: whole in the approved fields, except that a shorter closed name is only used where the full one is too long
  const PluginInfo* hex = findPlugin("gl.hexsynth");
  const PluginInfo* dco = findPlugin("gl.dcosynth");
  expect(hex && dco, "both synths are there");
  const auto lists = [](const PluginInfo& p, const char* end) {
    std::vector<std::string> v;
    for (const auto& d : p.params)
      if (d.name.size() > 6 && d.name.compare(d.name.size() - std::strlen(end), std::string::npos, end) == 0 &&
          (d.name.rfind("Mod ", 0) == 0 || d.name.rfind("Matrix ", 0) == 0))
        v.insert(v.end(), d.choices.begin(), d.choices.end());
    return v;
  };
  ImGui::NewFrame();
  int seen = 0, shorter = 0;
  for (const float k : {1.0f, 1.25f, 1.5f, 2.0f}) {
    dusk::Canvas cv;
    cv.s = k;
    const struct { const PluginInfo* p; float w; } kFields[] = {{hex, 153.0f}, {dco, 169.0f}};  // approved 12-22
    for (const auto& f : kFields)
      for (const char* end : {"source", "target"}) {
        const auto names = lists(*f.p, end);
        seen += static_cast<int>(names.size());
        const float need = twoline::widthOf(cv, names);
        std::printf("# %s %s: widest closed %.1f of %.1f\n", f.p->name.c_str(), end, double(need), double(f.w));
        if (need > f.w) std::printf("# %s %s at %.0f %%: needs %.0f, has %.0f\n", f.p->name.c_str(), end, double(k * 100), double(need), double(f.w));
        expect(need <= f.w, (f.p->name + " " + end + " names whole at " + std::to_string(static_cast<int>(k * 100)) + " %").c_str());
        for (const auto& n : names)
          if (twoline::closedName(n) != n) {
            ++shorter;
            const float full = ImGui::GetFont()->CalcTextSizeA(cv.font(twoline::kText), 1e9f, 0, n.c_str()).x / k;
            if (full <= twoline::roomIn(f.w)) std::printf("# %s would fit whole: %.1f in %.1f\n", n.c_str(), double(full), double(twoline::roomIn(f.w)));
            expect(full > twoline::roomIn(f.w), "a shorter closed name only where the full one is too long");
          }
      }
  }
  ImGui::EndFrame();
  expect(seen > 1000 && shorter > 0, "the lists were read");

  // ---- the lines: two equal halves, 1 px between them, nothing outside
  for (const float h : {30.0f, 31.25f, 34.0f, 40.0f}) {
    expect(twoline::lineH(h) * 2 + 1 == h && twoline::lineY(h, 1) + twoline::lineH(h) == h, "two equal halves fill the field");
  }

  // ---- the control
  const std::vector<std::string> src = {"None", "Velocity", "LFO 1", "LFO 2"}, dst = {"None", "Gain", "FX 1 flanger invert feedback", "Drive", "Cutoff"};
  gTop = &src, gBottom = &dst;
  const float top = kY + 8, bottom = kY + 26, x = kX + 40;
  point(700, 500), frame(), frame();
  expect(spoken.size() == 2 && spoken[0] == "Mod 1 source=Velocity" && spoken[1] == "Mod 1 target=FX 1 flanger invert feedback",
         "the screen reader gets both names, the full one too");
  expect(arrows == 2, "a list arrow on each line");
  expect(frame().hovered == -1, "nothing under the pointer beside the field");
  point(x, top), frame();
  expect(frame().hovered == 0, "the upper line under the pointer");
  point(x, bottom), frame();
  expect(frame().hovered == 1, "the lower line under the pointer");

  io.AddMouseWheelEvent(0, 1);
  frame(), frame();
  expect(gCur[0] == 1 && gCur[1] == 3, "the wheel steps the line under the pointer, one choice");
  for (int i = 0; i < 6; ++i) io.AddMouseWheelEvent(0, 1), frame(), frame();
  expect(gCur[0] == 1 && gCur[1] == 4, "the wheel stops at the last choice");

  click(x, top);
  frame();
  expect(open(), "a click on the upper line opens its list");
  const float row = ImGui::GetTextLineHeightWithSpacing();
  const auto a = click(gPopup.x + 10, gPopup.y + row * 2 + row * 0.4f);
  expect(a.line == 0 && a.value == 2 && gCur[0] == 2 && gCur[1] == 4, "picking there sets the upper line only");
  frame();
  expect(!open(), "the list closes after a pick");
  click(x, bottom);
  frame();
  expect(open(), "a click on the lower line opens its list");
  const auto b = click(gPopup.x + 10, gPopup.y + row * 1 + row * 0.4f);
  expect(b.line == 1 && b.value == 1 && gCur[0] == 2 && gCur[1] == 1, "picking there sets the lower line only");
  click(x, bottom), frame();
  const auto same = click(gPopup.x + 10, gPopup.y + row * 1 + row * 0.4f);
  expect(same.line == -1, "picking the choice it has changes nothing (no undo step)");

  // an empty or short list never fails
  const std::vector<std::string> none;
  gTop = &none, gCur[0] = 9, gCur[1] = 99;
  frame(), click(x, top);
  expect(!open(), "a line without choices opens nothing");
  return finish();
}
