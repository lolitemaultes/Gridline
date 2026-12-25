// Gridline - K-535: a dot riding a plot's line (an LFO's position, a meter's reading) keeps its centre at least its
// radius inside the plot, as K-538's dots do: at the wrap (phase 0 or 1) it no longer hangs half outside. Its y is the
// line's at that x (the caller reads the line there), so it still rides the line.
#pragma once
#include "../core/ClampSafe.h"

namespace gl::plotdot {

// The dot's x for `frac` (0..1) of the plot x0..x1, its centre at least `r` inside (the middle on a plot under 2r).
inline float x(float x0, float x1, double frac, float r) {
  if (x1 - x0 < 2 * r) return (x0 + x1) * 0.5f;
  return gl::clampSafe(x0 + (x1 - x0) * static_cast<float>(frac), x0 + r, x1 - r);
}
// The fraction of the plot at that x (to read the line there).
inline double fracAt(float x0, float x1, float px) { return x1 > x0 ? static_cast<double>((px - x0) / (x1 - x0)) : 0.5; }

}  // namespace gl::plotdot
