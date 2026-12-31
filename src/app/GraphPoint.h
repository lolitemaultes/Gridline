// Gridline - K-538: the maths shared by graphs whose points are dragged and whose live dot rides the
// drawn line. Header-only, no ImGui state: the unit tests (tests/packs/test_graphpoint.cpp) call it.
//
//  * polylineYAt: the drawn line's y at x (the polyline exactly as drawn, linear between vertices), so a
//    dot can be checked against, or placed on, the line it rides.
//  * polylineDist: a point's distance to the drawn line (the dot check where the line is steep).
//  * DragAnchor: a drag that keeps the grab offset and maps the pointer absolutely (value at the press +
//    pointer travel since the press, never per-frame deltas), so the dragged point stays under the pointer
//    whatever the clamps did on the way and whatever the parameter's step swallowed.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>
#include "../core/ClampSafe.h"

namespace gl::graphpt {

// K-536: the top left (outX, outY) of a w x h read-out box beside the pointer (mx, my) inside the graph x0,y0..x1,y1:
// right of and below the pointer, on its other side where that would leave the graph, then moved in as far as needed.
// A box larger than the graph starts at the graph's top left. Whole pixels.
inline void boxBeside(float mx, float my, float w, float h, float x0, float y0, float x1, float y1, float& outX, float& outY) {
  constexpr float kDx = 16.0f, kDy = 12.0f, kIn = 2.0f;  // clear of the arrow pointer; inside the graph's border
  float x = mx + kDx, y = my + kDy;
  if (x + w > x1 - kIn) x = mx - 8.0f - w;
  if (y + h > y1 - kIn) y = my - 8.0f - h;
  outX = std::ceil(std::max(x0 + kIn, std::min(x, x1 - kIn - w)));
  outY = std::ceil(std::max(y0 + kIn, std::min(y, y1 - kIn - h)));
}

// The polyline's y at x (vertices in x order, either direction); `fallback` when it is empty. Outside
// its x range: the nearer end's y.
template <class V>
inline float polylineYAt(const V* p, int n, float x, float fallback) {
  if (!p || n <= 0) return fallback;
  if (n == 1) return p[0].y;
  const bool up = p[n - 1].x >= p[0].x;
  auto before = [&](float a, float b) { return up ? a <= b : a >= b; };
  if (before(x, p[0].x)) return p[0].y;
  if (before(p[n - 1].x, x)) return p[n - 1].y;
  int lo = 0, hi = n - 1;  // p[lo].x <= x <= p[hi].x (in the line's direction)
  while (hi - lo > 1) {
    const int mid = (lo + hi) / 2;
    if (before(p[mid].x, x)) lo = mid; else hi = mid;
  }
  const float dx = p[hi].x - p[lo].x;
  if (std::fabs(dx) < 1e-6f) return p[hi].y;
  const float f = (x - p[lo].x) / dx;
  return p[lo].y + (p[hi].y - p[lo].y) * f;
}

// The distance from (x, y) to the polyline as drawn (its nearest segment); a large value when it is empty.
// A dot rides a line when this is under a pixel: unlike the y gap at the dot's x, it holds where the line
// is near-vertical (an attack or a wrap drawn across one pixel), where a fraction of a pixel across moves y a lot.
template <class V>
inline float polylineDist(const V* p, int n, float x, float y) {
  if (!p || n <= 0) return 1e30f;
  float best = std::hypot(p[0].x - x, p[0].y - y);
  for (int i = 0; i + 1 < n; ++i) {
    const float ax = p[i].x, ay = p[i].y, dx = p[i + 1].x - ax, dy = p[i + 1].y - ay;
    const float l2 = dx * dx + dy * dy;
    const float f = l2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    best = std::min(best, std::hypot(ax + dx * f - x, ay + dy * f - y));
  }
  return best;
}

// One axis of a dragged value that follows the pointer: begin() at the press with the value and the
// pointer; at(pointer) is the value the pointer now asks for: the value at the press plus the pointer's
// travel since then times `perPx` (value per pixel, negative for an axis drawn upwards), clamped. A change
// of `perPx` mid-drag (Shift for fine) re-anchors at the current value, so nothing jumps.
struct DragAnchor {
  double v0 = 0, m0 = 0, scale = 0;
  bool on = false;
  void begin(double value, double pointer, double perPx) { v0 = value, m0 = pointer, scale = perPx, on = true; }
  double at(double pointer, double perPx, double lo, double hi) {
    if (!on) begin(gl::clampSafe(v0, lo, hi), pointer, perPx);
    if (perPx != scale) {  // re-anchor where it is now
      v0 = gl::clampSafe(v0 + (pointer - m0) * scale, lo, hi);
      m0 = pointer, scale = perPx;
    }
    return gl::clampSafe(v0 + (pointer - m0) * scale, lo, hi);
  }
  void end() { on = false; }
};

// Sorts `v` (stably, by `less`) and returns where element `idx` went (-1 stays -1): a point dragged past
// its neighbour stays the dragged one after the list is put back in order.
template <class T, class Less>
inline int sortKeeping(std::vector<T>& v, int idx, Less less) {
  std::vector<size_t> order(v.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return less(v[a], v[b]); });
  std::vector<T> out;
  out.reserve(v.size());
  int at = -1;
  for (size_t k = 0; k < order.size(); ++k) {
    if (idx >= 0 && order[k] == static_cast<size_t>(idx)) at = static_cast<int>(k);
    out.push_back(v[order[k]]);
  }
  v.swap(out);
  return at;
}

}  // namespace gl::graphpt
