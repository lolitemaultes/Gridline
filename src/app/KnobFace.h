// Gridline - K-619: the flat knob face of the approved plugin sizes, once, for plugin editors and the Mixer: a ring on
// the outer edge lit from its start (or from the middle, for a value that goes both ways), a flat cap and a short round
// pointer. No shadow, no gradient, no ticks and no mark at the middle: at the middle nothing is lit and the pointer
// stands up. Sizes 22 (Mixer only), 26, 30 and 40 px; other diameters take the measures of the nearest smaller step.
// Only Dear ImGui and the caller's palette, so tests/test_k619_knob_face.cpp draws it alone.
#pragma once
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui.h"

namespace gl::knobface {

inline constexpr float kMixer = 22.0f, kDense = 26.0f, kStandard = 30.0f, kLarge = 40.0f;  // diameters

// Measures at 100 %, from the knob's middle.
struct Geo {
  float radius;           // the ring's outer edge
  float ring;             // the ring's width
  float cap;              // the cap's radius (1.5 px free inside the ring)
  float tipIn, tipOut;    // the pointer, without its round ends
  float pointer = 2.0f;   // its width
};
constexpr Geo geo(float diameter) {
  const float r = diameter * 0.5f;
  if (diameter < 24.0f) return {r, 2.5f, r - 4.0f, r * 0.24f, r - 5.5f};
  if (diameter < 36.0f) return {r, 3.0f, r - 4.5f, r * 0.32f, r - 6.5f};
  return {r, 3.5f, r - 5.0f, r * 0.32f, r - 7.0f};
}

struct Colours {
  ImU32 ring, lit, cap, pointer;
  ImU32 edge = 0;  // a hairline on the unlit ring's outer edge (0: none)
};
inline ImU32 blend(ImU32 a, ImU32 b, float t) {
  ImU32 o = 0;
  for (int s = 0; s < 32; s += 8)
    o |= static_cast<ImU32>(static_cast<float>((a >> s) & 0xFFu) * (1.0f - t) + static_cast<float>((b >> s) & 0xFFu) * t + 0.5f) << s;
  return o;
}
inline float contrast(ImU32 a, ImU32 b) {  // WCAG's ratio, 1..21
  auto lum = [](ImU32 c) {
    auto lin = [](ImU32 v) {
      const float x = static_cast<float>(v & 0xFFu) / 255.0f;
      return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * lin(c >> IM_COL32_R_SHIFT) + 0.7152f * lin(c >> IM_COL32_G_SHIFT) + 0.0722f * lin(c >> IM_COL32_B_SHIFT);
  };
  const float x = lum(a), y = lum(b);
  return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}
// From a theme palette (theme::pal(), or an editor's own) and the value's colour (a section's or family's role).
// Pointed at: the cap a step nearer to the text. Dragged: the lit ring too. Off: grey, and the ring stays readable.
template <class Palette>
Colours colours(const Palette& p, ImU32 value, bool hover = false, bool active = false, bool disabled = false) {
  Colours c{p.dark ? p.field : p.lineStrong, value, p.surface700, p.text};
  if (disabled) {
    c.lit = c.pointer = p.textFaint;
    c.cap = blend(p.surface700, p.surface800, 0.5f);
  }
  // High contrast light: the strong line is black, as the lit part of most knobs. Those get a grey unlit ring; a coloured
  // lit part keeps the black one (grey would hide it).
  if (constexpr ImU32 kGrey = IM_COL32(0x76, 0x76, 0x76, 255); p.high && !p.dark && contrast(kGrey, c.lit) > contrast(c.ring, c.lit)) c.ring = kGrey;
  // High contrast dark: the unlit ring is as black as the panel; a hairline shows how far the knob goes.
  if (p.high && p.dark) c.edge = IM_COL32(0x80, 0x80, 0x80, 255);
  if (disabled) return c;
  if (hover || active) c.cap = blend(c.cap, p.text, 0.12f);
  if (active) c.lit = blend(c.lit, p.text, 0.20f);
  return c;
}

// `norm` 0..1 runs over 270 degrees, clockwise from the lower left. `zoom`: the editor's scale (geo is at 100 %).
inline void draw(ImDrawList* dl, ImVec2 c, const Geo& g, float norm, bool bipolar, const Colours& k, float zoom = 1.0f) {
  constexpr float kPi = 3.14159265f, kFrom = kPi * 0.75f, kSweep = kPi * 1.5f;
  norm = norm >= 0.0f ? std::min(norm, 1.0f) : 0.0f;  // (NaN: 0)
  const float ringR = (g.radius - g.ring * 0.5f) * zoom, ringW = g.ring * zoom;
  const float at = kFrom + kSweep * norm, start = bipolar ? kFrom + kSweep * 0.5f : kFrom;
  const ImDrawListFlags flags = dl->Flags;
  dl->Flags &= ~ImDrawListFlags_AntiAliasedLinesUseTex;  // whole and half widths by the same strokes
  auto arc = [&](float a, float b, ImU32 col) {
    dl->PathArcTo(c, ringR, a, b, std::max(4, static_cast<int>(48.0f * (b - a) / kSweep)));
    dl->PathStroke(col, ImDrawFlags_None, ringW);
  };
  arc(kFrom, kFrom + kSweep, k.ring);
  if (k.edge) {
    dl->PathArcTo(c, (g.radius - 0.5f) * zoom, kFrom, kFrom + kSweep, 48);
    dl->PathStroke(k.edge, ImDrawFlags_None, zoom);
  }
  if (std::fabs(at - start) > 0.02f) arc(std::min(at, start), std::max(at, start), k.lit);
  dl->Flags = flags;
  dl->AddCircleFilled(c, g.cap * zoom, k.cap, 48);
  const ImVec2 dir(std::cos(at), std::sin(at));
  const ImVec2 a(c.x + dir.x * g.tipIn * zoom, c.y + dir.y * g.tipIn * zoom), b(c.x + dir.x * g.tipOut * zoom, c.y + dir.y * g.tipOut * zoom);
  const float w = g.pointer * zoom;
  // one convex shape, so its round ends do not overlap the stroke
  dl->PathArcTo(b, w * 0.5f, at - kPi * 0.5f, at + kPi * 0.5f, 6);
  dl->PathArcTo(a, w * 0.5f, at + kPi * 0.5f, at + kPi * 1.5f, 6);
  dl->PathFillConvex(k.pointer);
}

}  // namespace gl::knobface
