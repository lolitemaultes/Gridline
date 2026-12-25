// Gridline - "spacefx" pack: Band Delay's graph geometry along x (K-544, sweep batch 3 review, coordinator 12-17).
// The bars are centred on the band frequencies, so the first bar reaches half a bar left of the plot's edge; the
// y-axis labels end a 6 px gap before the widest first bar, and the widest label still fits inside the well.
#pragma once
#include <algorithm>

namespace gl::packs::spacefx {

struct BdGraphX {
  float g0 = 0, g1 = 0;    // the plot's left and right edges (px)
  float labelRight = 0;    // where the y-axis labels end (px)
};
// Half a bar's width for `n` bars over a plot `plotW` px wide (`d` = px per design px).
inline float bdBarHalf(float plotW, int n, float d) { return std::max(2.0f * d, plotW / static_cast<float>(n) * 0.30f); }
// The plot inside the well [w0, w1]; the widest bars are the band-delay engine's 16.
inline BdGraphX bdGraphX(float w0, float w1, float d) {
  BdGraphX g;
  g.g0 = w0 + 62.0f * d;  // room for the widest label (40 px), the 6 px gap and half the widest bar
  g.g1 = w1 - 12.0f * d;
  g.labelRight = g.g0 - bdBarHalf(g.g1 - g.g0, 16, d) - 6.0f * d;
  return g;
}

}  // namespace gl::packs::spacefx
