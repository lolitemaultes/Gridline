// Gridline - Turntable FX (old, gl.scratcher): the platter's colours, apart so they can be tested
// (tests/test_k518_turntable_contrast.cpp).
#pragma once
#include "../../app/DuskGridUi.h"

namespace gl::packs::spectral {

// The record: the dark well in Dark, a mid grey in Light (a dark disc on light faces).
inline ImU32 platterFill(const dusk::Palette& C) { return C.dark ? C.wellBg : theme::mix(C.wellBg, C.text, 0.45f); }

// The tonearm line drawn over the record: bright ink on the dark record, dark ink on the mid-grey one in Light
// (K-518: the light well colour there read 2.61:1; non-text needs 3:1).
inline ImU32 tonearmInk(const dusk::Palette& C) { return C.dark ? C.textHi : C.text; }

}  // namespace gl::packs::spectral
