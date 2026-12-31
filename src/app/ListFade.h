// Gridline - a list that scrolls on below its body: a soft fade over its last `h` px in the list's own ground colour,
// so a row cut by the body's bottom edge reads as "more below", not as a row cut through its words (coordinator 12-18,
// first in Plasma's Library Sounds list; plasma_list_edge_app checks it there).
// Draw it after the rows, inside the list's clip, and only while rows go on below the visible part. Decide that from
// the rows' own height (rows * rowH - scrollY > visible height), not ImGui's ScrollMaxY, which is still 0 on a list's
// first frame. Stop x1 before a scrollbar. A gradient (transparent top) is not an opaque fill over the words for the
// layout audit's "covered" rule.
#pragma once
#include "../../third_party/imgui/imgui.h"

namespace gl::ui {

inline void listBottomFade(ImDrawList* dl, float x0, float y1, float x1, float h, ImU32 ground) {
  const ImU32 clear = ground & ~IM_COL32_A_MASK, solid = ground | IM_COL32_A_MASK;
  dl->AddRectFilledMultiColor(ImVec2(x0, y1 - h), ImVec2(x1, y1), clear, clear, solid, solid);
}

// The same over the list's first `h` px, once it is scrolled down (rows go on above the visible part).
inline void listTopFade(ImDrawList* dl, float x0, float y0, float x1, float h, ImU32 ground) {
  const ImU32 clear = ground & ~IM_COL32_A_MASK, solid = ground | IM_COL32_A_MASK;
  dl->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, y0 + h), solid, solid, clear, clear);
}

}  // namespace gl::ui
