// Gridline - HUNT-1119 after G2b (coordinator 12-18): a disabled control's ink (the Tracker's arrows, steppers, bevel
// buttons, radio and check rows: theme::disabledInk) is a clear step quieter than the enabled ink on the same face, in
// every theme. G2b raised textFaint to WCAG AA, so textFaint is no longer quiet enough for a disabled control (the MIDI
// box's Channel arrows looked live with the output off). Measured as the ink's luminance distance from its face: the
// disabled one at most 0.75x the enabled one; in Dark also as brightness (hunt1119_tracker_app's brightest-pixel check).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;

namespace {
float chan(ImU32 c, int s) {
  const float v = static_cast<float>((c >> s) & 0xFF) / 255.0f;
  return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}
float lum(ImU32 c) { return 0.2126f * chan(c, IM_COL32_R_SHIFT) + 0.7152f * chan(c, IM_COL32_G_SHIFT) + 0.0722f * chan(c, IM_COL32_B_SHIFT); }
int brightest(ImU32 c) {
  int m = 0;
  for (int s : {IM_COL32_R_SHIFT, IM_COL32_G_SHIFT, IM_COL32_B_SHIFT}) m = std::max(m, static_cast<int>((c >> s) & 0xFF));
  return m;
}
void check(const std::string& name, const theme::Palette& p, bool dark) {
  for (ImU32 face : {p.surface700, p.surface800, p.surface950}) {
    const ImU32 en = p.text, dis = theme::disabledInk(p, face);
    const float de = std::fabs(lum(en) - lum(face)), dd = std::fabs(lum(dis) - lum(face));
    char b[160];
    std::snprintf(b, sizeof b, "%s face %08x: disabled ink %08x %.3f from its face, enabled %08x %.3f (at most 0.75x)", name.c_str(), face, dis, dd, en, de);
    expect(dd <= 0.75f * de, b);
    if (dark) {
      std::snprintf(b, sizeof b, "%s face %08x: disabled ink brightest %d, enabled %d (at most 0.75x)", name.c_str(), face, brightest(dis), brightest(en));
      expect(brightest(dis) * 4 <= brightest(en) * 3, b);
    }
    std::snprintf(b, sizeof b, "%s face %08x: textFaint is not the disabled ink (G2b keeps it at AA)", name.c_str(), face);
    expect(dis != p.textFaint, b);
  }
}
}  // namespace

int main() {
  check("dark", theme::makePalette(true, theme::Tweaks{}), true);
  check("light", theme::makePalette(false, theme::Tweaks{}), false);
  theme::Tweaks w{};
  w.whiteText = true;
  check("dark, white text", theme::makePalette(true, w), true);
  return finish();
}
