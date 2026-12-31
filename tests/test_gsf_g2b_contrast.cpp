// Gridline - GSF G2b (K-530, user 12-18): the theme's text roles and the piano roll's chord-tone shading at WCAG AA,
// in Dark and in Light (and with the white-text option). Text (text, textDim, textFaint) is 4.5:1 or more on every face
// body text sits on (chrome, panels, wells, fields) and 3:1 or more on the raised control faces (WCAG's large text and
// UI components). The chord-tone mark is 3:1 against the roll's grid (a non-text graphic), and the chord-tone fill a
// visible step from it (1.25:1, the root row 1.6:1) in both themes, not only in Dark.
#include <cstdio>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;

namespace {
void expectS(bool ok, const std::string& name) { expect(ok, name.c_str()); }
// a translucent colour over an opaque one
ImU32 over(ImU32 top, ImU32 base) {
  const float a = static_cast<float>((top >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  ImU32 out = IM_COL32_A_MASK;
  for (int s : {IM_COL32_R_SHIFT, IM_COL32_G_SHIFT, IM_COL32_B_SHIFT}) {
    const float v = static_cast<float>((top >> s) & 0xFF) * a + static_cast<float>((base >> s) & 0xFF) * (1.0f - a);
    out |= static_cast<ImU32>(v + 0.5f) << s;
  }
  return out;
}

void checkPalette(const char* name, const theme::Palette& p) {
  struct Face {
    const char* n;
    ImU32 c;
    float need;
  };
  const Face faces[] = {{"chrome", p.surface950, 4.5f}, {"panel", p.surface900, 4.5f}, {"well", p.well, 4.5f}, {"field", p.field, 4.5f},
                        {"raised", p.surface800, 3.0f}, {"hover", p.surface700, 3.0f}};
  struct Role {
    const char* n;
    ImU32 c;
  };
  const Role roles[] = {{"text", p.text}, {"textDim", p.textDim}, {"textFaint", p.textFaint}};
  for (const Role& r : roles)
    for (const Face& f : faces) {
      const float c = theme::contrastRatio(r.c, f.c);
      char b[160];
      std::snprintf(b, sizeof b, "%s: %s on %s %.2f:1 (needs %.1f)", name, r.n, f.n, static_cast<double>(c), static_cast<double>(f.need));
      expectS(c >= f.need, b);
    }
  // the hierarchy stays: text reads stronger than dim, dim than faint, on the panels
  expectS(theme::contrastRatio(p.text, p.surface900) > theme::contrastRatio(p.textDim, p.surface900) + 0.5f &&
              theme::contrastRatio(p.textDim, p.surface900) > theme::contrastRatio(p.textFaint, p.surface900) + 0.5f,
          std::string(name) + ": text > textDim > textFaint on the panels");
}

void checkChordTones(const char* name) {
  const theme::Palette& p = theme::pal();
  for (bool root : {false, true}) {
    const ImU32 fill = over(theme::chordToneFill(root), p.well), mark = theme::chordToneMark(root);
    const float cf = theme::contrastRatio(fill, p.well), cm = theme::contrastRatio(mark, p.well);
    char b[160];
    std::snprintf(b, sizeof b, "%s: chord %s fill %.2f:1 against the grid (needs %.2f)", name, root ? "root" : "tone", static_cast<double>(cf),
                  root ? 1.6 : 1.25);
    expectS(cf >= (root ? 1.6f : 1.25f), b);
    std::snprintf(b, sizeof b, "%s: chord %s mark %.2f:1 against the grid (needs 3.0)", name, root ? "root" : "tone", static_cast<double>(cm));
    expectS(cm >= 3.0f, b);
  }
}
}  // namespace

int main() {
  ImGui::CreateContext();
  for (bool dark : {true, false}) {
    const theme::Palette p = theme::makePalette(dark, theme::Tweaks{});
    checkPalette(dark ? "dark" : "light", p);
    theme::pushPalette(p);
    checkChordTones(dark ? "dark" : "light");
    theme::popPalette();
  }
  theme::Tweaks w;
  w.whiteText = true;
  checkPalette("dark, white text", theme::makePalette(true, w));
  ImGui::DestroyContext();
  return finish();
}
