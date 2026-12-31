// Gridline - GSF G5 (K-530): the layout model of GSF editors, headless. A GSF editor lays its parts out wide (columns)
// when it is given 880 px or more and narrow (one column, the parts stacked in order) from 600 to 879 px; under 600 px
// it keeps the narrow layout at 600 px and the editor zoom (edzoom) scales it down, as every editor is scaled today.
// A 16 px band keeps a window dragged across 880 from flickering between the two. Geometry only (no ImGui): the
// part rectangles land on whole pixels, inside the body, and never overlap.
#pragma once
#include <string>
#include <vector>

namespace gl::gsf::layout {

enum class Size { Narrow, Wide };
struct Breakpoints {
  float wide = 880.0f;       // at or above: wide
  float narrow = 600.0f;     // under: narrow at this width, zoomed down by the caller
  float hysteresis = 16.0f;  // once wide, it stays wide down to wide - hysteresis
};
// The layout for `availW`, given the one shown last frame (`prev`).
Size pick(float availW, Size prev, const Breakpoints& bp = {});
const char* sizeName(Size s);  // "wide" | "narrow"

struct PartSpec {
  std::string id;
  float h = 0;     // the part's height (px)
  int column = 0;  // its column in the wide layout (0-based); narrow stacks every part in the order given
  float weight = 1.0f;  // the column's share of the width (the first part of a column sets it)
};
struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  float x1() const { return x + w; }
  float y1() const { return y + h; }
};
// The parts' boxes (in the order of `parts`), in body coordinates: width `bodyW` (at least the narrow width), `gap`
// px between parts and columns. Returns the body height used.
float place(const std::vector<PartSpec>& parts, Size s, float bodyW, float gap, std::vector<Box>& out, const Breakpoints& bp = {});

}  // namespace gl::gsf::layout
