// Gridline - K-321m (0.8.0): how the Track Receipt window draws a song's timeline: the waveform's
// colour (a theme role, readable on the well in every theme) and where a timeline's tooltip goes
// (never over the part it describes, nor over that part's row in the list under the timeline).
#pragma once
#include <algorithm>
#include "Theme.h"

namespace gl::receiptui {

// The waveform under a timeline: the dim text colour, moved only as far as it must to stand at 3:1
// on the well (WCAG's rule for graphics), so it shows in Dark, Light, high contrast and with the
// user's brightness and contrast tweaks.
constexpr float kWaveContrast = 3.0f;
inline ImU32 timelineWave(const theme::Palette& P) { return theme::readableOn(P.textDim, P.well, kWaveContrast); }

struct Box {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
inline bool overlaps(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
inline Box unite(const Box& a, const Box& b) { return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)}; }

// Where a tooltip w x h goes for the hovered thing `hov` (the part, and its row): below it, `gap` px
// down; above it when there is no room below; on the side with more room when neither fits (it may
// then leave the view, never cover `hov`). Its left edge at `x`, kept inside the view.
inline Box placeTip(const Box& hov, float x, float w, float h, const Box& view, float gap = 6.0f) {
  Box t;
  t.x0 = std::max(view.x0, std::min(x, view.x1 - w));
  t.x1 = t.x0 + w;
  const float below = view.y1 - (hov.y1 + gap), above = (hov.y0 - gap) - view.y0;
  const bool down = h <= below || (h > above && below >= above);
  t.y0 = down ? hov.y1 + gap : hov.y0 - gap - h;
  t.y1 = t.y0 + h;
  return t;
}

}  // namespace gl::receiptui
