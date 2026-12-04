// Gridline - 0.7.9: response curves on mapping rows (macro targets, LFO targets, controller links).
//
// Every row that maps a source onto a control shows its curve as a small picture: quiet at rest, lit
// when pointed at or open, with the source's position now as a dot on the curve. A click opens the
// curve popover: the curves as small pictures to pick from, then the chosen curve's setting (the step
// count, the bend: a slider or a drag on the large picture) or, for a drawn curve, the LFO board's own
// point editor (points with Line, Smooth and Step segments). Every edit goes through the caller's
// commit (one undo step; a drag is one step through its merge key), so collaborators get it too.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Song.h"

namespace gl {
class App;
}

namespace gl::curveui {

// Changes a link's curve and its settings.
using Edit = std::function<void(ModCurve&, CurveShape&)>;
// Applies an edit (an undo step; edits with the same non-zero merge key are one step until the next
// endGesture).
using Commit = std::function<void(const char* label, const Edit& fn, uint64_t mergeKey)>;

struct Options {
  bool formula = false;     // Formula is one of the curves (the caller edits its text)
  ImU32 colour = 0;         // the lit line (0: the accent)
  const char* place = "";   // dev: where the row is ("macro", "lfo", "lfoset", "remote", "link")
};

// The curve in [mn, mx]: calm (a quiet line and a small dot) or lit (the colour, a faint diagonal and
// fill, a larger dot). `input` 0..1 is the source now (< 0: no dot).
void preview(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ModCurve c, const CurveShape& s, double input, ImU32 colour, bool lit,
             bool tracker = false);
// A mapping row's curve control, `size` big at the cursor: the picture and the curve's name; a click
// opens the curve popover.
void chip(App& a, const char* id, uint64_t key, ModCurve c, const CurveShape& s, double input, ImVec2 size, const Commit& commit,
          const Options& o = {});
// The picture alone at `p` (a target list row); a click opens the same popover. True while hovered.
bool miniPreview(App& a, const char* id, uint64_t key, ModCurve c, const CurveShape& s, double input, ImVec2 p, ImVec2 size,
                 const Commit& commit, const Options& o = {});
// The popover's content: the curves to pick from, the chosen one's setting, the large picture or the
// drawn editor.
void body(App& a, uint64_t key, ModCurve c, const CurveShape& s, double input, const Commit& commit, const Options& o);
// Where a link's source is now (0..1, after the link's Invert): the macro, the LFO's output, the
// controller's output. -1 when not known.
double linkInput(App& a, const ModLink& l);
// The curves offered, in the picker's order.
const std::vector<ModCurve>& pickerOrder(bool formula);

// Dev: curve [links] - the rows and the open popover drawn last (screen places), and every link's curve.
void devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace gl::curveui
