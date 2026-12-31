// Gridline - K-518: the knob track (rail) of the editors drawn with the dusk kit, in the Light theme.
//   In Light the rail was the field colour (near white) on the near-white cards (about 1.05:1), so the
//   unlit part of every ring vanished: a knob at 0 % and a centred bipolar knob looked the same.
//   1. Light: the rail reads at the codebase's knob-rail threshold (2.8:1, as the skin rails in
//      test_k457_light_roles) on both card stops, the stage and the wells.
//   2. Dark is untouched: the rail stays the field colour.
#include "Check.h"
#include "app/DuskGridUi.h"

using namespace gl;

int main() {
  theme::apply(false);
  {
    const dusk::Palette c = dusk::colors();
    const float top = theme::contrastRatio(c.knobRail, c.cardTop), bot = theme::contrastRatio(c.knobRail, c.cardBot);
    const float stage = theme::contrastRatio(c.knobRail, c.stageBg), well = theme::contrastRatio(c.knobRail, c.wellBg);
    std::printf("Light rail on card top %.2f, card bottom %.2f, stage %.2f, well %.2f\n", top, bot, stage, well);
    expect(top >= 2.8f && bot >= 2.8f, "Light: the knob rail reads at 2.8:1 on both card stops");
    expect(stage >= 2.8f, "Light: the knob rail reads at 2.8:1 on the stage");
    expect(well >= 2.0f, "Light: the knob rail stays visible in a well");
  }
  theme::apply(true);
  {
    const dusk::Palette c = dusk::colors();
    expect(c.knobRail == theme::pal().field, "Dark: the knob rail is unchanged (the field colour)");
  }
  return finish();
}
