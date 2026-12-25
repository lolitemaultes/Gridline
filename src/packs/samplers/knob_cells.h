// Gridline - samplers pack: a row of knob cells (K-544, Q-16 de "Transponieren"; coordinator 12-17). Equal cells when
// the widest label fits one, so the knobs sit evenly; otherwise each cell as wide as its label needs, the room left
// shared equally among the cells (every label gap the same), so no label is clipped.
#pragma once
#include <algorithm>

namespace gl::packs::samplers {

// `need[i]`: label i's width plus its padding; fills `cx` (centres) and `cw` (widths) for n cells over [x0, x0 + w].
inline void knobCells(float x0, float w, const float* need, int n, float* cx, float* cw) {
  float sum = 0, widest = 0;
  for (int i = 0; i < n; ++i) sum += need[i], widest = std::max(widest, need[i]);
  if (widest * static_cast<float>(n) <= w) {  // equal cells: the knobs evenly spaced
    for (int i = 0; i < n; ++i) cw[i] = w / static_cast<float>(n), cx[i] = x0 + cw[i] * (static_cast<float>(i) + 0.5f);
    return;
  }
  const float extra = std::max(0.0f, w - sum) / static_cast<float>(std::max(1, n));
  float x = x0;
  for (int i = 0; i < n; ++i) {
    cw[i] = need[i] + extra;
    cx[i] = x + cw[i] * 0.5f;
    x += cw[i];
  }
}

}  // namespace gl::packs::samplers
