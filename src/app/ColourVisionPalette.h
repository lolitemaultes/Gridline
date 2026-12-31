// Gridline - K-475 A2: the colour-vision setting's palettes. Not wired yet: nothing in the app calls apply() and there
// is no setting for it (only test_k475_theme uses this file); Settings > Accessibility > Colour vision comes with it. A mode remaps
// the palette roles that carry a state against another (on / error, a meter's safe / hot / over, playing / armed) so the
// two stay apart for people who see colours differently; every other role, and the user's own clip colours, are left
// alone. Off (the default) changes nothing. Header-only: makePalette is to apply it last (one call, after the tweaks).
#pragma once
#include <string>
#include "Theme.h"

namespace gl::cvision {

enum class Mode : int {
  Off = 0,
  RedGreen,  // "Red and green apart": safe for protan and deutan colour vision
};

// The setting's saved name ("redGreen"). Any other name is Off without a word: the "Blue and yellow apart" choice that
// is not offered (user decision 2026-12-21) and names from a later Gridline.
inline Mode modeFromName(const std::string& name) { return name == "redGreen" ? Mode::RedGreen : Mode::Off; }

// The state roles take colours from the Okabe-Ito set (Okabe and Ito, 2008), chosen to stay apart in every common
// colour vision: on, safe and playing in blue; a meter's hot step in yellow (orange on light panels); over, error and
// armed in vermillion. No "Blue and yellow apart" choice (user decision 12-18, a setting that changes nothing misleads):
// measured (test_k475_theme), the stock palette already keeps these pairs apart for tritan colour vision (it is built
// on red, green and yellow), and a test keeps it so; should a palette change ever break that, the choice comes back
// with a real remap.
inline void apply(theme::Palette& p, Mode m, bool dark) {
  if (m != Mode::RedGreen) return;
  const ImU32 blue = dark ? IM_COL32(0x56, 0xB4, 0xE9, 0xFF) : IM_COL32(0x00, 0x72, 0xB2, 0xFF);    // sky blue / blue
  const ImU32 hot = dark ? IM_COL32(0xF0, 0xE4, 0x42, 0xFF) : IM_COL32(0xE6, 0x9F, 0x00, 0xFF);     // yellow / orange
  const ImU32 over = dark ? IM_COL32(0xFF, 0x6E, 0x2E, 0xFF) : IM_COL32(0xB0, 0x3A, 0x00, 0xFF);    // vermillion (deeper on light)
  p.led = p.launch = p.meterLow = blue;
  p.meterMid = hot;
  p.meterHigh = p.danger = p.arm = over;
}

}  // namespace gl::cvision
