// Gridline - Q-17 / K-535: an envelope editor's Step mode (Shuttle and the other step envelopes): a press paints a
// flat step in the cell under the pointer. A drag paints every cell from the last painted one to the pointer, each
// at the height on the straight line between them, so a fast drag (the pointer jumps several cells in one frame)
// leaves no gaps. Pure: no interface code, so it is unit tested (tests/test_k535_env_step.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include "MEnv.h"
#include "../core/ClampSafe.h"

namespace gl::menv {

// One flat step: points inside [x0, x1] removed, then a hold from x0 to just before x1 at height y.
template <int N>
void paintStepCell(Env<N>& e, double x0, double x1, float y) {
  for (int k = e.n - 1; k >= 0; --k)
    if (e.x[k] >= x0 - 1e-9 && e.x[k] <= x1 + 1e-9) e.erase(k);
  const int at = e.segmentAt(x0);
  e.insert(at, x0, y, 0.f, SingleCurve);
  e.insert(at + 1, x1 - 1e-6, y, 0.f, Hold);
}

// Paints the step at (x, y), with cells `cell` wide over 0..xMax. With `hasPrev`, every cell between the one last
// painted (prevX, prevY) and this one is painted too.
template <int N>
void paintStep(Env<N>& e, double cell, double xMax, double x, float y, bool hasPrev, double prevX, float prevY) {
  if (!(cell > 0) || !(xMax > 0)) return;
  const int last = std::max(0, static_cast<int>(std::ceil(xMax / cell - 1e-9)) - 1);
  auto cellOf = [&](double v) { return gl::clampSafe(static_cast<int>(std::floor(v / cell)), 0, last); };
  const int to = cellOf(x);
  const int from = hasPrev && std::isfinite(prevX) ? cellOf(prevX) : to;
  const int dir = to >= from ? 1 : -1;
  // The cells after the last painted one, up to this one: each at the line's height at its middle (this cell at y).
  for (int k = from == to ? to : from + dir;; k += dir) {
    float h = y;
    if (k != to) {
      const double mid = (k + 0.5) * cell, span = x - prevX;
      const double f = std::fabs(span) > 1e-12 ? std::clamp((mid - prevX) / span, 0.0, 1.0) : 1.0;
      h = static_cast<float>(prevY + (y - prevY) * f);
    }
    const double x0 = k * cell;
    paintStepCell(e, x0, std::min(xMax, x0 + cell), h);
    if (k == to) break;
  }
}

}  // namespace gl::menv
