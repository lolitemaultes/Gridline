// Gridline — K-560: how the music font's signs are baked: each at its exact size in device pixels, with its thin upright
// and level strokes on whole pixels (a sharp's two uprights are a pixel wide on a normal screen: between two pixels they
// are a grey smear). Only the picture of a sign is fitted, by less than a pixel; the font's data is not changed.
#pragma once
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl::signfont {

// A point of an outline in font units: the end of a line or curve, and the curve's own points.
struct Point {
  enum class Kind { Move, Line, Quad, Cubic } kind = Kind::Move;
  float x = 0, y = 0, cx = 0, cy = 0, cx1 = 0, cy1 = 0;
};
// Moves the strokes that are thinner than `most` onto whole pixels, along x and along y; `scale`: pixels per unit.
void fit(std::vector<Point>& outline, float scale, float most);

const ImFontLoader* loader();  // for ImFontConfig::FontLoader

}  // namespace gl::signfont
