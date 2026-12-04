// Gridline — "synths" pack: Dusk Grid Option A visual-first extensions (K-401 Batch 2).
// Built strictly on top of app/DuskGridUi.h, theme::pal(), and theme::litRole(theme::role::k*)
// with zero hardcoded colour literals, zero audio-thread cost, and full undo/MIDI-link/automation
// bindings on every control.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include "../../app/DuskGridUi.h"
#include "../../app/InstrumentSkin.h"
#include "../../app/icons/Wordmark.h"
#include "../../core/PluginBrand.h"
#include "synths_widgets.h"

namespace gl::packs::synths::duskx {

using dusk::Canvas;

struct ExtColors {
  ImU32 purple = 0;
  ImU32 subBg = 0;
  ImU32 subBorder = 0;
  ImU32 rule = 0;
  ImU32 knobMuted = 0;
  ImU32 barWellBg = 0;
};

inline ExtColors extColors(const Canvas& cv) {
  const auto& P = theme::pal();
  ExtColors e;
  e.purple = theme::litRole(theme::role::kLfo[0]);
  e.subBg = P.dark ? theme::mix(P.surface900, P.surface800, 0.36f) : theme::mix(P.surface800, P.surface900, 0.45f);
  e.subBorder = theme::mix(P.line, P.surface700, P.dark ? 0.30f : 0.22f);
  e.rule = theme::withAlpha(P.text, P.dark ? 0.09f : 0.12f);
  e.knobMuted = P.textDim;
  e.barWellBg = P.dark ? theme::mix(P.well, P.field, 0.45f) : theme::mix(P.field, P.surface900, 0.28f);
  (void)cv;
  return e;
}

inline ImU32 dimmedCol(const Canvas& cv, ImU32 col, bool dimmed) {
  if (!dimmed) return col;
  return theme::mix(col, cv.c.textDim, cv.c.dark ? 0.45f : 0.38f);
}

inline void rule(const Canvas& cv, float x, float y, float w) {
  const ExtColors e = extColors(cv);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y);
  cv.dl->AddLine(p0, p1, e.rule, 1.0f);
}

inline void badge(const Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col, float fontPt = 9.4f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.16f : 0.13f), r);
  cv.dl->AddRect(p0, p1, theme::withAlpha(col, cv.c.dark ? 0.48f : 0.55f), r, 0, 1.0f);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(app().fontMonoBold, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, col, text);
  ImGui::PopFont();
}

// Clickable power icon + bold card title bound to a Toggle parameter (e.g. OSC 1/2/3 on/off).
inline bool powerTitleToggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                             const char* title, ImU32 accentCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dpow", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  pui::paramMenuItem(a, pid, *desc);
  if (hov) {
    cv.dl->AddRectFilled(ImVec2(p0.x - cv.d(2.0f), p0.y), ImVec2(p1.x, p1.y), theme::withAlpha(accentCol, 0.10f), cv.d(3.0f));
    a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to toggle · right-click for menu)");
  }
  const float cy = (p0.y + p1.y) * 0.5f;
  dusk::powerIcon(cv.dl, ImVec2(p0.x + cv.d(6.0f), cy), cv.d(4.8f), on, accentCol, cv.c.textFaint, cv.c.dark);
  const float fsz = cv.font(11.5f);
  ImGui::PushFont(app().fontBold, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(p0.x + cv.d(16.0f), ty), on ? cv.c.textHi : cv.c.textDim, title);
  ImGui::PopFont();
  ImGui::PopID();
  return clicked;
}

// Colour-toned segmented pill selector (Amber / Sky / Lime / Violet active fill + bottom glow bar).
inline bool segSwitchTone(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                          const char* const* labels, int count, ImU32 toneCol, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  const auto& P = theme::pal();
  const ImU32 onTop = theme::mix(P.surface800, tc, P.dark ? 0.24f : 0.16f);
  const ImU32 onBot = theme::mix(P.surface900, tc, P.dark ? 0.15f : 0.10f);
  const ImU32 onBorder = theme::withAlpha(tc, P.dark ? 0.68f : 0.80f);
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  bool anyHov = false;
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##dsegt", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);  // automation, MIDI link and macro menu on every segment
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, onTop, onBot, r);
      cv.dl->AddRect(p0, p1, onBorder, r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    const float fsz = cv.font(std::max(9.0f, fontPt));
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(2.0f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)] + "   (click or scroll)");
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  ImGui::PopID();
  return changed;
}

// Colour-toned illuminated toggle pill (with optional glowing LED).
inline bool toggleTone(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       bool withLed, ImU32 toneCol, float fontPt = 9.4f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  const auto& P = theme::pal();
  const ImU32 onTop = theme::mix(P.surface800, tc, P.dark ? 0.24f : 0.16f);
  const ImU32 onBot = theme::mix(P.surface900, tc, P.dark ? 0.15f : 0.10f);
  const ImU32 onBorder = theme::withAlpha(tc, P.dark ? 0.68f : 0.80f);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dtogt", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  pui::paramMenuItem(a, pid, *desc);
  const float r = cv.d(3.0f);
  if (on) {
    dusk::vgradRect(cv.dl, p0, p1, onTop, onBot, r);
    cv.dl->AddRect(p0, p1, onBorder, r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  const char* lbl = label ? label : desc->name.c_str();
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  if (withLed) {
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
                        on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, lbl);
  } else {
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(2.0f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : cv.c.textDim, lbl);
  }
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch · right-click for menu)");
  ImGui::PopID();
  return clicked;
}

// Compact Dusk Grid choice dropdown with ellipsized text, wheel stepping, and right-click param menu.
inline bool comboFieldCompact(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                              const char* label = nullptr, ImU32 valCol = 0, float fontPt = 9.6f,
                              const char* const* shortLabels = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##dcfc", cv.sz(w, h))) ImGui::OpenPopup("##dcfc_pop");
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  pui::paramMenuItem(a, pid, *desc);
  if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(cur)] + "   (click or scroll · right-click for menu)");
  const float r = cv.d(3.5f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);

  const char* curStr = shortLabels ? shortLabels[cur] : desc->choices[static_cast<size_t>(cur)].c_str();
  const float chevX = p1.x - cv.d(8.5f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(2.8f), cv.c.textDim);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  const float rightLim = chevX - cv.d(5.0f);
  ImGui::PushFont(nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  const ImU32 vc = valCol ? valCol : cv.c.text;
  if (label && *label) {
    const float lx = p0.x + cv.d(6.0f);
    const ImVec2 lsz = ui::TextSizeExact(label);
    cv.dl->AddText(ImVec2(lx, ty), cv.c.textDim, label);
    const float vxMin = lx + lsz.x + cv.d(4.5f);
    const float avail = std::max(4.0f, rightLim - vxMin);
    const ImVec2 vsz = ui::TextSizeExact(curStr);
    if (vsz.x <= avail) {
      cv.dl->AddText(ImVec2(rightLim - vsz.x, ty), vc, curStr);
    } else {
      theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(vxMin, ty), avail, vc, curStr);
    }
  } else {
    const float vx = p0.x + cv.d(6.0f);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(vx, ty), std::max(4.0f, rightLim - vx), vc, curStr);
  }
  ImGui::PopFont();

  if (ImGui::BeginPopup("##dcfc_pop")) {
    for (int i = 0; i < n; ++i) {
      if (ImGui::Selectable(desc->choices[static_cast<size_t>(i)].c_str(), i == cur)) {
        a.doc.setParam(pid, static_cast<double>(i), false);
        changed = true;
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

// Recessed Dusk Grid horizontal slider pill: subtle low-alpha fill + crisp 2px accent strictly
// along the bottom edge, with text centered strictly in the upper band (never cut by the bar!).
inline bool valueBarCompact(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                            const char* label, ImU32 accentCol, float fontPt = 9.6f,
                            const std::function<std::string(double)>& fmt = {}, ImU32 negCol = 0, bool dimmed = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##dvbc", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float r = cv.d(3.5f);
  const ExtColors e = extColors(cv);
  const ImU32 rawCol = (bip && disp < -1e-6 && negCol != 0) ? negCol : (accentCol ? accentCol : cv.c.hot);
  const ImU32 fillCol = dimmedCol(cv, rawCol, dimmed);

  // Recessed pill background
  const ImU32 bgCol = hov || act ? theme::mix(e.barWellBg, cv.c.raisedTop, 0.30f) : e.barWellBg;
  cv.dl->AddRectFilled(p0, p1, bgCol, r);

  // Low-alpha interior fill + crisp 2px accent bar strictly pinned to the bottom edge
  const float barH = std::max(1.5f, cv.d(2.0f));
  const float bx0 = p0.x + cv.d(1.5f), bx1 = p1.x - cv.d(1.5f), bw = std::max(1.0f, bx1 - bx0);
  const float by1 = p1.y - cv.d(0.6f);
  const float by0 = by1 - barH;
  const float fillAlpha = dimmed ? (cv.c.dark ? 0.06f : 0.05f) : (cv.c.dark ? 0.13f : 0.11f);
  if (bip) {
    const float z = bx0 + bw * static_cast<float>(desc->toNormalized(0.0));
    const float vx = bx0 + bw * norm;
    if (std::fabs(vx - z) > 0.5f) {
      cv.dl->AddRectFilled(ImVec2(std::min(z, vx), p0.y + 1.0f), ImVec2(std::max(z, vx), by0 - 0.5f),
                           theme::withAlpha(fillCol, fillAlpha), cv.d(1.5f));
    }
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1),
                         theme::withAlpha(fillCol, dimmed ? 0.55f : 0.92f), cv.d(1.0f));
  } else if (norm > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, p0.y + 1.0f), ImVec2(bx0 + bw * norm, by0 - 0.5f),
                         theme::withAlpha(fillCol, fillAlpha), cv.d(1.5f));
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * norm, by1),
                         theme::withAlpha(fillCol, dimmed ? 0.55f : 0.92f), cv.d(1.0f));
  }
  cv.dl->AddRect(p0, p1, act ? theme::withAlpha(fillCol, 0.78f) : cv.c.fieldBorder, r, 0, 1.0f);

  // Text strictly in upper band [p0.y, by0 - 1px] — never touched by bottom accent bar
  const float textH = std::max(4.0f, (by0 - cv.d(1.0f)) - p0.y);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), by0), true);
  if (label && *label) {
    ImGui::PushFont(nullptr, fsz);
    const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, textH);
    cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), dimmed ? cv.c.textDim : cv.c.textDim, label);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, fsz);
    const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
    const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, textH);
    cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), act ? cv.c.textHi : fillCol, vs.c_str());
    ImGui::PopFont();
  } else {
    ImGui::PushFont(app().fontMono, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, by0 - cv.d(0.8f)), act ? cv.c.textHi : fillCol, vs.c_str());
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// Compact Dusk Grid rotary knob with optional dimmed bypass state and crisp font sizes.
inline bool knobCompact(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float diam, const char* label,
                        float cellW, ImU32 accentCol = 0, bool selected = false, bool dimmed = false,
                        const std::function<std::string(double)>& fmt = {}, float lblPt = 9.8f, float valPt = 9.2f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  const ImVec2 p0(center.x - r, center.y - r);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##dkc", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 150.0f, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  const bool bipolar = desc->min < 0.0 && desc->max > 0.0;

  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + norm * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(diam >= 36.0f ? 3.0f : diam >= 26.0f ? 2.4f : 2.1f);
  const float rr = r - th * 0.5f;
  const ImU32 rawVc = accentCol ? accentCol : (selected || act || hov ? cv.c.hot : cv.c.accent);
  const ImU32 vc = dimmedCol(cv, rawVc, dimmed);

  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.6f)), rr, a0, a1, 28);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 28);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, center, rr, a0, a1, tv.magnets, vc, norm);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 28);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }

  const float cr = r * 0.70f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.3f)), cr + cv.d(0.4f), cv.c.knobShadow, 24);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 24);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 24);
  cv.dl->PathArcTo(center, cr - cv.d(0.7f), kPi * 1.12f, kPi * 1.88f, 14);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.42f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, (selected || act || hov) ? vc : cv.c.fieldBorder, 24, 1.0f);
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, dimmed ? cv.c.textDim : ((selected || act) ? vc : cv.c.textHi), cv.d(1.7f));
  if (pui::paramLinked(a, pid))
    cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.2f), cv.c.hot, 12);

  const float cw = cv.d(cellW);
  const float lx0 = center.x - cw * 0.5f;
  const char* lbl = label ? label : desc->name.c_str();
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 2.5f);
  const float lfs = cv.font(std::max(9.0f, lblPt));
  const float vfs = cv.font(std::max(9.0f, valPt));
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(28.0f)), true);
  ImGui::PushFont(selected ? app().fontBold : nullptr, lfs);
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  const ImU32 lcol = dimmed ? theme::mix(cv.c.textDim, cv.c.textFaint, 0.45f) : (selected || act ? vc : cv.c.textDim);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), lcol, lbl);
  ImGui::PopFont();

  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, vfs);
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = lp.y + cv.d(12.0f);
  const ImU32 vcol = dimmed ? cv.c.textDim : (selected || act ? cv.c.textHi : cv.c.text);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), vy), vcol, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// Dusk Grid vertical fader (Source Mixer, ADSRs, Mod Wheel) — full dragParamTrack binding.
inline bool vFader(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float trackH, const char* label,
                   float cellW, ImU32 accentCol, bool thin = true, const std::function<std::string(double)>& fmt = {},
                   float lblPt = 9.2f, float valPt = 8.8f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);

  const float hitW = std::min(cellW, thin ? 18.0f : 24.0f);
  const float thumbH = thin ? 6.0f : 9.0f;
  const float thumbW = thin ? 12.0f : 18.0f;
  const ImVec2 hp0 = cv.p(cx - hitW * 0.5f, y);
  const ImVec2 hp1 = cv.p(cx + hitW * 0.5f, y + trackH);
  ImGui::SetCursorScreenPos(hp0);
  ImGui::InvisibleButton("##dvf", ImVec2(hp1.x - hp0.x, hp1.y - hp0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const float trTop = hp0.y + cv.d(thumbH * 0.5f);
  const float trLen = std::max(4.0f, (hp1.y - hp0.y) - cv.d(thumbH));
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, trTop, trLen, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const ImU32 fc = accentCol ? accentCol : cv.c.hot;

  const float scx = cv.p(cx, 0).x;
  const float railHalf = cv.d(thin ? 1.8f : 2.3f);
  const ImVec2 rp0(scx - railHalf, hp0.y + cv.d(1.5f));
  const ImVec2 rp1(scx + railHalf, hp1.y - cv.d(1.5f));
  cv.dl->AddRectFilled(rp0, rp1, cv.c.wellBg, cv.d(2.0f));
  cv.dl->AddRect(rp0, rp1, cv.c.wellBorder, cv.d(2.0f), 0, 1.0f);

  const float ty = trTop + (1.0f - norm) * trLen;
  if (norm > 0.005f) {
    cv.dl->AddRectFilled(ImVec2(scx - railHalf + cv.d(0.4f), ty), ImVec2(scx + railHalf - cv.d(0.4f), rp1.y - cv.d(0.6f)),
                         theme::withAlpha(fc, 0.85f), cv.d(1.5f));
  }
  const float thw = cv.d(thumbW * 0.5f), thh = cv.d(thumbH * 0.5f);
  const ImVec2 tp0(scx - thw, ty - thh), tp1(scx + thw, ty + thh);
  cv.dl->AddRectFilled(ImVec2(tp0.x, tp0.y + cv.d(1.0f)), ImVec2(tp1.x, tp1.y + cv.d(1.0f)), cv.c.knobShadow, cv.d(2.0f));
  dusk::vgradRect(cv.dl, tp0, tp1, hov || act ? cv.c.knobCapTop : theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.72f),
                  cv.c.knobCapBot, cv.d(2.0f));
  cv.dl->AddRect(tp0, tp1, act || hov ? fc : cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(tp0.x + cv.d(2.0f), ty), ImVec2(tp1.x - cv.d(2.0f), ty), fc, cv.d(1.5f));
  if (pui::paramLinked(a, pid))
    cv.dl->AddCircleFilled(ImVec2(scx + thw + cv.d(1.5f), hp0.y + cv.d(2.0f)), cv.d(2.0f), cv.c.hot, 10);

  // Centered label + mono readout below track
  const float cw = cv.d(cellW);
  const float lx0 = scx - cw * 0.5f;
  const float ly0 = hp1.y + cv.d(3.5f);
  const char* lbl = label ? label : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  const float lfs = cv.font(std::max(9.0f, lblPt));
  const float vfs = cv.font(std::max(9.0f, valPt));
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, ly0 - 1.0f), ImVec2(lx0 + cw + 1.0f, ly0 + cv.d(26.0f)), true);
  ImGui::PushFont(app().fontMonoBold, lfs);
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), ly0), act || hov ? fc : cv.c.textDim, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, vfs);
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), ly0 + cv.d(12.0f)), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// Compact time formatter ("3ms", "18ms", "0.42s", "1.5s") so ADSR columns stay cleanly separated.
inline std::string fmtCompactSec(double sec) {
  char b[24];
  if (sec < 0.00995) std::snprintf(b, sizeof b, "%dms", std::max(1, static_cast<int>(std::lround(sec * 1000.0))));
  else if (sec < 0.0995) std::snprintf(b, sizeof b, "%dms", static_cast<int>(std::lround(sec * 1000.0)));
  else if (sec < 0.995) std::snprintf(b, sizeof b, "%.2fs", sec);
  else if (sec < 9.95) std::snprintf(b, sizeof b, "%.1fs", sec);
  else std::snprintf(b, sizeof b, "%.0fs", sec);
  return b;
}

inline std::string fmtPct01(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

inline std::string fmtBipPct(double v) {
  char b[16];
  const int p = static_cast<int>(std::lround(v * 100.0));
  std::snprintf(b, sizeof b, "%+d%%", p);
  return b;
}

inline std::string fmtSt(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(v)));
  return b;
}

inline std::string fmtCt(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround(v)));
  return b;
}

inline std::string fmtPan(double v) {
  if (std::fabs(v) < 0.01) return "Centred";
  char b[16];
  std::snprintf(b, sizeof b, "%s %d", v < 0 ? "L" : "R", static_cast<int>(std::lround(std::fabs(v) * 100.0)));
  return b;
}

inline std::string fmtPanShort(double v) {
  if (std::fabs(v) < 0.01) return "C";
  char b[16];
  std::snprintf(b, sizeof b, "%s%d", v < 0 ? "L" : "R", static_cast<int>(std::lround(std::fabs(v) * 100.0)));
  return b;
}

inline std::string fmtHzCompact(double hz) {
  char b[24];
  if (hz >= 10000.0) std::snprintf(b, sizeof b, "%.1fk", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.2fk", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f", hz);
  return b;
}

inline std::string fmtRateHz(double hz) {
  char b[24];
  if (hz >= 10.0) std::snprintf(b, sizeof b, "%.1f Hz", hz);
  else std::snprintf(b, sizeof b, "%.2f Hz", hz);
  return b;
}

// Draws a luminous ADSR envelope preview inside a recessed well.
inline void drawAdsrCurve(const Canvas& cv, ImVec2 p0, ImVec2 p1, float aN, float dN, float sN, float rN, ImU32 col,
                          const char* cornerLabel = nullptr, float dotR = 2.2f, float padTDesign = 6.0f) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(5.0f), padB = cv.d(5.0f), top = p0.y + cv.d(padTDesign), bot = p1.y - padB;
  const float uw = std::max(4.0f, w - padX * 2.0f), uh = std::max(4.0f, bot - top);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, bot), ImVec2(p1.x - padX, bot), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  const float ax = std::max(0.03f, std::clamp(aN, 0.0f, 1.0f) * 0.28f);
  const float dx = std::max(0.04f, std::clamp(dN, 0.0f, 1.0f) * 0.30f);
  const float rx = std::max(0.04f, std::clamp(rN, 0.0f, 1.0f) * 0.28f);
  const float sx = 0.22f;
  const float span = std::max(1.0f, ax + dx + sx + rx);
  const float x0 = p0.x + padX;
  const float xa = x0 + uw * (ax / span);
  const float xd = xa + uw * (dx / span);
  const float xs = xd + uw * (sx / span);
  const float xr = std::min(p1.x - padX, xs + uw * (rx / span));
  const float ys = bot - uh * std::clamp(sN, 0.0f, 1.0f);
  const ImVec2 pts[5] = {ImVec2(x0, bot), ImVec2(xa, top), ImVec2(xd, ys), ImVec2(xs, ys), ImVec2(xr, bot)};
  dusk::fillUnder(cv.dl, pts, 5, bot, col, 0.24f, 0.0f, top);
  dusk::glowPoly(cv.dl, pts, 5, col, cv.d(1.55f), cv.c.dark);
  const float dr = cv.d(dotR);
  for (int i = 1; i <= 3; ++i) {
    cv.dl->AddCircleFilled(pts[i], dr, cv.c.wellBg, 14);
    cv.dl->AddCircle(pts[i], dr, col, 14, cv.d(1.4f));
  }
  if (cornerLabel && *cornerLabel) {
    const float fsz = cv.font(9.0f);
    ImGui::PushFont(app().fontMonoBold, fsz);
    cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), p0.y + cv.d(2.5f)), cv.c.textDim, cornerLabel);
    ImGui::PopFont();
  }
  (void)h;
}

// Draws a log-frequency (20 Hz .. 20 kHz) filter Bode plot with optional envelope target shadow.
inline void drawFilterBodeCurve(const Canvas& cv, ImVec2 p0, ImVec2 p1, const std::function<double(double)>& magDb,
                                const std::function<double(double)>& envMagDb, bool showEnv, double cutoffHz, ImU32 col,
                                ImU32 envCol, bool freqLabels = true) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(5.0f), padT = cv.d(5.0f), padB = freqLabels ? cv.d(14.0f) : cv.d(5.0f);
  const float plotW = std::max(4.0f, w - padX * 2.0f);
  const float plotBot = p1.y - padB;
  const float y0db = p0.y + padT + (plotBot - (p0.y + padT)) * 0.42f;
  const float dbSpan = std::max(4.0f, plotBot - (p0.y + padT));
  auto freqX = [&](double hz) {
    const double u = std::clamp(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0), 0.0, 1.0);
    return p0.x + padX + static_cast<float>(u) * plotW;
  };
  auto dbY = [&](double db) {
    const float y = y0db - static_cast<float>(std::clamp(db, -28.0, 18.0)) * (dbSpan * 0.56f / 28.0f);
    return std::clamp(y, p0.y + cv.d(3.0f), plotBot);
  };

  constexpr double kGridHz[3] = {100.0, 1000.0, 10000.0};
  static const char* kGridLbl[3] = {"100", "1k", "10k"};
  for (int i = 0; i < 3; ++i) {
    const float gx = freqX(kGridHz[i]);
    dusk::dashedLine(cv.dl, ImVec2(gx, p0.y + padT), ImVec2(gx, plotBot), cv.c.gridSub, cv.d(2.0f), cv.d(3.5f));
    if (freqLabels) {
      const float fsz = cv.font(9.0f);
      ImGui::PushFont(app().fontMono, fsz);
      const ImVec2 ts = ui::TextSizeExact(kGridLbl[i]);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, plotBot + cv.d(1.5f)), cv.c.textDim, kGridLbl[i]);
      ImGui::PopFont();
    }
  }
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, y0db), ImVec2(p1.x - padX, y0db), cv.c.gridLine, cv.d(2.5f), cv.d(3.5f));

  constexpr int N = 76;
  ImVec2 pts[N + 1];
  if (showEnv && envMagDb) {
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double hz = 20.0 * std::pow(1000.0, u);
      pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * plotW, dbY(envMagDb(hz)));
    }
    for (int i = 0; i < N; i += 2) {
      cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(envCol, 0.58f), cv.d(1.15f));
    }
  }
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double hz = 20.0 * std::pow(1000.0, u);
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * plotW, dbY(magDb(hz)));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, plotBot, col, 0.28f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.65f), cv.c.dark);
  const ImVec2 node(freqX(cutoffHz), dbY(magDb(cutoffHz)));
  cv.dl->AddCircleFilled(node, cv.d(3.3f), cv.c.wellBg, 16);
  cv.dl->AddCircle(node, cv.d(3.3f), col, 16, cv.d(1.7f));
  (void)h;
}


// ---- Plugin header standard (title band and page tabs), shared by the synth flagship editors ----

// The family colour of a plugin's wordmark tile (deepened on light faces): the page tabs' selected bar.
inline ImU32 familyColour(const char* type) {
  const ImU32 m = icons::wordmark::markColour(type);
  return m ? theme::lit(m) : theme::pal().hot;
}

// Title band, 40 design px tall at (x, y), w wide: the plugin's wordmark 24 px tall at 8, 8, its tagline
// (12 px, dim) 12 px after the name when there is room for it next to a right slot of `rightSlotW`. Drawn on
// the editor surface, no fill and no rule. Returns the band's bottom (y + 40).
inline float titleBand(App& a, const Canvas& cv, const char* type, float x, float y, float w, float rightSlotW = 0) {
  pui::noteBand(type, rightSlotW);
  if (pui::hostShowsName()) return y + 40.0f;  // B2: the plugin header names it (the band is cropped, or is the strip)
  const ImVec2 at = cv.p(x + 8.0f, y + 8.0f);
  float nameW = pui::wordmarkAt(cv.dl, type, ImVec2(std::round(at.x), std::round(at.y)), std::round(cv.d(24.0f)));
  const std::string name = pluginDisplayName(type), tag = pluginTagline(type);
  if (nameW <= 0) {
    ImGui::PushFont(app().fontBold, cv.font(15.0f));
    const float th = theme::textTop(ImGui::GetFont(), cv.font(15.0f), at.y, cv.d(24.0f));
    cv.dl->AddText(ImVec2(at.x, th), cv.c.text, name.c_str());
    nameW = ui::TextSizeExact(name.c_str()).x;
    ImGui::PopFont();
  }
  const ImVec2 n0 = at, n1(at.x + nameW, at.y + cv.d(24.0f));
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(n0, n1)) a.setHint(tag.empty() ? name : name + "  \xC2\xB7  " + tag);
  if (!tag.empty()) {
    ImGui::PushFont(nullptr, cv.font(12.0f));
    const float tw = ui::TextSizeExact(tag.c_str()).x;
    const float need = nameW / cv.s + 12.0f + tw / cv.s + rightSlotW + 24.0f;
    if (need <= w) {
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(12.0f), at.y, cv.d(24.0f));
      cv.dl->AddText(ImVec2(n1.x + cv.d(12.0f), ty + cv.d(1.0f)), cv.c.textDim, tag.c_str());
    }
    ImGui::PopFont();
  }
  return y + 40.0f;
}

// Page tabs (level 2: 26 px, 12 px padding, 13 px text; `compact` level 3: 22 px, 10 px, 12 px), 8 px apart,
// from x. The page shown is per-person view state (`idx`, never in the plugin state, never synced or undone).
// `dots` (optional, n entries) lights a small status dot on a tab (a page that is in use). Returns true when
// the page changed. Too many tabs for `w`: padding shrinks to 8 px, then the last ones move into a More menu.
inline bool pageTabs(App& a, const Canvas& cv, const char* id, const char* const* labels, int n, int& idx, float x, float y, float w,
                     ImU32 family, bool compact = false, const bool* dots = nullptr, const char* const* hints = nullptr) {
  const auto& P = theme::pal();
  const float h = compact ? 22.0f : 26.0f, fpt = compact ? 12.0f : 13.0f, gap = 8.0f;
  float pad = compact ? 10.0f : 12.0f;
  ImGui::PushFont(nullptr, cv.font(fpt));
  std::vector<float> tw(static_cast<size_t>(n));
  auto total = [&](int count, float pd) {
    float sum = 0;
    for (int i = 0; i < count; ++i) sum += tw[static_cast<size_t>(i)] + pd * 2.0f + (i ? gap : 0.0f);
    return sum;
  };
  for (int i = 0; i < n; ++i) tw[static_cast<size_t>(i)] = ui::TextSizeExact(i18n::tr(labels[i])).x / cv.s;
  if (total(n, pad) > w) pad = 8.0f;
  int shown = n;
  const float moreW = 24.0f;
  while (shown > 1 && total(shown, pad) + (shown < n ? gap + moreW : 0.0f) > w) --shown;
  bool changed = false;
  ImGui::PushID(id);
  float cx = x;
  for (int i = 0; i < shown; ++i) {
    const float bw = tw[static_cast<size_t>(i)] + pad * 2.0f;
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + bw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##pt", ImVec2(p1.x - p0.x, p1.y - p0.y)) && idx != i) idx = i, changed = true;
    const bool hov = ImGui::IsItemHovered(), on = idx == i;
    if (on) {
      cv.dl->AddRectFilled(p0, p1, P.dark ? P.surface800 : theme::mix(P.surface800, P.paper, 0.6f), cv.d(theme::kRadius));
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(2.0f), p1.y - cv.d(2.0f)), ImVec2(p1.x - cv.d(2.0f), p1.y), family);
    } else if (hov) {
      cv.dl->AddRectFilled(p0, p1, theme::mix(P.surface900, P.surface800, 0.5f), cv.d(theme::kRadius));
    }
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), p0, p1, on || hov ? P.text : P.textDim, i18n::tr(labels[i]));
    if (dots && dots[i]) cv.dl->AddCircleFilled(ImVec2(p1.x - cv.d(4.5f), p0.y + cv.d(4.5f)), cv.d(2.2f), cv.c.led, 12);
    if (hov) a.setHint(hints && hints[i] ? std::string(i18n::tr(hints[i])) : std::string(i18n::tr(labels[i])));
    ImGui::PopID();
    cx += bw + gap;
  }
  if (shown < n) {
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + moreW, y + h);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##more", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##morepop");
    const bool sel = idx >= shown;
    if (sel || ImGui::IsItemHovered())
      cv.dl->AddRectFilled(p0, p1, theme::mix(P.surface900, P.surface800, sel ? 1.0f : 0.5f), cv.d(theme::kRadius));
    if (sel) cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(2.0f), p1.y - cv.d(2.0f)), ImVec2(p1.x - cv.d(2.0f), p1.y), family);
    dusk::chevronDown(cv.dl, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), cv.d(3.5f), sel ? P.text : P.textDim);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("More pages"));
    if (ImGui::BeginPopup("##morepop")) {
      for (int i = shown; i < n; ++i)
        if (ImGui::Selectable(i18n::tr(labels[i]), idx == i) && idx != i) idx = i, changed = true;
      ImGui::EndPopup();
    }
  }
  ImGui::PopID();
  ImGui::PopFont();
  return changed;
}

// A choice parameter as a row of waveform glyph buttons (glyphs[i]: the synths_widgets glyph of option i),
// each with the parameter menu; the lit one in `toneCol`. Scroll steps through the options.
inline bool glyphSwitch(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const int* glyphs,
                        int count, ImU32 toneCol) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = std::min(count, static_cast<int>(desc->choices.size()));
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const auto& P = theme::pal();
  bool changed = false;
  ImGui::PushID(param);
  const float gapW = 3.0f, cw = (w - gapW * static_cast<float>(n - 1)) / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const float sx = x + (cw + gapW) * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##gsw", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = i == cur;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    const float r = cv.d(3.0f);
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, toneCol, P.dark ? 0.24f : 0.16f),
                      theme::mix(P.surface900, toneCol, P.dark ? 0.15f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, P.dark ? 0.68f : 0.80f), r, 0, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const float gw = std::min(p1.x - p0.x - cv.d(10.0f), cv.d(24.0f)), gh = p1.y - p0.y - cv.d(10.0f);
    ui2::glyph(cv.dl, glyphs[i], ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), gw, gh, on ? toneCol : hov ? cv.c.text : cv.c.textDim);
    if (hov) {
      a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)] + "   (click or scroll)");
      if (ImGui::GetIO().MouseWheel != 0.0f) {
        const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
        if (next != cur) a.doc.setParam(pid, static_cast<double>(next), false), changed = true;
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// Live output scope of the instrument (its tap), trigger-aligned, inside a well; a flat line when silent.
inline void outputScope(App& a, const PluginTarget& t, const Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const float midY = std::round((p0.y + p1.y) * 0.5f) + 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(4.0f), midY), ImVec2(p1.x - cv.d(4.0f), midY), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  const ScopeTap* tap = t.tap(a);
  static float buf[2048];
  if (!tap || !tap->read(buf, 2048)) return;
  int start = 0;
  for (int i = 1023; i > 1; --i)
    if (buf[i - 1] <= 0 && buf[i] > 0) {
      start = i;
      break;
    }
  float peak = 0.0f;
  for (int i = 0; i < 900; ++i) peak = std::max(peak, std::fabs(buf[std::min(2047, start + i)]));
  if (peak < 1e-4f) return;
  const float g = ((p1.y - p0.y) * 0.5f - cv.d(4.0f)) / std::max(peak, 0.25f);
  ImVec2 pts[160];
  for (int k = 0; k < 160; ++k) {
    const float v = buf[std::min(2047, start + k * 900 / 160)];
    pts[k] = ImVec2(p0.x + cv.d(4.0f) + (p1.x - p0.x - cv.d(8.0f)) * static_cast<float>(k) / 159.0f, midY - v * g);
  }
  dusk::glowPoly(cv.dl, pts, 160, col, cv.d(1.4f), cv.c.dark);
}

// The ADSR the synth engines run (dsp::Adsr: linear attack, exponential decay and release with a time
// constant of a quarter of the set time), on a time axis of `span` seconds with `hold` seconds of sustain;
// dots at the stage ends.
inline void adsrRealCurve(const Canvas& cv, ImVec2 p0, ImVec2 p1, double att, double dec, double sus, double rel, double hold, double span,
                          ImU32 col) {
  const float padX = cv.d(6.0f), padT = cv.d(8.0f), padB = cv.d(6.0f);
  const float x0 = p0.x + padX, x1 = p1.x - padX, top = p0.y + padT, bot = p1.y - padB;
  auto X = [&](double sec) { return x0 + static_cast<float>(std::clamp(sec / span, 0.0, 1.0)) * (x1 - x0); };
  auto Y = [&](double lv) { return bot - static_cast<float>(std::clamp(lv, 0.0, 1.0)) * (bot - top); };
  constexpr int N = 160;
  ImVec2 pts[N + 1];
  const double susEnd = att + std::max(dec, 0.0) * 1.25 + hold;
  const double atRel = sus + (1.0 - sus) * std::exp(-(susEnd - att) / std::max(1e-4, dec * 0.25));
  int dots[3] = {0, 0, 0};
  for (int i = 0; i <= N; ++i) {
    const double tt = span * static_cast<double>(i) / N;
    double lv;
    if (tt <= att) lv = att > 0 ? tt / att : 1.0;
    else if (tt <= susEnd) lv = sus + (1.0 - sus) * std::exp(-(tt - att) / std::max(1e-4, dec * 0.25));
    else lv = atRel * std::exp(-(tt - susEnd) / std::max(1e-4, rel * 0.25));
    pts[i] = ImVec2(X(tt), Y(lv));
    if (tt <= att) dots[0] = i;
    if (tt <= att + dec) dots[1] = i;
    if (tt <= susEnd) dots[2] = i;
  }
  dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.24f, 0.0f, top);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), cv.c.dark);
  for (int d : dots) {
    cv.dl->AddCircleFilled(pts[d], cv.d(2.6f), cv.c.wellBg, 14);
    cv.dl->AddCircle(pts[d], cv.d(2.6f), col, 14, cv.d(1.4f));
  }
}

// Small caption (mono, 9 pt) at a design position; `right` puts its right edge at x.
inline void tag(const Canvas& cv, float x, float y, const char* text, ImU32 col, bool right = false, bool bold = false) {
  ImGui::PushFont(bold ? app().fontMonoBold : app().fontMono, cv.font(9.0f));
  ImVec2 p = cv.p(x, y);
  if (right) p.x -= ui::TextSizeExact(text).x;
  cv.dl->AddText(p, col, text);
  ImGui::PopFont();
}

// Audition keyboard (plays the channel; a drag glides from key to key) in a well, keys from the theme.
inline void auditionKeys(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h, int lowNote, int whites) {
  const auto& P = theme::pal();
  dusk::well(cv, x, y, w, h);
  iskin::Skin ik;
  ik.o = cv.o;
  ik.s = cv.s;
  iskin::KeyColors kc;
  kc.white = cv.c.dark ? theme::mix(cv.c.cardTop, cv.c.raisedTop, 0.45f) : P.keyWhite;
  kc.black = cv.c.dark ? P.surface950 : P.keyBlack;
  kc.pressed = cv.c.hot;
  kc.mark = cv.c.hot;
  kc.sep = cv.c.stageBorder;
  iskin::keyboard(a, t, ik, x + 2.0f, y + 2.0f, w - 4.0f, h - 4.0f, lowNote, whites, kc);
  if (ImGui::IsItemHovered()) a.setHint("Click or drag across the keys to play");
}

// ---- Shared by the space and spectral effect editors (K-401 batch 12) ----

// A button that is not a parameter (a view switch, Load, Reset): the segmented face, lit in `toneCol` when
// `on`. Returns true on a click.
inline bool actionButton(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on,
                         ImU32 toneCol, const char* hint = nullptr, float fontPt = 9.6f) {
  const auto& P = theme::pal();
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  const float r = cv.d(3.0f);
  if (on) {
    dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, P.dark ? 0.24f : 0.16f), theme::mix(P.surface900, tc, P.dark ? 0.15f : 0.10f), r);
    cv.dl->AddRect(p0, p1, theme::withAlpha(tc, P.dark ? 0.68f : 0.80f), r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, hov ? theme::withAlpha(tc, 0.7f) : cv.c.raisedBorder, r, 0, 1.0f);
  }
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(2.0f) : 0.0f)), on ? tc : hov ? cv.c.text : cv.c.textDim,
                    i18n::tr(label));
  ImGui::PopFont();
  if (hov && hint) a.setHint(i18n::tr(hint));
  return clicked;
}

// A choice parameter as a segmented switch whose segments stand for chosen values (values[i]; `cur` the
// segment lit, -1: none): for a choice whose engine reads only some of its values. Each segment has the
// parameter menu; a click is one undo step; scroll steps along the segments.
inline bool valueSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
                     const int* values, int n, int cur, ImU32 toneCol, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const auto& P = theme::pal();
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  bool changed = false, anyHov = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n), r = cv.d(3.0f);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##vseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(values[i]), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = i == cur;
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, P.dark ? 0.24f : 0.16f), theme::mix(P.surface900, tc, P.dark ? 0.15f : 0.10f), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, P.dark ? 0.68f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const float fsz = cv.font(std::max(9.0f, fontPt));
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(2.0f) : 0.0f)), on ? tc : hov ? cv.c.text : cv.c.textDim,
                      labels[i]);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + labels[i] + "   (click or scroll)");
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) a.doc.setParam(pid, static_cast<double>(values[next]), false), changed = true;
  }
  ImGui::PopID();
  return changed;
}

// Card heading in the card's role colour: the bold title at (x, y) and a dim read-out right-aligned at
// x + w (9.5 pt mono), both readable on Dark and Light faces.
inline void cardHead(const Canvas& cv, float x, float y, float w, const char* title, const char* right = nullptr, ImU32 rightCol = 0,
                     bool on = true) {
  ImGui::PushFont(app().fontBold, cv.font(11.5f));
  cv.dl->AddText(cv.p(x, y), on ? cv.c.textHi : cv.c.textDim, i18n::tr(title));
  ImGui::PopFont();
  if (right && *right) {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const ImVec2 ts = ui::TextSizeExact(right);
    cv.dl->AddText(ImVec2(cv.p(x + w, y).x - ts.x, cv.p(x, y + 1.5f).y), rightCol ? rightCol : cv.c.textDim, right);
    ImGui::PopFont();
  }
}

}  // namespace gl::packs::synths::duskx
