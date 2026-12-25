// Gridline - GSF G1 (K-530): controls bound to a value (core/GsfBinding.h). One call draws the control, names it on
// its GSF path (help, MCP, the crash log and the audits read it), tags its help type, shows its hint, writes the
// value as one undo step, and, bound to a document parameter, opens the parameter's menu on right-click (automation,
// Modulate, MIDI learn, links). The looks are K-542's: the segmented track, the [Off | On] pair, the power switch.
//   gsf::choice  - a Choice (or Toggle) parameter as one segmented track;
//   gsf::toggle  - an on/off as an [Off | On] pair (or, with no room for words, the power switch);
//   gsf::lamp    - a read-only state lamp (never a switch: K-542).
// Caller-owned layout: every control takes its rectangle (gsf::Rect::at / Rect::cursor), so a Form, a Dusk Grid
// row or an ImGui cursor all place it the same way.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/GsfBinding.h"
#include "../core/Json.h"

namespace gl::gsf {

struct Rect {
  ImVec2 p0, p1;
  bool advance = false;  // made by cursor(): the control leaves the ImGui cursor past it
  static Rect at(float x, float y, float w, float h) { return {ImVec2(x, y), ImVec2(x + w, y + h), false}; }
  // At the ImGui cursor, `size` big; the control advances the cursor past it (as an item of that size).
  static Rect cursor(ImVec2 size);
  float w() const { return p1.x - p0.x; }
  float h() const { return p1.y - p0.y; }
};

enum State : uint32_t { Hover = 1, Active = 2, Focus = 4, Disabled = 8, On = 64 };
struct Result {
  bool changed = false;  // the value was written this frame (one undo step)
  uint32_t state = 0;    // State bits of the control (any segment)
};

struct ChoiceSpec {
  // Each segment's width in px; 0: its label's width plus frame padding. `fill`: the segments share the rectangle's
  // width equally (2 px gaps), the labels cut to fit.
  float segW = 0;
  bool fill = false;
  // Names: by default each segment is `<id>[#option:k]` (a parameter's segments are its parameter's path with
  // [#option:k]); byLabel names them by their (English) label, as the controls they replaced were named.
  bool byLabel = false;
  bool dimmed = false;              // the setting does not apply now (drawn disabled, still chooses)
  const char* who = "gsf::choice";  // the caller in the toggle draw-log
  bool inField = false;             // the caller has drawn the frame (one round a name and its choice): no track of its own
};
// The natural size of a choice (segment widths and gaps), for layout before drawing.
ImVec2 choiceSize(const Binding& b, const ChoiceSpec& s = {});
Result choice(const char* id, const Binding& b, Rect r, const ChoiceSpec& s = {});

// GSF G6 (K-530): a knob bound to a value. Bound to a document parameter it is the app's one parameter knob
// (ui::ParamKnob: drag, Shift fine, wheel, double-click reset, Alt+click type, the parameter menu, one undo step per
// gesture) with K-476's modulation layer: the quiet ring of its links at rest, stacked arcs on hover, and the drop
// target a dragged LFO, macro or controller output links on. Bound to UI state (Binding::ref) it is ui::Knob.
// The knob is centred in `r` (radius: the smaller half of the rectangle, at least the app's minimum knob).
struct KnobSpec {
  bool bipolar = false;
  const char* label = nullptr;  // drawn under the knob by the knob itself (nullptr: none)
};
Result knob(const char* id, const Binding& b, Rect r, const KnobSpec& s = {});

struct ToggleSpec {
  enum Kind : uint8_t { OnOff, Power } kind = OnOff;
  const char* what = nullptr;  // its spoken name "<what> on/off" (nullptr: the parameter's name)
  ImU32 accent = 0;            // the section's colour for On (0: the theme's accent)
  bool dimmed = false;         // the setting does not apply now (drawn disabled, still switches)
  const char* who = "gsf::toggle";
  bool inField = false;        // as ChoiceSpec's; On and Off only
};
Result toggle(const char* id, const Binding& b, Rect r, const ToggleSpec& s = {});

// A state lamp: lit while the value reads on (Binding::on), in `role` (0: the theme's LED green). It takes no click;
// it is named and hinted like any control ("<name>: On").
void lamp(const char* id, const Binding& b, Rect r, ImU32 role = 0);  // k542-led-exempt: gsf::lamp definition

// GSF G7 (K-530): the controls the frame just drawn bound, by GSF path ("<window scope>/<id>"), for the assistant
// bridge (MCP ui_controls / ui_set) and the dev input, which run between frames. Empty once a newer frame drew none
// (the window closed) and while GSF naming is off (the path needs it: gsf::live::request turns it on).
struct BoundControl {
  std::string path;
  Binding b;
  const char* kind;  // "choice", "toggle", "knob", "lamp" (read-only)
};
const std::vector<BoundControl>& boundControls();
const BoundControl* findBound(const std::string& path);

}  // namespace gl::gsf

namespace gl {
class App;
namespace gsf {
// dev (GSF G1 app test): "gsfdemo on|off" shows a small "GSF controls" window bound to real parameters (the first
// channel's first Choice plugin parameter, the master's mute three ways); "gsfdemo" prints its controls' rectangles,
// the values and the undo position.
void devDemoCommand(App& a, const std::string& arg, int frame);
void devDemoDraw(App& a);
// GSF G7: the assistant bridge's AppBridge::ui (core/Mcp.h): "list" and "set" over boundControls(). Each call keeps
// GSF naming on for the next seconds (the paths need it).
Json mcpUi(App& a, const std::string& action, const Json& args, std::string& err);
}  // namespace gsf
}  // namespace gl
