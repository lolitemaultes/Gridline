#include "Theme.h"
#include "../core/ClampSafe.h"
#include "../core/HighContrast.h"
#include "App.h"
#include "ControlStyle.h"
#include "../../third_party/imgui/imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace gl::theme {

namespace {
Palette gPal;
Palette gBasePal;
bool gDark = true;
bool gHigh = false;  // K-475 A3
uint64_t gThemeGen = 0;
MarkTextureFn gMarkTex = nullptr;

constexpr ImU32 hex(uint32_t rrggbb, uint8_t a = 255) {
  return IM_COL32((rrggbb >> 16) & 0xFF, (rrggbb >> 8) & 0xFF, rrggbb & 0xFF, a);
}
// Pure white and black, named once: the far ends text is moved toward to read on a face (contrastText, readableOn,
// readableOnEach, lighten), not palette colours.
constexpr ImU32 kPureWhite = IM_COL32_WHITE, kPureBlack = IM_COL32_BLACK;
}  // namespace

const Palette& pal() { return gPal; }

ImU32 popupBg(const Palette& p) { return p.dark ? mix(p.surface900, p.surface800, 0.35f) : mix(p.surface800, p.paper, 0.6f); }

namespace {
std::vector<Palette> gPalStack;
}  // namespace

void pushPalette(const Palette& p) {
  gPalStack.push_back(gPal);
  gPal = p;
}

void popPalette() {
  if (gPalStack.empty()) return;
  gPal = gPalStack.back();
  gPalStack.pop_back();
}

void resetPaletteStack() {
  if (gPalStack.empty()) return;
  gPal = gBasePal;
  gPalStack.clear();
}

uint64_t generation() { return gThemeGen; }

bool isDark() { return gDark; }
bool isHighContrast() { return gHigh; }
void setHighContrast(bool high) {
  gHigh = high;
  apply(gDark);
}
void setHighContrastQuiet(bool high) { gHigh = high; }

ImU32 rgb(uint32_t rrggbb, float alpha) {
  const float a = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
  return hex(rrggbb, static_cast<uint8_t>(a * 255.0f + 0.5f));
}

ImU32 withAlpha(ImU32 c, float a) {
  const float af = std::isfinite(a) ? std::clamp(a, 0.0f, 1.0f) : 1.0f;
  uint32_t al = static_cast<uint32_t>(((c >> IM_COL32_A_SHIFT) & 0xFF) * af + 0.5f) & 0xFFu;
  return (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
}

ImU32 mix(ImU32 a, ImU32 b, float t) {
  const float tf = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
  auto ch = [&](int s) {
    float x = static_cast<float>((a >> s) & 0xFF), y = static_cast<float>((b >> s) & 0xFF);
    const float v = std::clamp(x + (y - x) * tf + 0.5f, 0.0f, 255.0f);
    return (static_cast<ImU32>(v) & 0xFFu) << s;
  };
  return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

ImVec4 vec(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

ImU32 lit(ImU32 role) {
  if (gPal.high) return readableOn(role, gPal.surface600, 3.0f);  // K-475 A3: every lit mark 3:1 on every face
  return gPal.dark ? role : mix(role, (role & IM_COL32_A_MASK) | hex(0x101418, 0), 0.34f);
}
ImU32 litRole(uint32_t rrggbb, float alpha) { return lit(rgb(rrggbb, alpha)); }

const FamilyRole& familyRole(Family f) {
  static const FamilyRole kTable[kFamilies] = {
      {Family::None, "", 0, "", ""},
      {Family::Synth, "synth", role::kStamp, "kStamp", "Synths and sound sources"},
      {Family::Sample, "sample", role::kSlice, "kSlice", "Samplers, drums and audio editing"},
      {Family::Space, "space", role::kGraph, "kGraph", "Delay, reverb, modulation, time"},
      {Family::Dynamics, "dynamics", role::kMenu, "kMenu", "Dynamics and loudness"},
      {Family::Tone, "tone", role::kMute, "kMute", "Filters, EQ, drive"},
      {Family::Voice, "voice", role::kSnap, "kSnap", "Voice, pitch and spectral"},
      {Family::Structure, "structure", role::kPlay, "kPlay", "Routing, control, notes, measuring"},
  };
  const int i = static_cast<int>(f);
  return kTable[i >= 0 && i < kFamilies ? i : 0];
}

Family familyFromColour(uint32_t rrggbb) {
  for (int i = 1; i < kFamilies; ++i)
    if (familyRole(static_cast<Family>(i)).rrggbb == (rrggbb & 0xFFFFFFu)) return static_cast<Family>(i);
  return Family::None;
}

ImU32 familyAccent(Family f, float alpha) {
  if (f == Family::None) return withAlpha(gPal.hot, alpha);
  return litRole(familyRole(f).rrggbb, alpha);
}

ImU32 familyPartner(Family f, float alpha) {
  // light yellow beside purple, blue and pink; sky blue beside orange; light purple beside the greens
  const Palette& p = gPal;
  uint32_t rrggbb = p.dark ? role::kPartnerWarm : role::kPartnerWarmLight;
  if (f == Family::Dynamics) rrggbb = p.dark ? role::kPartnerCool : role::kPartnerCoolLight;
  if (f == Family::Voice || f == Family::Structure) rrggbb = role::kPartnerPurple;
  const ImU32 accent = familyAccent(f) | IM_COL32_A_MASK;
  ImU32 c = litRole(rrggbb);
  // Moved on, light faces' darker way or dark faces' lighter way, until it reads on every face and is a step from the
  // accent in brightness as well as in hue.
  for (int i = 0; i < 24; ++i) {
    float worst = 99.0f;
    for (ImU32 face : {p.well, p.field, p.surface950, p.surface900, p.surface800, p.surface700}) worst = std::min(worst, contrastRatio(c, face | IM_COL32_A_MASK));
    if (worst >= 3.05f && contrastRatio(c, accent) >= 1.4f) break;
    c = mix(c, p.dark ? kPureWhite : kPureBlack, 0.06f);
  }
  return withAlpha(c, alpha);
}

ImU32 content(uint32_t rrggbb, float alpha) {
  ImU32 c = rgb(rrggbb, alpha);
  if (gPal.dark) return c;
  const int r = (rrggbb >> 16) & 0xFF, g = (rrggbb >> 8) & 0xFF, b = rrggbb & 0xFF;
  const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
  if (hi - lo < 32 && hi < 150) return mix(c, withAlpha(gPal.lineStrong, alpha), 0.55f);  // neutral dark grey
  return c;
}

ImU32 contrastText(ImU32 bg) {
  ImVec4 v = vec(bg);
  float lum = 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z;
  return lum > 0.55f ? kPureBlack : kPureWhite;
}

namespace {
ImU32 over(ImU32 bg, ImU32 fg) {  // fg (with its alpha) over an opaque bg
  const float a = static_cast<float>((fg >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  return mix(bg | IM_COL32_A_MASK, fg | IM_COL32_A_MASK, a);
}
}  // namespace

ImU32 chordToneMark(const Palette& p, ImU32* faces) {
  // The roll's row backgrounds (PianoRoll.cpp): the well, a black key's row, an out-of-scale row.
  const ImU32 well = p.well | IM_COL32_A_MASK;
  const ImU32 black = over(well, withAlpha(p.ink, 1.25f * (p.dark ? 0.16f : 0.05f)));
  const ImU32 outScale = over(black, withAlpha(p.ink, p.dark ? 0.22f : 0.08f));
  if (faces) faces[0] = well, faces[1] = black, faces[2] = outScale;
  return readableOnEach(rgb(theme::role::kSnap), {well, black, outScale}, 3.0f);
}

ImU32 chordToneWash(const Palette& p, bool root) { return over(p.well | IM_COL32_A_MASK, withAlpha(rgb(theme::role::kSnap), root ? 0.20f : 0.10f)); }

ImU32 tint(ImU32 role) { return gPal.whiteGlyphs ? (gPal.text & ~IM_COL32_A_MASK) | (role & IM_COL32_A_MASK) : lit(role); }
ImU32 tintRole(uint32_t rrggbb, float alpha) { return tint(rgb(rrggbb, alpha)); }

ImU32 clipInk(ImU32 base, bool muted) {
  const Palette& p = gPal;
  if (p.dark) return mix(base, p.clipInk, muted ? 0.0f : p.clipInkAmount);
  return mix(base, p.clipInk, muted ? 0.15f : p.clipInkAmount);
}

ImU32 primaryFaceText(ImU32 face) {
  return contrastRatio(kPureBlack, face) >= contrastRatio(kPureWhite, face) ? kPureBlack : kPureWhite;
}

ImU32 primaryFace(ImU32 hot, int state) {
  if (state <= 0) return hot;
  const ImU32 away = primaryFaceText(hot) == kPureBlack ? kPureWhite : kPureBlack;
  return mix(hot, away, state == 1 ? 0.12f : 0.22f);
}

float contrastRatio(ImU32 a, ImU32 b) {
  auto l = [](ImU32 c) {
    auto ch = [](uint32_t v) {
      const float s = static_cast<float>(v & 0xFF) / 255.0f;
      return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * ch(c >> IM_COL32_R_SHIFT) + 0.7152f * ch(c >> IM_COL32_G_SHIFT) + 0.0722f * ch(c >> IM_COL32_B_SHIFT);
  };
  const float x = l(a), y = l(b);
  return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}
ImU32 selectedStrip(const Palette& p) { return mix(p.surface700, p.paper, 0.04f); }
ImU32 knobGround(const Palette& p, const KnobSeat& seat) { return seat.ground ? seat.ground : seat.selected ? selectedStrip(p) : p.surface800; }
ImU32 knobCap(const Palette& p, const KnobSeat& seat) {
  const ImU32 ground = knobGround(p, seat);
  auto own = [&](bool selected) { return p.dark ? (selected ? mix(p.surface600, p.paper, 0.09f) : p.surface600) : selected ? p.surface800 : p.surface700; };
  ImU32 cap = own(seat.selected);
  if (seat.ground && contrastRatio(cap, ground) < kKnobCapContrast) {
    if (const ImU32 other = own(!seat.selected); contrastRatio(other, ground) >= kKnobCapContrast) return other;
    cap = own(p.dark);
  }
  ImU32 out = cap;  // (a palette of the user's own may have flatter faces)
  for (int i = 1; i <= 20 && contrastRatio(out, ground) < kKnobCapContrast; ++i) out = mix(cap, p.text, 0.03f * static_cast<float>(i));
  return out;
}
ImU32 knobCapHot(const Palette& p, const KnobSeat& seat) {
  const ImU32 cap = knobCap(p, seat), ground = knobGround(p, seat);
  if (p.dark || contrastRatio(cap, kPureBlack) <= contrastRatio(ground, kPureBlack)) return mix(cap, p.text, 0.12f);
  if (const ImU32 out = mix(cap, p.paper, 0.7f); contrastRatio(out, cap) >= 1.05f) return out;
  ImU32 out = ground;  // (it is white already: the first shade that stands out darker)
  for (int i = 1; i <= 20 && contrastRatio(out, ground) < kKnobCapContrast; ++i) out = mix(ground, p.text, 0.03f * static_cast<float>(i));
  return out;
}

ImU32 readableOn(ImU32 col, ImU32 bg, float ratio) {
  const ImU32 opaque = bg | IM_COL32_A_MASK;
  const ImU32 strong = contrastRatio(kPureWhite, opaque) >= contrastRatio(kPureBlack, opaque) ? kPureWhite : kPureBlack;
  ImU32 c = col;
  for (int i = 0; i < 24 && contrastRatio(c, opaque) < ratio; ++i) c = mix(c, strong, 0.12f);
  return contrastRatio(c, opaque) < ratio ? strong : c;
}

ImU32 readableOnEach(ImU32 col, std::initializer_list<ImU32> faces, float ratio) {
  auto worst = [&](ImU32 c) {
    float w = 99.0f;
    for (ImU32 f : faces) w = std::min(w, contrastRatio(c, f | IM_COL32_A_MASK));
    return w;
  };
  const ImU32 white = kPureWhite, black = kPureBlack;
  const ImU32 strong = worst(white) >= worst(black) ? white : black;
  ImU32 c = col;
  for (int i = 0; i < 30 && worst(c) < ratio; ++i) c = mix(c, strong, 0.10f);
  return worst(c) < ratio ? strong : c;
}

namespace {
struct QuietInks {
  int frame = -1, n = 0;
  ImU32 c[8] = {};
};
QuietInks& quiet() {
  static QuietInks q;
  const int f = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0;
  if (q.frame != f) q.frame = f, q.n = 0;
  return q;
}
}  // namespace
void quietInk(ImU32 col) {
  QuietInks& q = quiet();
  for (int i = 0; i < q.n; ++i)
    if (q.c[i] == (col | IM_COL32_A_MASK)) return;
  if (q.n < 8) q.c[q.n++] = col | IM_COL32_A_MASK;
}
bool isQuietInk(ImU32 col) {
  QuietInks& q = quiet();
  for (int i = 0; i < q.n; ++i)
    if (q.c[i] == (col | IM_COL32_A_MASK)) return true;
  return false;
}
int quietInks(ImU32* out, int max) {
  QuietInks& q = quiet();
  const int n = std::min(q.n, max);
  for (int i = 0; i < n; ++i) out[i] = q.c[i];
  return n;
}

// G2b: faint text now reads at AA, as strong as some enabled labels; a disabled label (exempt from AA) stays a
// clear step quieter than an enabled one: 1.5 below an enabled label's contrast on its face, at least 2:1, and never
// stronger than faint text.
ImU32 disabledInk(const Palette& p, ImU32 face) {
  // HUNT-1119 after G2b: halfway from the enabled ink to its face. G2b raised textFaint to AA, so textFaint (the old
  // start) is nearly as bright as a live label on a dark face; half the way keeps a disabled label readable (about
  // 2.4:1 or more) and clearly quieter (at most 0.75x the enabled ink's brightness in Dark and its distance from the
  // face in Light; test_hunt1119_disabled_ink)
  return mix(readableOn(p.text, face, 4.5f), face, 0.5f);
}

ButtonLook buttonLook(const Palette& p, ButtonKind kind, bool on, bool hov, bool held, bool disabled) {
  ButtonLook b{};
  b.edgeW = 1.0f;
  b.underline = false;
  if (disabled) {
    b.face = mix(p.surface700, p.surface800, 0.5f);
    b.edge = p.line;
    b.text = disabledInk(p, b.face);
    return b;  // K-542: a disabled toggle that is on is as flat as one that is off (no underline)
  }
  b.face = held ? p.surface600 : hov ? mix(p.surface700, p.surface600, 0.5f) : p.surface700;
  b.edge = hov ? p.lineStrong : p.line;
  if (kind == ButtonKind::Primary) {
    // Raised and a step lighter (darker on light faces: toward the text), a firm edge; no lit colour.
    b.face = mix(b.face, p.text, held ? 0.10f : hov ? 0.22f : 0.16f);
    b.edge = mix(p.lineStrong, p.text, hov ? 0.5f : 0.35f);
  } else if (kind == ButtonKind::Toggle && on) {
    // K-542 (user 2026-12-17): on is the soft accent tint with the label in the accent; no lit edge, no underline
    const FaceLook f = switchLook(p, true, hov, held);
    b.face = f.face, b.text = f.text;
    return b;
  }
  b.text = readableOn(p.text, b.face, 4.5f);
  return b;
}

// K-542: see Theme.h.
ImU32 trackFill(const Palette& p) { return p.dark ? p.surface950 : p.field; }
ImU32 trackEdge(const Palette& p) { return p.dark && !p.high ? 0 : p.line; }
ImU32 onTint(const Palette& p, ImU32 accent, ImU32 under) {
  ImU32 f = mix(under, accent ? accent : p.hot, p.dark ? 0.25f : 0.20f) | IM_COL32_A_MASK;
  // kept dark enough (light enough, on light faces) for an accent label to reach AA on it: a light accent (green,
  // yellow) over a lifted face could leave no colour that reads at 4.5:1 (as K-492's clearFace keeps lit faces)
  const ImU32 side = p.dark ? IM_COL32_WHITE : IM_COL32_BLACK, back = p.dark ? IM_COL32_BLACK : IM_COL32_WHITE;
  for (int i = 0; i < 40 && contrastRatio(side, f) < 5.2f; ++i) f = mix(f, back, 0.05f) | IM_COL32_A_MASK;
  return f;
}
ImU32 accentInk(const Palette& p, ImU32 accent, std::initializer_list<ImU32> faces) {
  const ImU32 a = (accent ? accent : p.hot) | IM_COL32_A_MASK;
  // lightened on dark faces, a darker accent on light ones; then only as far again as AA needs on every face
  return readableOnEach(p.dark ? mix(a, IM_COL32_WHITE, 0.30f) : mix(a, IM_COL32_BLACK, 0.30f), faces, 4.5f);
}
ImU32 shownTab(const Palette& p) { return segmentLook(p, true, false, false).face; }  // one tint with the lit buttons
ImU32 shownTabInk(const Palette& p) { return segmentLook(p, true, false, false).text; }
FaceLook segmentLook(const Palette& p, bool on, bool hov, bool held, bool disabled, ImU32 accent) {
  const ImU32 track = trackFill(p);
  FaceLook f{};
  f.edge = 0;
  if (disabled) {
    f.face = on ? mix(track, p.textFaint, 0.12f) | IM_COL32_A_MASK : 0;
    f.text = disabledInk(p, on ? f.face : track);
    return f;
  }
  if (on) {
    const ImU32 rest = onTint(p, accent, p.dark ? track : p.paper);
    const ImU32 lift = mix(rest, p.text, 0.06f) | IM_COL32_A_MASK;
    f.face = held || hov ? lift : rest;
    f.text = accentInk(p, accent, {rest, lift});
    // K-628: in high contrast lit is more than a colour: a line in the accent round the tint, seen on it and on what is round it
    if (p.high) f.ring = readableOnEach((accent ? accent : p.hot) | IM_COL32_A_MASK, {rest, lift, track, p.surface900, p.surface800}, 3.0f);
    return f;
  }
  f.face = held ? mix(track, p.text, 0.12f) | IM_COL32_A_MASK : hov ? mix(track, p.text, 0.07f) | IM_COL32_A_MASK : 0;
  f.text = readableOn(hov || held ? p.text : p.textDim, f.face ? f.face : track, 4.5f);
  return f;
}
BarLook barLook(const Palette& p, ImU32 ground, ImU32 accent, bool hov, bool held, bool quiet, ImU32 rest) {
  // of the lit cell's strength (onTint: 0.25 dark, 0.20 light): 60 %, 80 % while pointed at or dragged
  const float full = p.dark ? 0.25f : 0.20f, k = (hov || held ? 0.80f : 0.60f) * (quiet ? 0.5f : 1.0f);
  const float alpha = p.high ? 0.35f : full * k;
  ImU32 c = (accent ? accent : p.hot) | IM_COL32_A_MASK;
  BarLook l{};
  l.fill = withAlpha(c, alpha);
  ImU32 on = mix(ground, c, alpha) | IM_COL32_A_MASK;
  if (!p.dark && !p.high) {
    // The accents of the Light theme are darkened to read as lines and text; at this strength over white they turn grey.
    // Same hue, purer and at least as light, over the white of the field at rest, so pointing at it does not grey it.
    float h, s, v;
    const ImVec4 f = ImGui::ColorConvertU32ToFloat4(c);
    ImGui::ColorConvertRGBtoHSV(f.x, f.y, f.z, h, s, v);
    const float low = 1.0f - 0.95f * (1.0f - v * (1.0f - s)) / 0.80f;  // the drag stays under the lit cell of this colour
    v += (std::max(v, 0.7f) - v) * std::min(1.0f, 2.0f * s);  // (a grey stays as dark as it is)
    s = gl::clampSafe(1.0f - low / v, 0.0f, std::min(std::max(s, 0.8f), s * 1.5f));
    c = ImGui::ColorConvertFloat4ToU32(ImColor::HSV(h, s, v));
    l.fill = on = mix(rest ? rest : ground, c, alpha) | IM_COL32_A_MASK;
  }
  l.name = readableOnEach(quiet ? p.textFaint : p.textDim, {ground, on}, 4.6f);
  l.value = readableOnEach(held ? (p.dark ? p.paper : p.text) : quiet ? p.textFaint : p.text, {ground, on}, 4.6f);
  return l;
}
// K-628: the one outline of a button, in windows and in plugins. Light: the face is nearly the panel's own colour, so the
// outline shows the button: 3:1 on both panels. High contrast: the strong neutral line. Dark: the quiet hairline.
static ImU32 buttonEdge(const Palette& p, bool hov, bool held) {
  if (p.high) return hov || held ? p.text : p.lineStrong;
  if (p.dark) return hov ? p.lineStrong : p.line;
  return readableOnEach(hov || held ? mix(p.lineStrong, p.text, 0.35f) : p.lineStrong, {p.surface900, p.surface800}, 3.0f);
}
FaceLook switchLook(const Palette& p, bool on, bool hov, bool held, bool disabled, ImU32 accent) {
  FaceLook f{};
  if (disabled) {
    f.face = mix(p.surface700, p.surface800, 0.5f);
    f.edge = p.line;
    f.text = disabledInk(p, f.face);
    return f;
  }
  const ImU32 plain = held ? p.surface600 : hov ? mix(p.surface700, p.surface600, 0.5f) : p.surface700;
  f.edge = buttonEdge(p, hov, held);
  if (on) {  // K-628: one lit face for every control: the joined switch's
    const FaceLook s = segmentLook(p, true, hov, held, false, accent);
    f.face = s.face, f.text = s.text, f.ring = s.ring;
  } else {
    f.face = plain;
    f.text = readableOn(p.text, plain, 4.5f);
  }
  return f;
}

FaceLook buttonLook(const Palette& p, bool on, bool hov, bool held, bool disabled, ImU32 accent) {
  FaceLook f = switchLook(p, on, hov, held, disabled, accent);
  if (disabled || p.high) return f;
  // dark: the hairline is darker than the panels, so the face shows the button: a clear step from both panels
  if (p.dark && !on) {
    ImU32 rest = p.surface700;  // hovered and held faces rise by as much as the resting one, so their order stays
    for (int i = 0; i < 12 && std::min(contrastRatio(rest, p.surface900), contrastRatio(rest, p.surface800)) < 1.4f; ++i)
      rest = mix(rest, p.text, 0.04f) | IM_COL32_A_MASK, f.face = mix(f.face, p.text, 0.04f) | IM_COL32_A_MASK;
    f.text = readableOn(p.text, f.face, 4.5f);
  }
  if (on && held) f.face = mix(f.face, p.text, p.dark ? 0.08f : 0.07f) | IM_COL32_A_MASK, f.text = readableOn(f.text, f.face, 4.5f);
  return f;
}
FaceLook mainLook(const Palette& p, bool hov, bool held, bool disabled, ImU32 accent) {
  if (disabled) return buttonLook(p, false, false, false, true);  // greyed: as every other greyed button, nothing of the accent
  FaceLook f{};
  const ImU32 a = accent ? accent : p.hot;
  f.face = primaryFace(a, held ? 2 : hov ? 1 : 0);
  f.edge = 0;
  f.text = primaryFaceText(a);
  return f;
}

float brightnessAmount(float brightness) {
  const float b = std::clamp(brightness, -1.0f, 1.0f);
  if (b >= 0.0f) return 0.22f * b;  // at most ~1/5 of the way to white (unchanged)
  // Darker: as before near 0 (0.22 per unit), then on to the pitch-black faces at -1.
  const float t = -b;
  return -(0.22f * t + 0.78f * t * t * t * t);
}

namespace {
Tweaks gTweaks;

// K-177: the pitch-black faces brightness -100% reaches (both modes). The steps between the
// surfaces stay (chrome, panels, buttons, hover), hairlines and grid lines stay darker than
// the faces they divide, as on the stock dark faces, so nothing crosses on the way down.
struct BlackFaces {
  uint32_t surface950 = 0x000000, surface900 = 0x060707, surface800 = 0x111315, surface700 = 0x1B1E20, surface600 = 0x262A2D;
  uint32_t line = 0x000000, lineStrong = 0x3A4145, well = 0x121416, field = 0x000000;
  uint32_t gridBar = 0x000000, gridBeat = 0x060708, gridStep = 0x0B0D0E, stepOff = 0x1C1F22, stepOffAlt = 0x2A1C21;
};

// Moves a colour toward white (amount > 0) or toward its pitch-black face `black` (< 0), alpha kept.
ImU32 lighten(ImU32 c, float amount, uint32_t black) {
  if (amount == 0.0f) return c;
  const ImU32 target = (c & IM_COL32_A_MASK) | (amount > 0 ? (kPureWhite & ~IM_COL32_A_MASK) : (hex(black) & ~IM_COL32_A_MASK));
  return mix(c, target, std::min(1.0f, std::fabs(amount)));
}

// K-492: `from` moved toward `to` only as far as it must for `ok` (bisected on the mix; `to` itself when even that fails).
template <class Ok>
static ImU32 nearestReadable(ImU32 from, ImU32 to, const Ok& ok) {
  if (!ok(mix(from, to, 1.0f))) return mix(from, to, 1.0f);
  float lo = 0.0f, hi = 1.0f;
  for (int i = 0; i < 24; ++i) {
    const float mid = 0.5f * (lo + hi);
    (ok(mix(from, to, mid)) ? hi : lo) = mid;
  }
  return mix(from, to, hi);
}

// K-492: `c` at full brightness, its hue and saturation kept (alpha kept).
static ImU32 brightest(ImU32 c) {
  const ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
  float h = 0, sat = 0, val = 0, r = 0, g = 0, b = 0;
  ImGui::ColorConvertRGBtoHSV(v.x, v.y, v.z, h, sat, val);
  ImGui::ColorConvertHSVtoRGB(h, sat, 1.0f, r, g, b);
  return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, v.w));
}

void applyTweaks(Palette& p, const Tweaks& t) {
  auto unit = [](float v) { return std::isfinite(v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f; };
  const float b = brightnessAmount(unit(t.brightness));
  const float hue = unit(t.hue), sat = unit(t.saturation);
  const float k = unit(t.contrast);
  const BlackFaces K;
  const std::pair<ImU32*, uint32_t> faces[] = {{&p.surface950, K.surface950}, {&p.surface900, K.surface900}, {&p.surface800, K.surface800},
                                               {&p.surface700, K.surface700}, {&p.surface600, K.surface600}, {&p.line, K.line},
                                               {&p.lineStrong, K.lineStrong}, {&p.well, K.well},           {&p.field, K.field},
                                               {&p.gridBar, K.gridBar},       {&p.gridBeat, K.gridBeat},   {&p.gridStep, K.gridStep},
                                               {&p.stepOff, K.stepOff},       {&p.stepOffAlt, K.stepOffAlt}};
  for (const auto& [c, black] : faces) *c = lighten(*c, b, black);
  // K-104: the panels' tint: their hue turned and their colour raised or taken out (role colours,
  // text and glyphs keep theirs).
  if (hue != 0.0f || sat != 0.0f) {
    const float turn = hue * 0.5f;
    for (const auto& fc : faces) {
      ImU32& c = *fc.first;
      const ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
      float h = 0, sv = 0, val = 0;
      ImGui::ColorConvertRGBtoHSV(v.x, v.y, v.z, h, sv, val);
      h = h + turn - std::floor(h + turn);
      sv = sat >= 0.0f ? sv + (0.45f - sv) * sat : sv * (1.0f + sat);
      float r = 0, g = 0, bl = 0;
      ImGui::ColorConvertHSVtoRGB(h, std::clamp(sv, 0.0f, 1.0f), val, r, g, bl);
      c = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, bl, v.w));
    }
  }
  if (b < 0.0f) {
    // K-177: light faces taken down far enough read as dark ones: the text, glyph and knob
    // roles become the dark theme's once those read better, so nothing dark sits on near-black panels.
    if (!p.dark) {
      const Palette d = makePalette(true, Tweaks{});
      if (contrastRatio(d.text, p.surface900) > contrastRatio(p.text, p.surface900)) {
        p.dark = true;
        p.text = d.text, p.textDim = d.textDim, p.textFaint = d.textFaint;
        p.stepOn = d.stepOn, p.knobFill = d.knobFill, p.logo = d.logo;
        p.keyWhite = d.keyWhite, p.keyBlack = d.keyBlack;
        p.clipInk = d.clipInk, p.clipInkAmount = d.clipInkAmount;
      }
    }
    // Readable on the way down: text at least 4.5:1 on the panels, dim text 3:1, faint 2:1
    // (moved toward paper / ink only as far as needed).
    const ImU32 strong = p.dark ? p.paper : p.ink;
    auto keep = [&](ImU32& c, float ratio) {
      for (int i = 0; i < 20 && contrastRatio(c, p.surface900) < ratio; ++i) c = mix(c, strong, 0.12f);
    };
    keep(p.text, 4.5f);
    keep(p.textDim, 3.0f);
    keep(p.textFaint, 2.0f);
  }
  // Contrast: text and lines move away from (or toward) the panel colour.
  if (k != 0.0f) {
    const ImU32 strong = p.dark ? p.paper : p.ink, panel = p.surface900;
    auto push = [&](ImU32& c, float amt) { c = k > 0 ? mix(c, strong, k * amt) : mix(c, panel, -k * amt); };
    push(p.text, 0.7f);
    push(p.textDim, 0.55f);
    push(p.textFaint, 0.45f);
    push(p.lineStrong, 0.35f);
    // Hairlines go darker on dark slate (lighter on the light variant) for more contrast.
    const ImU32 deep = p.dark ? p.ink : p.paper;
    p.line = k > 0 ? mix(p.line, deep, k * 0.35f) : mix(p.line, panel, -k * 0.5f);
  }
  if (t.accent != Tweaks::kKeep) p.accent = hex(t.accent & 0xFFFFFF);
  if (t.hot != Tweaks::kKeep) p.hot = hex(t.hot & 0xFFFFFF);
  if (t.led != Tweaks::kKeep) p.led = hex(t.led & 0xFFFFFF), p.meterLow = p.led;
  if (t.playhead != Tweaks::kKeep) p.playhead = hex(t.playhead & 0xFFFFFF);
  if (t.stepEven != Tweaks::kKeep) p.stepOff = hex(t.stepEven & 0xFFFFFF);  // K-104
  if (t.stepOdd != Tweaks::kKeep) p.stepOffAlt = hex(t.stepOdd & 0xFFFFFF);
  p.chrome = p.surface950;
  // K-177: white text and glyphs, on dark faces (light faces keep their dark text: white on
  // them would not read). Dim and faint text stay steps of the same white over the panels.
  if (t.whiteText && p.dark) {
    p.text = p.paper;
    p.textDim = mix(p.paper, p.surface900, 0.22f);  // G2b: both at AA on the panels
    p.textFaint = mix(p.paper, p.surface900, 0.38f);
    p.logo = p.paper;
    p.stepOn = mix(p.stepOn, p.paper, 0.6f);
    p.knobFill = mix(p.knobFill, p.paper, 0.6f);
    p.clipInkAmount = 0.62f;
    p.whiteGlyphs = true;
  }
  // K-492: no tweak makes text or the lit colour less readable than the stock theme has them, up to AA (text 4.5:1,
  // or as readable as the stock colour is there when that is less), on every face they are drawn on
  // (panels, buttons, fields, wells). A colour too close to a face moves toward white or black only as far as it must:
  // a dark red lit colour on dark olive panels is lightened, the hue kept. Every screen gets it from the palette.
  if (!(t == Tweaks{})) {
    const Palette stock = makePalette(p.dark, Tweaks{});
    ImU32 Palette::* const faceRoles[] = {&Palette::surface950, &Palette::surface900, &Palette::surface800, &Palette::surface700, &Palette::field, &Palette::well};
    // Each colour keeps the side it has in the stock theme (light text and lit colour on dark faces, dark on light
    // ones): it moves further to that side, and a face it cannot clear even at white (or black), such as dark faces
    // made mid-grey by the brightness, moves back the other way until it does. Both only ever move apart, so it settles.
    auto lum = [](ImU32 c) { return contrastRatio(c, kPureBlack); };
    auto guard = [&](ImU32 Palette::*role, float target) {
      const ImU32 side = lum(stock.*role) >= lum(stock.surface900) ? p.paper : p.ink, back = side == p.paper ? p.ink : p.paper;
      for (int pass = 0; pass < 2; ++pass)
        for (const auto f : faceRoles) {
          const float need = std::min(target, contrastRatio(stock.*role, stock.*f));
          if (contrastRatio(p.*role, p.*f) >= need) continue;
          auto ok = [&](ImU32 c) { return contrastRatio(c, p.*f) >= need; };
          // toward paper, a colour first brightens in its own hue (a dark red lit colour becomes a clear red, not a
          // pale pink), and only then, if that is not enough, toward paper itself
          const ImU32 vivid = side == p.paper ? brightest(p.*role) : side;
          const ImU32 viaHue = nearestReadable(p.*role, vivid, ok);
          p.*role = ok(viaHue) ? viaHue : nearestReadable(vivid, side, ok);
          if (contrastRatio(p.*role, p.*f) < need) p.*f = nearestReadable(p.*f, back, [&](ImU32 c) { return contrastRatio(p.*role, c) >= need; });
        }
    };
    guard(&Palette::text, 4.5f);
    guard(&Palette::textDim, 4.5f);
    guard(&Palette::textFaint, 4.5f);  // G2b
    guard(&Palette::hot, 4.5f);
  }
  // K-395: defensive readability invariant — text must never become unreadable against its panel.
  const float minTextContrast = k < 0.0f ? 2.0f : 4.5f;
  if (contrastRatio(p.text, p.surface900) < minTextContrast) {
    const ImU32 strong = contrastRatio(p.paper, p.surface900) >= contrastRatio(p.ink, p.surface900) ? p.paper : p.ink;
    for (int i = 0; i < 20 && contrastRatio(p.text, p.surface900) < minTextContrast; ++i) p.text = mix(p.text, strong, 0.15f);
  }
}
}  // namespace

const Tweaks& tweaks() { return gTweaks; }

// G2b: the chord-tone colours are set by contrast against the grid well, so Light reads like Dark: the fill takes the
// least kSnap alpha (from the stock 0.10 / 0.20) whose composite over the well is the step asked for; the mark moves
// kSnap toward the side away from the well only as far as 3:1 needs.
static ImU32 overWell(ImU32 c, float a) { return mix(gPal.well, (c & ~IM_COL32_A_MASK) | IM_COL32_A_MASK, a); }
ImU32 chordToneFill(bool root) {
  const ImU32 c = chordToneMark(root);
  const float need = root ? 1.6f : 1.25f;
  float a = root ? 0.20f : 0.10f;
  while (a < 1.0f && contrastRatio(overWell(c, a), gPal.well) < need) a += 0.01f;
  return withAlpha(c, std::min(a, 1.0f));
}
ImU32 chordToneMark(bool) {
  const ImU32 c = litRole(role::kSnap);
  const ImU32 away = contrastRatio(gPal.paper, gPal.well) >= contrastRatio(gPal.ink, gPal.well) ? gPal.paper : gPal.ink;
  return nearestReadable(c, away, [](ImU32 m) { return contrastRatio(m, gPal.well) >= 3.0f; });
}


namespace {
Palette gDarkFaces;
}  // namespace

const Palette& darkFaces() { return gPal.dark ? gPal : gDarkFaces; }

void setTweaks(const Tweaks& t) {
  gTweaks = t;
  apply(gDark);
}

void applyWithTweaks(bool dark, const Tweaks& t) {
  gTweaks = t;
  apply(dark);
}

namespace {
// K-475 A3: the high-contrast palettes. Near-black (or white) faces, white (or black) text, every line and
// state role at least 3:1 on every face (k475 test), a focus colour used for nothing else.
Palette highContrastPalette(bool dark) {
  Palette p{};
  p.dark = dark;
  p.high = true;
  p.paper = hex(highcontrast::kPaper);
  p.ink = hex(highcontrast::kInk);
  const highcontrast::Roles& r = dark ? highcontrast::kDark : highcontrast::kLight;
  p.surface950 = hex(r.surface950);
  p.surface900 = hex(r.surface900);
  p.surface800 = hex(r.surface800);
  p.surface700 = hex(r.surface700);
  p.surface600 = hex(r.surface600);
  p.line = hex(r.line);
  p.lineStrong = hex(r.lineStrong);
  p.text = hex(r.text);
  p.textDim = hex(r.textDim);
  p.textFaint = hex(r.textFaint);
  p.accent = hex(r.accent);
  p.hot = hex(r.hot);
  p.focus = hex(r.focus);
  p.led = hex(r.led);
  p.danger = hex(r.danger);
  p.playhead = hex(r.playhead);
  p.meterLow = hex(r.meterLow);
  p.meterMid = hex(r.meterMid);
  p.stepOff = hex(r.stepOff);
  p.stepOffAlt = hex(r.stepOffAlt);
  p.stepOn = hex(r.stepOn);
  p.gridBar = hex(r.gridBar);
  p.gridBeat = hex(r.gridBeat);
  p.gridStep = hex(r.gridStep);
  p.well = hex(r.well);
  p.field = hex(r.field);
  p.knobFill = hex(r.knobFill);
  p.keyWhite = hex(r.keyWhite);
  p.keyBlack = hex(r.keyBlack);
  p.logo = dark ? p.paper : p.ink;
  p.chrome = p.surface950;
  p.meterHigh = p.danger;
  p.clipInk = dark ? p.paper : p.ink;
  p.clipInkAmount = 0.6f;
  p.whiteGlyphs = false;
  p.solo = p.hot;
  p.muteLamp = p.led;
  p.arm = p.danger;
  p.loopStrip = p.hot;  // no meaning carried by alpha below 0.5
  p.monitor = p.hot;
  p.launch = p.led;
  p.selection = withAlpha(p.accent, 0.5f);
  return p;
}
}  // namespace

Palette makePalette(bool dark, const Tweaks& t, bool high) { return high ? highContrastPalette(dark) : makePalette(dark, t); }

Palette makePalette(bool dark, const Tweaks& t) {
  Palette p{};
  p.dark = dark;
  p.paper = hex(0xFFFFFF);
  p.ink = hex(0x000000);
  if (dark) {
    // Studio slate (J-13): the reference DAW's form colour roles — slate
    // panels (#3F484D family), dark fields (#262B2F), light-grey captions
    // (#C9CFD3), orange lit glyphs, green LEDs — drawn by Gridline.
    p.accent = hex(0xFF9E3D);
    p.danger = hex(0xFF5B53);
    p.surface950 = hex(0x262C30);
    p.surface900 = hex(0x353D42);
    p.surface800 = hex(0x434C51);
    p.surface700 = hex(0x4F595E);
    p.surface600 = hex(0x5D676C);
    p.line = hex(0x293034);
    p.lineStrong = hex(0x5A6368);
    p.text = hex(0xD5DBDF);
    p.textDim = hex(0xB9C0C3);  // G2b: AA (4.5:1) on chrome, panels, wells and fields; 3:1 on raised faces
    p.textFaint = hex(0xA2A9AC);
    p.stepOff = hex(0x4A535A);
    p.stepOffAlt = hex(0x5E4A52);
    p.stepOn = hex(0xE3E8EB);
    p.gridBar = hex(0x1D2225);
    p.gridBeat = hex(0x283034);
    p.gridStep = hex(0x2E363A);
    p.playhead = hex(0xC6F07A);
    p.logo = p.paper;
    p.chrome = p.surface950;
    p.hot = hex(0xFFB547);
    p.led = hex(0xA8E44A);
    p.well = hex(0x30373B);
    p.field = hex(0x23282B);
    p.knobFill = hex(0xCFD8DD);
    p.keyWhite = hex(0xDCE1E4);
    p.keyBlack = hex(0x1E2225);
  } else {
    // Light studio variant (J-14): the same colour roles on light slate —
    // pale panels (#E3E8EB family) on a darker chrome, white fields, an
    // orange lit glyph deep enough to read on light faces, green LEDs.
    p.accent = hex(0xE07A12);
    p.danger = hex(0xE0443C);
    p.surface950 = hex(0xC9D1D6);
    p.surface900 = hex(0xE0E5E8);
    p.surface800 = hex(0xEEF1F3);
    p.surface700 = hex(0xD5DCE0);
    p.surface600 = hex(0xC4CDD2);
    p.line = hex(0xB7C0C6);
    p.lineStrong = hex(0x929DA4);
    p.text = hex(0x1B2226);
    p.textDim = hex(0x3F484D);  // G2b: as the dark theme's
    p.textFaint = hex(0x535A5E);
    p.stepOff = hex(0xC8D0D5);
    p.stepOffAlt = hex(0xDCC6CD);
    p.stepOn = hex(0x5A666D);
    p.gridBar = hex(0x97A2A9);
    p.gridBeat = hex(0xB6BFC5);
    p.gridStep = hex(0xC9D0D5);
    p.playhead = hex(0x3E8E14);
    p.logo = p.ink;
    p.chrome = p.surface950;
    p.hot = hex(0xD96A00);
    p.led = hex(0x4CA81C);
    p.well = hex(0xD8DEE2);
    p.field = hex(0xFAFBFC);
    p.knobFill = hex(0x4A555B);
    p.keyWhite = hex(0xFFFFFF);
    p.keyBlack = hex(0x2A3135);
  }
  p.clipInk = dark ? p.paper : p.ink;
  p.clipInkAmount = dark ? 0.45f : 0.42f;
  p.whiteGlyphs = false;
  p.meterLow = dark ? hex(0x86D64A) : hex(0x4CA81C);
  p.meterMid = dark ? hex(0xF2D04A) : hex(0xD9A800);
  // K-79 roles: derived from the palette's own colours (and the user's tweaks) below.
  constexpr ImU32 kUnset = 0;
  p.solo = p.muteLamp = p.arm = p.loopStrip = p.monitor = p.launch = p.selection = kUnset;
  p.meterHigh = p.danger;
  applyTweaks(p, t);
  if (p.solo == kUnset) p.solo = p.hot;
  if (p.muteLamp == kUnset) p.muteLamp = p.led;
  if (p.arm == kUnset) p.arm = p.danger;
  if (p.loopStrip == kUnset) p.loopStrip = withAlpha(p.hot, 0.55f);
  if (p.monitor == kUnset) p.monitor = p.hot;
  if (p.launch == kUnset) p.launch = p.led;
  if (p.selection == kUnset) p.selection = withAlpha(p.accent, 0.35f);
  // K-475 A3: the focus outline is the accent outside high contrast, taken as far toward ink or paper as it must go to
  // read 3:1 on every face (WCAG 2.2 focus appearance); it is drawn only while keyboard focus is on.
  p.focus = readableOnEach(p.accent, {p.field, p.well, p.surface950, p.surface900, p.surface800, p.surface700, p.surface600}, 3.0f);
  return p;
}

void apply(bool dark) {
  gDark = dark;
  gBasePal = makePalette(dark, gTweaks, gHigh);
  gDarkFaces = gBasePal.dark ? gBasePal : makePalette(true, gTweaks, gHigh);
  // K-395: if apply() runs while a temporary palette (plugin skin / Smooth faces) is pushed,
  // update the stack's base slot so unwinding scopes always lands on the new theme rather than
  // restoring the previous theme's palette.
  if (gPalStack.empty())
    gPal = gBasePal;
  else
    gPalStack[0] = gBasePal;
  ++gThemeGen;
  applyImGuiStyle();
}

void applyImGuiStyle() {
  if (!ImGui::GetCurrentContext()) return;
  const Palette& p = gBasePal;
  const bool dark = p.dark;  // K-177: light faces taken down to near black are styled as dark ones

  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowPadding = ImVec2(kS2, kS2);
  s.FramePadding = ImVec2(kS2, (kControlH - kFontBody) * 0.5f);  // 24 px controls
  s.ItemSpacing = ImVec2(kS2, 6);  // 6 px rows: the one off-scale value, keeps lists and editors dense
  s.ItemInnerSpacing = ImVec2(kS2, kS1);
  s.CellPadding = ImVec2(kS2, kS1);
  s.IndentSpacing = kS4;
  s.ScrollbarSize = 10;
  s.ScrollbarRounding = 10;
  s.ScrollbarPadding = 2;
  s.GrabMinSize = 12;
  s.GrabRounding = kRadiusSmBase;
  s.WindowBorderSize = 1;
  s.ChildBorderSize = 1;
  s.PopupBorderSize = 1;
  s.FrameBorderSize = 1;  // fields, checkboxes and sliders read as controls on every surface
  s.TabBorderSize = p.high ? 1.0f : 0.0f;  // K-475 A3: tabs outlined in high contrast
  s.TabBarBorderSize = 1;
  s.TabBarOverlineSize = p.high ? 2.0f : 0.0f;  // the focused pane's tab is tinted; high contrast also keeps the bar
  s.WindowRounding = kRadiusLgBase;
  s.ChildRounding = kRadiusLgBase;
  s.FrameRounding = kRadiusBase;
  s.PopupRounding = kRadiusLgBase;
  s.TabRounding = kRadiusBase;
  s.WindowMinSize = ImVec2(160, 96);
  s.WindowTitleAlign = ImVec2(0.0f, 0.5f);
  s.WindowMenuButtonPosition = ImGuiDir_None;  // no docking triangle in tab bars
  s.DockingNodeHasCloseButton = false;         // one close button per tab, not per node
  s.TabCloseButtonMinWidthSelected = 0.0f;     // close buttons appear on hover
  s.TabCloseButtonMinWidthUnselected = 0.0f;
  s.DockingSeparatorSize = kS1;                // panels read as cards on the chrome
  s.SeparatorTextBorderSize = 1;
  s.SeparatorTextPadding = ImVec2(0, kS1);
  s.SelectableTextAlign = ImVec2(0.0f, 0.5f);
  s.HoverDelayShort = 0.25f;
  s.HoverDelayNormal = 0.6f;
  s.HoverStationaryDelay = 0.2f;

  ImVec4* c = s.Colors;
  auto V = [](ImU32 x) { return vec(x); };
  ImVec4 acc = V(p.accent);
  c[ImGuiCol_Text] = V(p.text);
  c[ImGuiCol_TextDisabled] = V(p.textFaint);
  c[ImGuiCol_WindowBg] = V(p.surface900);
  c[ImGuiCol_ChildBg] = V(withAlpha(p.surface900, 0));
  // Menus, combos and tooltips: a panel one step off the window slate with a
  // dark (light theme: strong) outline, so popups read above any surface.
  c[ImGuiCol_PopupBg] = V(popupBg(p));
  c[ImGuiCol_Border] = V(p.high ? p.line : dark ? p.line : p.lineStrong);  // dark hairlines on slate, visible on light fields
  // K-628: the buttons ImGui draws itself (a number field's - and +, a dialog's own) have the flat button's hairline
  GImGuiGridlineButtonPlain = ImGui::ColorConvertFloat4ToU32(c[ImGuiCol_Border]);
  GImGuiGridlineButtonEdge = ui::controlStyle() == ui::ControlStyle::Tracker ? 0 : buttonLook(p, false, false, false).edge;
  c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_FrameBg] = V(p.field);
  c[ImGuiCol_FrameBgHovered] = V(dark ? mix(p.field, p.surface700, 0.35f) : p.surface700);
  c[ImGuiCol_FrameBgActive] = V(dark ? mix(p.field, p.surface700, 0.55f) : p.surface600);
  c[ImGuiCol_TitleBg] = V(p.chrome);
  c[ImGuiCol_TitleBgActive] = V(mix(p.chrome, p.surface900, 0.45f));  // focused floating window: lifted caption
  c[ImGuiCol_TitleBgCollapsed] = V(p.chrome);
  c[ImGuiCol_MenuBarBg] = V(p.chrome);
  c[ImGuiCol_ScrollbarBg] = V(withAlpha(p.ink, dark ? 0.14f : 0.05f));  // slim groove, like the studio scroll bars
  c[ImGuiCol_ScrollbarGrab] = V(p.lineStrong);
  c[ImGuiCol_ScrollbarGrabHovered] = V(mix(p.lineStrong, p.text, 0.25f));
  c[ImGuiCol_ScrollbarGrabActive] = V(mix(p.lineStrong, p.text, 0.45f));
  c[ImGuiCol_CheckMark] = V(p.hot);
  c[ImGuiCol_CheckboxSelectedBg] = V(mix(p.field, p.hot, dark ? 0.10f : 0.08f));
  c[ImGuiCol_TreeLines] = V(p.lineStrong);
  c[ImGuiCol_UnsavedMarker] = V(p.hot);
  c[ImGuiCol_SliderGrab] = V(p.knobFill);
  c[ImGuiCol_SliderGrabActive] = V(p.hot);
  c[ImGuiCol_Button] = V(buttonLook(p, false, false, false).face);  // K-628
  c[ImGuiCol_ButtonHovered] = V(buttonLook(p, false, true, false).face);
  c[ImGuiCol_ButtonActive] = V(buttonLook(p, false, true, true).face);
  c[ImGuiCol_Header] = V(p.surface700);
  c[ImGuiCol_HeaderHovered] = V(dark ? mix(p.surface700, p.surface600, 0.5f) : p.surface700);  // menu / list hover bar
  c[ImGuiCol_HeaderActive] = V(p.surface600);
  c[ImGuiCol_Separator] = V(p.line);
  c[ImGuiCol_SeparatorHovered] = acc;
  c[ImGuiCol_SeparatorActive] = acc;
  c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ResizeGripHovered] = V(withAlpha(p.accent, 0.6f));
  c[ImGuiCol_ResizeGripActive] = acc;
  c[ImGuiCol_InputTextCursor] = acc;
  c[ImGuiCol_Tab] = V(p.chrome);
  c[ImGuiCol_TabHovered] = V(p.surface800);
  c[ImGuiCol_TabSelected] = V(shownTab(p));
  c[ImGuiCol_TabSelectedOverline] = acc;
  c[ImGuiCol_TabDimmed] = V(p.chrome);
  c[ImGuiCol_TabDimmedSelected] = V(p.surface900);
  c[ImGuiCol_TabDimmedSelectedOverline] = V(withAlpha(p.text, 0));
  c[ImGuiCol_DockingPreview] = V(withAlpha(p.accent, 0.45f));
  c[ImGuiCol_DockingEmptyBg] = V(p.chrome);
  c[ImGuiCol_PlotLines] = V(p.text);
  c[ImGuiCol_PlotHistogram] = V(p.text);
  c[ImGuiCol_TableHeaderBg] = V(p.surface800);
  c[ImGuiCol_TableBorderStrong] = V(p.lineStrong);
  c[ImGuiCol_TableBorderLight] = V(p.line);
  c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_TableRowBgAlt] = V(withAlpha(p.text, 0.03f));
  c[ImGuiCol_TextSelectedBg] = V(withAlpha(p.accent, 0.45f));
  c[ImGuiCol_DragDropTarget] = acc;
  c[ImGuiCol_NavCursor] = acc;  // (K-475: hidden while keyboard focus is on; A11yKeys draws its own outline in p.focus)
  c[ImGuiCol_NavWindowingHighlight] = acc;
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, dark ? 0.6f : 0.3f);
}

// ------------------------------------------------------------- dev notes ----

namespace {
struct DevNote {
  const char* name = nullptr;
  ImU32 col = 0;
};
DevNote gNotes[24];
}  // namespace

void devNote(const char* element, ImU32 c) {
  for (DevNote& n : gNotes) {
    if (!n.name) {
      n.name = element, n.col = c;
      return;
    }
    if (n.name == element || std::strcmp(n.name, element) == 0) {
      n.col = c;
      return;
    }
  }
}

ImU32 devUsed(const char* element) {
  for (const DevNote& n : gNotes)
    if (n.name && std::strcmp(n.name, element) == 0) return n.col;
  return 0;
}

void devDump(char* out, int outSize) {
  if (outSize <= 0) return;
  out[0] = 0;
  int at = 0;
  auto put = [&](const char* k, ImU32 c) {
    if (at >= outSize - 1) return;
    const int n = std::snprintf(out + at, static_cast<size_t>(outSize - at), "%s%s=#%02X%02X%02X", at ? " " : "", k, (c >> IM_COL32_R_SHIFT) & 0xFF,
                                (c >> IM_COL32_G_SHIFT) & 0xFF, (c >> IM_COL32_B_SHIFT) & 0xFF);
    if (n > 0) at = std::min(outSize - 1, at + n);
  };
  const Palette& p = gPal;
  put("chrome", p.chrome), put("surface950", p.surface950), put("surface900", p.surface900), put("surface800", p.surface800);
  put("surface700", p.surface700), put("field", p.field), put("well", p.well), put("line", p.line), put("text", p.text);
  put("textDim", p.textDim), put("textFaint", p.textFaint), put("hot", p.hot), put("accent", p.accent);
  for (const DevNote& n : gNotes)
    if (n.name) {
      char k[48];
      std::snprintf(k, sizeof k, "used.%s", n.name);
      put(k, n.col);
    }
}

// ------------------------------------------------------------------ logo ----

void setMarkTextureProvider(MarkTextureFn fn) { gMarkTex = fn; }

void drawMark(ImDrawList* dl, ImVec2 pos, float size, ImU32 fg, ImU32 bg, float opacity) {
  ImU32 f = withAlpha(fg, opacity);
  if (gMarkTex) {  // true holes: whatever is behind shows through; pixel-exact raster
    float sc = std::max(0.5f, ImGui::GetIO().DisplayFramebufferScale.x);
    int px = static_cast<int>(std::lround(size * sc));
    ImTextureID tex = px >= 8 ? gMarkTex(px) : ImTextureID_Invalid;
    if (tex != ImTextureID_Invalid) {
      pos = ImVec2(std::round(pos.x * sc) / sc, std::round(pos.y * sc) / sc);
      float s2 = static_cast<float>(px) / sc;
      dl->AddImage(ImTextureRef(tex), pos, ImVec2(pos.x + s2, pos.y + s2), ImVec2(0, 0), ImVec2(1, 1), f);
      return;
    }
  }
  const float u = size / 120.0f;
  dl->AddRectFilled(pos, ImVec2(pos.x + size, pos.y + size), f, 28.0f * u);
  // Cut-outs: four 10u bars centred at 40u and 80u, inset 24u (guide §05).
  ImU32 b = withAlpha(bg, 1.0f);
  auto bar = [&](float x0, float y0, float x1, float y1) {
    dl->AddRectFilled(ImVec2(pos.x + x0 * u, pos.y + y0 * u), ImVec2(pos.x + x1 * u, pos.y + y1 * u), b);
  };
  for (float c : {40.0f, 80.0f}) {
    bar(c - 5, 24, c + 5, 96);
    bar(24, c - 5, 96, c + 5);
  }
}

// Master lockup SVG: viewBox 520 x 120, mark 120u, wordmark at x = 148u,
// baseline 92u, Inter Bold 104u, letter-spacing -3u.
namespace {
constexpr float kWordX = 148.0f / 120.0f, kWordBase = 92.0f / 120.0f, kWordSize = 104.0f / 120.0f,
                kWordTrack = -3.0f / 120.0f;
const char* kWord = "gridline";

float wordWidth(ImFont* font, float fs, float track) {
  if (!font) return fs * 3.6f;
  ImFontBaked* fb = font->GetFontBaked(fs);
  float w = 0;
  for (const char* c = kWord; *c; ++c) w += fb->GetCharAdvance(static_cast<ImWchar>(*c)) + (c[1] ? track : 0.0f);
  return w;
}
}  // namespace

float lockupWidth(float height, ImFont* font) {
  return height * kWordX + wordWidth(font, height * kWordSize, height * kWordTrack);
}

float drawLockup(ImDrawList* dl, ImVec2 pos, float height, ImU32 fg, ImU32 bg, ImFont* font, float opacity) {
  drawMark(dl, pos, height, fg, bg, opacity);
  const float fs = height * kWordSize, track = height * kWordTrack;
  float x = pos.x + height * kWordX;
  if (!font) {
    dl->AddText(ImVec2(x, pos.y), withAlpha(fg, opacity), kWord);
    return lockupWidth(height, font);
  }
  ImFontBaked* fb = font->GetFontBaked(fs);
  float top = pos.y + height * kWordBase - fb->Ascent;
  for (const char* c = kWord; *c; ++c) {
    char one[2] = {*c, 0};
    dl->AddText(font, fs, ImVec2(x, top), withAlpha(fg, opacity), one);
    x += fb->GetCharAdvance(static_cast<ImWchar>(*c)) + track;
  }
  return lockupWidth(height, font);
}

// ------------------------------------------------------------------ text ----

namespace {
void (*gCutWatch)(const char*, float, float) = nullptr;
}  // namespace
void watchCutTexts(void (*seen)(const char* text, float width, float need)) { gCutWatch = seen; }

namespace {
std::string fitImpl(ImFont* font, float size, const char* text, float maxW) {
  auto width = [&](const char* b, const char* e) { return font->CalcTextSizeA(size, 1e9f, 0, b, e).x; };
  const char* end = text + std::strlen(text);
  if (width(text, end) <= maxW) return text;
  if (gCutWatch) gCutWatch(text, maxW, width(text, end));
  const char* ell = "\xE2\x80\xA6";  // …
  float ew = width(ell, ell + 3);
  if (maxW <= ew) return "";
  // Binary search the longest prefix (on UTF-8 boundaries) that fits with the ellipsis.
  size_t lo = 0, hi = static_cast<size_t>(end - text);
  while (lo < hi) {
    size_t mid = (lo + hi + 1) / 2;
    while (mid > 0 && (static_cast<unsigned char>(text[mid]) & 0xC0) == 0x80) --mid;
    if (mid <= lo) {
      hi = lo;
      break;
    }
    if (width(text, text + mid) + ew <= maxW)
      lo = mid;
    else
      hi = mid - 1;
  }
  while (lo > 0 && (static_cast<unsigned char>(text[lo]) & 0xC0) == 0x80) --lo;
  std::string out(text, lo);
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out + ell;
}
}  // namespace

std::string fitTextAt(ImFont* font, float size, const char* text, float maxW) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  return text ? fitImpl(font, size, text, maxW) : std::string();
}

void textEllipsis(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxW, ImU32 col, const char* text) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  std::string s = fitImpl(font, size, text, maxW);
  if (!s.empty()) dl->AddText(font, size, pos, col, s.c_str());
}

float baselineOf(ImFont* font, float size, float lineTop) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  ImFontBaked* b = font->GetFontBaked(size);
  const ImFontGlyph* cap = b ? b->FindGlyph('H') : nullptr;
  return lineTop + (cap ? cap->Y1 : size * 0.8f);
}

float textTop(ImFont* font, float size, float top, float h) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  ImFontBaked* b = font->GetFontBaked(size);
  const ImFontGlyph* cap = b ? b->FindGlyph('H') : nullptr;
  if (!b || !cap) return std::round(top + (h - size) * 0.5f);
  const float capTop = cap->Y0, base = cap->Y1;  // from the line's top
  const float y = top + h * 0.5f - (capTop + base) * 0.5f, d = ImGui::GetCurrentContext()->FontRasterizerDensity;
  if (std::fabs(d - std::round(d)) < 0.001f) return std::round(y);
  const float line = std::round(b->Ascent);
  return std::round((y + line) * d) / d - line;  // K-614: between whole scales the baseline on the nearest device row, where the text is drawn
}

void inkX(ImFont* font, float size, const char* text, float* x0, float* x1) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  ImFontBaked* b = font->GetFontBaked(size);
  float pen = 0, lo = 1e9f, hi = -1e9f;
  for (const char* s = text; s && *s;) {
    unsigned int c = 0;
    s += ImTextCharFromUtf8(&c, s, nullptr);
    if (c == 0) break;
    const ImFontGlyph* g = b ? b->FindGlyph(static_cast<ImWchar>(c)) : nullptr;
    if (!g) continue;
    if (g->Visible) lo = std::min(lo, pen + g->X0), hi = std::max(hi, pen + g->X1);
    pen += g->AdvanceX;
  }
  if (lo > hi) lo = 0, hi = pen;
  *x0 = lo, *x1 = hi;
}

void centreText(ImDrawList* dl, ImFont* font, float size, ImVec2 a, ImVec2 b, ImU32 col, const char* text) {
  if (!font) font = ImGui::GetFont();
  if (size <= 0) size = ImGui::GetFontSize();
  const std::string s = fitImpl(font, size, text, b.x - a.x - 2);
  if (s.empty()) return;
  float x0 = 0, x1 = 0;
  inkX(font, size, s.c_str(), &x0, &x1);
  const float x = std::round((a.x + b.x) * 0.5f - (x0 + x1) * 0.5f);
  dl->AddText(font, size, ImVec2(x, textTop(font, size, a.y, b.y - a.y)), col, s.c_str());
}

namespace {
// Middle ellipsis: the start and the end stay (a path keeps its root and its
// last folders / file name), the middle gives way.
std::string fitMiddleImpl(ImFont* font, float size, const char* text, float maxW) {
  auto width = [&](const char* b, const char* e) { return font->CalcTextSizeA(size, 1e9f, 0, b, e).x; };
  const size_t len = std::strlen(text);
  const char* end = text + len;
  if (width(text, end) <= maxW) return text;
  const char* ell = "\xE2\x80\xA6";  // …
  const float ew = width(ell, ell + 3);
  if (maxW <= ew) return "";
  auto back = [&](size_t i) {  // to a UTF-8 boundary at or before i
    while (i > 0 && i < len && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) --i;
    return i;
  };
  // kept characters: 40% from the start, 60% from the end (the end names the thing)
  auto fits = [&](size_t n, std::string* out) {
    const size_t head = back(n * 2 / 5), tail = back(len - (n - n * 2 / 5));
    if (width(text, text + head) + ew + width(text + tail, end) > maxW) return false;
    if (out) *out = std::string(text, head) + ell + std::string(text + tail, end);
    return true;
  };
  size_t lo = 0, hi = len;
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (fits(mid, nullptr)) lo = mid;
    else hi = mid - 1;
  }
  std::string out = ell;
  fits(lo, &out);
  return out;
}
}  // namespace

const char* fitTextMiddle(const char* text, float maxW) {
  static std::string buf[4];
  static int slot = 0;
  slot = (slot + 1) & 3;
  buf[slot] = fitMiddleImpl(ImGui::GetFont(), ImGui::GetFontSize(), text, maxW);
  return buf[slot].c_str();
}

const char* fitText(const char* text, float maxW) {
  static std::string buf[4];
  static int slot = 0;
  slot = (slot + 1) & 3;
  buf[slot] = fitImpl(ImGui::GetFont(), ImGui::GetFontSize(), text, maxW);
  return buf[slot].c_str();
}

ImFont* numFont(const App& a) { return a.fontMono; }

}  // namespace gl::theme
