// Gridline - "theme: Light primary buttons take dark text (AA)" (user 2026-12-12). A primary (filled, lit)
// face's label is black or white by WCAG contrast (theme::primaryFaceText), so it reads at AA (4.5:1) on
// the face at rest, hovered and held, in Dark and Light and with the user's theme tweaks. The stock Light
// orange takes black (6.0:1; white was 3.5:1); the stock Dark one keeps black.
#include <cstdio>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;

namespace {
void checkPalette(const std::string& name, const theme::Palette& p) {
  // A primary face at rest, hovered and held (theme::primaryFace: PrimaryButton, a notice's primary action).
  const ImU32 faces[] = {theme::primaryFace(p.hot, 0), theme::primaryFace(p.hot, 1), theme::primaryFace(p.hot, 2)};
  const char* names[] = {"rest", "hovered", "held"};
  for (int i = 0; i < 3; ++i) {
    const ImU32 text = theme::primaryFaceText(p.hot);
    const float c = theme::contrastRatio(text, faces[i]);
    char b[160];
    std::snprintf(b, sizeof b, "%s: a primary face's label reads at AA when %s (%.2f:1)", name.c_str(), names[i], static_cast<double>(c));
    expect(c >= 4.5f, b);
  }
}
}  // namespace

int main() {
  ImGui::CreateContext();
  const theme::Palette dark = theme::makePalette(true, theme::Tweaks{}), light = theme::makePalette(false, theme::Tweaks{});
  checkPalette("dark", dark);
  checkPalette("light", light);
  expect(theme::primaryFaceText(light.hot) == IM_COL32_BLACK, "the stock Light orange takes black text");
  expect(theme::primaryFaceText(dark.hot) == IM_COL32_BLACK, "the stock Dark orange keeps black text");
  for (bool d : {true, false}) {
    const std::string base = d ? "dark" : "light";
    for (float c : {-1.0f, -0.5f, 0.5f}) {
      theme::Tweaks t;
      t.contrast = c;
      checkPalette(base + " contrast " + std::to_string(c), theme::makePalette(d, t));
    }
    for (float br : {-1.0f, -0.5f, 0.6f, 1.0f}) {
      theme::Tweaks t;
      t.brightness = br;
      checkPalette(base + " brightness " + std::to_string(br), theme::makePalette(d, t));
    }
    theme::Tweaks tint;
    tint.hue = 0.3f, tint.saturation = 0.8f;
    checkPalette(base + " tinted", theme::makePalette(d, tint));
    theme::Tweaks white;
    white.whiteText = true;
    checkPalette(base + " white text", theme::makePalette(d, white));
    for (uint32_t hot : {0x2F7DFFu, 0x1DB954u, 0xE0B000u, 0x9A4DFFu, 0x808080u}) {  // the user's own lit colour
      theme::Tweaks t;
      t.hot = hot;
      char n[48];
      std::snprintf(n, sizeof n, "%s lit #%06X", base.c_str(), static_cast<unsigned>(hot));
      checkPalette(n, theme::makePalette(d, t));
    }
  }
  ImGui::DestroyContext();
  return finish();
}
