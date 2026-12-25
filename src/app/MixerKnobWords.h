// Gridline - K-626: what a mixer track's width knob says, in the Mixer and on the Stage: one word and one scale for the
// parameter "Stereo separation" (its saved name, and a screen reader's, stay). And the two knobs' symbols.
#pragma once
#include <cstdio>
#include <string>
#include "../core/I18n.h"
#include "../core/StageMap.h"
#include "KnobKinds.h"

namespace gl::mixknob {

inline constexpr const char* kPanGlyph = "knob-pan";      // the symbols on the two knobs' caps
inline constexpr const char* kWidthGlyph = "knob-width";  // (and on Spread, in surround)

inline std::string widthText(double sep) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", stage::widthPercent(sep));
  return b;
}
inline ui::KnobWords widthWords() { return {i18n::N_("Width"), widthText, i18n::N_("Left: narrower, right: wider")}; }

}  // namespace gl::mixknob
