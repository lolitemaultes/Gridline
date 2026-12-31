// Gridline tests: K-475 A4, the keyboard model's pure parts (core/A11yFocus.h).
//  * reading order: rows top to bottom, left to right in a row, a slightly lower neighbour stays in
//    its row, the drawing order breaks ties; K-476's keyboard pick walks the same order, filtered;
//  * Tab / Shift+Tab wrap round; an unknown current starts at the first / last;
//  * pane order in Studio and the Tracker (the table in the plan, 3.9) and its cycling;
//  * knob keys: fine, coarse (Shift), page, Home / End, reset to the default, clamped.
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/A11yFocus.h"

using namespace gl;
using a11y::FocusItem;

namespace {

bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

void readingOrder() {
  // a toolbar row (one item 3 px lower, still the same row), then two rows of knobs drawn column-wise
  std::vector<FocusItem> it = {
      {1, 100, 10, 120, 30, false}, {2, 10, 12, 30, 32, false}, {3, 50, 10, 70, 30, false},  // row 1, drawn out of order
      {4, 10, 60, 40, 90, true},    {5, 10, 100, 40, 130, true},                             // column 1 (rows 2, 3)
      {6, 60, 60, 90, 90, false},   {7, 60, 100, 90, 130, true},                             // column 2 (rows 2, 3)
  };
  std::vector<uint32_t> ids;
  for (size_t i : a11y::focusOrder(it)) ids.push_back(it[i].id);
  expect((ids == std::vector<uint32_t>{2, 3, 1, 4, 6, 5, 7}), "A4: reading order is rows top to bottom, left to right");
  // K-476: a floating window (layer 2) over the panes: its stops whole first, then the window behind it, then the panes
  std::vector<FocusItem> lay = {{1, 10, 10, 30, 30, true, 0}, {2, 60, 12, 80, 32, true, 2}, {3, 10, 60, 30, 80, true, 0}, {4, 60, 62, 80, 82, true, 2}, {5, 40, 11, 50, 31, true, 1}};
  std::vector<uint32_t> li;
  for (size_t i : a11y::targetOrder(lay)) li.push_back(lay[i].id);
  expect((li == std::vector<uint32_t>{2, 4, 5, 1, 3}), "K-476: a window in front is read whole before what is behind it");
  std::vector<uint32_t> t;
  for (size_t i : a11y::targetOrder(it)) t.push_back(it[i].id);
  expect((t == std::vector<uint32_t>{4, 5, 7}), "A4: K-476's pick order is the same order, targetable controls only");
  // ties keep the drawing order
  std::vector<FocusItem> same = {{9, 0, 0, 10, 10, false}, {8, 0, 0, 10, 10, false}};
  const auto o = a11y::focusOrder(same);
  expect(o.size() == 2 && same[o[0]].id == 9, "A4: identical rectangles keep the drawing order");
  expect(a11y::focusOrder({}).empty(), "A4: an empty pane has no order");
  // Tab and Shift+Tab
  const auto ord = a11y::focusOrder(it);
  expect(a11y::nextInOrder(it, ord, 2, +1) == 3 && a11y::nextInOrder(it, ord, 7, +1) == 2, "A4: Tab moves on and wraps to the first");
  expect(a11y::nextInOrder(it, ord, 2, -1) == 7 && a11y::nextInOrder(it, ord, 4, -1) == 1, "A4: Shift+Tab moves back and wraps");
  expect(a11y::nextInOrder(it, ord, 999, +1) == 2 && a11y::nextInOrder(it, ord, 999, -1) == 7, "A4: from nothing, Tab starts first, Shift+Tab last");
  expect(a11y::nextInOrder(it, {}, 2, +1) == 0, "A4: no controls: nothing to focus");
}

void panes() {
  // Studio: the plan's order (toolbar, browser, rack, playlist, piano roll, mixer, plugins)
  const std::vector<std::string> names = {"Mixer", "Piano roll", "Plugin: Trio", "Playlist", "Browser", "Channel rack", "##Tooltip_00"};
  const std::vector<std::string> regions = {"studio.mixer", "studio.main", "", "studio.main", "studio.browser", "", ""};
  std::vector<int> ranks;
  for (size_t i = 0; i < names.size(); ++i) ranks.push_back(a11y::paneRank(false, names[i], regions[i]));
  expect(ranks[6] == -1, "A4: a tooltip is no pane");
  expect(a11y::paneRank(false, "##topbar", "") == 0 && a11y::paneRank(true, "##topbar", "") == 0, "A4: the top bar is the first pane");
  expect(a11y::paneRank(false, "##status", "") == -1 && a11y::paneRank(false, "##notifications", "") == -1, "A4: bars and cards are no panes");
  std::vector<std::string> cycle;
  int cur = -1;
  for (int k = 0; k < 7; ++k) {
    cur = a11y::nextPane(ranks, cur, +1);
    cycle.push_back(names[static_cast<size_t>(cur)]);
  }
  expect((cycle == std::vector<std::string>{"Browser", "Channel rack", "Playlist", "Piano roll", "Mixer", "Plugin: Trio", "Browser"}),
         "A4: Studio panes cycle browser, rack, playlist, piano roll, mixer, plugins, and wrap");
  expect(names[static_cast<size_t>(a11y::nextPane(ranks, -1, -1))] == "Plugin: Trio", "A4: Shift cycles from the last pane");
  // Tracker: header, pages, side, lower
  const std::vector<std::string> tr = {"lower", "side", "header", "pages"};
  std::vector<int> trk = {a11y::paneRank(true, "X", "tracker.lower"), a11y::paneRank(true, "Y", "tracker.side"),
                          a11y::paneRank(true, "Z", "tracker.header"), a11y::paneRank(true, "W", "tracker.pages")};
  std::vector<std::string> tc;
  cur = -1;
  for (int k = 0; k < 4; ++k) cur = a11y::nextPane(trk, cur, +1), tc.push_back(tr[static_cast<size_t>(cur)]);
  expect((tc == std::vector<std::string>{"header", "pages", "side", "lower"}), "A4: Tracker panes cycle header, pages, side, lower");
  expect(a11y::nextPane({-1, -1}, -1, +1) == -1, "A4: no panes: nothing to cycle");
}

void knobKeys() {
  using K = a11y::StepKey;
  expect(near(a11y::stepValue(0.5, K::Up, 0.01, false, 0.2), 0.51), "A4: Up is one fine step");
  expect(near(a11y::stepValue(0.5, K::Down, 0.01, true, 0.2), 0.40), "A4: Shift+Down is ten fine steps");
  expect(near(a11y::stepValue(0.5, K::PageUp, 0.01, false, 0.2), 0.6), "A4: Page Up is a tenth of the range");
  expect(near(a11y::stepValue(0.05, K::PageDown, 0.01, false, 0.2), 0.0), "A4: Page Down clamps at the minimum");
  expect(a11y::stepValue(0.5, K::Home, 0.01, false, 0.2) == 0.0 && a11y::stepValue(0.5, K::End, 0.01, false, 0.2) == 1.0,
         "A4: Home and End go to the ends");
  expect(near(a11y::stepValue(0.9, K::Reset, 0.01, false, 0.2), 0.2), "A4: Delete resets to the default");
  expect(near(a11y::stepValue(0.5, K::Up, 0.0, false, 0.2), 0.51), "A4: no step size: 1/100 of the range");
  expect(near(a11y::stepValue(0.5, K::Up, 0.25, false, 0.2), 0.75), "A4: a stepped control moves one of its own steps");
  expect(std::isfinite(a11y::stepValue(NAN, K::Up, NAN, true, NAN)), "A4: non-finite input stays finite");
}

// The focus ring keeps 2 design px from every neighbouring control and from its region's edge, at 100% and 200%:
// the rack's pan knob beside the volume knob (14 px knobs, 4 px apart), the Swing knob beside its label.
void ringClearance() {
  for (float s : {1.0f, 2.0f}) {
    const float k = 14.0f * s, t = 2.0f * s, gap = 2.0f * s;
    // pan knob at (100, 50), radius k; the volume knob's item 4 px (design) to its right; the row's top 4 px above
    const float cx = 100 * s, cy = 50 * s;
    const FocusItem vol{2, cx + k + 4 * s, cy - k, cx + 3 * k + 4 * s, cy + k, false};
    const FocusItem label{3, cx - k - 30 * s, cy - 6 * s, cx - k - 3 * s, cy + 6 * s, false};
    const FocusItem clip{0, cx - 60 * s, cy - k - 4 * s, cx + 80 * s, cy + 60 * s, false};
    const float want = k + t + 2 * s;  // the old ring: outside the arc
    const float r = a11y::focusRingRadius(cx, cy, want, k + 1 * s, k - t, t, gap, {vol, label}, clip);
    char n[128];
    std::snprintf(n, sizeof n, "A4: the ring keeps 2 px from the next knob at %.0f%% (gap %.1f)", static_cast<double>(s * 100),
                  static_cast<double>(a11y::ringGap(cx, cy, r, t, vol)));
    expect(a11y::ringGap(cx, cy, r, t, vol) >= gap - 1e-3f, n);
    std::snprintf(n, sizeof n, "A4: the ring keeps 2 px from a label at %.0f%%", static_cast<double>(s * 100));
    expect(a11y::ringGap(cx, cy, r, t, label) >= gap - 1e-3f, n);
    const float topGap = (cy - clip.y0) - (r + t * 0.5f);
    std::snprintf(n, sizeof n, "A4: the ring stays 2 px inside its region's edge at %.0f%% (gap %.1f)", static_cast<double>(s * 100),
                  static_cast<double>(topGap));
    expect(topGap >= gap - 1e-3f, n);
    // with room all round, the ring is the wanted one
    const float free = a11y::focusRingRadius(cx, cy, want, k + 1 * s, k - t, t, gap, {}, FocusItem{0, 0, 0, 1000 * s, 1000 * s, false});
    std::snprintf(n, sizeof n, "A4: with room the ring is the full one at %.0f%%", static_cast<double>(s * 100));
    expect(free == want, n);
  }
}

// K-637: a hint too long for its line loses whole parts, the way out last but one.
void hintParts() {
  std::string h = "Arrows: adjust (Shift: finer, slower), Page Up: coarse, Home / End: the limits, Tab: next, Esc: leave";
  const char* want[] = {"Arrows: adjust (Shift: finer, slower), Page Up: coarse, Tab: next, Esc: leave", "Arrows: adjust (Shift: finer, slower), Tab: next, Esc: leave",
                        "Arrows: adjust (Shift: finer, slower), Esc: leave", "Arrows: adjust (Shift: finer, slower)", ""};
  for (const char* w : want) {
    h = a11y::dropHintPart(h);
    expect(h == w, ("K-637: the hint loses a whole part: \"" + h + "\"").c_str());
  }
  expect(a11y::dropHintPart("A: a\xE3\x80\x81" "B: b\xE3\x80\x81" "C: c") == "A: a\xE3\x80\x81" "C: c", "K-637: Japanese commas part it too");
}

}  // namespace

int main() {
  hintParts();
  ringClearance();
  readingOrder();
  panes();
  knobKeys();
  return finish();
}
