// Gridline - the B2 plugin header for the built-in editors (PluginEditors*.cpp): an editor's first strip
// (its global switches, status and meter) drawn on the shared header row.
//
// How it works: the header's switches callback runs the editor itself in a "strip pass". The editor computes
// what it always computes, begins its canvas with b2ed::begin (a canvas on the header row: the strip's design
// x0 at the cursor, its centre line on the row's, 1 px per design px, smaller only when the header has less room
// than the strip), draws the strip's items as it always did, and returns after them (b2ed::inStrip()). In the editor's own pass under the header the strip's frame and
// items are left out (b2ed::frame / b2ed::items) and the canvas starts under the strip (the crop). Drawn alone
// (a device chain card, a thumbnail) the editor keeps its strip as it was.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include "DuskGridUi.h"
#include "PluginUI.h"

namespace gl::b2ed {

struct Pass {
  bool on = false;
  ImVec2 at{0, 0};
  float x0 = 0, yc = 0;  // the strip's design x at the cursor, its design centre line
  float s = 1.0f;        // the strip's scale (under 1 when the header has less room than the strip)
};
inline Pass& pass() {
  static Pass p;
  return p;
}
// True while the header row draws the editor's strip items.
inline bool inStrip() { return pass().on; }
// The strip's frame (card, the caption) is drawn: the editor is drawn alone.
// (K-543: also when the header had no room for the strip's items on its row: the editor keeps its strip in its body)
inline bool hostTook(const PluginTarget& t) { return pui::headerDrawn(t) && pui::headerShowsSwitches(t); }
inline bool frame(const PluginTarget& t) { return !inStrip() && !hostTook(t); }
// The strip's items (switches, status, meter) are drawn: on the header row, or in the editor drawn alone.
inline bool items(const PluginTarget& t) { return inStrip() || !hostTook(t); }
// K-543: the strip is drawn in the editor's own body because the header row had no room for it (a section's title
// row): an editor may then start its items at the card's left edge (its title is on the header).
inline bool inBody(const PluginTarget& t) { return !inStrip() && pui::headerDrawn(t) && !pui::headerShowsSwitches(t); }
// The parts that stay in the editor's own strip when the header is drawn (not in the strip pass).
inline bool body() { return !inStrip(); }

// Tests (GL_HEADER_CHECK): under the header, the gap between the header's bottom and the editor's visible canvas
// (no band row left between them), on stderr once per editor and value: "B2GAP <key> gap <px>".
inline void noteTop(const PluginTarget& t, float y) {
  static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr;
  const pui::HeaderLayout* hl = chk ? pui::headerLayout(t) : nullptr;
  if (!hl) return;
  static std::map<uint64_t, int> seen;
  const int gap = static_cast<int>(std::lround(y - (hl->rowY0 + pui::headerHeight(t))));
  if (auto it = seen.find(t.key()); it != seen.end() && it->second == gap) return;
  seen[t.key()] = gap;
  std::fprintf(stderr, "B2GAP %llu gap %d\n", static_cast<unsigned long long>(t.key()), gap);
}

// The editor's canvas. In the strip pass: a canvas on the header row (nothing is drawn by it). Under the header:
// the canvas leaves its top `crop` design px out (the strip moved to the header). Alone: as it always was.
inline dusk::Canvas begin(const PluginTarget& t, float width, float designW, float designH, float crop) {
  if (inStrip()) {
    dusk::Canvas cv;
    cv.dl = ImGui::GetWindowDrawList();
    cv.s = pass().s;
    cv.w = designW;
    cv.h = designH;
    cv.c = dusk::colors();
    cv.o = ImVec2(std::round(pass().at.x - pass().x0 * cv.s), std::round(pass().at.y + 11.0f - pass().yc * cv.s));
    return cv;
  }
  const bool hdr = hostTook(t);
  const dusk::Canvas cv = dusk::begin(width, designW, designH, hdr ? crop : -1.0f);
  if (hdr) noteTop(t, cv.p(0, crop).y);
  return cv;
}
// The same canvas moved left by `dx` design px in the strip pass (the strip's right group pulled in next to its
// switches, so the header row carries no empty run); unchanged otherwise.
inline dusk::Canvas pulled(const dusk::Canvas& cv, float dx) {
  if (!inStrip()) return cv;
  dusk::Canvas c = cv;
  c.o.x -= std::round(dx * c.s);
  return c;
}

// Tests (GL_HEADER_CHECK): an item of the strip drawn from screen x `x0` on starts left of the strip's own room, so it
// is over the header's items (the Save icon): on stderr once per editor and item, "B2OVER <type> <item> <px>".
inline void noteLeft(const PluginTarget& t, float x0, const char* item) {
  static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr;
  if (!chk || !inStrip() || x0 >= pass().at.x - 0.5f) return;
  const PluginState* st = t.state(app().doc.song());
  static std::map<std::string, int> seen;
  if (!seen.emplace((st ? st->type : "?") + item, 1).second) return;
  std::fprintf(stderr, "B2OVER %s %s %d\n", st ? st->type.c_str() : "?", item, static_cast<int>(std::lround(pass().at.x - x0)));
}

using EditorFn = void (*)(App&, const PluginTarget&, float);
// Header parts whose switches are the editor's strip items from design x X0 to X1 (less PULL, the design px the
// right group is pulled in by), centred on design y YC. The editor returns after its items in the strip pass.
// The room kept right of the strip's last item: its anti-aliased outline reaches about a px past its box, which
// must not touch the window's edge when the switches end the row.
constexpr int kSlack = 2;
template <EditorFn Ed, int X0, int X1, int YC, int PULL = 0>
pui::HeaderParts stripParts(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.bodyFallback = true;  // K-543: no room on the row: the editor keeps its strip in its body (never a second header row)
  // (the header asks for its parts with the cursor at its left edge: the room it has is the row's width)
  const float full = static_cast<float>(X1 - X0 - PULL + kSlack);
  const float left = ImGui::GetCursorScreenPos().x, room = std::floor(ImGui::GetContentRegionAvail().x);
  const float w = room >= 120.0f ? std::min(full, room) : full;
  p.switchesW = w;
  p.switches = [full, left, w](App& a, const PluginTarget& t) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    // Narrower than the strip (a small window, a large interface scale): the strip is drawn smaller to fit from
    // the header's left edge on, never pushed past it.
    const float x = std::max(at.x, left), fit = at.x + w - x;
    Pass& ps = pass();
    ps.on = true;
    ps.at = ImVec2(x, at.y);
    ps.x0 = static_cast<float>(X0);
    ps.yc = static_cast<float>(YC);
    ps.s = std::clamp(fit / full, 0.4f, 1.0f);
    Ed(a, t, static_cast<float>(X1 - X0));
    ps.on = false;
    ps.s = 1.0f;
    ImGui::SetCursorScreenPos(ImVec2(x, at.y));
    ImGui::Dummy(ImVec2(std::max(1.0f, fit), 22.0f));
  };
  return p;
}

}  // namespace gl::b2ed
