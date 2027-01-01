// Gridline - K-626: where a Mixer strip's knobs stand. Their faces are kinds of ui::Knob (KnobKinds.h).
#pragma once
#include <algorithm>

namespace gl::mixknob {

// The columns of a strip: everything over and under the fader stands on them.
struct Columns {
  float x0 = 0, x1 = 0;    // left edges of the two 22 px columns: lamp / pan, S / separation
  float c0 = 0, c1 = 0;    // and their centre lines
  float right = 0;         // the right column's right edge
};
// stripW: an insert's width, any (K-629)
inline Columns columns(float centre, float stripW, float knobR) {
  // GitHub #91: from 54 px (2 px between the two, 4 px to the edges) over 66 (4 px) to 96 and wider (8 px)
  const float tight = std::clamp(stripW - 4 * knobR - 8, 2.0f, 4.0f), wide = std::clamp((stripW - 66.0f) * 4.0f / 30.0f, 0.0f, 4.0f);
  const float gap = static_cast<float>(static_cast<int>(tight + wide + 0.5f));
  Columns c;
  c.x0 = static_cast<float>(static_cast<int>(centre - knobR * 2 - gap * 0.5f + 0.5f));
  c.x1 = c.x0 + knobR * 2 + gap;
  c.c0 = c.x0 + knobR, c.c1 = c.x1 + knobR;
  c.right = c.x1 + knobR * 2;
  return c;
}

}  // namespace gl::mixknob
