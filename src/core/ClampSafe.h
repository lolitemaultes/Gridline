// Gridline - Q-16: std::clamp with bounds that may cross. std::clamp(v, lo, hi) needs lo <= hi (it is
// undefined otherwise, and hardened standard libraries abort). clampSafe gives the same result whenever
// lo <= hi, and lo when hi < lo (a panel too small for its content keeps it at its start edge). A NaN
// value passes through; a NaN bound never compares, so the value passes too. One compare more than
// std::clamp, no allocation: safe on the audio thread. tests/test_q16_clamp_audit.cpp keeps std::clamp
// with computed bounds out of src/.
#pragma once

namespace gl {

template <class T>
constexpr T clampSafe(T v, T lo, T hi) noexcept {
  if (hi < lo) return lo;
  return v < lo ? lo : (hi < v ? hi : v);
}

}  // namespace gl
