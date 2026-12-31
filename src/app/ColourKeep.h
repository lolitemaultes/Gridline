// Gridline - K-598: the places in a plugin editor that have colours of their own, noted for the hue test.
//
// An editor draws in one accent, its family's (theme::familyAccent). What is allowed another colour says so where it is
// drawn: keep(p0, p1, "meter"). tools/colour_rule.py counts every other hue. The kinds everyone may use: "meter", "power"
// (a green power button), "warning" (clip, over, record) and "mute" (red, and only while something is muted: its badge, its
// caption, the lit Mute button). Every other kind ("partner", "band 3", "macro 1", ...) also
// needs a row for the plugin, with its reason, in tests/colour_allow.tsv; a row more is the user's decision.
//
// Nothing is noted outside the colour log (ColourLog.h). UI thread; header only, so the plugins need no more than this.
#pragma once
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl::colourlog {

struct Kept {
  ImVec2 p0, p1;  // screen px
  std::string what;
};
inline std::vector<Kept>* gKept = nullptr;  // set by the colour log while an editor draws

inline void keep(ImVec2 p0, ImVec2 p1, const char* what) {
  if (gKept) gKept->push_back({p0, p1, what});
}
// "macro 1": a kind with a number (from 1).
inline void keep(ImVec2 p0, ImVec2 p1, const char* what, int number) {
  if (gKept) gKept->push_back({p0, p1, std::string(what) + " " + std::to_string(number)});
}

}  // namespace gl::colourlog
