// Gridline — "dynamics" pack: Dusk Grid helpers of the redrawn editors (Crest, Loudness, Pedal Rack, Multi FX).
// Built on app/DuskGridUi.h; every colour from theme::pal() and theme roles. Kept in the pack (not in the shared
// kit) so parallel editor tracks do not collide; the title band follows the plugin header standard.
#pragma once
#include "../hdr_band_check.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include "../../app/DuskGridUi.h"
#include "../../core/PluginBrand.h"
#include "dyn_widgets.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::dynamics::dk {

using dusk::Canvas;

// Title band, 40 design px tall at (x, y), w wide: the plugin's wordmark 24 px tall at 8, 8, its tagline (12 px,
// dim) when there is room for it next to a right slot of `rightSlotW`. No fill, no rule. Returns y + 40.
inline float titleBand(App& a, const Canvas& cv, const char* type, float x, float y, float w, float rightSlotW = 0) {
  pui::noteBand(type, rightSlotW);
  // K-543 gate (tests, GL_HEADER_CHECK): a band that keeps the editor's own controls under the plugin header is a
  // second top row (k543_header_one_row_app counts these lines; shrink-only)
  if (static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr; chk && rightSlotW > 0 && pui::hostShowsName())
    packs::hdrband::report(type, rightSlotW);
  if (pui::hostShowsName()) return y + 40.0f;  // B2: the plugin header names it (the band is cropped, or is the strip)
  const ImVec2 at = cv.p(x + 8.0f, y + 8.0f);
  float nameW = pui::wordmarkAt(cv.dl, type, ImVec2(std::round(at.x), std::round(at.y)), std::round(cv.d(24.0f)));
  const std::string name = pluginDisplayName(type), tagline = pluginTagline(type);
  if (nameW <= 0) {
    ImGui::PushFont(app().fontBold, cv.font(15.0f));
    const float th = theme::textTop(ImGui::GetFont(), cv.font(15.0f), at.y, cv.d(24.0f));
    cv.dl->AddText(ImVec2(at.x, th), cv.c.text, name.c_str());
    nameW = ::gl::ui::TextSizeExact(name.c_str()).x;
    ImGui::PopFont();
  }
  const ImVec2 n1(at.x + nameW, at.y + cv.d(24.0f));
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(at, n1)) a.setHint(tagline.empty() ? name : name + "  \xC2\xB7  " + tagline);
  if (!tagline.empty()) {
    ImGui::PushFont(nullptr, cv.font(12.0f));
    const float tw = ::gl::ui::TextSizeExact(tagline.c_str()).x;
    if (nameW / cv.s + 12.0f + tw / cv.s + rightSlotW + 24.0f <= w) {
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(12.0f), at.y, cv.d(24.0f));
      cv.dl->AddText(ImVec2(n1.x + cv.d(12.0f), ty + cv.d(1.0f)), cv.c.textDim, tagline.c_str());
    }
    ImGui::PopFont();
  }
  return y + 40.0f;
}

// Small mono caption (9 pt) at a design position; `right` puts its right edge at x.
inline void tag(const Canvas& cv, float x, float y, const char* text, ImU32 col, bool right = false, bool bold = false) {
  ImGui::PushFont(bold ? app().fontMonoBold : app().fontMono, cv.font(9.0f));
  ImVec2 p = cv.p(x, y);
  if (right) p.x -= ::gl::ui::TextSizeExact(text).x;
  cv.dl->AddText(p, col, text);
  ImGui::PopFont();
}

// Text width in design px of `text` in a mono 9 pt caption.
inline float tagWidth(const Canvas& cv, const char* text) {
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const float w = ::gl::ui::TextSizeExact(text).x / cv.s;
  ImGui::PopFont();
  return w;
}

// Read-only word (a stage, a state) on the shared flat plate: lit in its colour, else quiet; no rim (K-536).
inline void badge(const Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col, bool lit = true) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  gl::ui::face::plate(cv.dl, p0, p1, r);
  const float fsz = cv.font(9.4f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, gl::dusk::plateInk(cv, lit ? col : cv.c.textDim), text);
  ImGui::PopFont();
}

// A thin horizontal rule inside a card.
inline void rule(const Canvas& cv, float x, float y, float w) {
  cv.dl->AddLine(cv.p(x, y), cv.p(x + w, y), theme::withAlpha(cv.c.text, cv.c.dark ? 0.10f : 0.14f), 1.0f);
}

// A card with its role stripe and title, and an optional right caption.
inline void cardHead(const Canvas& cv, float x, float y, float w, float h, const char* title, ImU32 tone, const char* right = nullptr,
                     ImU32 rightCol = 0) {
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, tone);
  dusk::cardTitle(cv, x + 10, y + 9, title, true, false);
  if (right && *right) tag(cv, x + w - 10, y + 12, right, rightCol ? rightCol : tone, true);
}

// Faces of a lit control in a role colour, and of an unlit one. K-542 (batch 4): the shared toggle face, the soft tint
// of the tone when on, no lit border, no underline; the look's `text` is the label's ink.
inline theme::FaceLook litFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 tone, bool hov = false, bool held = false) {
  return gl::ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), true, hov, held, false, tone, "dk::litFace");
}
inline theme::FaceLook plainFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool hov, bool held = false) {
  return gl::ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), false, hov, held, false, 0, "dk::plainFace");
}
inline void faceText(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, ImU32 ink, const char* text, float pt) {
  const float fsz = cv.font(std::max(9.0f, pt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, ink, text);
  ImGui::PopFont();
}

// Settings the engine prepares buffers for go through a whole-state edit (a program build), as one undo step.
inline void setBuilt(App& a, const PluginTarget& t, int param, double v, const char* label = "plugin option") {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  PluginState ns = *sp;
  normalizePluginState(ns);
  if (param < 0 || static_cast<size_t>(param) >= ns.params.size()) return;
  ns.params[static_cast<size_t>(param)] = static_cast<float>(v);
  setPluginState(a, t, ns, label);
}
inline void setValue(App& a, const PluginTarget& t, int param, double v, bool built) {
  if (built) setBuilt(a, t, param, v);
  else a.doc.setParam(t.pid(param), v, false);
}

// Segmented buttons over n cells (in `rows` rows) for any parameter: cell i shows labels[i], is lit when `cur` == i
// and sets valueOf(i). Every cell has the parameter menu; scroll steps. `dim` greys the switch (not used now).
inline bool segCells(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int n,
                     int cur, const std::function<double(int)>& valueOf, ImU32 tone, float pt = 9.6f, int rows = 1, bool built = false,
                     const char* const* hints = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || n <= 0) return false;
  const ImU32 tc = tone ? tone : cv.c.hot;
  rows = std::max(1, rows);
  const int cols = (n + rows - 1) / rows;
  // K-544 (batch 4): one of n is one control: one track over the block, the cells whole and touching inside it, each
  // face inset 2 px from the track's edge and 1 px from a joint (the cells were separate boxes 3 px apart)
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  const float cw = w / static_cast<float>(cols), ch = h / static_cast<float>(rows);
  bool changed = false, anyHov = false;
  ImGui::PushID(param);
  for (int i = 0; i < n; ++i) {
    const int col = i % cols, row = i / cols;
    const float sx = x + cw * static_cast<float>(col), sy = y + ch * static_cast<float>(row);
    const ImVec2 p0 = cv.p(sx, sy), p1 = cv.p(sx + cw, sy + ch);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##dkseg", ImVec2(p1.x - p0.x, p1.y - p0.y));
    pui::nameParamItem(t.pid(param), i);  // K-482 H1
    if (segHit && i != cur) setValue(a, t, param, valueOf(i), built), changed = true;
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), on = i == cur;
    anyHov = anyHov || hov;
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    const ImVec2 f0(p0.x + (col == 0 ? cv.d(2.0f) : cv.d(1.0f)), p0.y + (row == 0 ? cv.d(2.0f) : cv.d(1.0f)));
    const ImVec2 f1(p1.x - (col == cols - 1 ? cv.d(2.0f) : cv.d(1.0f)), p1.y - (row == rows - 1 ? cv.d(2.0f) : cv.d(1.0f)));
    const theme::FaceLook l = gl::ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, held, false, tc, "dk::segCells");
    faceText(cv, f0, f1, on, l.text, labels[i], pt);
    if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll)"), {i18n::trParam(desc->name), hints ? std::string(hints[i]) : std::string(labels[i])}));
    ImGui::PopID();
  }
  if (anyHov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) setValue(a, t, param, valueOf(next), built), changed = true;
  }
  ImGui::PopID();
  return changed;
}

// K-544 (batch 4): one of n on editor state (no parameter), or a read-only display of one (`id` null): one track, the
// chosen cell the soft tint. Returns the clicked cell, or -1.
inline int segUi(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int cur, ImU32 tone,
                 const char* who, float pt = 9.6f) {
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  int hit = -1;
  for (int i = 0; i < n; ++i) {
    bool hov = false, held = false;
    if (id) {
      const float cw = (tb.x - ta.x) / static_cast<float>(n);
      ImGui::PushID(id);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(ImVec2(ta.x + cw * static_cast<float>(i), ta.y));
      if (ImGui::InvisibleButton("##dkui", ImVec2(cw, tb.y - ta.y))) hit = i;
      a11ytree::node(a11y::Role::Radio, i18n::tr(labels[i]));  // K-475
      a11ytree::states(i == cur ? a11y::state::Selected : 0);
      hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
      ImGui::PopID();
      ImGui::PopID();
    }
    dusk::segInTrack(cv, ta, tb, n, i, i == cur, hov, held, false, tone ? tone : cv.c.hot, labels[i], pt, who);
  }
  return hit;
}

// The same for a choice parameter (value = index).
inline bool segTone(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int n,
                    ImU32 tone, float pt = 9.6f, int rows = 1, bool built = false) {
  const PluginState* sp = t.state(a.doc.song());
  const int cur = sp ? gl::clampSafe(ui::ival(*sp, param), 0, std::max(0, n - 1)) : 0;
  return segCells(a, t, cv, param, x, y, w, h, labels, n, cur, [](int i) { return static_cast<double>(i); }, tone, pt, rows, built);
}

// A parameter's switch in a role colour: a worded face, or with `withLed` its name beside an [Off | On] pair;
// `invert` lights it while the parameter is 0.
inline bool toggleTone(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, bool withLed,
                       ImU32 tone, bool built = false, bool invert = false, float pt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool raw = getParam(s, pid).value_or(0.0) >= 0.5;
  const bool on = raw != invert;
  if (withLed) {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name, in the section's colour
    dusk::OnOffOpts o;
    o.accent = tone, o.fontPt = std::max(9.0f, pt);
    bool first = true;
    const int pick = dusk::onOffDraw(cv, ("##dkonoff" + std::to_string(param)).c_str(), x, y, w, h, label ? label : desc->name.c_str(), on, o,
                                     [&](int side) {
                                       if (side < 0) pui::nameParamItem(pid);
                                       else pui::nameParamItem(pid, side);
                                       if (first && (side < 0 || side == (on ? 0 : 1))) {  // aim: the name, else the side that switches it
                                         audit::bindControl(pid), pui::devItemHere(pid);
                                         first = false;
                                       }
                                       pui::paramMenuItem(a, pid, *desc);
                                       if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click Off or On)") : i18n::N_("%s: off   (click Off or On)"), {i18n::trParam(desc->name)}));
                                     });
    if (pick >= 0) setValue(a, t, param, (pick == 1) != invert ? 1.0 : 0.0, built);
    return pick >= 0;
  }
  const ImU32 tc = tone ? tone : cv.c.hot;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dktog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (clicked) setValue(a, t, param, raw ? 0.0 : 1.0, built);
  pui::paramMenuItem(a, pid, *desc);
  const theme::FaceLook look = on ? litFace(cv, p0, p1, tc, hov) : plainFace(cv, p0, p1, hov);
  const float fsz = cv.font(std::max(9.0f, pt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, label);
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(raw ? i18n::N_("%s: on   (click to switch, right-click for the parameter menu)")
                               : i18n::N_("%s: off   (click to switch, right-click for the parameter menu)"),
                           {desc->name}));
  ImGui::PopID();
  return clicked;
}

// A list choice for a parameter holding a whole number (value = index into names, offset `first`): a field with
// the name, a popup list on click, scroll steps, the parameter menu on right-click.
inline bool listField(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* names, int n,
                      ImU32 valCol = 0, const char* label = nullptr, int first = 0, bool built = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || n <= 0) return false;
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))) - first, 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##dklist", cv.sz(w, h))) ImGui::OpenPopup("##dklist_pop");
  const bool hov = ImGui::IsItemHovered();
  audit::bindControl(pid);
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? -1 : 1), 0, n - 1);
    if (next != cur) setValue(a, t, param, next + first, built), changed = true;
  }
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll to change)"), {i18n::trParam(desc->name), names[cur]}));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(10.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  const float fsz = cv.font(10.0f);
  ImGui::PushFont(nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
  float vx0 = p0.x + cv.d(7.0f);
  if (label && *label) {
    const ImVec2 ls = ::gl::ui::TextSizeExact(label);
    cv.dl->AddText(ImVec2(vx0, ty), cv.c.textDim, label);
    vx0 += ls.x + cv.d(8.0f);
  }
  theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(vx0, ty), std::max(4.0f, chevX - cv.d(7.0f) - vx0), valCol ? valCol : cv.c.text, names[cur]);
  ImGui::PopFont();
  if (ImGui::BeginPopup("##dklist_pop")) {
    for (int i = 0; i < n; ++i)
      if (ImGui::Selectable(names[i], i == cur) && i != cur) setValue(a, t, param, i + first, built), changed = true;
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

// A push button for an action (no parameter): raised face, label, disabled look when `enabled` is false.
inline bool button(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool enabled = true, bool on = false,
                   ImU32 tone = 0, const char* hint = nullptr) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y)) && enabled;
  if (a11ytree::collecting()) {  // K-475 A8g
    a11ytree::node(a11y::Role::Button, a11y::buttonName(label, hint ? i18n::tr(hint) : nullptr));
    a11ytree::states(static_cast<uint16_t>((on ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
    a11ytree::hint(hint);
  }
  const bool hov = ImGui::IsItemHovered() && enabled;
  ImU32 ink = cv.c.textDim;
  if (on) ink = litFace(cv, p0, p1, tone ? tone : cv.c.hot, hov).text;
  else if (enabled) ink = plainFace(cv, p0, p1, hov).text;
  else cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);  // not available now: an outline only, the label still readable
  const float fsz = cv.font(9.6f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, ink, label);
  ImGui::PopFont();
  if (hint && ImGui::IsItemHovered()) a.setHint(hint);
  return clicked;
}

// Vertical fader (label and value under the track), the parameter's drag, reset, menu and undo.
inline bool vFader(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float trackH, const char* label, float cellW, ImU32 tone,
                   const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const float hitW = std::min(cellW, 22.0f), thumbH = 8.0f, thumbW = 16.0f;
  const ImVec2 hp0 = cv.p(cx - hitW * 0.5f, y), hp1 = cv.p(cx + hitW * 0.5f, y + trackH);
  ImGui::SetCursorScreenPos(hp0);
  ImGui::InvisibleButton("##dkvf", ImVec2(hp1.x - hp0.x, hp1.y - hp0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const float trTop = hp0.y + cv.d(thumbH * 0.5f), trLen = std::max(4.0f, (hp1.y - hp0.y) - cv.d(thumbH));
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, trTop, trLen, false);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const ImU32 fc = tone ? tone : cv.c.hot;
  const float scx = cv.p(cx, 0).x, railHalf = cv.d(2.0f);
  const ImVec2 rp0(scx - railHalf, hp0.y + cv.d(1.5f)), rp1(scx + railHalf, hp1.y - cv.d(1.5f));
  cv.dl->AddRectFilled(rp0, rp1, cv.c.wellBg, cv.d(2.0f));
  cv.dl->AddRect(rp0, rp1, cv.c.wellBorder, cv.d(2.0f), 0, 1.0f);
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float ty = trTop + (1.0f - norm) * trLen;
  const float zy = bip ? trTop + (1.0f - static_cast<float>(desc->toNormalized(0.0))) * trLen : rp1.y - cv.d(0.6f);
  if (std::fabs(zy - ty) > 0.5f)
    cv.dl->AddRectFilled(ImVec2(scx - railHalf + cv.d(0.4f), std::min(ty, zy)), ImVec2(scx + railHalf - cv.d(0.4f), std::max(ty, zy)),
                         theme::withAlpha(fc, 0.85f), cv.d(1.5f));
  const float thw = cv.d(thumbW * 0.5f), thh = cv.d(thumbH * 0.5f);
  const ImVec2 tp0(scx - thw, ty - thh), tp1(scx + thw, ty + thh);
  cv.dl->AddRectFilled(ImVec2(tp0.x, tp0.y + cv.d(1.0f)), ImVec2(tp1.x, tp1.y + cv.d(1.0f)), cv.c.knobShadow, cv.d(2.0f));
  dusk::vgradRect(cv.dl, tp0, tp1, hov || act ? cv.c.knobCapTop : theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.72f), cv.c.knobCapBot, cv.d(2.0f));
  cv.dl->AddRect(tp0, tp1, act || hov ? fc : cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  cv.dl->AddLine(ImVec2(tp0.x + cv.d(2.0f), ty), ImVec2(tp1.x - cv.d(2.0f), ty), fc, cv.d(1.5f));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(ImVec2(scx + thw + cv.d(1.5f), hp0.y + cv.d(2.0f)), cv.d(2.0f), cv.c.hot, 10);
  const float cw = cv.d(cellW), lx0 = scx - cw * 0.5f, ly0 = hp1.y + cv.d(4.0f);
  const char* lbl = label ? label : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, ly0 - 1.0f), ImVec2(lx0 + cw + 1.0f, ly0 + cv.d(26.0f)), true);
  ImGui::PushFont(nullptr, cv.font(9.6f));
  const ImVec2 lsz = ::gl::ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), ly0), act || hov ? fc : cv.c.textDim, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.2f));
  const ImVec2 vsz = ::gl::ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), ly0 + cv.d(12.0f)), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// A display-only note in a card where controls would be (a section the current engine or mode does not use).
inline void note(const Canvas& cv, float x, float y, float w, float h, const char* line1, const char* line2 = nullptr) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRect(p0, p1, theme::withAlpha(cv.c.text, cv.c.dark ? 0.14f : 0.18f), cv.d(4.0f), 0, 1.0f);
  const float fsz = cv.font(9.6f);
  ImGui::PushFont(nullptr, fsz);
  const float lh = ImGui::GetFontSize() + cv.d(3.0f);
  const float cy = (p0.y + p1.y) * 0.5f - (line2 ? lh : lh * 0.5f);
  theme::centreText(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x, cy), ImVec2(p1.x, cy + lh), cv.c.textDim, line1);
  if (line2) theme::centreText(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x, cy + lh), ImVec2(p1.x, cy + 2 * lh), cv.c.textDim, line2);
  ImGui::PopFont();
}

// Horizontal level bar (dBFS) in a field: label left, value right, fill from the left over `floorDb`..0.
inline void levelField(const Canvas& cv, float x, float y, float w, float h, const char* label, float db, ImU32 tone, float floorDb = -60.0f) {
  char v[24];
  if (db <= -119.0f) std::snprintf(v, sizeof v, "-inf dBFS");
  else std::snprintf(v, sizeof v, "%.1f dBFS", static_cast<double>(db));
  dusk::readout(cv, x, y, w, h, label, v, std::clamp((db - floorDb) / -floorDb, 0.0f, 1.0f), db > -0.5f ? cv.c.danger : tone);
}

}  // namespace gl::packs::dynamics::dk
