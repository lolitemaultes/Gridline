// Gridline — "synths" pack: Dusk Grid Option A visual-first extensions (K-401 Batch 2).
// Built strictly on top of app/DuskGridUi.h, theme::pal(), and theme::litRole(theme::role::k*)
// with zero hardcoded colour literals, zero audio-thread cost, and full undo/MIDI-link/automation
// bindings on every control.
#pragma once
#include "bar_span.h"
#include "../hdr_band_check.h"
#include "../../app/A11yTree.h"  // K-475 A8b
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
#include "../../app/ThemeFamily.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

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
  ui::face::plate(cv.dl, p0, p1, r);  // K-536: read-only, so no lit edge
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(app().fontMonoBold, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, gl::dusk::plateInk(cv, col), text);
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
    a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to toggle · right-click for menu)") : i18n::N_("%s: off   (click to toggle · right-click for menu)"), {i18n::trParam(desc->name)}));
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
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);  // K-542: one track; the chosen segment is the soft tint of the tone
  bool anyHov = false;
  const dusk::SegSplit split = dusk::segSplit(cv, w, n, std::max(9.0f, fontPt), [&](int i) {
    return i18n::tr(labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str());
  });
  for (int i = 0; i < n; ++i) {
    const float sx = x + (split.own ? split.x[i] : cw * static_cast<float>(i)), sw = split.own ? split.x[i + 1] - split.x[i] : cw;
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + sw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##dsegt", ImVec2(p1.x - p0.x, p1.y - p0.y));
    pui::nameParamItem(t.pid(param), i);  // K-482 H1
    if (segHit && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur), held = ImGui::IsItemActive();
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);  // automation, MIDI link and macro menu on every segment
    // K-545i (K-546 finding): the segment's word in the interface language (it drew English everywhere)
    const char* lbl = i18n::tr(labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str());
    dusk::segInTrack(cv, ta, tb, n, i, on, hov, held, false, toneCol, lbl, std::max(9.0f, fontPt), "duskx::segSwitchTone", &split);
    if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll)"), {i18n::trParam(desc->name), labels ? std::string(lbl) : i18n::tr(desc->choices[static_cast<size_t>(i)].c_str())}));
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  ImGui::PopID();
  return changed;
}

// Colour-toned illuminated toggle pill (with optional glowing LED).
// K-542 option A: a section's own on/off (it has no name of its own beside it: the section's title names it) is the
// shared power switch, an s x s square; `name` is what it switches, for the keyboard and a screen reader.
inline bool sectionPower(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float s, const char* name, ImU32 toneCol) {
  dusk::OnOffOpts o;
  o.accent = toneCol, o.name = name;
  return dusk::onOff(a, t, cv, param, x, y, s, s, "", o);
}

inline bool toggleTone(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       bool withLed, ImU32 toneCol, float fontPt = 9.4f) {
  if (withLed) {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name, in the section's colour
    dusk::OnOffOpts o;
    o.accent = toneCol, o.fontPt = std::max(9.0f, fontPt);
    return dusk::onOff(a, t, cv, param, x, y, w, h, label, o);
  }
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dtogt", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  pui::paramMenuItem(a, pid, *desc);
  // K-542: the soft tint of the tone when on, a plain face when off; no lit border, no underline
  const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, toneCol, "duskx::toggleTone");
  const char* lbl = label ? label : desc->name.c_str();
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  if (withLed) {
    const ImVec2 lc(p0.x + cv.d(8.5f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(2.8f);
    if (on) {
      if (cv.c.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(tc, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, tc, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
    }
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
    const float tx0 = p0.x + cv.d(15.0f);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(tx0, ty), std::max(4.0f, p1.x - cv.d(3.5f) - tx0),
                        look.text, lbl);
  } else {
    // K-542 (b15 gate): a worded face notes whether its name is whole, as dusk::onOff does; fitted as centreText fits it
    const std::string shown = theme::fitTextAt(ImGui::GetFont(), fsz, lbl, std::max(4.0f, p1.x - p0.x - 2.0f));
    togglelog::noteFit("duskx::toggleTone", lbl, shown == lbl);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, lbl);
  }
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch · right-click for menu)") : i18n::N_("%s: off   (click to switch · right-click for menu)"), {i18n::trParam(desc->name)}));
  ImGui::PopID();
  return clicked;
}

// Compact Dusk Grid choice dropdown with ellipsized text, wheel stepping, and right-click param menu.
inline bool comboFieldCompact(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                              const char* label = nullptr, ImU32 valCol = 0, float fontPt = 9.6f,
                              const char* const* shortLabels = nullptr, bool translate = false) {
  // K-545m: `translate`: the values and the list in the interface language (an editor turns it on when its texts are all translated)
  const auto shown = [&](const std::string& v) { return translate ? i18n::trParam(v) : v; };
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  if (ImGui::InvisibleButton("##dcfc", cv.sz(w, h))) ImGui::OpenPopup("##dcfc_pop");
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  pui::paramMenuItem(a, pid, *desc);
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll · right-click for menu)"), {i18n::trParam(desc->name), i18n::trParam(desc->choices[static_cast<size_t>(cur)])}));
  const float r = cv.d(3.5f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);

  const std::string curText = shown(shortLabels ? std::string(shortLabels[cur]) : desc->choices[static_cast<size_t>(cur)]);
  const char* curStr = curText.c_str();
  const float chevX = p1.x - cv.d(8.5f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(2.8f), cv.c.textDim);
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(nullptr, fsz);
  // K-545: the value ends clear of the arrow (it touched it); a value that needs the last px of a narrow field takes them
  const float need = ui::TextSizeExact(curStr).x + (label && *label ? ui::TextSizeExact(label).x + cv.d(10.5f) : cv.d(6.0f));
  const float rightLim = chevX - (need <= chevX - cv.d(8.5f) - p0.x ? cv.d(8.5f) : cv.d(5.0f));
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  const ImU32 vc = valCol ? valCol : cv.c.text;
  if (togglelog::armed()) {  // K-545 (tests): the room at the longest choice
    float widest = 0;
    for (int i = 0; i < n; ++i)
      widest = std::max(widest, ui::TextSizeExact(shown(shortLabels ? std::string(shortLabels[i]) : desc->choices[static_cast<size_t>(i)]).c_str()).x);
    const bool named = label && *label;  // (a list with no name beside it: only its arrow)
    const float room = rightLim - p0.x - cv.d(6.0f) - (named ? ui::TextSizeExact(label).x : 0.0f) - widest;
    togglelog::noteField("duskx::comboFieldCompact", named ? label : curStr, named ? room / cv.d(1.0f) : 99.0f,
                         (chevX - cv.d(2.8f) - rightLim) / cv.d(1.0f));
  }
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
      if (ImGui::Selectable(shown(desc->choices[static_cast<size_t>(i)]).c_str(), i == cur)) {
        a.doc.setParam(pid, static_cast<double>(i), false);
        changed = true;
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

// Recessed Dusk Grid horizontal slider pill: its ground, level and colours are the shared ones (dusk::barField).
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
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  ImGui::InvisibleButton("##dvbc", cv.sz(w, h));
  pui::nameParamItem(t.pid(param));  // K-482 H1
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float r = cv.d(3.5f);
  const ExtColors e = extColors(cv);
  const ImU32 rawCol = (bip && disp < -1e-6 && negCol != 0) ? negCol : (accentCol ? accentCol : cv.c.hot);

  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, rawCol, hov, act, dimmed, e.barWellBg, true, &fmt);

  // K-544 (batch 3 review): the text centred on the whole field, as the dropdowns beside it (one baseline per row)
  const float textH = p1.y - p0.y;
  const float fsz = cv.font(std::max(9.0f, fontPt));
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), p1.y), true);
  if (label && *label) {
    ImGui::PushFont(nullptr, fsz);
    const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, textH);
    const float lw = ui::TextSizeExact(label).x;
    cv.dl->AddText(ImVec2(p0.x + cv.d(dusk::kBarPad), ly), look.name, label);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, fsz);
    const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
    // K-544 (sweep batch 3 review): the label is whole when it and the value fit with their margins and a 6 px gap
    dusk::noteFieldRoom("duskx::valueBarCompact", cv, *desc, fmt, disp, label, lw, p1.x - p0.x - cv.d(2.0f * dusk::kBarPad));
    togglelog::noteFit("duskx::valueBarCompact", label, lw + vsz.x + cv.d(2.0f * dusk::kBarPad + 6.0f) <= p1.x - p0.x);
    const float vy = dusk::fieldTop(dusk::fieldBase(cv, std::max(9.0f, fontPt), p0.y, textH));  // on the name's line
    cv.dl->AddText(ImVec2(p1.x - cv.d(dusk::kBarPad) - vsz.x, vy), look.value, vs.c_str());
    ImGui::PopFont();
  } else {
    ImGui::PushFont(app().fontMono, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.value, vs.c_str());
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
  pui::nameParamItem(t.pid(param));  // K-482 H1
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
  pui::nameParamItem(t.pid(param));  // K-482 H1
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
  if (std::fabs(v) < 0.01) return i18n::tr("Centred");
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
    return gl::clampSafe(y, p0.y + cv.d(3.0f), plotBot);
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
inline ImU32 familyColour(const char* type) { return theme::familyAccent(std::string(type)); }  // GSF G2: the family role

// Title band, 40 design px tall at (x, y), w wide: the plugin's wordmark 24 px tall at 8, 8, its tagline
// (12 px, dim) 12 px after the name when there is room for it next to a right slot of `rightSlotW`. Drawn on
// the editor surface, no fill and no rule. Returns the band's bottom (y + 40).
inline float titleBand(App& a, const Canvas& cv, const char* type, float x, float y, float w, float rightSlotW = 0) {
  pui::noteBand(type, rightSlotW);
  // K-543 gate (tests, GL_HEADER_CHECK): a band that keeps the editor's own controls under the plugin header is a
  // second top row (k543_header_one_row_app counts these lines; shrink-only)
  if (static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr; chk && rightSlotW > 0 && pui::hostShowsName())
    packs::hdrband::report(type, rightSlotW);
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

// Page tabs (level 2: 26 px, 12 px padding, 13 px text; `compact` level 3: 22 px, 10 px, 12 px), K-542 (design owner
// 12-17): one track from x, the tabs touching in it, the chosen one the tinted face (no coloured bar). The page shown is per-person view state (`idx`, never in the plugin state, never synced or undone).
// `dots` (optional, n entries) lights a small status dot on a tab (a page that is in use). Returns true when
// the page changed. Too many tabs for `w`: padding shrinks to 8 px, then the last ones move into a More menu.
inline bool pageTabs(App& a, const Canvas& cv, const char* id, const char* const* labels, int n, int& idx, float x, float y, float w,
                     ImU32 family, bool compact = false, const bool* dots = nullptr, const char* const* hints = nullptr) {
  const float h = compact ? 22.0f : 26.0f, fpt = compact ? 12.0f : 13.0f, gap = 0.0f;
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
  const float trackW = total(shown, pad) + (shown < n ? moreW : 0.0f);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + trackW, y + h);
  dusk::segTrack(cv, ta, tb);
  // a tab's face inside the track: 2 px in from the track's ends, 1 px either side of a joint
  auto face = [&](ImVec2 p0, ImVec2 p1, bool on, bool hov, bool held) {
    const ImVec2 f0(p0.x + (p0.x - ta.x < 0.5f ? cv.d(2.0f) : cv.d(1.0f)), p0.y + cv.d(2.0f));
    const ImVec2 f1(p1.x - (tb.x - p1.x < 0.5f ? cv.d(2.0f) : cv.d(1.0f)), p1.y - cv.d(2.0f));
    return ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, held, false, family, "duskx::pageTabs");
  };
  float cx = x;
  for (int i = 0; i < shown; ++i) {
    const float bw = tw[static_cast<size_t>(i)] + pad * 2.0f;
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + bw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool ptHit = ImGui::InvisibleButton("##pt", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::item(((std::strstr(id, "pages") ? std::string("pages") : gsf::camel(id)) + "/page[#option:" + std::to_string(i) + "]").c_str());  // K-482 H1; GSF: a second row of tabs is named by its id (##curveKind -> curveKind/page[#option:i])
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Tab, a11y::labelText(i18n::tr(labels[i]))), a11ytree::states(idx == i ? a11y::state::Selected : 0);  // K-475 A8b
    if (ptHit && idx != i) idx = i, changed = true;
    const bool hov = ImGui::IsItemHovered(), on = idx == i;
    const theme::FaceLook l = face(p0, p1, on, hov, ImGui::IsItemActive());
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fpt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), p0, p1, l.text, i18n::tr(labels[i]));
    ImGui::PopFont();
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
    const theme::FaceLook l = face(p0, p1, sel, ImGui::IsItemHovered(), ImGui::IsItemActive());
    dusk::chevronDown(cv.dl, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), cv.d(3.5f), l.text);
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
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  // K-542/544: one track, the glyph segments joined inside it (hit cells touch), the chosen one the soft tint in the
  // section's colour; no separate boxes, no lit border
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  for (int i = 0; i < n; ++i) {
    ImVec2 p0, p1, f0, f1;
    ui::face::segmentRect(ta, tb, n, i, 0.0f, &p0, &p1);
    ui::face::segmentRect(ta, tb, n, i, cv.d(2.0f), &f0, &f1, cv.d(2.0f));
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool gswHit = ImGui::InvisibleButton("##gsw", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
    pui::nameParamItem(pid, i);  // K-482 H1
    if (gswHit && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = i == cur, held = ImGui::IsItemActive();
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, held, false, toneCol, "duskx::glyphSwitch");
    const float gw = std::min(f1.x - f0.x - cv.d(8.0f), cv.d(24.0f)), gh = f1.y - f0.y - cv.d(8.0f);
    ui2::glyph(cv.dl, glyphs[i], ImVec2((f0.x + f1.x) * 0.5f, (f0.y + f1.y) * 0.5f), gw, gh, on ? l.text : hov ? cv.c.text : cv.c.textDim);
    if (hov) {
      a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll)"), {i18n::trParam(desc->name), i18n::tr(desc->choices[static_cast<size_t>(i)].c_str())}));
      if (ImGui::GetIO().MouseWheel != 0.0f) {
        const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
        if (next != cur) a.doc.setParam(pid, static_cast<double>(next), false), changed = true;
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// The word "Output" at a scope well's left end, in the interface's language. Returns where the scope begins: 8 px after the
// word (the curve is inset by 4 of them), so a wave never runs through it.
inline float outputWord(const Canvas& cv, ImVec2 p0, ImVec2 p1) {
  ImGui::PushFont(app().fontRegular, std::max(13.0f, cv.d(13.0f)));  // (the font size 13 is 11 px of Inter)
  const char* word = i18n::tr("Output");
  const ImVec2 sz = ui::TextSizeExact(word);
  const ImVec2 at(std::round(p0.x + cv.d(8.0f)), std::round((p0.y + p1.y - sz.y) * 0.5f));
  cv.dl->AddText(at, theme::readableOn(cv.c.textDim, cv.c.wellBg), word);
  ImGui::PopFont();
  const float x = std::ceil(at.x + sz.x + 8.0f - cv.d(4.0f));
  if (dusk::lg::tracing())  // (dev: the word's box and the curve's first pixel column)
    std::fprintf(stderr, "outputword %.0f %.0f %.0f %.0f wave %.0f\n", at.x, at.y, at.x + sz.x, at.y + sz.y, x + cv.d(4.0f));
  return x;
}

// Live output scope of the instrument (its tap), trigger-aligned, inside a well; a flat line when silent. `word`: the well
// says "Output" itself (one without a heading above it).
inline void outputScope(App& a, const PluginTarget& t, const Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, bool word = false) {
  if (word) p0.x = outputWord(cv, p0, p1);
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
  cv.dl->PushClipRect(p0, p1, true);  // (a sharp peak's glow stays inside the well)
  dusk::glowPoly(cv.dl, pts, 160, col, cv.d(1.4f), cv.c.dark);
  cv.dl->PopClipRect();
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
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  // K-542 (batch 3 review): the shared toggle face: the soft tint of the tone when on; no lit border, no underline
  const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, tc, "duskx::actionButton");
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, i18n::tr(label));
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
  const ImU32 tc = toneCol ? toneCol : cv.c.hot;
  bool changed = false, anyHov = false;
  ImGui::PushID(param);
  // K-542 (batch 3 review): one track; the hit cells are whole, touching slices, the chosen one tinted (no lit box)
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  for (int i = 0; i < n; ++i) {
    ImVec2 p0, p1;
    ui::face::segmentRect(ta, tb, n, i, 0.0f, &p0, &p1);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##vseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(values[i]), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), on = i == cur;
    if (a11ytree::collecting()) {  // K-475 A8g
      a11ytree::node(a11y::Role::Radio, a11y::labelText(labels[i]));
      a11ytree::states(on ? a11y::state::Selected : 0);
    }
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    dusk::segInTrack(cv, ta, tb, n, i, on, hov, held, false, tc, labels[i], std::max(9.0f, fontPt), "duskx::valueSeg");
    if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll)"), {i18n::trParam(desc->name), labels[i]}));
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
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
