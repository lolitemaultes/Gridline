// Gridline - K-542 (user 2026-12-17): one button style everywhere. A choice row is one dark track with the
// chosen segment softly tinted in the accent and its label in the accent; an on/off switch is the same tint when
// on and a plain face when off. No lit border, no coloured underline. Every enabled label reads at WCAG AA (4.5:1)
// on its face in every state, Dark and Light, with the user's theme tweaks and in a section's own colour; a
// disabled one stays faint. The bar-button law (K-491's buttonLook) follows: a toggle's on state is this tint.
// Headless Dear ImGui (no window, no renderer).
#include <algorithm>
#include <cstdio>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"

using namespace gl;

namespace {
// section colours the editors tint their cards with (amber, green, sky, violet, rose, plain hot)
const ImU32 kAccents[] = {0, IM_COL32(0xF0, 0xA0, 0x30, 255), IM_COL32(0x7C, 0xD0, 0x5A, 255), IM_COL32(0x4F, 0xB0, 0xF0, 255),
                          IM_COL32(0xB0, 0x7C, 0xF0, 255), IM_COL32(0xF0, 0x5A, 0x78, 255)};

void checkPalette(const char* name, const theme::Palette& p) {
  char b[260];
  // AA for every enabled label: segments and switches, on/off, rest/hover/held, every accent.
  float worst = 99;
  std::string where;
  for (ImU32 acc : kAccents)
    for (int kind = 0; kind < 2; ++kind)
      for (int on = 0; on < 2; ++on)
        for (int st = 0; st < 3; ++st) {
          const theme::FaceLook l = kind == 0 ? theme::segmentLook(p, on != 0, st == 1, st == 2, false, acc)
                                              : theme::switchLook(p, on != 0, st == 1, st == 2, false, acc);
          const ImU32 under = l.face ? l.face : theme::trackFill(p);
          const float c = theme::contrastRatio(l.text, under);
          if (c < worst) {
            worst = c;
            std::snprintf(b, sizeof b, "%s on=%d state=%d accent %08X", kind == 0 ? "segment" : "switch", on, st, acc);
            where = b;
          }
        }
  std::snprintf(b, sizeof b, "%s: every enabled segment and switch label reads at AA (worst %.2f at %s)", name, static_cast<double>(worst), where.c_str());
  expect(worst >= 4.5f, b);

  // The chosen segment: the soft tint of the accent, no edge; its label in the accent (not the plain text colour).
  const theme::FaceLook sOn = theme::segmentLook(p, true, false, false);
  const theme::FaceLook sOff = theme::segmentLook(p, false, false, false);
  const ImU32 tint = theme::onTint(p, 0, p.dark ? theme::trackFill(p) : p.paper);
  std::snprintf(b, sizeof b, "%s: the chosen segment's face is the soft accent tint, with no edge", name);
  expect(sOn.face == tint && sOn.edge == 0 && sOn.face != theme::trackFill(p), b);
  std::snprintf(b, sizeof b, "%s: the chosen segment's label is in the accent; the others are quiet on the track", name);
  expect(sOn.text != p.text && sOn.text != p.textDim && sOff.face == 0 && sOff.edge == 0 && sOff.text != sOn.text, b);
  // K-628: the joined switch's outline: none in Dark (its well shows it), a line in Light, and in both high-contrast
  // themes one of 3:1 or more to both panels and to its own track; what is lit has a ring there, 3:1 on its face and round it.
  const ImU32 rim = theme::trackEdge(p);
  std::snprintf(b, sizeof b, "%s: the joined switch's outline is the theme's", name);
  expect((rim != 0) == (!p.dark || p.high), b);
  if (p.high) {
    const float line = std::min({theme::contrastRatio(rim, p.surface900), theme::contrastRatio(rim, p.surface800), theme::contrastRatio(rim, theme::trackFill(p))});
    std::snprintf(b, sizeof b, "%s: that outline is seen on both panels (%.2f)", name, static_cast<double>(rim ? line : 0));
    expect(rim && line >= 3.0f, b);
  }
  float ring = 99;
  for (ImU32 acc : kAccents)
    for (const theme::FaceLook& l : {theme::segmentLook(p, true, false, false, false, acc), theme::switchLook(p, true, true, false, false, acc), theme::buttonLook(p, true, false, false, false, acc)})
      for (ImU32 by : {l.face, theme::trackFill(p), p.surface900, p.surface800}) ring = std::min(ring, l.ring ? theme::contrastRatio(l.ring, by) : 0.0f);
  std::snprintf(b, sizeof b, "%s: in high contrast alone what is lit has a ring, seen on it and round it (%.2f)", name, static_cast<double>(ring));
  expect(p.high ? ring >= 3.0f : ring == 0.0f, b);
  expect(sOff.ring == 0 && theme::buttonLook(p, false, true, false).ring == 0, (std::string(name) + ": ... and nothing else has one").c_str());
  // Hover is a quiet lift, never the chosen face.
  std::snprintf(b, sizeof b, "%s: the shown tab of a row of tabs has the lit joined button's face and ink", name);
  expect(theme::shownTab(p) == sOn.face && theme::shownTabInk(p) == sOn.text, b);
  const theme::FaceLook sHov = theme::segmentLook(p, false, true, false);
  std::snprintf(b, sizeof b, "%s: a hovered segment lifts quietly (not the chosen tint)", name);
  expect(sHov.face != 0 && sHov.face != sOn.face && sHov.text != sOn.text, b);

  // A switch: the tint when on, a plain face when off; a neutral edge both ways (never the lit colour).
  const theme::FaceLook wOn = theme::switchLook(p, true, false, false);
  const theme::FaceLook wOff = theme::switchLook(p, false, false, false);
  // K-628 (user 12-23): one lit face for every control, so the tint is the joined switch's.
  std::snprintf(b, sizeof b, "%s: a switch is the joined switch's tint when on and a plain face when off, a neutral edge both ways", name);
  expect(wOn.face == sOn.face && wOn.text == sOn.text && wOff.face == p.surface700 && wOn.edge == wOff.edge && wOn.edge != p.hot, b);
  std::snprintf(b, sizeof b, "%s: off is not disabled (its label at full strength)", name);
  expect(wOff.text == theme::readableOn(p.text, p.surface700, 4.5f), b);

  // K-628: the flat button. Its word reads at AA in every state, and it can be seen on both panels: in Dark by its face,
  // in Light and in high contrast by its hairline.
  float word = 99, seen = 99;
  for (int on = 0; on < 2; ++on)
    for (int st = 0; st < 3; ++st) {
      const theme::FaceLook f = theme::buttonLook(p, on != 0, st == 1, st == 2);
      word = std::min(word, theme::contrastRatio(f.text, f.face));
      if (on) continue;
      const ImU32 mark = p.dark && !p.high ? f.face : f.edge;
      seen = std::min({seen, theme::contrastRatio(mark, p.surface900), theme::contrastRatio(mark, p.surface800)});
    }
  std::snprintf(b, sizeof b, "%s: a flat button's word reads at AA in every state (worst %.2f)", name, static_cast<double>(word));
  expect(word >= 4.5f, b);
  std::snprintf(b, sizeof b, "%s: a flat button is seen on both panels (worst %.2f)", name, static_cast<double>(seen));
  expect(seen >= (p.dark && !p.high ? 1.35f : 3.0f), b);
  for (int st = 0; st < 3; ++st) {
    const theme::FaceLook m = theme::mainLook(p, st == 1, st == 2, false);
    std::snprintf(b, sizeof b, "%s: the main action's word reads at AA (state %d, %.2f)", name, st, static_cast<double>(theme::contrastRatio(m.text, m.face)));
    expect(theme::contrastRatio(m.text, m.face) >= 4.5f && m.edge == 0, b);
  }
  // K-628: greyed, the main action is a greyed button like any other: nothing of the accent is left, and its word can be made out
  const theme::FaceLook gm = theme::mainLook(p, false, false, true), gb = theme::buttonLook(p, false, false, false, true);
  std::snprintf(b, sizeof b, "%s: a greyed main action is a greyed button (word %.2f)", name, static_cast<double>(theme::contrastRatio(gm.text, gm.face)));
  expect(gm.face == gb.face && gm.edge == gb.edge && gm.text == theme::disabledInk(p, gm.face), b);

  // The bar-button law: a toggle's on state is this switch face, with no underline and no lit edge.
  for (int st = 0; st < 3; ++st) {
    const theme::ButtonLook t = theme::buttonLook(p, theme::ButtonKind::Toggle, true, st == 1, st == 2);
    const theme::FaceLook w = theme::switchLook(p, true, st == 1, st == 2);
    std::snprintf(b, sizeof b, "%s: a bar toggle that is on (state %d) has no underline and no lit edge, and its face is the tint", name, st);
    expect(!t.underline && t.edge != p.hot && t.face == w.face && t.text == w.text, b);
  }
  const theme::ButtonLook td = theme::buttonLook(p, theme::ButtonKind::Toggle, true, false, false, true);
  std::snprintf(b, sizeof b, "%s: a disabled toggle that is on has no underline either", name);
  expect(!td.underline, b);

  // Disabled: faint on a flat face, visibly quieter than enabled.
  const theme::FaceLook dis = theme::switchLook(p, false, false, false, true);
  std::snprintf(b, sizeof b, "%s: a disabled switch stays visibly quieter", name);
  expect(dis.text == theme::disabledInk(p, dis.face) && theme::contrastRatio(dis.text, dis.face) + 1.0f < theme::contrastRatio(wOff.text, wOff.face), b);
}
}  // namespace

int main() {
  ImGui::CreateContext();
  checkPalette("dark", theme::makePalette(true, theme::Tweaks{}));
  checkPalette("light", theme::makePalette(false, theme::Tweaks{}));
  checkPalette("dark high contrast", theme::makePalette(true, theme::Tweaks{}, true));
  checkPalette("light high contrast", theme::makePalette(false, theme::Tweaks{}, true));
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
    theme::Tweaks olive;  // (tests/k492_kerf_resize_app.cmake: the report's olive / dark red)
    olive.hue = -0.62f, olive.saturation = 0.35f, olive.brightness = dark ? -0.3f : 0.0f;
    checkPalette(dark ? "dark olive" : "light olive", theme::makePalette(dark, olive));
    theme::Tweaks white;
    white.whiteText = true;
    checkPalette(dark ? "dark white text" : "light white text", theme::makePalette(dark, white));
  }
  ImGui::DestroyContext();
  return finish();
}
