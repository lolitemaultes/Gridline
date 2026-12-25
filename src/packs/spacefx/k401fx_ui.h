// Gridline — shared drawing helpers of the redrawn effect editors (Multi Delay, Band Delay, Ensemble,
// Bucket Chorus, Swirl, Retro Phaser, Pitch Shifter, Stereo Spread, Octa Filter, Clip Dist).
// Built on app/DuskGridUi.h; every colour comes from the theme (theme::pal(), theme::litRole()),
// so the editors read in Dark and Light alike. UI thread only.
//
// Grid: every editor is drawn on a design canvas (dusk::Canvas) in logical pixels. Cards sit 12 px from
// the canvas edge and 8 px apart; a card's caption sits 10 px in and 9 px down; knob cells are spaced
// evenly across a card (cellX) so rows share one baseline and equal gaps.
#pragma once
#include "../hdr_band_check.h"
#include "../../app/A11yTree.h"  // K-475 A8b
#include "app/PluginUI.h"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "../../app/GsfLive.h"
#include "../../app/DuskGridUi.h"
#include "../../app/icons/Wordmark.h"
#include "../../core/I18n.h"
#include "../../core/PluginBrand.h"
#include "../../app/ThemeFamily.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::k401fx {

using dusk::Canvas;

inline constexpr float kPad = 12.0f;     // canvas edge to the first card
inline constexpr float kGap = 8.0f;      // between cards
inline constexpr float kBand = 40.0f;    // title band height
inline constexpr float kRowH = 22.0f;    // switch / field row height
inline constexpr float kKnob = 30.0f;    // knob diameter
inline constexpr float kKnobCell = 56.0f;  // knob height incl. label and value (30 + 3 + 13 + 10)

// The family colour of a plugin's wordmark tile (deepened on light faces).
inline ImU32 familyColour(const char* type) { return theme::familyAccent(std::string(type)); }  // GSF G2: the family role

// Title band (40 px) at the top of the canvas: the plugin's wordmark 24 px tall at 8, 8 and its tagline
// (12 px, dim) when it fits before a right slot of `rightSlotW` (the plugin's own global controls).
inline void titleBand(App& a, const Canvas& cv, const char* type, float w, float rightSlotW = 0) {
  pui::noteBand(type, rightSlotW);
  // K-543 gate (tests, GL_HEADER_CHECK): a band that keeps the editor's own controls under the plugin header is a
  // second top row (k543_header_one_row_app counts these lines; shrink-only)
  if (static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr; chk && rightSlotW > 0 && pui::hostShowsName())
    packs::hdrband::report(type, rightSlotW);
  if (pui::hostShowsName()) return;  // B2: the plugin header names it (the band is cropped, or is the strip)
  const ImVec2 at = cv.p(kPad, 8.0f);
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
    if (kPad + nameW / cv.s + 12.0f + tw / cv.s + rightSlotW + 24.0f <= w) {
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(12.0f), at.y, cv.d(24.0f));
      cv.dl->AddText(ImVec2(n1.x + cv.d(12.0f), ty + cv.d(1.0f)), cv.c.textDim, tag.c_str());
    }
    ImGui::PopFont();
  }
}

// Page tabs (26 px, 12 px padding, 13 px text) from x, K-542 (design owner 12-17): one track, the tabs touching in it,
// the chosen one the tinted face (no coloured bar). The page shown is per-person view state.
inline bool pageTabs(App& a, const Canvas& cv, const char* id, const char* const* labels, int n, int& idx, float x, float y, ImU32 family) {
  constexpr float h = 26.0f, fpt = 13.0f, gap = 0.0f, pad = 12.0f;
  bool changed = false;
  ImGui::PushID(id);
  ImGui::PushFont(nullptr, cv.font(fpt));
  float trackW = 0;
  for (int i = 0; i < n; ++i) trackW += ui::TextSizeExact(i18n::tr(labels[i])).x / cv.s + pad * 2.0f;
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + trackW, y + h);
  dusk::segTrack(cv, ta, tb);
  float cx = x;
  for (int i = 0; i < n; ++i) {
    const char* lbl = i18n::tr(labels[i]);
    const float bw = ui::TextSizeExact(lbl).x / cv.s + pad * 2.0f;
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + bw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool ptHit = ImGui::InvisibleButton("##pt", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::item(("pages/page[#option:" + std::to_string(i) + "]").c_str());  // K-482 H1
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Tab, a11y::labelText(lbl)), a11ytree::states(idx == i ? a11y::state::Selected : 0);  // K-475 A8b
    if (ptHit && idx != i) idx = i, changed = true;
    const bool hov = ImGui::IsItemHovered(), on = idx == i;
    const ImVec2 f0(p0.x + (i == 0 ? cv.d(2.0f) : cv.d(1.0f)), p0.y + cv.d(2.0f)), f1(p1.x - (i == n - 1 ? cv.d(2.0f) : cv.d(1.0f)), p1.y - cv.d(2.0f));
    const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, ImGui::IsItemActive(), false, family, "k401fx::pageTabs");
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fpt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), p0, p1, l.text, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(std::string(i18n::tr("Page")) + ": " + lbl);
    ImGui::PopID();
    cx += bw + gap;
  }
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

// Section caption in small caps (9.5 pt mono bold, dim ink), with an optional right-aligned value.
inline void heading(const Canvas& cv, float x, float y, float w, const char* left, const char* right = nullptr, ImU32 rightCol = 0) {
  ImGui::PushFont(app().fontMonoBold, cv.font(9.5f));
  cv.dl->AddText(cv.p(x, y), cv.c.textDim, left);
  ImGui::PopFont();
  if (right && *right) {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const ImVec2 ts = ui::TextSizeExact(right);
    cv.dl->AddText(ImVec2(cv.p(x + w, y).x - ts.x, cv.p(x, y).y), rightCol ? rightCol : cv.c.textDim, right);
    ImGui::PopFont();
  }
}

// A card with its role colour along the top and its caption (x + 10, y + 9).
inline void section(const Canvas& cv, float x, float y, float w, float h, const char* title, ImU32 col, const char* right = nullptr) {
  dusk::card(cv, x, y, w, h);
  if (col) dusk::cardStripe(cv, x, y, w, col);
  if (title && *title) heading(cv, x + 10.0f, y + 9.0f, w - 20.0f, title, right, col);
}

// Small text (9 pt mono) at a design position; `align` -1 left, 0 centred, 1 right of x.
inline void tag(const Canvas& cv, float x, float y, const char* text, ImU32 col, int align = -1, bool bold = false) {
  ImGui::PushFont(bold ? app().fontMonoBold : app().fontMono, cv.font(9.0f));
  ImVec2 p = cv.p(x, y);
  const float tw = ui::TextSizeExact(text).x;
  if (align == 0) p.x -= tw * 0.5f;
  else if (align > 0) p.x -= tw;
  cv.dl->AddText(p, col, text);
  ImGui::PopFont();
}

// Centre x of cell i of n evenly spaced cells across [x, x + w].
inline float cellX(float x, float w, int i, int n) { return x + w * (static_cast<float>(i) + 0.5f) / static_cast<float>(n); }

// Knob in a role colour (dusk::tintKnob) at cell centre cx, top y: diameter kKnob, cell width `cellW`.
inline bool knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, const char* label, ImU32 col,
                 float cellW = 64.0f, const std::function<std::string(double)>& fmt = {}, float diam = kKnob, int salt = 0) {
  return dusk::tintKnob(a, t, cv, param, cx, y, diam, label, cellW, col, false, fmt, salt);
}

// A row of knobs spread evenly across [x, x + w] (one baseline, equal gaps).
struct KnobDef {
  int param;
  const char* label;
  std::function<std::string(double)> fmt = {};
};
inline void knobRow(App& a, const PluginTarget& t, const Canvas& cv, const std::vector<KnobDef>& ks, float x, float y, float w, ImU32 col,
                    float diam = kKnob) {
  const int n = static_cast<int>(ks.size());
  const float cell = std::min(76.0f, w / static_cast<float>(std::max(1, n)));
  for (int i = 0; i < n; ++i)
    if (ks[static_cast<size_t>(i)].param >= 0)
      knob(a, t, cv, ks[static_cast<size_t>(i)].param, cellX(x, w, i, n), y, ks[static_cast<size_t>(i)].label, col, cell, ks[static_cast<size_t>(i)].fmt,
           diam);
}

// A toggle in a knob cell (centred on cx, level with the knobs of the row at y): the name and an [Off | On] pair.
// K-542: when the whole name does not fit beside the pair, the cell is captioned as a knob's: the pair alone on the
// knob row's centre line and the name under it on the knob labels' line (never a cut name).
inline bool cellToggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float w, const char* label,
                       ImU32 col = 0) {
  // K-542: the [Off | On] pair alone in the cell, on the knob row's centre line, named by the cell's caption on the
  // knob labels' line (as segCell): a name beside the pair had no room in a knob cell and was cut
  // (a cell labelled just "On" is the section's own switch: the section's title names it, no caption, and the spoken
  // name is the parameter's)
  const bool bare = !label || !std::strcmp(label, "On");
  dusk::OnOffOpts o;
  o.accent = col, o.name = bare ? nullptr : label;
  // (the pair at a fixed compact width, centred in the cell: the same size in every cell, a clear gap to its neighbours)
  const float pw = std::min(w, 60.0f);
  const bool r = dusk::onOff(a, t, cv, param, cx - pw * 0.5f, y + kKnob * 0.5f - kRowH * 0.5f, pw, kRowH, "On", o);
  if (bare) return r;
  ImGui::PushFont(nullptr, cv.font(9.8f));
  const char* lbl = i18n::tr(label);
  const ImVec2 sz = ui::TextSizeExact(lbl);
  togglelog::noteFit("k401fx::cellToggle", lbl, sz.x <= cv.d(w));  // the caption is whole when it fits its cell
  cv.dl->AddText(ImVec2(cv.p(cx, 0).x - sz.x * 0.5f, cv.p(0, y + kKnob + 3.0f).y), cv.c.textDim, lbl);
  ImGui::PopFont();
  return r;
}

// A choice parameter as a segment switch in a knob cell: the switch sits on the knob row's centre line and its
// label on the knob labels' line (so a row mixing knobs and switches reads as one row).
inline bool segCell(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float w, const char* label,
                    const char* const* labels = nullptr, int n = 0) {
  const bool r = dusk::segSwitch(a, t, cv, param, cx - w * 0.5f, y + kKnob * 0.5f - kRowH * 0.5f, w, kRowH, labels, n);
  ImGui::PushFont(nullptr, cv.font(9.8f));
  const char* lbl = i18n::tr(label);
  const ImVec2 sz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(cv.p(cx, 0).x - sz.x * 0.5f, cv.p(0, y + kKnob + 3.0f).y), cv.c.textDim, lbl);
  ImGui::PopFont();
  return r;
}

// A veil over controls the engine does not read in the current mode (drawn after them; the controls are
// disabled with ImGui::BeginDisabled around them), with a short note at its bottom centre.
inline void veil(const Canvas& cv, float x, float y, float w, float h, const char* note) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, theme::withAlpha(cv.c.cardBot, cv.c.dark ? 0.42f : 0.46f), cv.d(6.0f));
  if (note && *note) {
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    const char* tx = i18n::tr(note);
    const ImVec2 ts = ui::TextSizeExact(tx);
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    const ImVec2 b0(c.x - ts.x * 0.5f - cv.d(8.0f), c.y - ts.y * 0.5f - cv.d(4.0f)), b1(c.x + ts.x * 0.5f + cv.d(8.0f), c.y + ts.y * 0.5f + cv.d(4.0f));
    cv.dl->AddRectFilled(b0, b1, cv.c.fieldBg, cv.d(4.0f));
    cv.dl->AddRect(b0, b1, cv.c.fieldBorder, cv.d(4.0f));
    cv.dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), cv.c.text, tx);
    ImGui::PopFont();
  }
}

// A choice field in a knob cell: the field on the knob row's centre line, its label on the knob labels' line.
inline bool comboCell(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float w, const char* label, int count = 0);

// A choice parameter as a column of buttons (one per choice, `h` tall, `gap` apart); click picks, right-click
// opens the parameter menu. Labels default to the parameter's own choice names.
inline bool choiceList(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, float gap,
                       const char* const* labels = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const int cur = static_cast<int>(std::lround(getParam(s, pid).value_or(0.0)));
  const int n = static_cast<int>(desc->choices.size());
  bool changed = false;
  ImGui::PushID(param);
  // K-544 (batch 3 review): one of N is one control: a vertical track over the rows' whole height (the same height
  // as n rows `gap` apart), the cells joined inside it, the chosen one tinted
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + (h + gap) * static_cast<float>(n) - gap);
  dusk::segTrack(cv, ta, tb);
  const float ch = (tb.y - ta.y) / static_cast<float>(std::max(1, n));
  for (int i = 0; i < n; ++i) {
    const ImVec2 p0(ta.x, ta.y + ch * static_cast<float>(i)), p1(tb.x, ta.y + ch * static_cast<float>(i + 1));
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool clHit = ImGui::InvisibleButton("##cl", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))); pui::nameParamItem(pid, i); if (clHit && cur != i) a.doc.setParam(pid, i, false), changed = true;
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    const char* lbl = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    const ImVec2 f0(p0.x + cv.d(2.0f), p0.y + (i == 0 ? cv.d(2.0f) : cv.d(1.0f))), f1(p1.x - cv.d(2.0f), p1.y - (i == n - 1 ? cv.d(2.0f) : cv.d(1.0f)));
    const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), cur == i, hov, held, false, 0, "k401fx::choiceList");
    ImGui::PushFont(cur == i ? app().fontBold : nullptr, cv.font(11.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(11.0f), f0, f1, l.text, i18n::tr(lbl));
    ImGui::PopFont();
    if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (right-click: parameter menu)"), {i18n::trParam(desc->name), i18n::tr(lbl)}));
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// A small round lamp bound to a toggle parameter (click flips it, right-click opens the parameter menu).
inline bool lamp(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float cy, ImU32 col, const char* hint) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  ImGui::SetCursorScreenPos(cv.p(cx - 9.0f, cy - 7.0f));
  const bool clicked = ImGui::InvisibleButton("##lamp", cv.sz(18.0f, 14.0f));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const ImVec2 c = cv.p(cx, cy);
  if (on) {
    if (cv.c.dark) cv.dl->AddCircleFilled(c, cv.d(6.0f), theme::withAlpha(col, 0.25f), 16);
    cv.dl->AddCircleFilled(c, cv.d(3.6f), col, 16);
  } else {
    cv.dl->AddCircleFilled(c, cv.d(3.6f), cv.c.fieldBg, 16);
    cv.dl->AddCircle(c, cv.d(3.6f), hov ? cv.c.text : cv.c.textDim, 16, 1.0f);
  }
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {std::string(hint)}));
  ImGui::PopID();
  return clicked;
}

// A choice field (dusk::comboField look) that offers only the first `count` choices of the parameter (an engine
// that reads fewer of them); 0 = all. Wheel steps, right-click opens the parameter menu.
inline bool combo(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, int count = 0,
                  const char* label = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  // K-545l: the values in the interface language ("Invert" is a sound turned over here, not a selection)
  const auto shown = [&desc](int i) {
    const std::string& c = desc->choices[static_cast<size_t>(i)];
    return c == "Invert" ? i18n::tr(C_("flip", "Invert")) : i18n::tr(c.c_str());
  };
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  if (ImGui::InvisibleButton("##k4c", cv.sz(w, h))) ImGui::OpenPopup("##k4c_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? -1 : 1), 0, n - 1);
    if (next != cur) a.doc.setParam(pid, static_cast<double>(next), false), changed = true;
  }
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll to change)"), {i18n::trParam(desc->name), shown(cur)}));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(10.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(chevX - cv.d(5.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y);
  const char* curStr = shown(cur);
  if (label && *label) {
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), cv.c.textDim, label);
    const ImVec2 vsz = ui::TextSizeExact(curStr);
    cv.dl->AddText(ImVec2(chevX - cv.d(10.0f) - vsz.x, ty), cv.c.text, curStr);
  } else {
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), cv.c.text, curStr);
  }
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (ImGui::BeginPopup("##k4c_pop")) {
    for (int i = 0; i < n; ++i)
      if (ImGui::Selectable(shown(i), i == cur) && i != cur)
        a.doc.setParam(pid, static_cast<double>(i), false), changed = true;
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

inline bool comboCell(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float w, const char* label, int count) {
  const bool r = combo(a, t, cv, param, cx - w * 0.5f, y + kKnob * 0.5f - kRowH * 0.5f, w, kRowH, count);
  ImGui::PushFont(nullptr, cv.font(9.8f));
  const char* lbl = i18n::tr(label);
  const ImVec2 sz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(cv.p(cx, 0).x - sz.x * 0.5f, cv.p(0, y + kKnob + 3.0f).y), cv.c.textDim, lbl);
  ImGui::PopFont();
  return r;
}

// Segmented switch over the whole numbers lo..hi of a continuous parameter (a stage count, a voice count).
inline bool intSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, int lo, int hi,
                   const char* prefix = "") {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const int cur = static_cast<int>(std::lround(getParam(s, pid).value_or(lo)));
  const int n = hi - lo + 1;
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));  // K-544 batch 4: one joined control
  for (int i = 0; i < n; ++i) {
    const ImVec2 p0 = cv.p(x + cw * static_cast<float>(i), y), p1 = cv.p(x + cw * static_cast<float>(i + 1) - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool isegHit = ImGui::InvisibleButton("##iseg", ImVec2(cv.p(x + cw * static_cast<float>(i + 1), 0).x - p0.x, p1.y - p0.y)); pui::nameParamItem(pid, lo + i); if (isegHit && lo + i != cur) {
      a.doc.setParam(pid, static_cast<double>(lo + i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    char b[16];
    std::snprintf(b, sizeof b, "%s%d", prefix, lo + i);
    {
      const bool on = lo + i == cur;
      const theme::FaceLook l = dusk::segCell(cv, p0, p1, on, hov, 0, "spacefx.intSeg");
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(10.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), p0, p1, l.text, b);
      ImGui::PopFont();
    }
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + std::to_string(lo + i));
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// Log frequency axis 20 Hz .. 20 kHz across [x0, x1].
inline float hzX(double hz, float x0, float x1) {
  const double u = std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0);
  return x0 + (x1 - x0) * static_cast<float>(u);
}
inline double xHz(float x, float x0, float x1) { return 20.0 * std::pow(1000.0, std::clamp((x - x0) / std::max(1.0f, x1 - x0), 0.0f, 1.0f)); }

// Frequency grid in a well's plot area: decade lines (bright) with 100 / 1k / 10k labels under the plot,
// and dB lines at `dbStep` from dbTop to dbBot with labels at the left edge.
inline void freqGrid(const Canvas& cv, ImVec2 p0, ImVec2 p1, double dbTop, double dbBot, double dbStep, bool dbLabels = true) {
  const ImU32 line = cv.c.gridLine, sub = cv.c.gridSub;
  for (int dec = 1; dec <= 3; ++dec)
    for (int m = 1; m <= 9; ++m) {
      const double hz = 2.0 * std::pow(10.0, dec) * m / 2.0;
      if (hz < 20.0 || hz > 20000.0) continue;
      const float x = hzX(hz, p0.x, p1.x);
      cv.dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), m == 1 ? line : sub, 1.0f);
    }
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double hz : {100.0, 1000.0, 10000.0}) {
    const char* s = hz < 1000 ? "100" : hz < 10000 ? "1k" : "10k";
    const float tw = ui::TextSizeExact(s).x;
    cv.dl->AddText(ImVec2(hzX(hz, p0.x, p1.x) - tw * 0.5f, p1.y + cv.d(2.0f)), cv.c.textDim, s);
  }
  if (dbStep > 0)
    for (double db = dbTop; db >= dbBot - 1e-9; db -= dbStep) {
      const float y = p0.y + (p1.y - p0.y) * static_cast<float>((dbTop - db) / (dbTop - dbBot));
      cv.dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), std::fabs(db) < 1e-9 ? line : sub, 1.0f);
      if (dbLabels) {
        char b[12];
        std::snprintf(b, sizeof b, "%+.0f", db);
        if (std::fabs(db) < 1e-9) std::snprintf(b, sizeof b, "0");
        const float tw = ui::TextSizeExact(b).x;
        cv.dl->AddText(ImVec2(p0.x - cv.d(4.0f) - tw, y - cv.d(5.5f)), cv.c.textDim, b);
      }
    }
  ImGui::PopFont();
}

// A curve with a soft fill under it down to baseY.
inline void curve(const Canvas& cv, const std::vector<ImVec2>& pts, float baseY, ImU32 col, float thick = 1.8f, bool fill = true) {
  if (pts.size() < 2) return;
  if (fill) dusk::fillUnder(cv.dl, pts.data(), static_cast<int>(pts.size()), baseY, col, cv.c.dark ? 0.24f : 0.18f, 0.02f);
  dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), col, cv.d(thick), cv.c.dark);
}

// Percent, dB and time formats used by several editors.
inline std::string pct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}
inline std::string hz(double v) {
  char b[16];
  if (v >= 1000.0) std::snprintf(b, sizeof b, v >= 10000.0 ? "%.0f kHz" : "%.1f kHz", v / 1000.0);
  else if (v >= 100.0) std::snprintf(b, sizeof b, "%.0f Hz", v);
  else if (v >= 10.0) std::snprintf(b, sizeof b, "%.1f Hz", v);
  else std::snprintf(b, sizeof b, "%.2f Hz", v);
  return b;
}
inline std::string ms(double v) {
  char b[16];
  if (v >= 1000.0) std::snprintf(b, sizeof b, "%.2f s", v / 1000.0);
  else if (v >= 10.0) std::snprintf(b, sizeof b, "%.0f ms", v);
  else std::snprintf(b, sizeof b, "%.1f ms", v);
  return b;
}

// Parameter value (raw, as stored) of a state, 0 when missing.
inline float pv(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
inline int iv(const PluginState& st, int k, int def = 0) { return static_cast<int>(std::lround(pv(st, k, static_cast<float>(def)))); }
inline bool bv(const PluginState& st, int k, bool def = false) { return pv(st, k, def ? 1.0f : 0.0f) >= 0.5f; }

}  // namespace gl::k401fx
