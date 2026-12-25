// Gridline - K-475 A4: the keyboard model's pure parts (tested in test_k475_keys): the reading order of
// the controls in a pane, the order of the panes, and how a key moves a knob or fader.
//
// focusOrder() is the one reading order of Gridline's controls. Tab and Shift+Tab walk it while control
// focus is on (Ctrl/Cmd+F6 chose a pane); K-476's keyboard pick ("Pick on screen") walks the same order
// filtered to the controls that can take a link. Nothing here is saved or synced.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::a11y {

// One focusable control as drawn this frame: its ImGui id and its rectangle (screen pixels).
struct FocusItem {
  uint32_t id = 0;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool targetable = false;  // K-476: the control can take a modulation link
  int layer = 0;            // K-476: 0 the docked panes; a floating window's place from the back (1..): in front, read first
};

// The reading order: rows top to bottom (an item starts a new row when its top is below the middle of
// the row's first item), each row left to right; ties keep the drawing order. Returns indices into
// `items`. Empty and inverted rectangles keep their place by their top-left corner. A higher `layer` (a window in
// front) comes whole before the ones behind it: two windows' rows never mix.
std::vector<size_t> focusOrder(const std::vector<FocusItem>& items);
// The same order with only the targetable items (K-476's keyboard pick).
std::vector<size_t> targetOrder(const std::vector<FocusItem>& items);
// The next (dir +1) or previous (dir -1) id after `current` in `order` (indices into `items`), wrapping
// round; the first (last) one when `current` is not in it; 0 when the order is empty.
uint32_t nextInOrder(const std::vector<FocusItem>& items, const std::vector<size_t>& order, uint32_t current, int dir);

// ---- panes ----
// The rank of a window as a pane in the cycling order of a layout (`tracker`: the Tracker; else Studio),
// from its stable window name and its layout region ("" for a floating window); -1 when it is no pane
// (a popup, a tooltip, an overlay, a "##" host window). Studio: top bar, browser, channel rack, playlist, piano roll, the
// other main-area windows, mixer, then floating windows (plugins). Tracker: top bar, header, pages,
// side, lower, then floating windows.
int paneRank(bool tracker, const std::string& stableName, const std::string& region);
// The next (dir +1) or previous pane after `current` among `ranks` (one per visible pane, the same
// index as their names), wrapping; the first when `current` < 0. -1 when there is none.
int nextPane(const std::vector<int>& ranks, int current, int dir);

// ---- the focus ring of a round control ----
// The radius of the ring (stroke `thickness`) round a round control centred at (cx, cy): `want` where it fits,
// else as large as keeps its outer edge `clearance` away from every `neighbours` rectangle and inside `clip`
// (x0, y0, x1, y1) by `clearance`; not below `tight` (just outside the face); when even that does not fit, an
// inset ring inside the face (`inset`). All in screen pixels (pass design px times the interface scale).
float focusRingRadius(float cx, float cy, float want, float tight, float inset, float thickness, float clearance,
                      const std::vector<FocusItem>& neighbours, const FocusItem& clip);
// The gap between a ring (centre, radius, stroke) and a rectangle: the distance from the ring's outer edge to it
// (negative when they overlap).
float ringGap(float cx, float cy, float radius, float thickness, const FocusItem& r);

// ---- knobs, faders and sliders by key ----
enum class StepKey : uint8_t { Up, Down, PageUp, PageDown, Home, End, Reset };
// The new normalised value (0..1) of a control at `norm` after one key: Up/Down a fine step (`fine`,
// one unit of the control's range in normalised terms; 1/100 when <= 0), with `coarse` ten of them;
// Page Up/Down a tenth of the range; Home/End the ends; Reset the default `defNorm`. Clamped to 0..1.
double stepValue(double norm, StepKey k, double fine, bool coarse, double defNorm);

// ---- the hint line's keys ----
// A key hint ("Arrows: adjust, Home / End: the limits, Tab: next control, Esc: leave") without one of its parts, for a line
// too narrow for all: the middle ones go first, from the back, then the one before the last, then the last, then the first
// ("" then). Parts end at a comma outside brackets (", ", or the full-width ones).
std::string dropHintPart(const std::string& hint);

}  // namespace gl::a11y
