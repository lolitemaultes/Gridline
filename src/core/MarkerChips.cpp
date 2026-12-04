// Gridline - c080-hype-bugs: marker chip layout (see MarkerChips.h).
#include "MarkerChips.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace gl::markerchips {

std::vector<Chip> layout(const std::vector<Item>& items, float minW, float gap, float rightLimit) {
  std::vector<Chip> out(items.size());
  std::vector<size_t> idx(items.size());
  std::iota(idx.begin(), idx.end(), size_t{0});
  std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
    if (std::fabs(items[a].x - items[b].x) >= 0.5f) return items[a].x < items[b].x;
    return items[a].order < items[b].order;
  });
  int group = -1;
  for (size_t g0 = 0; g0 < idx.size();) {
    size_t g1 = g0 + 1;  // [g0, g1): one place
    while (g1 < idx.size() && std::fabs(items[idx[g1]].x - items[idx[g0]].x) < 0.5f) ++g1;
    ++group;
    const float x = items[idx[g0]].x;
    const float limit = g1 < idx.size() ? items[idx[g1]].x - gap : rightLimit;
    float cur = x;
    size_t last = idx[g0];
    for (size_t k = g0; k < g1; ++k) {
      const Item& it = items[idx[k]];
      Chip& c = out[idx[k]];
      c.group = group;
      c.groupSize = static_cast<int>(g1 - g0);
      if (k > g0 && cur + minW > limit) continue;  // no room left at this place: left out
      float w = it.want;
      if (cur + w > limit) {
        w = std::max(minW, limit - cur);
        c.cut = w < it.want;
      }
      c.x0 = cur;
      c.x1 = cur + w;
      c.shown = true;
      cur = c.x1 + gap;
      last = idx[k];
    }
    // The last chip of the place may reach on toward the next marker (never past the next place).
    if (Chip& c = out[last]; c.shown && items[last].extendTo > c.x1) c.x1 = std::max(c.x1, std::min(items[last].extendTo, limit));
    g0 = g1;
  }
  return out;
}

}  // namespace gl::markerchips
