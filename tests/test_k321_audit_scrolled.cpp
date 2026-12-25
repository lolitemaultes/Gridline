// Gridline - K-321o: the layout audit's overlap rule compares the part of a text its clip rectangle lets
// through. A headless ImGui frame with a heading over a scrolling region, read by audit::textRuns:
//  - a line half scrolled out under the heading, whose cut part lies on the heading's words: nothing to see, no finding;
//  - the same line lower, with the heading's words really on it: an overlap finding;
//  - every position in between, a pixel at a time: found from 1 px of overlap just inside the region's edge on, though the
//    line's upper part is cut there, and as long as less than 1 px lies between what shows of the two;
//  - a word cut by a fixed box, not a scrolling region: still a "clip" finding.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "app/AlignCheck.h"
#include "app/LayoutAudit.h"
#include "core/Song.h"
#include "imgui.h"
#include "imgui_internal.h"

// What LayoutAudit.cpp calls elsewhere in the app: nothing here is scaled or typed into.
namespace gl::alignaudit {
void nextJoined();
void nextGridCell();
void nextField();
void track(ImVec2, ImVec2);
void nextJoined() {}
void nextGridCell() {}
void nextField() {}
void track(ImVec2, ImVec2) {}
}  // namespace gl::alignaudit
namespace gl::typein {
void touch(const ParamId&);
void touch(const ParamId&) {}
}  // namespace gl::typein
namespace gl::edzoomui {
bool pendingWindowTransform(const void*, ImVec2&, float&, ImVec2&, ImVec2&);
bool pendingWindowTransform(const void*, ImVec2&, float&, ImVec2&, ImVec2&) { return false; }
}  // namespace gl::edzoomui

using namespace gl;

namespace {
constexpr float kTop = 60.0f;  // the scrolling region's upper edge

struct Found {
  int overlap = 0, clip = 0;
  bool line = false, heading = false;  // both texts were read
  float shared = 0;    // rows of pixels both show: their glyphs' heights, the line's from the region's edge down
  bool cut = false, shows = false;  // the line reaches over the edge; some of it shows
  float whole = 0;     // rows the two would share without the edge
};

// `lineY`: where the scrolled line's top is on the screen; `headingY`: the heading's. `box`: a word in a fixed box too narrow for it.
Found frame(float lineY, float headingY, bool box) {
  Found f;
  for (int i = 0; i < 4; ++i) {  // (a region's scroll range is known from its second frame)
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(400, 300));
    ImGui::Begin("audit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetCursorScreenPos(ImVec2(20, headingY));
    ImGui::TextUnformatted("Heading");
    if (box) {
      const ImVec2 p(20, 270);
      ImGui::PushClipRect(p, ImVec2(p.x + 30, p.y + 20), true);
      ImGui::GetWindowDrawList()->AddText(p, IM_COL32_WHITE, "Too long for its box");
      ImGui::PopClipRect();
    }
    ImGui::SetCursorScreenPos(ImVec2(10, kTop));
    ImGui::BeginChild("list", ImVec2(300, 150));
    ImGui::SetScrollY(100.0f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(10, 800));
    ImGui::SetCursorScreenPos(ImVec2(20, lineY));
    ImGui::TextUnformatted("Scrolled");
    (void)at;
    ImGui::EndChild();
    ImGuiWindow* root = ImGui::GetCurrentWindow();
    if (i == 3) {
      align::Scene sc;
      sc.texts = audit::textRuns(root);
      align::Options o;
      o.gaps = o.columns = o.ctlOverlaps = o.ctlClip = false;
      align::Box line, heading;
      for (const align::Text& t : sc.texts) {
        if (t.str == "Scrolled") line = t.ink;
        if (t.str == "Heading") heading = t.ink;
      }
      f.cut = line.y0 < kTop && line.y1 > kTop;
      f.shows = line.y1 > kTop;
      f.whole = std::min(line.y1, heading.y1) - std::max(line.y0, heading.y0);
      f.shared = std::min(line.y1, heading.y1) - std::max({line.y0, kTop, heading.y0});
      for (const align::Text& t : sc.texts) f.line |= t.str == "Scrolled", f.heading |= t.str == "Heading";
      for (const align::Finding& x : align::check(sc, o)) f.overlap += x.rule == "overlap", f.clip += x.rule == "clip";
    }
    ImGui::End();
    ImGui::Render();
  }
  return f;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // headless: textures are never uploaded
  io.DisplaySize = ImVec2(400, 300);
  io.DeltaTime = 1.0f / 60.0f;
  {  // the line's upper half is above the region's edge, on the heading's words
    const Found f = frame(kTop - 7, kTop - 15, false);
    expect(f.line && f.heading, "both texts are read");
    expect(f.overlap == 0, "a line half scrolled out under the heading does not overlap it");
    expect(f.clip == 0, "text a scrolling region cuts is no cut text");
  }
  {  // one row lower, all shown, and the heading's words reach into the region
    const Found f = frame(kTop + 6, kTop + 1, false);
    expect(f.line && f.heading, "both texts are read (touching)");
    expect(f.overlap == 1, "words really on a line in the region are found");
  }
  {
    const Found f = frame(kTop + 40, 20, true);
    expect(f.overlap == 0 && f.clip == 1, "a word cut by a fixed box is still found");
  }
  {  // the line slides down past the edge, the heading's words reach 4 px into the region
    int wrong = 0, smallest = 0, none = 0;
    for (int dy = -16; dy <= 6; ++dy) {
      const Found f = frame(kTop + static_cast<float>(dy), kTop - 9, false);
      if (!f.line || !f.heading) continue;  // (wholly above the edge: ImGui draws nothing)
      const bool want = f.shows && f.whole >= 0.5f && f.shared > -1.0f;
      wrong += f.overlap != (want ? 1 : 0);
      smallest += f.shared >= 0.5f && f.shared < 1.5f && f.cut;
      none += !want;
    }
    expect(wrong == 0, "found exactly while what shows of the two is less than 1 px apart");
    expect(smallest > 0, "1 px of overlap just inside the edge, the line cut there, was one of the places");
    expect(none > 0, "and so was a place where they are further apart");
  }
  {  // the limit itself, on two texts given by hand: a heading's box 0..12, a line's box 8..20 whose visible part starts at `from`
    const auto found = [](float from, float to) {
      align::Text h, l;
      h.str = "Heading", l.str = "Scrolled";
      h.r = h.ink = h.shown = align::Box{0, 0, 40, 12};
      l.r = l.ink = align::Box{0, 8, 40, 20};
      l.shown = align::Box{0, from, 40, to};
      h.hasShown = l.hasShown = true;
      align::Scene sc;
      sc.texts = {h, l};
      align::Options o;
      o.gaps = o.columns = o.ctlOverlaps = o.ctlClip = false;
      int n = 0;
      for (const align::Finding& x : align::check(sc, o)) n += x.rule == "overlap";
      return n;
    };
    expect(found(8, 20) == 1, "4 px shared: found");
    expect(found(11, 20) == 1, "1 px shared: found");
    expect(found(12.5f, 20) == 1, "half a pixel apart: found");
    expect(found(13, 20) == 0, "1 px apart: no overlap");
    expect(found(0, 0) == 0, "nothing of the line shows: no overlap");
  }
  ImGui::DestroyContext();
  return finish();
}
