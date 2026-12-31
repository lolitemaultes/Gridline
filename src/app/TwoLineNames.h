// Gridline - K-619: the measures and the closed names of the two-line field (TwoLineField.h). No drawing and no app
// state, so the test measures every name of the modulation lists with the app's own font.
#pragma once
#include <string>

namespace gl::twoline {

// Design px. A line: 8 before its name, the name, 8, a 7 wide list arrow, 8. The approved drawing's 11 px text is 13 here: a
// font size in the app counts from the highest to the lowest point of the face, 1.21 times the size a drawing gives.
inline constexpr float kPad = 8.0f, kArrow = 7.0f, kText = 13.0f, kLeast = 34.0f;
inline constexpr float kAround = kPad * 3.0f + kArrow;
// The field's width for a name `nameW` wide, and the room a field `w` wide has for one.
constexpr float widthFor(float nameW) { return nameW + kAround; }
constexpr float roomIn(float w) { return w - kAround; }
// The two lines' boxes: one above the other, 1 px between them for the dividing line.
constexpr float lineH(float h) { return (h - 1.0f) * 0.5f; }
constexpr float lineY(float h, int line) { return line ? lineH(h) + 1.0f : 0.0f; }

// Names too long for a closed field, with the words it shows instead (user 2026-12-22: the open list, the hint and the screen
// reader keep the full name). Every other name is shown as it is.
inline std::string closedName(const std::string& full) {
  static constexpr struct { const char* full; const char* closed; } kNames[] = {
      {"FX 1 flanger invert feedback", "FX 1 invert feedback"},
      {"FX 2 flanger invert feedback", "FX 2 invert feedback"},
      {"Restart envelopes on release", "Restart on release"},
  };
  for (const auto& n : kNames)
    if (full == n.full) return n.closed;
  return full;
}

}  // namespace gl::twoline
