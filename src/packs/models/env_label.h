// Gridline - K-539 (user 2026-12-21): where an envelope graph writes the name of its sustain point: beside the point's
// marker line, clear of the curve and of the point, on a flat curve as on a steep one. Pure geometry (screen px).
#pragma once
#include <algorithm>
#include <cmath>

namespace gl::packs::models {

struct LabelSpot {
  float x = 0, y = 0;   // the text's top left
  float clear = 0;      // the least distance from its box to the curve or the point's ring (0: they touch)
};

// The least distance from the box x0..x1, y0..y1 to the polyline xs, ys (n points).
inline float boxToLine(float x0, float y0, float x1, float y1, const float* xs, const float* ys, int n) {
  float best = 1e9f;
  for (int i = 0; i + 1 < n; ++i) {
    // sampled every half px along the longer axis: the curve's own points are at most a few px apart
    const float dx = xs[i + 1] - xs[i], dy = ys[i + 1] - ys[i];
    const int k = std::clamp(static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)) * 2.0f)), 1, 4000);
    for (int j = 0; j <= k; ++j) {
      const float t = static_cast<float>(j) / static_cast<float>(k), x = xs[i] + dx * t, y = ys[i] + dy * t;
      best = std::min(best, std::hypot(std::max({x0 - x, 0.0f, x - x1}), std::max({y0 - y, 0.0f, y - y1})));
    }
  }
  return best;
}

inline float labelClearance(float x, float y, float w, float h, float px, float py, float ring, const float* xs, const float* ys, int n) {
  const float d = std::hypot(std::max({x - px, 0.0f, px - (x + w)}), std::max({y - py, 0.0f, py - (y + h)})) - ring;
  return std::max(0.0f, std::min(d, boxToLine(x, y, x + w, y + h, xs, ys, n)));
}

// The spot of a w x h text for the point at px, py (its ring's radius `ring`) in the plot gx0..gx1, gy0..gy1: `gap` px
// from the marker line, the highest place with `need` px of clearance, right of the line first, else left of it; the
// clearest place when there is none.
inline LabelSpot labelSpot(float px, float py, float ring, float w, float h, float gap, float need, float gx0, float gy0, float gx1, float gy1,
                           const float* xs, const float* ys, int n) {
  LabelSpot best{px + gap, gy0, 0.0f};
  for (const float x : {px + gap, px - gap - w}) {
    if (x < gx0 || x + w > gx1) continue;
    for (float y = gy0; y + h <= gy1; y += 1.0f) {
      const float c = labelClearance(x, y, w, h, px, py, ring, xs, ys, n);
      if (c >= need) return {x, y, c};
      if (c > best.clear) best = {x, y, c};
    }
  }
  return best;
}

}  // namespace gl::packs::models
