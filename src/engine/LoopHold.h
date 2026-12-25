// Gridline - what a feedback loop gives back, held at a level (K-690, K-693, K-694).
// Some loops add up to more than the signal that feeds them and would grow without end. Up to 4 (+12 dB)
// nothing changes, to the bit; above, the value bends towards 8 (+18 dB) and stays there.
#pragma once
#include <cmath>

namespace gl::dsp {

inline double holdFeedback(double v) {
  const double a = std::fabs(v);
  if (a <= 4.0) return v;
  return std::copysign(4.0 + 4.0 * std::tanh((a - 4.0) * 0.25), v);
}

}  // namespace gl::dsp
