// Gridline - K-491 (user report on 0.7.9): bar buttons read their state plainly. An action never looks
// on, a toggle shows on and off, a primary action has its own face (not the toggle-on one), every
// enabled label reads at WCAG AA (4.5:1) on its face in Dark and Light (and the user's theme tweaks),
// and a disabled one stays visibly quieter. Headless Dear ImGui (no window, no renderer).
#include <cstdio>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;
using theme::ButtonKind;

namespace {
const char* kindName(ButtonKind k) { return k == ButtonKind::Action ? "action" : k == ButtonKind::Toggle ? "toggle" : "primary"; }

void checkPalette(const char* name, const theme::Palette& p) {
  char b[200];
  float worst = 99;
  std::string where;
  for (ButtonKind k : {ButtonKind::Action, ButtonKind::Toggle, ButtonKind::Primary})
    for (int on = 0; on < 2; ++on)
      for (int st = 0; st < 3; ++st) {  // rest, hovered, held
        const theme::ButtonLook l = theme::buttonLook(p, k, on != 0, st == 1, st == 2);
        const float c = theme::contrastRatio(l.text, l.face);
        if (c < worst) {
          worst = c;
          std::snprintf(b, sizeof b, "%s on=%d state=%d", kindName(k), on, st);
          where = b;
        }
      }
  std::snprintf(b, sizeof b, "%s: every enabled button label reads at AA, 4.5:1 or more (worst %.2f at %s)", name, static_cast<double>(worst), where.c_str());
  expect(worst >= 4.5f, b);

  // An action asked to be "on" still looks like an action: no lit edge, no underline, same face.
  const theme::ButtonLook act = theme::buttonLook(p, ButtonKind::Action, false, false, false);
  const theme::ButtonLook actOn = theme::buttonLook(p, ButtonKind::Action, true, false, false);
  std::snprintf(b, sizeof b, "%s: an action button is never drawn in the on state", name);
  expect(!actOn.underline && actOn.edge != p.hot && actOn.face == act.face && actOn.edge == act.edge, b);
  // A toggle: on is marked (K-542: the soft accent tint and an accent label; no lit edge, no underline), off is a
  // plain face whose label is as strong as an action's.
  const theme::ButtonLook tOn = theme::buttonLook(p, ButtonKind::Toggle, true, false, false);
  const theme::ButtonLook tOff = theme::buttonLook(p, ButtonKind::Toggle, false, false, false);
  std::snprintf(b, sizeof b, "%s: a toggle shows on (the accent tint and label, no lit edge or underline) and off (plain, label not dimmed)", name);
  expect(!tOn.underline && tOn.edge != p.hot && tOn.face != tOff.face && tOn.text != tOff.text && !tOff.underline && tOff.edge != p.hot &&
             tOff.text == act.text, b);
  // A primary action: its own face, never the toggle-on look.
  const theme::ButtonLook pr = theme::buttonLook(p, ButtonKind::Primary, false, false, false);
  std::snprintf(b, sizeof b, "%s: a primary action has its own face, never the lit edge or underline", name);
  expect(!pr.underline && pr.edge != p.hot && pr.face != act.face && pr.face != tOn.face, b);
  // Disabled: quieter than enabled (lower contrast), and its label is not the enabled one.
  const theme::ButtonLook dis = theme::buttonLook(p, ButtonKind::Action, false, false, false, true);
  std::snprintf(b, sizeof b, "%s: a disabled button stays visibly quieter (%.2f vs %.2f)", name,
                static_cast<double>(theme::contrastRatio(dis.text, dis.face)), static_cast<double>(theme::contrastRatio(act.text, act.face)));
  expect(theme::contrastRatio(dis.text, dis.face) + 1.0f < theme::contrastRatio(act.text, act.face) && dis.text != act.text, b);
}
}  // namespace

int main() {
  ImGui::CreateContext();
  // The stock palettes.
  checkPalette("dark", theme::makePalette(true, theme::Tweaks{}));
  checkPalette("light", theme::makePalette(false, theme::Tweaks{}));
  // The user's theme tweaks: contrast down, brightness both ways, a tinted panel, white text.
  for (bool dark : {true, false}) {
    for (float c : {-1.0f, -0.5f, 0.5f}) {
      theme::Tweaks t;
      t.contrast = c;
      char n[64];
      std::snprintf(n, sizeof n, "%s contrast %.1f", dark ? "dark" : "light", static_cast<double>(c));
      checkPalette(n, theme::makePalette(dark, t));
    }
    for (float br : {-1.0f, -0.5f, 0.6f, 1.0f}) {
      theme::Tweaks t;
      t.brightness = br;
      char n[64];
      std::snprintf(n, sizeof n, "%s brightness %.1f", dark ? "dark" : "light", static_cast<double>(br));
      checkPalette(n, theme::makePalette(dark, t));
    }
    theme::Tweaks tint;
    tint.hue = 0.3f, tint.saturation = 0.8f;
    checkPalette(dark ? "dark tinted" : "light tinted", theme::makePalette(dark, tint));
    theme::Tweaks white;
    white.whiteText = true;
    checkPalette(dark ? "dark white text" : "light white text", theme::makePalette(dark, white));
  }
  // readableOn: leaves a readable colour alone, lifts a dim one only as far as needed.
  const theme::Palette d = theme::makePalette(true, theme::Tweaks{});
  expect(theme::readableOn(d.text, d.surface900) == d.text, "readableOn keeps a colour that already reads at 4.5:1");
  const ImU32 lifted = theme::readableOn(d.textDim, d.surface700);
  expect(theme::contrastRatio(lifted, d.surface700) >= 4.5f && lifted != d.paper, "readableOn lifts dim text on a button face just to 4.5:1");
  ImGui::DestroyContext();
  return finish();
}
