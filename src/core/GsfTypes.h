// Gridline — K-482 H7: the control types help knows (HELP_PLAN §3.4). A library widget tags the element it draws with
// one of these (no allocation: a pointer into the table), and an element without a topic of its own still gets its
// type's "How to use" topic (type:<id>, help/types.gsfhelp). tools/help/check_help.py reads this table (help.type).
#pragma once
#include <cstddef>

namespace gl::gsf::types {

// The fixed list, in the order of HELP_PLAN §3.4. Keep check_help.py's reader in step: one "id" literal per entry
// between the two markers below.
inline constexpr const char* kTypes[] = {
    // gsf-types-begin
    "knob.unipolar", "knob.bipolar", "knob.stepped",
    "fader.volume", "fader.send",
    "slider",
    "button.push", "button.toggle", "button.icon", "button.segmented",
    "choice.dropdown", "choice.segmented", "choice.list",
    "field.number", "field.text", "field.search",
    "meter.peak", "meter.levelPeak", "meter.loudness",
    "lamp.led", "lamp.state",
    "pointEditor.envelope", "pointEditor.curve", "pointEditor.eq",
    "keyboard",
    "row.list", "row.tree", "row.menu", "row.check", "row.submenu",
    "canvas.playlist", "canvas.pianoRoll", "canvas.stepGrid",
    "pad",
    // gsf-types-end
};
inline constexpr size_t kTypeCount = sizeof kTypes / sizeof kTypes[0];

// The table's own pointer for `id` (compare pointers afterwards), or nullptr when it is not a known type.
const char* find(const char* id);

// The same at compile time: the library widgets tag their elements with these constants (the table's own
// pointers, so a tag costs no lookup and no allocation); a misspelt id fails to compile.
constexpr bool same(const char* a, const char* b) {
  while (*a && *a == *b) ++a, ++b;
  return *a == *b;
}
constexpr const char* known(const char* id) {
  for (const char* t : kTypes)
    if (same(t, id)) return t;
  return nullptr;
}
inline constexpr const char* kKnobUnipolar = known("knob.unipolar");
inline constexpr const char* kKnobBipolar = known("knob.bipolar");
inline constexpr const char* kKnobStepped = known("knob.stepped");
inline constexpr const char* kFaderVolume = known("fader.volume");
inline constexpr const char* kSlider = known("slider");
inline constexpr const char* kButtonPush = known("button.push");
inline constexpr const char* kButtonToggle = known("button.toggle");
inline constexpr const char* kButtonIcon = known("button.icon");
inline constexpr const char* kChoiceSegmented = known("choice.segmented");
inline constexpr const char* kChoiceDropdown = known("choice.dropdown");
static_assert(kKnobUnipolar && kKnobBipolar && kKnobStepped && kFaderVolume && kSlider && kButtonPush && kButtonToggle &&
                  kButtonIcon && kChoiceSegmented && kChoiceDropdown,
              "a widget type constant names no entry of kTypes");

}  // namespace gl::gsf::types
