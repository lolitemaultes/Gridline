// Gridline - K-475 A2: how colours look to people with colour-vision deficiency, so state colours can be checked to stay
// apart (and the colour-vision setting's palettes can be tested). Simulation uses the published severity-1.0 matrices
// of Machado, Oliveira and Fernandes (2009) on linear sRGB; distance is CIE76 delta E in CIELAB (D65). Pure functions.
#pragma once
#include <cstdint>

namespace gl::cvd {

enum class Kind : uint8_t {
  Protan,  // red cones missing (protanopia)
  Deutan,  // green cones missing (deuteranopia)
  Tritan,  // blue cones missing (tritanopia)
};
const char* kindName(Kind k);  // "protan", "deutan", "tritan"

struct Rgb {
  float r = 0, g = 0, b = 0;  // sRGB, 0..1
};
Rgb fromU32(uint32_t abgr);  // an ImU32 (IM_COL32: A in the top byte, then B, G, R)

// The colour as someone with `k` (full severity) sees it, as sRGB 0..1.
Rgb simulate(Rgb c, Kind k);
// CIE76 colour difference (about 2.3 is "just noticeable"; 10 and up reads as a different colour at a glance).
float deltaE(Rgb a, Rgb b);
// Their difference as someone with `k` sees them.
float deltaEFor(Rgb a, Rgb b, Kind k);

}  // namespace gl::cvd
