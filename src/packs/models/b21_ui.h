// Gridline — "models" pack: helpers of the round 21 drum and string model editors (Sweep Kick, Kick
// Sculptor, Membrane Pad, Membrane Kit, Drum Model, Pluck Model, Twin String, Step Bass). They sit on the
// shared Dusk helpers (app/DuskGridUi.h, spacefx/k401fx_ui.h): cards with a coloured top rule and a small-caps
// caption, knobs with the larger type (dusk::lg::knob), switches on one control height. Every colour comes
// from the theme. UI thread only.
#pragma once
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../../app/DuskGridUi.h"
#include "../spacefx/k401fx_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models::b21 {

using dusk::Canvas;
namespace lg = dusk::lg;
using k401fx::kPad;

inline constexpr float kGap = 8.0f;     // between cards
inline constexpr float kCtl = 26.0f;    // switch / field / button height
inline constexpr float kKnob = 36.0f;   // knob diameter
inline constexpr float kCell = 70.0f;   // knob cell height (diam + label + value)
inline constexpr float kCapH = 30.0f;   // card caption row (controls start below it)

// A card with its role colour along the top and a small-caps caption (k401fx::section).
inline void card(const Canvas& cv, float x, float y, float w, float h, const char* title, ImU32 col, const char* right = nullptr) {
  k401fx::section(cv, x, y, w, h, title, col, right);
}

// Hover hint over a design rect (for hints that depend on the engine; drawn after the control so it wins).
inline void hintOver(App& a, const Canvas& cv, float x, float y, float w, float h, const std::string& hint) {
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(cv.p(x, y), cv.p(x + w, y + h)))
    a.setHint(hint);
}

// A knob (larger type) whose hover hint names what the value means for the selected engine.
inline bool knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, const char* label, float cellW, ImU32 tint,
                 const std::function<std::string(double)>& fmt = {}, const char* hint = nullptr, float diam = kKnob) {
  const bool ch = lg::knob(a, t, cv, param, cx, y, diam, label, cellW, tint, fmt);
  if (hint && ImGui::IsItemHovered()) {
    const auto v = getParam(a.doc.song(), t.pid(param));
    const auto d = describeParam(a.doc.song(), t.pid(param));
    const std::string vs = !v ? std::string() : fmt ? fmt(*v) : d ? d->format(*v) : std::string();
    a.setHint(keycaps::fill(i18n::N_("%s: %s  \xC2\xB7  %s   (drag · double-click to reset · right-click for menu)"),
                             {std::string(i18n::tr(label)), vs, std::string(i18n::tr(hint))}));
  }
  return ch;
}

// A label under a switch or field that sits on a knob line (cell centre cx, knob row top y): the same type and
// line as a knob's label, so the row reads as one.
inline void cellLabel(const Canvas& cv, float cx, float y, float cellW, const char* label, float diam = kKnob) {
  const char* l = i18n::tr(label);
  const float w = std::min(cellW, lg::textW(cv, nullptr, lg::kFLabel, l));
  lg::text(cv, nullptr, lg::kFLabel, cx - w * 0.5f, y + diam + 4.0f, cv.c.textDim, l);
}

// An on / off switch centred on a knob line (cell centre cx, knob row top y), `label` on the switch.
inline bool toggleCell(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float cellW, const char* label, ImU32 tint,
                       const char* caption = nullptr, float diam = kKnob) {
  const float w = cellW - 8.0f;
  // K-542 (user 2026-12-17): with a caption under the cell, the switch is the [Off | On] pair alone and the caption
  // names it (a caption that only said "On" takes the switch's name)
  const bool capOn = caption && (!std::strcmp(caption, "On") || !std::strcmp(caption, "ON"));
  const bool ch = lg::toggle(a, t, cv, param, cx - w * 0.5f, y + diam * 0.5f - kCtl * 0.5f, w, kCtl, caption ? "" : label, tint);
  if (caption) cellLabel(cv, cx, y, cellW, capOn && label ? label : caption, diam);
  return ch;
}

// A choice field centred on a knob line, with a caption under it like a knob's label.
inline bool comboCell(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float cellW, const char* caption,
                      float diam = kKnob) {
  const float w = cellW - 4.0f;
  const bool ch = k401fx::combo(a, t, cv, param, cx - w * 0.5f, y + diam * 0.5f - kCtl * 0.5f, w, kCtl);
  if (caption) cellLabel(cv, cx, y, cellW, caption, diam);
  return ch;
}

// Centre x of cell i of n equal cells across [x, x + w].
inline float cellX(float x, float w, int i, int n) { return k401fx::cellX(x, w, i, n); }

// The engine switch in the title band: two segments over a 0 / 1 parameter (toggle or two-choice), each
// with its own hint (what that engine is). Click picks (one undo step), right-click opens the parameter menu.
inline bool engineSwitch(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, const char* const* labels,
                         const char* const* hints) {
  const bool ch = lg::seg(a, t, cv, param, x, y, w, kCtl, labels, 2, false, 0, false, "engine");
  const float cw = (w - 4.0f) * 0.5f;
  for (int i = 0; i < 2; ++i)
    hintOver(a, cv, x + (cw + 4.0f) * static_cast<float>(i), y, cw, kCtl,
             keycaps::fill(i18n::N_("Engine: %s  \xC2\xB7  %s   (takes effect from the next note \xC2\xB7 right-click for menu)"), {i18n::tr(labels[i]), i18n::tr(hints[i])}));
  return ch;
}

// Axis label text in the graphs (9 pt mono, dim).
inline void axisText(const Canvas& cv, ImVec2 at, const char* s, int align = -1) {
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const float tw = ui::TextSizeExact(s).x;
  cv.dl->AddText(ImVec2(align == 0 ? at.x - tw * 0.5f : align > 0 ? at.x - tw : at.x, at.y), cv.c.textDim, s);
  ImGui::PopFont();
}

// A time axis 0..span seconds along [x0, x1] at y (labels in ms or s), with faint vertical grid lines to gy0.
inline void timeAxis(const Canvas& cv, float x0, float x1, float y, float gy0, double span, int ticks = 4) {
  for (int i = 0; i <= ticks; ++i) {
    const float x = x0 + (x1 - x0) * static_cast<float>(i) / static_cast<float>(ticks);
    if (i > 0 && i < ticks) cv.dl->AddLine(ImVec2(x, gy0), ImVec2(x, y), cv.c.gridSub, 1.0f);
    const double tv = span * i / ticks;
    char b[24];
    if (span < 2.0) std::snprintf(b, sizeof b, "%.0f ms", tv * 1000.0);
    else std::snprintf(b, sizeof b, "%.1f s", tv);
    axisText(cv, ImVec2(gl::clampSafe(x - ui::TextSizeExact(b).x * 0.5f, x0, x1 - ui::TextSizeExact(b).x), y + cv.d(3.0f)), b);
  }
}

// The next "nice" length at or above v (1, 2, 2.5, 4, 5 or 8 times a power of ten), so axis ticks read evenly.
inline double niceCeil(double v) {
  if (v <= 0) return 1;
  const double e = std::pow(10.0, std::floor(std::log10(v)));
  for (double m : {1.0, 2.0, 2.5, 4.0, 5.0, 8.0, 10.0})
    if (m * e >= v * 0.999) return m * e;
  return 10 * e;
}

// Pitch axis labels on a log Hz scale between lo and hi at x (right-aligned), with faint lines across to x1;
// labels keep 14 px apart; the ends are labelled too when few marks fall inside.
inline void hzAxis(const Canvas& cv, float x0, float x1, const std::function<float(double)>& yHz, double lo, double hi) {
  static const double marks[] = {10, 20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 400, 500, 700, 1000, 1500, 2000, 3000, 5000, 7000, 10000, 20000};
  float lastY = 1e9f;
  for (double m : marks) {
    if (m < lo || m > hi) continue;
    const float yy = yHz(m);
    if (lastY - yy < cv.d(14.0f)) continue;
    lastY = yy;
    cv.dl->AddLine(ImVec2(x0, yy), ImVec2(x1, yy), cv.c.gridSub, 1.0f);
    char b[16];
    if (m >= 1000) std::snprintf(b, sizeof b, m >= 10000 || std::fmod(m, 1000) == 0 ? "%.0fk" : "%.1fk", m / 1000);
    else std::snprintf(b, sizeof b, "%.0f", m);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float tw = ui::TextSizeExact(b).x;
    cv.dl->AddText(ImVec2(x0 - cv.d(6.0f) - tw, yy - cv.d(5.5f)), cv.c.textDim, b);
    ImGui::PopFont();
  }
}

// Value formats.
inline std::string fmt(const char* f, double v) {
  char b[64];
  const int n = std::snprintf(b, sizeof b, f, v);
  if (n < static_cast<int>(sizeof b)) return n < 0 ? std::string() : std::string(b, static_cast<size_t>(n));
  std::string s(static_cast<size_t>(n) + 1, '\0');  // (a long text: measured, then written whole)
  std::snprintf(s.data(), s.size(), f, v);
  s.resize(static_cast<size_t>(n));
  return s;
}
inline std::string hzText(double v) {
  if (v >= 10000.0) return fmt("%.1f kHz", v / 1000.0);
  if (v >= 1000.0) return fmt("%.2f kHz", v / 1000.0);
  if (v >= 100.0) return fmt("%.0f Hz", v);
  if (v < 1.0) return fmt("%.2f Hz", v);
  return fmt("%.1f Hz", v);
}
inline std::string secText(double s) {
  if (s < 0.0005) return "0 ms";
  if (s < 0.01) return fmt("%.1f ms", s * 1000.0);
  if (s < 1.0) return fmt("%.0f ms", s * 1000.0);
  return fmt("%.2f s", s);
}
inline std::string pctText(double v) { return fmt("%.0f%%", v * 100.0); }
inline std::string noteName(int n) {
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return std::string(names[((n % 12) + 12) % 12]) + std::to_string(n / 12 - 1);
}

}  // namespace gl::packs::models::b21
