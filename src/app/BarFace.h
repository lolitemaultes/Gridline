// Gridline - K-536 (user 2026-12-22: no underlines; 2026-12-23: no marks either): how a value field shows its level. One
// small rounded shape inside the field, set in from its edge like the lit cell of a joined row, with nothing else round
// it. The draw call only, the colour given, so the test reads it back; the editors use dusk::barField (DuskGridUi.h).
#pragma once
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui.h"

namespace gl::barface {

struct Geo {
  bool any = false;          // false: the value is at its zero point or less than 2 px from it (a stray line), nothing is drawn
  float lo = 0, hi = 0;      // the shape, on whole device pixels
  float y0 = 0, y1 = 0;
  float r = 0;               // its corner
  float s0 = 0, s1 = 0;      // the shape as drawn: wider than [lo, hi] when that is narrower than its two corners
};

// The level of a field [a, b] from `f0` (its zero point) to `f1` (its value), both 0..1. `r`: the field's corner; `k`:
// the editor's scale; `px`: device pixels per unit.
inline Geo geo(ImVec2 a, ImVec2 b, float r, float f0, float f1, float k, float px = 1.0f) {
  Geo g;
  px = std::max(1.0f, px);
  const auto grid = [px](float v) { return std::round(v * px) / px; };
  f0 = std::clamp(f0, 0.0f, 1.0f), f1 = std::clamp(f1, 0.0f, 1.0f);
  const float in = std::max(1.0f, std::round(2.0f * k * px)) / px;  // (segCell's inset)
  const float x0 = grid(a.x) + in, x1 = grid(b.x) - in;
  g.y0 = grid(a.y) + in, g.y1 = grid(b.y) - in;
  const float z = grid(x0 + (x1 - x0) * f0), v = grid(x0 + (x1 - x0) * f1);
  g.lo = std::min(z, v), g.hi = std::max(z, v);
  g.any = g.hi - g.lo >= 2.0f * k - 0.01f && g.y1 - g.y0 >= 4.0f;
  g.r = std::min(std::max(r - in, 2.0f * k), (g.y1 - g.y0) * 0.5f);
  // Narrower than two corners: the full shape stands at the zero point and is cut at the value, not squeezed to a dot.
  const float w = std::ceil(2.0f * g.r * px) / px;
  g.s0 = g.lo, g.s1 = g.hi;
  if (g.hi - g.lo < w) (v >= z ? g.s1 = g.lo + w : g.s0 = g.hi - w);
  return g;
}

inline void draw(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float f0, float f1, float k, ImU32 fill, float px = 1.0f) {
  const Geo g = geo(a, b, r, f0, f1, k, px);
  if (!g.any) return;
  const float soft = dl->_FringeScale;
  dl->_FringeScale = std::min(soft, 1.0f / std::max(1.0f, px));
  const bool cut = g.s1 - g.s0 > g.hi - g.lo;
  if (cut) dl->PushClipRect(ImVec2(g.lo, g.y0), ImVec2(g.hi, g.y1), true);
  dl->AddRectFilled(ImVec2(g.s0, g.y0), ImVec2(g.s1, g.y1), fill, g.r);
  if (cut) dl->PopClipRect();
  dl->_FringeScale = soft;
}

}  // namespace gl::barface
