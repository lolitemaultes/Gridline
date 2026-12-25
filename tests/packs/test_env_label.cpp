// Gridline - K-539 (user 2026-12-21): the name of an envelope's sustain point is clear of the curve and of the point.
// Alloy drew it through its falling curve and against the point, Halftone against the point.
#include <string>
#include <vector>
#include "../../src/packs/models/env_label.h"
#include "../Check.h"

using namespace gl::packs::models;

int main() {
  constexpr float X0 = 10, Y0 = 20, X1 = 410, Y1 = 110, W = 41, H = 11, R = 5;
  struct Case {
    const char* name;
    float px, py;                       // the sustain point
    std::vector<std::pair<float, float>> pts;  // the curve
  };
  const std::vector<Case> cases = {
      {"point at the top, a slow fall", 210, 20, {{10, 110}, {14, 20}, {210, 20}, {360, 110}, {410, 110}}},
      {"point at the top, a steep fall", 210, 20, {{10, 110}, {14, 20}, {210, 20}, {222, 110}, {410, 110}}},
      {"flat along the top", 210, 20, {{10, 20}, {410, 20}}},
      {"flat in the middle", 210, 65, {{10, 65}, {410, 65}}},
      {"flat along the bottom", 210, 110, {{10, 110}, {410, 110}}},
      {"a steep rise to the point", 210, 20, {{10, 110}, {200, 110}, {210, 20}, {410, 20}}},
      {"point near the right edge", 400, 40, {{10, 20}, {400, 40}, {410, 110}}},
      {"point at the left edge", 10, 60, {{10, 60}, {60, 20}, {410, 110}}},
  };
  for (const Case& c : cases) {
    std::vector<float> xs, ys;
    for (const auto& p : c.pts) xs.push_back(p.first), ys.push_back(p.second);
    const int n = static_cast<int>(xs.size());
    const LabelSpot s = labelSpot(c.px, c.py, R, W, H, 4, 3, X0, Y0, X1, Y1, xs.data(), ys.data(), n);
    // measured here again, the curve sampled each quarter px
    float d = 1e9f;
    for (size_t i = 0; i + 1 < xs.size(); ++i)
      for (int k = 0; k <= 2000; ++k) {
        const float t = static_cast<float>(k) / 2000.0f, x = xs[i] + (xs[i + 1] - xs[i]) * t, y = ys[i] + (ys[i + 1] - ys[i]) * t;
        d = std::min(d, std::hypot(std::max({s.x - x, 0.0f, x - s.x - W}), std::max({s.y - y, 0.0f, y - s.y - H})));
      }
    const float ring = std::hypot(std::max({s.x - c.px, 0.0f, c.px - s.x - W}), std::max({s.y - c.py, 0.0f, c.py - s.y - H})) - R;
    const std::string n0 = c.name;
    expect(d >= 2.9f, (n0 + ": clear of the curve (" + std::to_string(d) + " px)").c_str());
    expect(ring >= 2.9f, (n0 + ": clear of the point (" + std::to_string(ring) + " px)").c_str());
    expect(s.x >= X0 && s.x + W <= X1 && s.y >= Y0 - 1 && s.y + H <= Y1, (n0 + ": inside the plot").c_str());
    const float side = s.x > c.px ? s.x - c.px : c.px - s.x - W;
    expect(side >= 3.9f && side <= 4.1f, (n0 + ": beside the marker line").c_str());
  }
  return finish();
}
