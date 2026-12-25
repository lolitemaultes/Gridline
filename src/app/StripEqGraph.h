// Gridline - K-644: the Mixer equalizer's curve as points, and where a band's mark stands on it: on the drawn line itself,
// at the band's frequency (a shelf has only about half of its gain there, and bands near each other add up).
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "../engine/StripEq.h"
#include "../../third_party/imgui/imgui.h"

namespace gl::stripeq {

struct Graph {
  ImVec2 at;             // its upper left corner
  float w = 80, h = 88;  // 20 Hz to 20 kHz, -18 to +18 dB with 4 px free above and below
  float mid() const { return at.y + h * 0.5f; }
  float x(float hz) const { return at.x + static_cast<float>(std::log(static_cast<double>(std::clamp(hz, 20.0f, 20000.0f)) / 20.0) / std::log(1000.0)) * w; }
  float y(double db) const { return mid() - static_cast<float>(std::clamp(db, -18.0, 18.0) / 18.0) * (h * 0.5f - 4); }
};
inline std::vector<ImVec2> curve(const Graph& g, const StripEqSettings& s) {
  const int pts = std::max(16, static_cast<int>(g.w / 3));
  std::vector<ImVec2> line;
  line.reserve(static_cast<size_t>(pts) + 1);
  for (int i = 0; i <= pts; ++i) {
    const double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / pts);
    const double db = s.active() ? 20.0 * std::log10(std::max(1e-6, stripEqMagnitude(s, f, 48000.0))) : 0.0;
    line.push_back(ImVec2(g.at.x + g.w * static_cast<float>(i) / static_cast<float>(pts), g.y(db)));
  }
  return line;
}
// The line's height at `x`.
inline float yOn(const std::vector<ImVec2>& line, float x) {
  for (size_t i = 0; i + 1 < line.size(); ++i)
    if (x <= line[i + 1].x) {
      const float w = line[i + 1].x - line[i].x, t = w > 0 ? std::clamp((x - line[i].x) / w, 0.0f, 1.0f) : 0.0f;
      return line[i].y + (line[i + 1].y - line[i].y) * t;
    }
  return line.empty() ? 0.0f : line.back().y;
}

}  // namespace gl::stripeq
