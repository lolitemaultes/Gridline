// Gridline - K-626: the flat kinds of ui::Knob and ui::ParamKnob (ui::SetNextKnobKind), all with the one shared flat
// face (KnobFace.h, K-619): a ring, one lit arc to the value, a cap. Any window can use them; the Mixer is the first.
//   Flat      lit from the start, or from the top towards the value when the knob is bipolar (pan, width)
//   FlatWell  the same on a dark list, with an unlit ring that still shows there
// With an icon (any file of assets/icons/ui) the cap carries that symbol in place of the pointer, and the ring alone
// shows the value (with a pointer the arc grows out of the start from the smallest turn on): a mark across the ring for a small turn, which grows into the lit arc without a jump.
#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "KnobFace.h"
#include "Theme.h"

namespace gl::theme {
struct Palette;
}
namespace gl::ui {

enum class KnobKind : uint8_t { Style, Flat, FlatWell };  // Style: as the look draws its knobs

namespace knobkind {
inline constexpr float kFrom = 2.35619449f, kSweep = 4.71238898f;  // KnobFace.h's 270 degrees, clockwise from the lower left
inline constexpr float kMinLit = 0.26f;    // with a symbol: up to here a mark across the ring shows the value, not an arc
inline constexpr float kMark = 2.0f;       // the mark's width (at any size of knob)
inline constexpr float kIconBox = 0.5f;    // the symbol's box: 11 px on the 22 px knob, 15 on the 30 px one
struct Value {
  float from = 0, at = 0;  // the lit arc's fixed end and the value's angle
  bool lit = false;        // the arc is drawn (with a symbol; else the mark shows the value)
};
inline Value value(float norm, bool bipolar) {
  norm = norm >= 0.0f ? (norm < 1.0f ? norm : 1.0f) : 0.0f;  // (NaN: 0)
  Value v{kFrom + (bipolar ? kSweep * 0.5f : 0.0f), kFrom + kSweep * norm, false};
  v.lit = std::fabs(v.at - v.from) >= kMinLit;
  return v;
}
// The mark in the middle of a two-way knob, in device px: one upright bar on whole pixels, from the ring's outer to its
// inner edge, centred on `cx` (logical) at `scale`. Where the ring's middle does not allow kMark's own whole width to be
// centred (2 / 3 / 3 / 4 px at 100 / 125 / 150 / 200 %), it is the even or odd width next to it.
struct Bar {
  float x0, y0, x1, y1;
};
inline Bar middleMark(float cx, float cy, float radius, float ring, float scale) {
  const float mid = cx * scale, want = kMark * scale, best = std::floor(want + 0.5f);
  auto off = [mid](float w) { return std::fabs(std::round(mid - w * 0.5f) + w * 0.5f - mid); };
  float w = best;
  if (off(best) > 0.26f) w = want < best ? best - 1 : best + 1;
  const float x0 = std::round(mid - w * 0.5f), y0 = std::round((cy - radius) * scale);
  return {x0, y0, x0 + w, y0 + std::max(1.0f, std::floor(ring * scale + 0.5f))};
}
struct Span {
  float a0, a1;
};
// With a symbol: the light on a ring whose centre line has radius `mid`. A mark at the value's angle; its tail stays at the
// start once it gets there, and its head falls back to the value itself by kMinLit, where the arc is all there is. One
// way, the ring ends at the start, so the mark stands inside it.
inline Span light(const Value& v, bool bipolar, float mid) {
  const float half = kMark * 0.5f / mid, dir = v.at < v.from ? -1.0f : 1.0f, t = std::fabs(v.at - v.from);
  float tail = t - half, head = t + half;
  if (t >= kMinLit) tail = 0, head = t;
  else if (!bipolar) tail = 0, head = 2 * half + (kMinLit - 2 * half) * t / kMinLit;
  else if (tail > 0) tail = 0, head = t + half * (kMinLit - t) / (kMinLit - half);
  const float a = v.from + dir * tail, b = v.from + dir * head;
  return a < b ? Span{a, b} : Span{b, a};
}
}  // namespace knobkind

// The next Knob is of this kind (the control, its menus and gestures are the same for all). `icon`: the symbol on its
// cap, or null for a pointer. `seat`: what it stands on, so that its disc stands out: true on a selected strip, a colour elsewhere.
void SetNextKnobKind(KnobKind kind, const char* icon = nullptr, const theme::KnobSeat& seat = {});
void devFlatKnobs(bool on);  // --dev-input "flatknobs 0|1": every knob of the look's own style is flat (K-634's focus test in a shrunk editor)
// What the next Knob says instead of its parameter's name and number, in its hint, its menu's title and the text at the
// pointer (while it is dragged): a shown name, the value as words, a second line or null. A screen reader's name and
// saved automation keep the parameter's.
struct KnobWords {
  const char* name = nullptr;
  std::string (*value)(double v) = nullptr;
  const char* line = nullptr;
};
void SetNextKnobWords(const KnobWords& words);
std::string knobWordsText(const KnobWords& words, const std::string& name, const std::string& value);
// The cap of a small flat knob with keyboard focus, where a ring round it has no room (A11yKeys.cpp): the whole cap in the
// focus colour, its symbol or pointer in black or white. The value ring stays as it is.
void DrawFocusedCap(ImDrawList* dl, ImVec2 c, float radius, float norm, const char* icon, const theme::KnobSeat& seat);
ImU32 FocusedCap(const theme::Palette& p, const theme::KnobSeat& seat);  // its colour: the theme's focus, at least 3:1 off the cap it covers
void DrawKnobKind(ImDrawList* dl, ImVec2 c, float radius, float norm, KnobKind kind, bool bipolar, bool hov, bool act, const char* icon = nullptr,
                  const theme::KnobSeat& seat = {});
// The same ring, closed, and cap for a control that draws its own handle in it (the surround position).
void DrawKnobDisc(ImDrawList* dl, ImVec2 c, float radius, bool hov, bool act, const theme::KnobSeat& seat = {});

}  // namespace gl::ui
