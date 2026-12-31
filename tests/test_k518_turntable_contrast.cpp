// Gridline - K-518 phase 2: Turntable FX (old): the tonearm reads on the record (non-text contrast, 3:1).
//   In Light the record is a mid grey and the tonearm was the light well colour on it, 2.61:1.
//   1. Light: the tonearm reads at 3:1 on the record.
//   2. Dark: both colours are unchanged (the dark well, the bright ink).
#include "Check.h"
#include "packs/spectral/scratcher_colors.h"

using namespace gl;

int main() {
  theme::apply(false);
  {
    const dusk::Palette C = dusk::colors();
    const float r = theme::contrastRatio(packs::spectral::tonearmInk(C), packs::spectral::platterFill(C));
    std::printf("Light tonearm on the record %.2f:1\n", r);
    expect(r >= 3.0f, "Light: the tonearm reads at 3:1 on the record");
  }
  theme::apply(true);
  {
    const dusk::Palette C = dusk::colors();
    expect(packs::spectral::platterFill(C) == C.wellBg && packs::spectral::tonearmInk(C) == C.textHi, "Dark: the record and tonearm are unchanged");
  }
  return finish();
}
