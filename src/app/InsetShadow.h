// Gridline - K-536: the inner shadow of a recessed face (a field, a well, a button that is on). Light comes from above:
// a soft dark band under the top edge and a thin one down both sides, following the face's rounded corners. Each band is
// a mesh of nested outlines of the face's own shape: nothing is drawn outside the outline and no pixel is shaded twice by
// one band (strokes cut by a square clip left dark stubs in the corners, strokes pushed onto the outline dark dots).
// Pure Dear ImGui, so tests/test_k536_inset_shadow.cpp can draw it alone.
#pragma once
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"

namespace gl::look {

// `strength` 0..1. `closed`: the thin band runs along the bottom too (a light theme, where the lip below cannot be seen);
// not on a face narrower than 8 px (a fader slot, a meter), where it would fold over itself.
// `toBottom`: the side bands run straight down to p1.y, for a box whose own bottom line meets them (a section, K-538).
inline void insetShadow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float r, float depth, float strength, bool closed = false,
                        bool toBottom = false) {
  if (strength <= 0 || p1.x - p0.x < 1.0f || p1.y - p0.y < 1.0f) return;
  const float halfW = (p1.x - p0.x) * 0.5f, halfH = (p1.y - p0.y) * 0.5f;
  r = std::max(0.0f, std::min({r, halfW, halfH}));
  closed = closed && !toBottom && std::min(p1.x - p0.x, p1.y - p0.y) >= 8.0f;
  constexpr int kArc = 6, kLevels = 4, kMax = 4 * (kArc + 1) + 1;
  constexpr float kQuarter = 3.14159265f * 0.5f;
  const int n = std::clamp(static_cast<int>(depth), 2, 3);
  const float soft = dl->_FringeScale, th = 1.0f + depth / static_cast<float>(n), half = std::max(0.0f, (th - soft) * 0.5f);
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  for (int i = 0; i < n; ++i) {
    const float k = static_cast<float>(i) / static_cast<float>(n);
    const float a = std::floor(strength * 0.5f * (1.0f - k) * (1.0f - k) * 255.0f), o = depth * k;
    // a band's four lines, by their distance from the outline: clear, dark, dark, clear. One outside the outline moves onto
    // it with the darkness the band has there; in the corners it is clear on the outline itself and dark a third of a pixel
    // in, as the face's own edge is soft there (hard, it shaded pixels that lie mostly outside the curve).
    struct Level {
      float d, alpha, corner;
    };
    auto level = [&](float middle, int l, float room) {  // `room`: to the face's middle, where the two sides' bands meet
      const float at[kLevels] = {middle - half - soft, middle - half, middle + half, middle + half + soft};
      const float d = std::min(room, std::max(at[l], l > 0 && at[0] < 0 ? soft / 3.0f : 0.0f));
      const float alpha = std::clamp(1.0f - (std::fabs(d - middle) - half) / soft, 0.0f, 1.0f);
      return Level{d, alpha, l == 0 ? 0.0f : alpha};
    };
    ImVec2 pt[kMax];
    float al[kMax];
    int count = 0;
    const int from = static_cast<int>(dl->_VtxCurrentIdx);
    for (int l = 0; l < kLevels; ++l) {
      const Level s = level(o * 0.35f, l, halfW), t = level(1.0f + o, l, halfH);  // at the sides (and a closed bottom), at the top
      const float rs = std::max(0.0f, r - s.d), rt = std::max(0.0f, r - t.d);
      count = 0;
      auto soften = [](const Level& v, float f) { return v.alpha + (v.corner - v.alpha) * std::sin(2.0f * f) * std::sin(2.0f * f); };
      auto add = [&](float x, float y, float alpha) { pt[count] = ImVec2(x, y), al[count++] = alpha; };
      // up the left side, over the top, down the right side, from bottom corner to bottom corner
      auto bottom = [&](bool left) {
        if (toBottom) return add(left ? p0.x + s.d : p1.x - s.d, p1.y, s.alpha);
        for (int q = 0; q <= kArc; ++q) {
          const float f = kQuarter * static_cast<float>(left ? kArc - q : q) / static_cast<float>(kArc);  // 0: on the side
          const float in = s.d + rs - rs * std::cos(f);
          add(left ? p0.x + in : p1.x - in, p1.y - s.d - rs + rs * std::sin(f), soften(s, f) * (closed ? 1.0f : std::min(1.0f, 2.0f * std::cos(f) * std::cos(f))));  // open: it runs out along the curve's lower half
        }
      };
      auto top = [&](bool left) {
        for (int q = 0; q <= kArc; ++q) {
          const float f = kQuarter * static_cast<float>(left ? q : kArc - q) / static_cast<float>(kArc), up = std::sin(f);
          const float in = s.d + rs - rs * std::cos(f);
          add(left ? p0.x + in : p1.x - in, p0.y + t.d + rt - rt * up, soften(s, f) + (soften(t, f) - soften(s, f)) * up);
        }
      };
      bottom(true), top(true), top(false), bottom(false);
      if (closed) add(pt[0].x, pt[0].y, al[0]);
      dl->PrimReserve(l + 1 < kLevels ? (count - 1) * 6 : 0, count);
      for (int q = 0; q < count; ++q) dl->PrimWriteVtx(pt[q], uv, IM_COL32(0, 0, 0, static_cast<int>(a * al[q] + 0.5f)));
      if (l + 1 == kLevels) break;
      for (int q = 0; q + 1 < count; ++q) {
        const int v = from + l * count + q, w = v + count;
        for (const int x : {v, v + 1, w + 1, v, w + 1, w}) dl->PrimWriteIdx(static_cast<ImDrawIdx>(x));
      }
    }
  }
}

}  // namespace gl::look
