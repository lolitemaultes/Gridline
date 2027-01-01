// Gridline - synths pack: the span of a value field's bottom accent bar (K-544, sweep batch 3 review).
// A bipolar field fills from its zero point `z` to the value `vx` (screen px). At zero the span is empty: no stub is
// drawn (a 1 px stub at the centre ran under the right-aligned value's descenders and read as a tick through the text).
#pragma once
#include <algorithm>

namespace gl::packs::synths {

// Fills [*x0, *x1] with the bar's span and returns true when there is a bar to draw.
inline bool barSpan(float z, float vx, float* x0, float* x1) {
  *x0 = std::min(z, vx);
  *x1 = std::max(z, vx);
  return *x1 - *x0 >= 0.5f;
}

}  // namespace gl::packs::synths
