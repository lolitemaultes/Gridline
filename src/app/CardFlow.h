// Gridline — K-522: the channel window's pages (Misc, Envelope) as cards on one grid. A card is a section:
// its header, then its controls on 64 px knob cells (the name over the knob, its value under it), toggles and
// lists in rows of their own under the knobs. Cards flow into rows in order, as many to a row as the page's
// width holds, 8 px apart; a row's cards share one height and one header baseline, its last card reaches the
// page's right edge. Every row, header and control starts on a whole logical px.
#pragma once
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/PluginInfo.h"

namespace gl {
class App;
}

namespace gl::cards {

constexpr float kCell = 64, kKnobBlock = 60, kGap = 8, kPadX = 16, kPadTop = 12, kPadBottom = 16;
constexpr float kKnobR = 14, kKnobOff = 16, kValueOff = 48;  // in a cell: the knob's radius, its top and the value's, from the name's
constexpr float kListW = 4 * kCell - kGap;                     // a list (its name in its preview)

struct Metrics {
  float fh = 0;     // a control row's height (the frame height, whole px)
  float headH = 0;  // a header's line (ui::Label's face, whole px)
};
Metrics metrics(App& a);
// The fewest cells that hold a toggle's (translated) label, less the gap.
float toggleWidth(const char* label);
// The toggles of one row share one width: the widest label's.
float toggleRowWidth(std::initializer_list<const char*> labels);
// The page's width: `width` on the 8 px grid, at least `minContent` plus a card's padding.
float pageWidth(float width, float minContent);

struct Card {
  const char* title = "";
  float minW = 0;      // the content's narrowest width
  bool ownRow = false;  // starts a row of its own
  std::function<float(float innerW)> contentH;  // the content's height at this inner width
  // (set by layout)
  ImVec2 at, c0;  // the card's top-left, its content's top-left
  float w = 0, h = 0;
};
// Flows the cards into rows from `o` across `W`; returns the bottom of the last row.
float layout(std::vector<Card>& cards, ImVec2 o, float W, const Metrics& m);
// The cards' faces and headers (and, while the page probe runs, their boxes).
void draw(const std::vector<Card>& cards);

// A knob cell at `at` (its top-left): the name over the knob, the knob, its value under it, centred in the
// 64 px cell. `name` is shown (its tooltip the full `d.name` when they differ). Returns true while changed.
bool knobCell(App& a, const char* key, ImVec2 at, double& v, const ParamDesc& d, bool bipolar, const std::string& value, bool* released,
              const char* name = nullptr);

}  // namespace gl::cards
