// Gridline — "synths" pack: helpers of the batch 16 editors (DCO Synth, FM Duo, Hex Synth, Twin VA,
// Pocket Synth, Sample Keys) on top of synths_dusk_ui.h. Several of these plugins keep the reference's
// 0..1 positions for their switches and selectors (a continuous parameter that the engine reads as
// "on when not zero" or "int(n x)"), so the switches here read a position the way the engine does and
// write the position that the engine reads back as the picked option. Every control binds the parameter
// (undo as one step, the right-click parameter menu, collab sync through Document::setParam).
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include "synths_dusk_ui.h"

namespace gl::packs::synths::b16 {

using dusk::Canvas;

// How an engine reads a 0..1 switch position.
enum class On { Half, Above, NonZero };

inline bool isOn(double v, On m) { return m == On::Half ? v >= 0.5 : m == On::Above ? v > 0.5 : v != 0.0; }

// Option i of n as the engine reads a position x: min(n - 1, int((n - 1) x)) (in float, as the engines do).
inline int posIndex(double x, int n) {
  const float f = static_cast<float>(x);
  return std::clamp(static_cast<int>(static_cast<float>(n - 1) * f), 0, n - 1);
}
// The position written for option i: i / (n - 1), nudged up until the engine's own float law reads i.
inline double posFor(int i, int n) {
  if (n <= 1) return 0.0;
  float v = static_cast<float>(i) / static_cast<float>(n - 1);
  while (v < 1.0f && static_cast<int>(static_cast<float>(n - 1) * v) < i) v = std::nextafter(v, 2.0f);
  return static_cast<double>(v);
}

inline void faceOn(const Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 tc) {
  const auto& P = theme::pal();
  const float r = cv.d(3.0f);
  dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, P.dark ? 0.24f : 0.16f), theme::mix(P.surface900, tc, P.dark ? 0.15f : 0.10f), r);
  cv.dl->AddRect(p0, p1, theme::withAlpha(tc, P.dark ? 0.68f : 0.80f), r, 0, 1.0f);
  cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);
}
inline void faceOff(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool hov) {
  const float r = cv.d(3.0f);
  dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
  cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
  cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
}

// A switch pill with a lamp over a 0..1 position read as `mode`; a click writes 0 or 1.
inline bool posToggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                      ImU32 toneCol, On mode, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = isOn(getParam(s, pid).value_or(0.0), mode);
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##b16tog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  pui::paramMenuItem(a, pid, *desc);
  if (on) faceOn(cv, p0, p1, tc);
  else faceOff(cv, p0, p1, hov);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const ImVec2 lc(p0.x + cv.d(8.5f), (p0.y + p1.y) * 0.5f - (on ? cv.d(0.6f) : 0.0f));
  const float lr = cv.d(2.8f);
  if (on) {
    if (cv.c.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(tc, 0.25f), 14);
    cv.dl->AddCircleFilled(lc, lr, tc, 14);
  } else {
    cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
  }
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(2.0f) : 0.0f));
  const float tx0 = p0.x + cv.d(15.0f);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(tx0, ty), std::max(4.0f, p1.x - cv.d(3.5f) - tx0),
                      on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, label ? label : desc->name.c_str());
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch · right-click for menu)");
  ImGui::PopID();
  return clicked;
}

// Segmented switch over a 0..1 position with n options (posIndex / posFor); scroll steps.
inline bool posSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
                   int n, ImU32 toneCol, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || n < 2) return false;
  const int cur = posIndex(getParam(s, pid).value_or(0.0), n);
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  bool changed = false, anyHov = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##b16seg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, posFor(i, n), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = i == cur;
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    if (on) faceOn(cv, p0, p1, tc);
    else faceOff(cv, p0, p1, hov);
    const float fsz = cv.font(std::max(9.0f, fontPt));
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(2.0f) : 0.0f)), on ? tc : hov ? cv.c.text : cv.c.textDim,
                      labels[i]);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + labels[i] + "   (click or scroll · right-click for menu)");
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, posFor(next, n), false);
      changed = true;
    }
  }
  ImGui::PopID();
  return changed;
}

// Drop-down field over a 0..1 position with n named options (posIndex / posFor); scroll steps.
inline bool posCombo(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
                     int n, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || n < 2) return false;
  const int cur = posIndex(getParam(s, pid).value_or(0.0), n);
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##b16cmb", cv.sz(w, h))) ImGui::OpenPopup("##b16cmb_pop");
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? -1 : 1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, posFor(next, n), false);
      changed = true;
    }
  }
  pui::paramMenuItem(a, pid, *desc);
  if (hov) a.setHint(desc->name + ": " + labels[cur] + "   (click or scroll · right-click for menu)");
  const float r = cv.d(3.5f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(8.5f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(2.8f), cv.c.textDim);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(6.0f), ty), std::max(4.0f, chevX - cv.d(5.0f) - p0.x - cv.d(6.0f)), cv.c.text,
                      labels[cur]);
  ImGui::PopFont();
  if (ImGui::BeginPopup("##b16cmb_pop")) {
    for (int i = 0; i < n; ++i)
      if (ImGui::Selectable(labels[i], i == cur)) {
        a.doc.setParam(pid, posFor(i, n), false);
        changed = true;
      }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

// A knob without a caption for dense tables (the column header names it): the value in the hint while
// pointed at, and under the knob while dragged. Same drag, double-click reset and right-click menu as the
// captioned knobs. `fromMiddle` draws the value arc from the top (a centred law on a 0..1 position).
inline bool miniKnob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float cy, float diam, ImU32 col, bool fromMiddle,
                     const std::function<std::string(double)>& fmt, const char* what = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, cy);
  ImGui::SetCursorScreenPos(ImVec2(center.x - r, center.y - r));
  ImGui::InvisibleButton("##b16mk", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 150.0f, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, an = a0 + norm * (a1 - a0);
  const float from = fromMiddle || (desc->min < 0.0 && desc->max > 0.0) ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(2.0f), rr = r - th * 0.5f;
  const ImU32 vc = col ? col : cv.c.accent;
  cv.dl->PathArcTo(center, rr, a0, a1, 24);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 24);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  }
  const float cr = r * 0.66f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.0f)), cr + cv.d(0.4f), cv.c.knobShadow, 20);
  cv.dl->AddCircleFilled(center, cr, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.6f), 20);
  cv.dl->AddCircle(center, cr, hov || act ? vc : cv.c.fieldBorder, 20, 1.0f);
  cv.dl->AddLine(ImVec2(center.x + std::cos(an) * cr * 0.2f, center.y + std::sin(an) * cr * 0.2f),
                 ImVec2(center.x + std::cos(an) * cr * 0.86f, center.y + std::sin(an) * cr * 0.86f), act ? vc : cv.c.textHi, cv.d(1.5f));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.0f), cv.c.hot, 10);
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  if (hov || act) a.setHint((what ? std::string(what) : desc->name) + ": " + vs + "   (drag · double-click to reset · right-click for menu)");
  if (act) {  // the value over the knob while it moves
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const ImVec2 ts = ui::TextSizeExact(vs.c_str());
    const ImVec2 b0(center.x - ts.x * 0.5f - cv.d(3.0f), center.y - r - ts.y - cv.d(5.0f)), b1(center.x + ts.x * 0.5f + cv.d(3.0f), center.y - r - cv.d(2.0f));
    ImGui::GetForegroundDrawList()->AddRectFilled(b0, b1, cv.c.fieldBg, cv.d(2.0f));
    ImGui::GetForegroundDrawList()->AddRect(b0, b1, vc, cv.d(2.0f));
    ImGui::GetForegroundDrawList()->AddText(ImVec2(b0.x + cv.d(3.0f), b0.y + cv.d(1.5f)), cv.c.textHi, vs.c_str());
    ImGui::PopFont();
  }
  ImGui::PopID();
  return changed;
}

// A lane of thin vertical bars, one parameter each (a step sequencer row): drag a bar up or down,
// double-click resets it, right-click opens its parameter menu. `lit(i)` dims the bars past the length.
inline void barLane(App& a, const PluginTarget& t, const Canvas& cv, int first, int n, float x, float y, float w, float h, ImU32 col,
                    const std::function<bool(int)>& lit, const std::function<std::string(int, double)>& fmt, float zero01 = 0.0f) {
  const Song& s = a.doc.song();
  const float bw = w / static_cast<float>(n);
  const float zy = cv.p(0, y + h - h * zero01).y;
  for (int i = 0; i < n; ++i) {
    const ParamId pid = t.pid(first + i);
    auto desc = describeParam(s, pid);
    auto cur = getParam(s, pid);
    if (!desc || !cur) continue;
    double val = *cur;
    ImGui::PushID(first + i);
    const ImVec2 p0 = cv.p(x + bw * static_cast<float>(i), y), p1 = cv.p(x + bw * static_cast<float>(i + 1), y + h);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##b16bar", ImVec2(std::max(1.0f, p1.x - p0.x), p1.y - p0.y));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.y, p1.y - p0.y, false);
    const double disp = changed ? val : pui::shownValue(a, pid, *cur);
    const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
    const bool on = lit(i);
    const ImU32 c = on ? col : theme::mix(cv.c.textFaint, cv.c.wellBg, 0.35f);
    const float vy = p1.y - norm * (p1.y - p0.y);
    const float gx0 = p0.x + std::max(0.5f, (p1.x - p0.x) * 0.16f), gx1 = p1.x - std::max(0.5f, (p1.x - p0.x) * 0.16f);
    cv.dl->AddRectFilled(ImVec2(gx0, std::min(vy, zy)), ImVec2(gx1, std::max(vy, zy) + 1.0f), theme::withAlpha(c, hov || act ? 1.0f : 0.82f));
    if (hov || act) a.setHint(desc->name + ": " + fmt(i, disp) + "   (drag up or down · right-click for menu)");
    ImGui::PopID();
  }
}

// A small caption over a control row (9 pt, faint, small caps as the cards' captions).
inline void label(const Canvas& cv, float x, float y, const char* text) {
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(cv.p(x, y), cv.c.textFaint, text);
  ImGui::PopFont();
}

// A card with a coloured top stripe and its caption (left, optional right read-out); the common block.
inline void block(const Canvas& cv, float x, float y, float w, float h, ImU32 stripe, const char* title, const char* right = nullptr,
                  ImU32 rightCol = 0) {
  dusk::card(cv, x, y, w, h);
  if (stripe) dusk::cardStripe(cv, x, y, w, stripe);
  dusk::caption(cv, x + 10, y + 9, w - 20, title, right, rightCol);
}

// Read-out helpers.
inline std::string pct0(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}
inline std::string secs(double t) {
  char b[24];
  if (t < 0.0005) std::snprintf(b, sizeof b, "0 ms");
  else if (t < 1.0) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(t * 1000.0)));
  else std::snprintf(b, sizeof b, "%.2f s", t);
  return b;
}

}  // namespace gl::packs::synths::b16
