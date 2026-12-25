// Gridline — row and grid helpers for the batch 15 plugin editors (Shaper, Utility, Hardware Insert, MIDI
// Out, Pixel Tone, Finger Bass, Enhance, Overdrive), on top of the shared Dusk Grid kit (DuskGridUi.h) and
// the title band of synths_dusk_ui.h. Every colour comes from the theme (dusk::colors()).
//   Grid       equal columns with one gutter: every block of an editor shares these edges
//   section    a card with its role stripe and its caption
//   knobFace   the Dusk Grid knob face alone (no label), for knobs with their name beside them
//   sideKnob   a knob with name and value to its right (one row baseline)
//   toggleSeg  a two-way switch for a toggle parameter (off label, on label), with the parameter menu
//   button     an action button (not a parameter): raised face, lit while `lit`, greyed when disabled
//   numField   a value field dragged up and down (label left, value right), with the parameter menu
//   noteField  a display-only field with a label and a dim value (a setting the engine does not use now)
//   pointDrag  a handle on a graph that moves one parameter with the mouse's y (one undo step per drag)
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include "../packs/synths/synths_dusk_ui.h"
#include "DuskGridUi.h"
#include "../core/KeyCaps.h"

namespace gl::duskr {

using dusk::Canvas;

// The plugin header standard's title band and family colour (synths_dusk_ui.h), for editors outside the
// synths pack.
inline float titleBand(App& a, const Canvas& cv, const char* type, float x, float y, float w, float rightSlotW = 0) {
  return packs::synths::duskx::titleBand(a, cv, type, x, y, w, rightSlotW);
}
inline ImU32 familyColour(const char* type) { return packs::synths::duskx::familyColour(type); }

// n equal columns from x over w with `gap` between them.
struct Grid {
  float x = 0, w = 0, gap = 8;
  int n = 1;
  float colW() const { return (w - gap * static_cast<float>(n - 1)) / static_cast<float>(n); }
  float left(int i) const { return x + (colW() + gap) * static_cast<float>(i); }
  // The span of columns i..j (inclusive).
  float spanW(int i, int j) const { return left(j) + colW() - left(i); }
  float centre(int i) const { return left(i) + colW() * 0.5f; }
};

// A card with its role colour along the top and its caption (9.5 pt mono caps) at 10, 10; `right` is a
// read-out at the caption's right end.
inline void section(const Canvas& cv, float x, float y, float w, float h, const char* title, ImU32 stripe, const char* right = nullptr,
                    ImU32 rightCol = 0) {
  dusk::card(cv, x, y, w, h);
  if (stripe) dusk::cardStripe(cv, x, y, w, stripe);
  if (title && *title) dusk::caption(cv, x + 10.0f, y + 10.0f, w - 20.0f, title, right, rightCol);
}

// The Dusk Grid knob face (rail, value arc, cap, pointer) of radius r (design px) at centre c (screen).
inline void knobFace(const Canvas& cv, ImVec2 center, float r, float norm, bool bipolar, ImU32 tint, bool hot) {
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + std::clamp(norm, 0.0f, 1.0f) * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(r >= 18.0f ? 2.8f : 2.5f);
  const float rr = cv.d(r) - th * 0.5f;
  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.7f)), rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 32);
    cv.dl->PathStroke(tint, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, tint, 12);
  }
  const float cr = cv.d(r) * 0.71f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 28);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 28);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 28);
  cv.dl->PathArcTo(center, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 16);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, hot ? tint : cv.c.fieldBorder, 28, 1.0f);
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, hot ? tint : cv.c.textHi, cv.d(1.9f));
}

// A knob of diameter `diam` at (x, y) (its top left), its name and value to its right, both lines centred
// on the knob's middle. Drag, wheel, double-click, right-click menu as every knob.
inline bool sideKnob(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float diam, const char* label, float textW,
                     ImU32 tint, const std::function<std::string(double)>& fmt = {}, int idSalt = 0) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param + idSalt * 100000);
  const ImVec2 p0 = cv.p(x, y);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##sk", cv.sz(diam, diam));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, v, 150.0f, false);
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  const ImVec2 c = cv.p(x + diam * 0.5f, y + diam * 0.5f);
  knobFace(cv, c, diam * 0.5f, norm, desc->min < 0.0 && desc->max > 0.0, tint, hov || act);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, c, cv.d(diam * 0.5f) - cv.d(1.4f), 3.14159265f * 0.75f, 3.14159265f * 2.25f, tv.magnets, tint, norm);
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(cv.p(x + diam * 0.89f, y + diam * 0.11f), cv.d(2.4f), cv.c.hot, 12);
  if (textW <= 0.0f) {  // the knob alone (the caller draws what goes beside it)
    ImGui::PopID();
    return changed;
  }
  const char* lbl = label ? label : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  const float tx = x + diam + 10.0f, mid = y + diam * 0.5f;
  cv.dl->PushClipRect(cv.p(tx - 1.0f, y - 2.0f), cv.p(tx + textW, y + diam + 2.0f), true);
  ImGui::PushFont(app().fontBold, cv.font(10.5f));
  cv.dl->AddText(cv.p(tx, mid - 14.0f), act ? tint : cv.c.text, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.8f));
  cv.dl->AddText(cv.p(tx, mid + 2.0f), act ? cv.c.textHi : cv.c.textDim, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// A two-way switch for a toggle parameter: [offLabel | onLabel], the lit side is the value.
inline bool toggleSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* offLabel,
                      const char* onLabel, float fontPt = 10.0f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w * 0.5f;
  for (int i = 0; i < 2; ++i) {
    const ImVec2 p0 = cv.p(x + cw * static_cast<float>(i), y), p1 = cv.p(x + cw * static_cast<float>(i) + cw - (i == 0 ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##tseg", ImVec2(cv.p(x + cw * static_cast<float>(i) + cw, 0).x - p0.x, p1.y - p0.y));
    pui::nameParamItem(t.pid(param), i);  // K-482 H1
    if (segHit && (i == 1) != on) {
      a.doc.setParam(pid, i == 1 ? 1.0 : 0.0, false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    dusk::segFace(cv, p0, p1, (i == 1) == on, hov, i == 0 ? offLabel : onLabel, fontPt);
    if (hov) a.setHint(keycaps::fill(i == 1 ? i18n::N_("%s: on") : i18n::N_("%s: off"), {desc->name}));
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// An action button (not a parameter). Returns true when clicked (and enabled).
inline bool button(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool lit = false,
                   bool enabled = true, const char* hint = nullptr, float fontPt = 10.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475 A8c: named as it reads (the label is shown text)
    a11ytree::node(a11y::Role::Button, label ? label : "");
    a11ytree::states(static_cast<uint16_t>((lit ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
  }
  const bool hov = ImGui::IsItemHovered();
  if (hov && hint) a.setHint(hint);
  if (enabled) {
    dusk::segFace(cv, p0, p1, lit, hov, label, fontPt);
  } else {
    cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, p1, cv.c.textFaint, label);
    ImGui::PopFont();
  }
  return clicked && enabled;
}

// A value field: label at the left, value at the right; drag up or down over `pixels` for the whole range
// (Shift: fine), wheel, double-click to type, right-click for the parameter menu.
inline bool numField(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                     float pixels = 400.0f, const std::function<std::string(double)>& fmt = {}, ImU32 valCol = 0) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##nf", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamItem(a, pid, *desc, v, pixels, false);
  const double disp = changed ? v : shown;
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  const float fsz = cv.font(10.0f);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(app().fontMono, fsz);
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  const float vx = p1.x - cv.d(8.0f) - vsz.x;
  cv.dl->AddText(ImVec2(vx, vy), act ? cv.c.textHi : valCol ? valCol : cv.c.text, vs.c_str());
  ImGui::PopFont();
  if (label && *label) {
    ImGui::PushFont(nullptr, fsz);
    const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(8.0f), ly), std::max(0.0f, vx - p0.x - cv.d(16.0f)), cv.c.textDim, label);
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// A display-only field (label left, value right) in the field colours; `dim` greys the value.
inline void noteField(const Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, bool dim = true) {
  dusk::readoutSpan(cv, x, y, w, h, label, value, 0.0f, 0.0f, 0, dim ? cv.c.textFaint : cv.c.text);
}

// A round handle at `c` (screen) on a graph: dragging it moves `param` with the mouse's y over `spanPx`
// (screen px for the whole range; Shift: fine), one undo step per drag. Returns true while it changed.
inline bool pointDrag(App& a, const PluginTarget& t, const Canvas& cv, const char* id, ImVec2 c, int param, float spanPx, ImU32 col,
                      const std::string& hint) {
  const float hr = cv.d(8.0f);
  ImGui::SetCursorScreenPos(ImVec2(c.x - hr, c.y - hr));
  ImGui::InvisibleButton(id, ImVec2(hr * 2.0f, hr * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ParamId pid = t.pid(param);
  if (auto d = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *d);
  bool changed = false;
  if (act) {
    const ImGuiIO& io = ImGui::GetIO();
    const Song& s = a.doc.song();
    const auto d = describeParam(s, pid);
    const auto v = getParam(s, pid);
    if (d && v && io.MouseDelta.y != 0.0f) {
      const double n = std::clamp(d->toNormalized(*v) - static_cast<double>(io.MouseDelta.y / std::max(1.0f, spanPx) * (io.KeyShift ? 0.15f : 1.0f)), 0.0, 1.0);
      const double nv = d->clamp(d->fromNormalized(n));
      if (nv != *v) a.doc.setParam(pid, nv, true), changed = true;
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (hov || act) a.setHint(keycaps::fill(i18n::N_("%s   (drag up or down; Shift: fine)"), {hint}));
  const float r = cv.d(hov || act ? 4.6f : 3.6f);
  cv.dl->AddCircleFilled(c, r + cv.d(1.4f), cv.c.wellBg, 16);
  cv.dl->AddCircleFilled(c, r, col, 16);
  return changed;
}

}  // namespace gl::duskr
