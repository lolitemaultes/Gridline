// Gridline - K-492 (user reports on 0.7.9: a Kerf in a heavy olive / dark red theme could not be read): no theme tweak
// makes text, dim text or the lit colour less readable than the stock theme has them, up to WCAG AA, on any face they
// are drawn on (panels, buttons, fields, wells). Swept over extreme tweaks: panel hue and saturation, contrast,
// brightness, white text and lit colours from near black to near white, in Dark and Light. The readable derivations
// the editors use (readableOn) then reach AA on their own faces from there. Headless Dear ImGui.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;

namespace {
using Role = ImU32 theme::Palette::*;
struct Named {
  Role r;
  const char* name;
};
const Named kFaces[] = {{&theme::Palette::surface950, "chrome"}, {&theme::Palette::surface900, "panel"}, {&theme::Palette::surface800, "card"},
                        {&theme::Palette::surface700, "button"}, {&theme::Palette::field, "field"},     {&theme::Palette::well, "well"}};
const Named kInks[] = {{&theme::Palette::text, "text"}, {&theme::Palette::textDim, "dim text"}, {&theme::Palette::hot, "lit colour"}};

std::string tweakName(bool dark, const theme::Tweaks& t) {
  char b[200];
  std::snprintf(b, sizeof b, "%s hue %.2f sat %.2f contrast %.2f bright %.2f white %d hot %06X", dark ? "dark" : "light", static_cast<double>(t.hue),
                static_cast<double>(t.saturation), static_cast<double>(t.contrast), static_cast<double>(t.brightness), t.whiteText ? 1 : 0,
                t.hot == theme::Tweaks::kKeep ? 0xFFFFFFu : t.hot);
  return b;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  const std::vector<uint32_t> hots = {theme::Tweaks::kKeep, 0xB8322A, 0x5A1010, 0x202020, 0x3B4A2A, 0x808080, 0xF0F0F0, 0xFFFFFF, 0x12AB34, 0x3D63DD};
  const float hues[] = {0.0f, -0.62f, 0.3f, 1.0f};
  const float sats[] = {0.0f, 0.35f, 1.0f, -1.0f};
  const float contrasts[] = {0.0f, -1.0f, 1.0f};
  const float brights[] = {0.0f, -1.0f, -0.5f, 0.6f, 1.0f};
  int checked = 0, bad = 0;
  float worstRel = 99;
  std::string worst;
  for (int dark = 0; dark < 2; ++dark)
    for (uint32_t hot : hots)
      for (float hue : hues)
        for (float sat : sats)
          for (float k : contrasts)
            for (float br : brights)
              for (int white = 0; white < 2; ++white) {
                theme::Tweaks t;
                t.hot = hot, t.hue = hue, t.saturation = sat, t.contrast = k, t.brightness = br, t.whiteText = white != 0;
                const theme::Palette p = theme::makePalette(dark != 0, t);
                const theme::Palette stock = theme::makePalette(p.dark, theme::Tweaks{});
                for (const Named& ink : kInks)
                  for (const Named& f : kFaces) {
                    const float need = std::min(4.5f, theme::contrastRatio(stock.*(ink.r), stock.*(f.r)));
                    const float got = theme::contrastRatio(p.*(ink.r), p.*(f.r));
                    ++checked;
                    if (got + 0.01f < need) {
                      ++bad;
                      if (got - need < worstRel) {
                        worstRel = got - need;
                        char b[300];
                        std::snprintf(b, sizeof b, "%s on %s %.2f (needs %.2f) with %s", ink.name, f.name, static_cast<double>(got), static_cast<double>(need),
                                      tweakName(dark != 0, t).c_str());
                        worst = b;
                      }
                    }
                  }
              }
  char b[500];
  std::snprintf(b, sizeof b, "every tweak keeps text, dim text and the lit colour as readable as the stock theme, up to 4.5:1 (%d of %d short; worst: %s)", bad,
                checked, worst.empty() ? "none" : worst.c_str());
  expect(bad == 0, b);

  // The user's report: dark olive panels and a dark red lit colour. The lit colour is lightened (hue kept), so a lit
  // label derived from it reaches AA on a lit face, and the selected waveform 3:1 on the well.
  for (int dark = 0; dark < 2; ++dark) {
    theme::Tweaks t;
    t.hue = -0.62f, t.saturation = 0.35f, t.hot = 0xB8322A, t.brightness = -0.3f;
    const theme::Palette p = theme::makePalette(dark != 0, t);
    const ImU32 litFace = theme::mix(p.surface700, p.hot, p.dark ? 0.20f : 0.14f);
    std::snprintf(b, sizeof b, "%s, the report's theme: the lit colour reads at %.2f on the cards (stock-relative AA)", dark ? "dark" : "light",
                  static_cast<double>(theme::contrastRatio(p.hot, p.surface800)));
    expect(theme::contrastRatio(p.hot, p.surface800) >= 3.0f, b);
    std::snprintf(b, sizeof b, "%s, the report's theme: a lit label on a lit face reads at AA", dark ? "dark" : "light");
    expect(theme::contrastRatio(theme::readableOn(p.hot, litFace), litFace) >= 4.5f, b);
    std::snprintf(b, sizeof b, "%s, the report's theme: the selected waveform stands out from the well (3:1)", dark ? "dark" : "light");
    expect(theme::contrastRatio(theme::readableOn(p.hot, p.well, 3.0f), p.well) >= 3.0f, b);
    // the hue is kept: still a red (its red channel the largest)
    const ImVec4 v = ImGui::ColorConvertU32ToFloat4(p.hot);
    std::snprintf(b, sizeof b, "%s, the report's theme: the lit colour keeps its hue (a red)", dark ? "dark" : "light");
    expect(v.x >= v.y && v.x >= v.z, b);
  }
  // The stock themes are untouched (their lit colour and text as designed).
  auto rgb = [](ImU32 c) { return ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu); };
  const theme::Palette sd = theme::makePalette(true, theme::Tweaks{}), sl = theme::makePalette(false, theme::Tweaks{});
  expect(rgb(sd.hot) == 0xFFB547 && rgb(sd.text) == 0xD5DBDF && rgb(sd.textDim) == 0xB9C0C3, "dark: the stock palette is unchanged");
  expect(rgb(sl.hot) == 0xD96A00 && rgb(sl.text) == 0x1B2226 && rgb(sl.textDim) == 0x3F484D, "light: the stock palette is unchanged");
  ImGui::DestroyContext();
  return finish();
}
