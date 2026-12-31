// Gridline - GSF G5 (K-530): see GsfLayout.h.
#include "GsfLayout.h"
#include <algorithm>
#include <cmath>

namespace gl::gsf::layout {

Size pick(float availW, Size prev, const Breakpoints& bp) {
  if (!(availW == availW)) return prev;  // NaN: keep
  if (prev == Size::Wide) return availW >= bp.wide - bp.hysteresis ? Size::Wide : Size::Narrow;
  return availW >= bp.wide ? Size::Wide : Size::Narrow;
}

const char* sizeName(Size s) { return s == Size::Wide ? "wide" : "narrow"; }

float place(const std::vector<PartSpec>& parts, Size s, float bodyW, float gap, std::vector<Box>& out, const Breakpoints& bp) {
  out.assign(parts.size(), Box{});
  const float W = std::floor(std::max(bodyW, bp.narrow));
  gap = std::max(0.0f, std::round(gap));
  if (parts.empty()) return 0.0f;
  if (s == Size::Narrow) {
    float y = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
      out[i] = Box{0, y, W, std::round(std::max(0.0f, parts[i].h))};
      y += out[i].h + gap;
    }
    return y - gap;
  }
  // wide: columns by PartSpec::column, widths by the weight of each column's first part, whole px, the last column
  // taking the rounding remainder
  int cols = 0;
  for (const PartSpec& p : parts) cols = std::max(cols, std::max(0, p.column) + 1);
  std::vector<float> weight(static_cast<size_t>(cols), 0.0f);
  for (const PartSpec& p : parts) {
    float& w = weight[static_cast<size_t>(std::max(0, p.column))];
    if (w == 0.0f) w = std::max(0.05f, p.weight);
  }
  float total = 0;
  for (float& w : weight) total += (w == 0.0f ? (w = 1.0f) : w);
  const float inner = W - gap * static_cast<float>(cols - 1);
  std::vector<float> x(static_cast<size_t>(cols)), cw(static_cast<size_t>(cols));
  float at = 0;
  for (int c = 0; c < cols; ++c) {
    x[static_cast<size_t>(c)] = at;
    const float w = c + 1 == cols ? W - at : std::floor(inner * weight[static_cast<size_t>(c)] / total);
    cw[static_cast<size_t>(c)] = w;
    at += w + gap;
  }
  std::vector<float> y(static_cast<size_t>(cols), 0.0f);
  float used = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    const size_t c = static_cast<size_t>(std::max(0, parts[i].column));
    out[i] = Box{x[c], y[c], cw[c], std::round(std::max(0.0f, parts[i].h))};
    y[c] += out[i].h + gap;
    used = std::max(used, out[i].y1());
  }
  return used;
}

}  // namespace gl::gsf::layout
