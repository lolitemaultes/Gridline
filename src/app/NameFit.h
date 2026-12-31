// Gridline - K-525: a name in a narrow place (strip effect lists, small cards).
//
// The whole name when it fits; else its leading whole words when at least one fits ("Stereo Width" ->
// "Stereo"); else the name fading out over its last few pixels. Never a hard cut or an ellipsis after
// a few letters ("Paramet..."). The text is drawn at the size given (callers keep the app's small text
// size, theme::kFontLabel, as the floor).
#pragma once
#include <string>
#include "../../third_party/imgui/imgui.h"

namespace gl::namefit {

// The fade runs over the last kFadeW px of what is drawn (about three letters), down to kFadeFloor
// opacity at its end, so it reads as a fade at a glance (K-525 reviews: a 3 px fade, and later one that
// ended at 30 %, both read as a hard cut: "Parametr", "Compres").
inline constexpr float kFadeW = 20.0f;
inline constexpr float kFadeFloor = 0.08f;

// What would be drawn in maxW (faded: the end fades out).
std::string fit(ImFont* font, float size, const char* text, float maxW, bool* faded = nullptr, bool words = true);
// Draws it at pos (top-left of the line); returns the width the drawn text takes (at most maxW).
// words = false: never shorten to whole words (names that would read as another one: "Vocal double").
// minLetters > 0: when the name has to fade and fewer letters than that fit, nothing is drawn (no stub).
// strike (K-475 A2): a line through the name (a bypassed effect), drawn with the name so it fades with it: the same
// alpha ramp over the same last pixels, never solid past letters that have faded out.
float draw(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxW, ImU32 col, const char* text, bool words = true, int minLetters = 0,
           bool strike = false);
// Whether the name is drawn fading out at its end in maxW.
bool fades(ImFont* font, float size, float maxW, const char* text, bool words = true);
// Whether draw() with these arguments draws anything (false: the name would be a stub of fewer than
// minLetters letters).
bool shows(ImFont* font, float size, float maxW, const char* text, bool words = true, int minLetters = 0);

}  // namespace gl::namefit
