// Gridline - K-535 (Scribe follow-up): the channel rack's drop badge on a Scribe row split in two sides (replace its
// audio | a new Scribe below): each side's outline box and the badge (a pill) on the lit one. Pure geometry, so a test
// can check it without a window.
#pragma once
#include <algorithm>
#include <cmath>

namespace gl::scribedrop {

struct SideBoxes {
  float lit0 = 0, lit1 = 0;      // the lit side's outline box (x)
  float other0 = 0, other1 = 0;  // the other side's (other1 <= other0: none)
  float pillX = 0;               // the badge's left edge
};

// `rowX`/`rowW`: the row; `pillW`: the badge's width; `badgeX`: the pointer's column from the row's left (the replace
// side's badge follows it); `inset`: the least room between the badge and its box's edges.
inline SideBoxes sideBoxes(float rowX, float rowW, float pillW, bool newSide, float badgeX, float inset = 8.0f) {
  const float half = std::floor((rowW - 2) * 0.5f);
  const float a0 = std::round(rowX + 1), a1 = std::round(rowX + 1 + half) - 2.0f;  // the replace side
  const float b0 = std::round(rowX + 1 + half), b1 = std::round(rowX + 1 + 2 * half);  // the new side
  SideBoxes s;
  s.lit0 = newSide ? b0 : a0, s.lit1 = newSide ? b1 : a1;
  s.other0 = newSide ? a0 : b0, s.other1 = newSide ? a1 : b1;
  const float x = newSide ? rowX + half + 10.0f : rowX + std::min(badgeX, std::max(10.0f, half - pillW - 10.0f));
  // A badge wider than its side: the lit box grows into the other side (that one shrinks, a 2 px gap between them),
  // never past the row's sides.
  const float need = pillW + 2 * inset;
  if (s.lit1 - s.lit0 < need) {
    if (newSide) s.lit0 = std::max(a0, s.lit1 - need);
    else s.lit1 = std::min(b1, s.lit0 + need);
    if (newSide) s.other1 = std::min(s.other1, s.lit0 - 2.0f);
    else s.other0 = std::max(s.other0, s.lit1 + 2.0f);
  }
  // The badge inside its box, the same least room on both sides (a row too narrow for it: at the box's left).
  s.pillX = std::max(s.lit0 + inset, std::min(x, s.lit1 - inset - pillW));
  return s;
}

}  // namespace gl::scribedrop
