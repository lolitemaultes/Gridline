// Gridline - K-457: the Light mapping of the built-in plugin editors (unit checks).
//   1. Dark is untouched: every Light mapping returns its input unchanged in Dark.
//   2. Light: a dark reference skin becomes the theme's surfaces (light), its displays the
//      recessed field, its text dark ink at 4.5:1, its lit colours deepened to 3:1 and its
//      knob rails at about 3:1 on the cards.
//   3. Raw colours by role: dark neutrals become surfaces, light neutrals ink, lit colours
//      stay lit; the mapping is stable when applied twice.
//   4. Captions are at least 9 pt (the app's logical text unit, as theme::kFont*).
//   5. The text pass: surface-coloured ink becomes dim ink, faint ink reads at 3.2:1 and any
//      other ink at 4.5:1 on the darkest card; white (on a lit fill) is kept; on the fill
//      actually under it, ink that does not read becomes the theme's ink or white.
// The rendered check of every editor and page is k457_light_audit (k457_light_audit_app.cmake);
// the source check of dark literal fills is part of k177_colour_audit.
#include <cstdio>
#include <cstring>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/PluginSkin.h"
#include "app/Theme.h"

// The test links the Light mapping alone (not the whole skin kit), so it brings skin::hex().
namespace gl::skin {
ImU32 hex(uint32_t rgb, float a) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, static_cast<int>(a * 255.0f + 0.5f)); }
}  // namespace gl::skin

using namespace gl;
using skin::hex;

namespace {

float luma(ImU32 c) {
  return (0.299f * static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) + 0.587f * static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) +
          0.114f * static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF)) /
         255.0f;
}

template <typename T>
bool same(const T& a, const T& b) {
  return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// A dark reference skin of the kind the stock editors use (slate panel, black displays,
// light captions, an orange lit colour).
skin::Skin darkSkin(ImU32 fill) {
  skin::Skin s;
  s.panel = hex(0x3F484D), s.panelHi = hex(0x4A5355), s.panelLo = hex(0x262B2F);
  s.bevel = hex(0x31373B), s.well = hex(0x262B2F), s.raised = hex(0x4A5359);
  s.labelBg = hex(0x31373B), s.rail = hex(0x2B3136), s.cap = hex(0x4A5359), s.handle = hex(0x93969F);
  s.pointer = hex(0xE4ECEE), s.text = hex(0xE6E9EC), s.textDim = hex(0x9FA8AD);
  s.lcdBg = hex(0x1B1F21), s.lcdText = hex(0xFFC060);
  s.graphBg = hex(0x1E2326), s.graphGrid = hex(0x2C3337), s.graphGridStrong = hex(0x4A545A), s.graphText = hex(0x8E979C);
  s.fill = fill, s.fillPressed = fill, s.graphCurve = fill, s.select = fill;
  s.pillBg = hex(0x3B4246), s.pillText = hex(0xA9B3B6), s.valueBg = hex(0x262B2F), s.valueText = hex(0xFFFFFF);
  return s;
}


}  // namespace

int main() {
  ImGui::CreateContext();
  const ImU32 fills[] = {hex(0xFFA830), hex(0xBCFF31), hex(0x4ECCFF), hex(0xFCC202), hex(0xE9EFF3), hex(0x9B575D)};
  const ImU32 raws[] = {hex(0x1B1F21), hex(0x3F484D), hex(0x5F686D), hex(0xE4E8EB), hex(0xFFFFFF, 0.3f),
                        hex(0x2E4A7A), hex(0xFF9637), hex(0x7AE4A3), hex(0x34495A), 0};

  // 1. Dark: identity everywhere.
  theme::apply(true);
  {
    bool ok = !skin::lightFaces();
    for (ImU32 f : fills) {
      const skin::Skin k = darkSkin(f);
      ok = ok && same(skin::themed(k), k);
    }
    for (ImU32 c : raws)
      ok = ok && skin::light::role(c) == c && skin::light::surface(c) == c && skin::light::ink(c) == c && skin::light::accent(c) == c &&
           skin::light::pick(c, 0x12345678u) == c;
    skin::WheelLook w;
    skin::DigiLook d;
    skin::TabLook tb;
    skin::MeterLook m;
    ok = ok && same(skin::themed(w), w) && same(skin::themed(d), d) && same(skin::themed(tb), tb) && same(skin::themed(m), m);
    expect(ok, "Dark: every Light mapping is the identity");
  }

  // 2. Light: a dark skin takes the theme's roles.
  theme::apply(false);
  const theme::Palette& P = theme::pal();
  expect(skin::lightFaces(), "Light: lightFaces()");
  for (ImU32 f : fills) {
    const skin::Skin k = skin::themed(darkSkin(f));
    char name[96];
    std::snprintf(name, sizeof name, "Light: skin with fill %08X has light surfaces", f);
    expect(luma(k.panel) > 0.7f && luma(k.bevel) > 0.7f && luma(k.well) > 0.7f && luma(k.raised) > 0.7f && luma(k.labelBg) > 0.7f &&
               luma(k.cap) > 0.7f,
           name);
    std::snprintf(name, sizeof name, "Light: skin with fill %08X has light displays", f);
    expect(k.lcdBg == P.field && k.graphBg == P.field && k.valueBg == P.field, name);
    std::snprintf(name, sizeof name, "Light: skin with fill %08X has dark ink (4.5:1)", f);
    expect(theme::contrastRatio(k.text, k.panel) >= 4.5f && theme::contrastRatio(k.textDim, P.surface800) >= 4.5f &&
               theme::contrastRatio(k.lcdText, k.lcdBg) >= 4.5f && theme::contrastRatio(k.valueText, k.valueBg) >= 4.5f,
           name);
    std::snprintf(name, sizeof name, "Light: skin with fill %08X keeps a lit colour at 3:1", f);
    expect(theme::contrastRatio(k.fill, P.surface800) >= 2.95f, name);
    std::snprintf(name, sizeof name, "Light: skin with fill %08X has knob rails at about 3:1", f);
    expect(theme::contrastRatio(k.rail, P.surface800) >= 2.8f, name);
    std::snprintf(name, sizeof name, "Light: skin with fill %08X is stable when themed twice", f);
    expect(same(skin::themed(k), k), name);
  }
  {
    const skin::MeterLook m = skin::themed(skin::MeterLook{});
    expect(m.bg == P.well, "Light: meter tracks are the recessed well (not white, not black)");
  }

  // 3. Raw colours by role.
  expect(skin::light::role(hex(0x1B1F21)) == P.field, "Light: the darkest neutral is the field");
  expect(luma(skin::light::role(hex(0x3F484D))) > 0.7f, "Light: a slate panel is a light surface");
  expect(theme::contrastRatio(skin::light::role(hex(0xE4E8EB)), P.surface800) >= 4.5f, "Light: light caption ink turns dark");
  expect(luma(skin::light::role(hex(0x2E4A7A))) > 0.7f, "Light: a dark tinted panel is a light tinted card");
  expect(theme::contrastRatio(skin::light::role(hex(0xFF9637)), P.surface800) >= 2.95f, "Light: a lit orange stays lit at 3:1");
  {
    bool ok = true;
    for (ImU32 c : raws) {
      const ImU32 once = skin::light::role(c);
      ok = ok && skin::light::accent(skin::light::accent(c)) == skin::light::accent(c) && skin::light::surface(skin::light::surface(c)) == skin::light::surface(c);
      ok = ok && ((once & IM_COL32_A_MASK) == (c & IM_COL32_A_MASK));
    }
    expect(ok, "Light: accent and surface are stable when applied twice; alpha is kept");
  }

  // 5. The text pass.
  {
    auto onCard = [&](ImU32 x) {
      return theme::contrastRatio(theme::mix(P.surface900, x | IM_COL32_A_MASK, static_cast<float>((x >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f), P.surface900);
    };
    expect((skin::light::textInk(P.surface800) & ~IM_COL32_A_MASK) == (P.textDim & ~IM_COL32_A_MASK), "Light text: surface-coloured ink becomes dim ink");
    expect(onCard(skin::light::textInk(P.textFaint)) >= 3.2f, "Light text: faint ink reads at 3.2:1 on the darkest card");
    expect(onCard(skin::light::textInk(theme::withAlpha(P.textDim, 0.45f))) >= 3.2f, "Light text: faded ink reads at 3.2:1");
    bool ok = true;
    for (ImU32 c : {P.hot, P.led, P.accent, hex(0x5489A8), hex(0x8F8D7C), P.textDim, P.text}) ok = ok && onCard(skin::light::textInk(c)) >= 4.5f;
    expect(ok, "Light text: coloured and grey ink reads at 4.5:1 on the darkest card");
    expect(skin::light::textInk(IM_COL32_WHITE) == IM_COL32_WHITE && skin::light::textInk(P.text) == P.text, "Light text: white and full ink are kept");
    auto on = [&](ImU32 ink, ImU32 fill) { return theme::contrastRatio(theme::mix(fill, ink | IM_COL32_A_MASK, static_cast<float>((ink >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f), fill); };
    expect(on(skin::light::inkOn(IM_COL32_WHITE, P.surface800), P.surface800) >= 4.5f, "Light text: white on a light card becomes ink");
    expect(on(skin::light::inkOn(P.textDim, P.accent), P.accent) >= 4.5f, "Light text: dim ink on a lit fill reads at 4.5:1");
    expect(on(skin::light::inkOn(P.text, hex(0x3A2A5A)), hex(0x3A2A5A)) >= 4.5f, "Light text: dark ink on a dark fill turns white");
    expect(skin::light::inkOn(P.text, P.surface900) == P.text, "Light text: ink that reads is kept");
  }

  // 4. Captions.
  expect(skin::minCaption(7.5f) >= 9.0f && skin::minCaption(8.0f) >= 9.0f && skin::minCaption(12.0f) == 12.0f, "Captions are at least 9 pt");
  theme::apply(true);

  ImGui::DestroyContext();
  return finish();
}
