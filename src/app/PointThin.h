// Gridline - which automation points are drawn where many lie on the same few pixels: the first in
// each cell of a few pixels. A curve of tens of thousands of points then costs what its outline does.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "../core/ClampSafe.h"

namespace gl {

class PointThin {
 public:
  void begin(float x0, float y0, float x1, float y1, float cell = 3.0f) {
    x0_ = x0, y0_ = y0, cell_ = cell;
    w_ = cells(x1 - x0), h_ = cells(y1 - y0);
    taken_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
  }
  // False when a point was already shown there. Positions outside the area count for its edge.
  bool show(float x, float y) {
    uint8_t& t = taken_[static_cast<size_t>(at(y - y0_, h_)) * static_cast<size_t>(w_) + static_cast<size_t>(at(x - x0_, w_))];
    if (t) return false;
    t = 1;
    return true;
  }

 private:
  int cells(float len) const { return 1 + static_cast<int>(std::clamp(len, 0.0f, 16384.0f) / cell_); }
  int at(float d, int n) const { return static_cast<int>(gl::clampSafe(d / cell_, 0.0f, static_cast<float>(n - 1))); }
  float x0_ = 0, y0_ = 0, cell_ = 3.0f;
  int w_ = 1, h_ = 1;
  std::vector<uint8_t> taken_ = {0};
};

}  // namespace gl
