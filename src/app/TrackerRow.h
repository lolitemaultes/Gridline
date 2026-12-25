#pragma once
// Gridline - the Tracker's lists: the ground of the current row, one function for every list (K-640). In Dark a step
// lighter than the sunken well, as always. In Light that grey was all but the well's own (1.03:1), so the row is lit
// there: white with a little of the lit colour, the tint Light's lit buttons have. Its text reads better on it than on
// the grey before.
#include "Theme.h"

namespace gl::trackerview {
inline ImU32 rowSelected(const theme::Palette& p, float alpha = 0.95f) {
  return p.dark ? theme::withAlpha(p.surface600, alpha) : theme::mix(p.paper, p.hot | IM_COL32_A_MASK, 0.20f);
}
// The other rows of a selection of several: fainter than the current row.
inline ImU32 rowAlsoSelected(const theme::Palette& p) {
  return p.dark ? theme::withAlpha(p.surface600, 0.72f) : theme::withAlpha(rowSelected(p), 0.55f);
}
}  // namespace gl::trackerview
