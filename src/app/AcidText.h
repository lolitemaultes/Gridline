// Gridline — the Acid editor's texts that follow its parameters (K-535), kept free of ImGui so tests read them.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace gl::acidui {

// The header badge: the number of steps the sequencer plays (its Steps parameter, 1..16).
inline std::string stepsBadge(double steps) {
  const long n = std::lround(std::clamp(steps, 1.0, 16.0));
  return std::to_string(n) + (n == 1 ? " STEP" : " STEPS");
}

}  // namespace gl::acidui
