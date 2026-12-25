// Gridline — "modulation" pack: shared parts of the note processors' editors (round 22, option B).
// The editors draw inline on a channel's Misc page under the Note FX list, on one 600 px design canvas
// (scaled to the width they get): 14 px margin, 10 px between cards, 26 px control rows, the title band
// 40 px tall with the plugin's wordmark, its short description and (where it has one) a live read-out.
// They sit on the Dusk Grid kit (app/DuskGridUi.h, dusk::lg); every colour comes from the theme.
// Every parameter edit goes through Document::setParam (one undo step per gesture, shared with
// collaborators); the right-click menu of each control is the standard parameter menu.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
#include "../../app/A11yTree.h"
#include "../../app/DuskGridUi.h"
#include "../../core/I18n.h"
#include "../../core/PluginBrand.h"
#include "../../engine/NoteFx.h"
#include "../spacefx/k401fx_ui.h"
#include "modulation.h"
#include "modulation_widgets.h"

namespace gl::packs::modulation::nfx {

using dusk::Canvas;
namespace lg = dusk::lg;

// K-475 A8c: describes the item just drawn for screen readers (a shown name, already translated), with state bits.
inline void a11yName(a11y::Role role, const std::string& name, uint16_t states = 0, const std::string& value = {}) {
  if (!a11ytree::collecting()) return;
  a11ytree::node(role, name, value);
  if (states) a11ytree::states(states);
}

inline constexpr float kW = 600.0f;   // design width (the Note FX panel's width)
inline constexpr float kM = 14.0f;    // margin
inline constexpr float kG = 10.0f;    // between cards
inline constexpr float kIW = kW - 2 * kM;  // 572
inline constexpr float kCtl = 26.0f;  // control rows
inline constexpr float kTop = 54.0f;  // first card under the title band
inline constexpr float kPadIn = 12.0f;  // inside a card

// The plugin target of a note processor (dusk::lg helpers address its parameters through it).
inline PluginTarget target(const EditTarget& e) {
  PluginTarget t{e.owner, -1};
  t.noteFx = e.noteFx;
  return t;
}

inline constexpr float kBandCrop = 8.0f;  // B2: the 40 px title band shows as a 32 px strip (its top 8 px left out)
inline Canvas begin(const EditTarget& e, float designH, float designW = kW) {
  Canvas cv = dusk::begin(e.width, designW, designH, kBandCrop);
  lg::traceCanvas(cv);
  return cv;
}

// The processor's live step (or -1 while idle).
inline int position(const EditTarget& e) {
  auto rt = e.a->builder.noteFxRuntime(e.owner, e.noteFx);
  return rt ? rt->position.load() : -1;
}

// Title band (40 px): the wordmark 24 px tall at (14, 8), the short description (12 px, dim) when it fits,
// a live read-out at the right (an LED, lit while `lit`, and mono text), a hairline under the band.
// `rightReserve` keeps room at the right end for the editor's own controls.
inline void titleBand(App& a, const Canvas& cv, const char* type, const char* tagline, const char* live = nullptr, bool lit = false,
                      float rightReserve = 0.0f) {
  // B2: a 32 px strip (canvas 8..40, its top 8 px cropped): the wordmark 20 px tall on its middle (canvas y 24),
  // the live status at the right on the same line
  const ImVec2 at = cv.p(kM, 14.0f);
  if (static const bool chk = std::getenv("GL_HEADER_CHECK") != nullptr; chk) {  // tests: the note processor's strip was drawn
    static std::string last;
    if (last != type) last = type, std::fprintf(stderr, "B2NOTESTRIP %s\n", type);
  }
  float nameW = pui::wordmarkAt(cv.dl, type, ImVec2(std::round(at.x), std::round(at.y)), std::round(cv.d(20.0f)));
  const std::string name = pluginDisplayName(type);
  if (nameW <= 0) {
    ImGui::PushFont(app().fontBold, cv.font(14.0f));
    cv.dl->AddText(ImVec2(at.x, theme::textTop(ImGui::GetFont(), cv.font(14.0f), at.y, cv.d(20.0f))), cv.c.textHi, name.c_str());
    nameW = ui::TextSizeExact(name.c_str()).x;
    ImGui::PopFont();
  }
  float liveW = 0.0f;
  if (live && *live) {
    liveW = lg::textW(cv, app().fontMono, 10.5f, live);
    const float xr = cv.w - kM - rightReserve;  // K-488: the canvas's own right edge (the 900 px Note Script window too)
    const ImVec2 led = cv.p(xr - liveW - 10.0f, 24.0f);
    if (lit) {
      if (cv.c.dark) cv.dl->AddCircleFilled(led, cv.d(5.5f), theme::withAlpha(cv.c.led, 0.25f), 14);
      cv.dl->AddCircleFilled(led, cv.d(3.2f), cv.c.led, 14);
    } else {
      cv.dl->AddCircle(led, cv.d(3.2f), cv.c.textFaint, 14, 1.0f);
    }
    ImGui::PushFont(app().fontMono, cv.font(10.5f));
    cv.dl->AddText(ImVec2(cv.p(xr - liveW, 0).x, theme::textTop(ImGui::GetFont(), cv.font(10.5f), cv.p(0, 12).y, cv.d(24.0f))),
                   lit ? cv.c.text : cv.c.textDim, live);
    ImGui::PopFont();
    lg::geo("text", "band.live", xr - liveW - 13.2f, 18.0f, liveW + 13.2f, 12.0f);  // LED .. text end, on the band's centre line (y 24)
    liveW += 22.0f;
  }
  // B2: no description line in the strip (the description is the wordmark's hover hint)
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(at, ImVec2(at.x + nameW, at.y + cv.d(20.0f))))
    a.setHint(name + "  \xC2\xB7  " + i18n::tr(tagline ? tagline : ""));
  cv.dl->AddLine(cv.p(1.0f, 40.0f), cv.p(cv.w - 1.0f, 40.0f), cv.c.cardBorder, 1.0f);
  lg::geo("band", "title", 0, 0, cv.w, 40);
}

// A card in the mockups' style: title in capitals (13 px bold), optional note at the right.
inline void card(const Canvas& cv, const char* name, float x, float y, float w, float h, const char* title, const char* note = nullptr,
                 ImU32 tint = 0) {
  const std::string t = title ? lg::upper(i18n::tr(title)) : std::string();
  lg::card(cv, name, x, y, w, h, title ? t.c_str() : nullptr, tint, note);
}

// The width of a column of captions left of what they name: `least`, or the widest one with 8 px behind it (a translation
// ran under the keys, sweep 0.8.0).
inline float captionColumn(const Canvas& cv, std::initializer_list<const char*> captions, float least) {
  float w = least;
  for (const char* s : captions) w = std::max(w, std::ceil(lg::textW(cv, app().fontBold, lg::kFCap, lg::upper(i18n::tr(s)).c_str())) + 8.0f);
  return w;
}
// Small caption over a control (10 px, dim, capitals), as the mockups label fields.
inline void caption(const Canvas& cv, float x, float y, const char* s, ImU32 col = 0) {
  const std::string u = lg::upper(i18n::tr(s));
  lg::text(cv, app().fontBold, lg::kFCap, x, y, col ? col : cv.c.textDim, u.c_str());
}

inline std::string fmt(const char* f, double v) {
  char b[64];
  std::snprintf(b, sizeof b, f, v);
  return b;
}

inline const char* noteNameOf(int k) {
  static const char* n[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return n[((k % 12) + 12) % 12];
}
inline std::string noteName(int k) { return std::string(noteNameOf(k)) + std::to_string(k / 12 - 1); }
inline bool isBlack(int k) {
  const int p = ((k % 12) + 12) % 12;
  return p == 1 || p == 3 || p == 6 || p == 8 || p == 10;
}

// ---- keyboard ---------------------------------------------------------------------------------------
// A piano keyboard over keys lo..hi (lo and hi white keys) in the design rect. `fill(k)` gives a key's lit
// colour (0: none), drawn over its lower part. Returns the white-key width (design px).
struct KeyGeom {
  float x = 0, y = 0, w = 0, h = 0;
  int lo = 0, hi = 0;
  float ww = 1;  // white key width
  int whiteIndex(int k) const {
    int n = 0;
    for (int i = lo; i < k; ++i) n += !isBlack(i);
    return n;
  }
  // Centre x of a key (design px) and its rect.
  float cx(int k) const {
    if (!isBlack(k)) return x + (static_cast<float>(whiteIndex(k)) + 0.5f) * ww;
    return x + static_cast<float>(whiteIndex(k)) * ww;
  }
  void rect(int k, float& x0, float& y0, float& x1, float& y1) const {
    if (!isBlack(k)) {
      x0 = x + static_cast<float>(whiteIndex(k)) * ww, x1 = x0 + ww, y0 = y, y1 = y + h;
    } else {
      const float bw = ww * 0.58f;
      x0 = cx(k) - bw * 0.5f, x1 = x0 + bw, y0 = y, y1 = y + h * 0.60f;
    }
  }
  // The key under a design point (black keys first), or -1.
  int keyAt(float px, float py) const {
    if (px < x || px >= x + w || py < y || py >= y + h) return -1;
    for (int k = lo; k <= hi; ++k)
      if (isBlack(k)) {
        float x0, y0, x1, y1;
        rect(k, x0, y0, x1, y1);
        if (px >= x0 && px < x1 && py < y1) return k;
      }
    for (int k = lo; k <= hi; ++k)
      if (!isBlack(k)) {
        float x0, y0, x1, y1;
        rect(k, x0, y0, x1, y1);
        if (px >= x0 && px < x1) return k;
      }
    return -1;
  }
};
inline KeyGeom keyGeom(float x, float y, float w, float h, int lo, int hi) {
  KeyGeom g{x, y, w, h, lo, hi, 1};
  int whites = 0;
  for (int k = lo; k <= hi; ++k) whites += !isBlack(k);
  g.ww = w / static_cast<float>(std::max(1, whites));
  return g;
}
inline void drawKeys(const Canvas& cv, const KeyGeom& g, const std::function<ImU32(int)>& fill, float fillFrac = 0.45f, int hot = -1) {
  const auto& P = theme::pal();
  const float r = cv.d(2.0f);
  cv.dl->AddRectFilled(cv.p(g.x - 1, g.y - 1), cv.p(g.x + g.w + 1, g.y + g.h + 1), cv.c.wellBorder, cv.d(3.0f));
  for (int pass = 0; pass < 2; ++pass)
    for (int k = g.lo; k <= g.hi; ++k) {
      if (isBlack(k) != (pass == 1)) continue;
      float x0, y0, x1, y1;
      g.rect(k, x0, y0, x1, y1);
      const bool blk = pass == 1;
      const ImVec2 p0 = cv.p(x0 + (blk ? 0.0f : 0.5f), y0), p1 = cv.p(x1 - (blk ? 0.0f : 0.5f), y1);
      cv.dl->AddRectFilled(p0, p1, blk ? P.keyBlack : P.keyWhite, blk ? r : 0.0f, blk ? ImDrawFlags_RoundCornersBottom : 0);
      const ImU32 f = fill ? fill(k) : 0;
      if (f) {
        const float fy = blk ? y1 - (y1 - y0) * 0.42f : y1 - (y1 - y0) * fillFrac;
        cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(blk ? 1.5f : 1.0f), cv.p(0, fy).y), ImVec2(p1.x - cv.d(blk ? 1.5f : 1.0f), p1.y - cv.d(1.5f)), f,
                             cv.d(1.5f));
      }
      if (k == hot) cv.dl->AddRect(p0, p1, cv.c.onBorder, blk ? r : 0.0f, 0, 1.5f);
    }
}

// ---- controls ------------------------------------------------------------------------------------------
// The line top that puts text of any face and size on its row's baseline (the one switches, choice rows and buttons use): a value,
// a caption and a sentence in one row stand on one line (theme::centreText centres each face by itself, up to 2 px off).
// `rowPt`: the size of the words in that row.
inline float rowTop(ImFont* font, float px, float top, float h, const Canvas& cv, float rowPt = lg::kFBody) {
  const float body = cv.font(rowPt);
  ImFont* sans = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  return std::round(theme::baselineOf(sans, body, theme::textTop(sans, body, top, h)) - theme::baselineOf(font, px, 0.0f));
}
// Text in the row box [y, y + h] on that baseline: from x, or centred between x and x1.
inline void rowText(const Canvas& cv, ImFont* font, float pt, float x, float y, float h, ImU32 col, const char* s, float x1 = -1.0f,
                    float rowPt = lg::kFBody) {
  ImGui::PushFont(font, cv.font(pt));
  const float px = ImGui::GetFontSize();  // as lg::text draws it (a push rounds the size: 10.5 is drawn at 11)
  ImGui::PopFont();
  if (!font) font = ImGui::GetFont();
  const float top = rowTop(font, px, cv.p(0, y).y, cv.d(h), cv, rowPt);
  if (x1 < 0) {
    cv.dl->AddText(font, px, ImVec2(cv.p(x, 0).x, top), col, s);
    return;
  }
  const float a = cv.p(x, 0).x, b = cv.p(x1, 0).x;
  const std::string t = theme::fitTextAt(font, px, s, b - a - 2);
  float i0 = 0, i1 = 0;
  theme::inkX(font, px, t.c_str(), &i0, &i1);
  cv.dl->AddText(font, px, ImVec2(std::round((a + b) * 0.5f - (i0 + i1) * 0.5f), top), col, t.c_str());
}

// The same, ending at `xr`.
inline void rowTextRight(const Canvas& cv, ImFont* font, float pt, float xr, float y, float h, ImU32 col, const char* s, float rowPt = lg::kFBody) {
  rowText(cv, font, pt, xr - lg::textW(cv, font, pt, s), y, h, col, s, -1.0f, rowPt);
}

// A whole-number parameter as a stepper: a minus face, the value (drag sideways or the wheel to change it,
// right-click for the parameter menu), a plus face. One undo step per click or drag.
inline bool stepper(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                    const std::function<std::string(double)>& fmt, const char* gname = nullptr, bool dead = false,
                    float rowPt = lg::kFBody) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  bool changed = false;
  ImGui::PushID(param + 50331653);
  if (dead) ImGui::BeginDisabled();
  const float bw = 22.0f;  // the minus and plus zones at the ends of the field
  const ImVec2 f0 = cv.p(x, y), f1 = cv.p(x + w, y + h);
  bool anyHov = false, act = false;
  auto stepBtn = [&](const char* id, float bx, int dir) {
    const ImVec2 p0 = cv.p(bx, y), p1 = cv.p(bx + bw, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
    if (a11ytree::collecting())  // K-475 A8c: the minus / plus zones read as what they do
      a11ytree::node(a11y::Role::Button, desc->name + (dir > 0 ? i18n::tr(": one up") : i18n::tr(": one down")));
    const bool hov = ImGui::IsItemHovered();
    anyHov = anyHov || hov;
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {  // shown by dragParamItem below
      const pui::ParamIds ids(pid);
      ImGui::OpenPopup("##pmenu");
    }
    if (hov) cv.dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.45f), cv.d(3.0f));
    if (hov) a.setHint(desc->name + (dir > 0 ? i18n::tr(": one up") : i18n::tr(": one down")));
    if (clicked) {
      const double nv = desc->clamp(std::round(v) + dir);
      if (nv != v) a.doc.setParam(pid, nv, false), changed = true;
    }
  };
  audit::track(f0, f1);  // K-544: minus, value and plus are one box (crowd::joined)
  cv.dl->AddRectFilled(f0, f1, cv.c.fieldBg, cv.d(4.0f));
  stepBtn("##dn", x, -1);
  stepBtn("##up", x + w - bw, 1);
  ImGui::SetCursorScreenPos(cv.p(x + bw, y));
  ImGui::InvisibleButton("##val", ImVec2(std::max(1.0f, cv.d(w - 2 * bw)), f1.y - f0.y));
  anyHov = anyHov || ImGui::IsItemHovered();
  act = ImGui::IsItemActive();
  audit::nextKind(align::kField);  // a value in a box, not a dial
  if (!dead && pui::dragParamItem(a, pid, *desc, v, 120.0f, true)) changed = true;
  pui::devItemHere(pid, f0, f1);
  if (dead) ImGui::EndDisabled();
  cv.dl->AddRect(f0, f1, act || anyHov ? cv.c.onBorder : cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
  for (int dir : {-1, 1}) {
    const ImVec2 c(dir < 0 ? cv.p(x + 11.0f, 0).x : cv.p(x + w - 11.0f, 0).x, (f0.y + f1.y) * 0.5f);
    ui::drawIconBox(cv.dl, dir > 0 ? ui::Icon::Plus : ui::Icon::Minus, c, cv.d(12.0f), cv.c.textDim);  // K-600: one box, so both have one weight
  }
  const std::string vs = fmt ? fmt(changed ? v : *getParam(a.doc.song(), pid)) : desc->format(v);
  rowText(cv, app().fontMono, lg::kFValue, x + bw, y, h, act ? cv.c.textHi : cv.c.text, vs.c_str(), x + w - bw, rowPt);
  ImGui::PopID();
  if (dead) lg::dimCover(cv, x, y, w, h);
  lg::geo("btn", gname ? gname : "stepper", x, y, w, h);
  return changed;
}

// A parameter as a plain value field (mono text centred): drag sideways or the wheel to change it, Shift
// fine, right-click for the parameter menu, double-click to type. One undo step per drag.
inline bool valueField(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                       const std::function<std::string(double)>& fmt, ImU32 textCol = 0, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  ImGui::PushID(param + 61089409);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();  // K-544: a field, not a button
  ImGui::InvisibleButton("##vf", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kField);  // a value in a box, not a dial
  const bool changed = pui::dragParamItem(a, pid, *desc, v, 160.0f, true);
  pui::devItemHere(pid, p0, p1);
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, cv.d(4.0f));
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : hov ? theme::withAlpha(cv.c.onBorder, 0.6f) : cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
  const std::string vs = fmt ? fmt(changed ? v : *cur) : desc->format(v);
  rowText(cv, app().fontMono, lg::kFValue, x, y, h, textCol ? textCol : act ? cv.c.textHi : cv.c.text, vs.c_str(), x + w);
  ImGui::PopID();
  lg::geo("btn", gname ? gname : "field", x, y, w, h);
  return changed;
}

// Two parameters lo .. hi (one range) as one bar with two drag ends: a press picks the nearer end and drags
// it (Shift fine), the wheel moves the end nearer the pointer, a double-click resets both, right-click opens
// the nearer end's parameter menu. One undo step per drag.
inline bool rangeBar(App& a, const PluginTarget& t, const Canvas& cv, int pLo, int pHi, float x, float y, float w, float h, ImU32 tint,
                     const std::function<std::string(double, double)>& text, bool dim = false, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId idLo = t.pid(pLo), idHi = t.pid(pHi);
  const auto dLo = describeParam(s, idLo), dHi = describeParam(s, idHi);
  if (!dLo || !dHi) return false;
  const double lo = getParam(s, idLo).value_or(dLo->def), hi = getParam(s, idHi).value_or(dHi->def);
  ImGui::PushID(pLo * 131 + pHi + 0x52A0);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##rb", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, dLo->name + ", " + dHi->name, text(lo, hi));  // K-475 A8c: both ends, shown as text
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiIO& io = ImGui::GetIO();
  const float bx0 = p0.x + cv.d(2.0f), bw = std::max(1.0f, p1.x - p0.x - cv.d(4.0f));
  auto norm = [&](const ParamDesc& d, double v) { return static_cast<float>(std::clamp((v - d.min) / std::max(1e-9, d.max - d.min), 0.0, 1.0)); };
  const float xLo = bx0 + bw * norm(*dLo, lo), xHi = bx0 + bw * norm(*dHi, hi);
  static int grabbed = 0;  // 0 lo, 1 hi (of the bar being dragged)
  const int nearer = (std::fabs(io.MousePos.x - xLo) < std::fabs(io.MousePos.x - xHi) || (xLo == xHi && io.MousePos.x < xLo)) ? 0 : 1;
  bool changed = false;
  // K-538: the end follows the pointer: measured from the press (it added each frame's movement, so past either end
  // of the bar and back it no longer met the pointer); Shift: fine.
  static graphpt::DragAnchor endDrag;
  if (ImGui::IsItemActivated()) grabbed = nearer, endDrag.end();
  if (act) {
    const ParamId pid = grabbed ? idHi : idLo;
    const ParamDesc& d = grabbed ? *dHi : *dLo;
    const double cur = grabbed ? hi : lo;
    const double per = (io.KeyShift ? 0.15 : 1.0) / bw;
    if (!endDrag.on) endDrag.begin(norm(d, cur), io.MouseClickedPos[ImGuiMouseButton_Left].x, per);
    const double nv = d.clamp(d.min + endDrag.at(io.MousePos.x, per, 0.0, 1.0) * (d.max - d.min));
    if (nv != cur) a.doc.setParam(pid, nv, true), changed = true;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture(), endDrag.end();
  {  // K-538 (--dev-input "ptat nfx.range<pLo> <0 lo | 1 hi>"): the two ends where they are drawn
    const double nLo = norm(*dLo, getParam(s, idLo).value_or(lo)), nHi = norm(*dHi, getParam(s, idHi).value_or(hi));
    pui::DevPoints dp;
    dp.x0 = bx0, dp.x1 = bx0 + bw, dp.y0 = p0.y, dp.y1 = p1.y;
    dp.pts = {{nLo, 0.5, 0.0}, {nHi, 0.5, 1.0}};
    dp.drag = act ? grabbed : -1;
    pui::devPointsSet("nfx.range" + std::to_string(pLo), dp);
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    a.doc.endGesture();
    a.doc.beginGroup("reset range");  // both ends, one undo step
    a.doc.setParam(idLo, dLo->def, false);
    a.doc.setParam(idHi, dHi->def, false);
    a.doc.endGroup();
    changed = true;
  }
  if (hov && !act && io.MouseWheel != 0.0f) {
    const ParamId pid = nearer ? idHi : idLo;
    const ParamDesc& d = nearer ? *dHi : *dLo;
    const double cur = nearer ? hi : lo;
    a.doc.setParam(pid, d.clamp(cur + (d.max - d.min) * io.MouseWheel * (io.KeyShift ? 0.01 : 0.05)), false);
    changed = true;
  }
  static int menuEnd = 0;
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) menuEnd = nearer;
  pui::paramMenuItem(a, menuEnd ? idHi : idLo);
  pui::devItemHere(idLo, p0, ImVec2((p0.x + p1.x) * 0.5f, p1.y));
  pui::devItemHere(idHi, ImVec2((p0.x + p1.x) * 0.5f, p0.y), p1);
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  const float a0 = std::min(xLo, xHi), a1 = std::max(xLo, xHi);
  cv.dl->AddRectFilled(ImVec2(a0, p0.y + cv.d(2.0f)), ImVec2(std::max(a0 + 2.0f, a1), p1.y - cv.d(2.0f)),
                       theme::withAlpha(tint, dim ? 0.18f : cv.c.dark ? 0.45f : 0.38f), cv.d(2.5f));
  for (float ex : {xLo, xHi})
    cv.dl->AddRectFilled(ImVec2(ex - cv.d(1.5f), p0.y + cv.d(3.0f)), ImVec2(ex + cv.d(1.5f), p1.y - cv.d(3.0f)), tint, cv.d(1.0f));
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const std::string vs = text ? text(lo, hi) : dLo->format(lo) + "-" + dHi->format(hi);
  rowText(cv, app().fontMono, lg::kFValue, x, y, h, dim ? cv.c.textFaint : cv.c.textHi, vs.c_str(), x + w);
  if (hov || act) a.setHint(dLo->name + " / " + dHi->name + ": " + vs + "   (" + i18n::tr("drag an end, scroll, double-click: reset") + ")");
  ImGui::PopID();
  lg::geo("btn", gname ? gname : "range", x, y, w, h);
  return changed;
}

// The channel a routing slot plays on, as a field (the channel list in its menu). `none` names the
// processor's own channel. One undo step per pick (the processor's data).
inline void targetField(const EditTarget& e, const Canvas& cv, int slot, float x, float y, float w, float h, const char* none,
                        bool dim = false) {
  const Song& s = e.a->doc.song();
  std::vector<ObjectId> targets = noteFxTargets(e.st ? e.st->data : "");
  const ObjectId cur = static_cast<size_t>(slot) < targets.size() ? targets[static_cast<size_t>(slot)] : kNoId;
  const Channel* cc = cur != kNoId && cur != e.owner ? s.channel(cur) : nullptr;
  ImGui::PushID(slot + 0x7100);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##tf", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##tfpop");
  if (a11ytree::collecting())  // K-475 A8c: a list that picks the channel, its choice as the value
    a11ytree::node(a11y::Role::ComboBox, i18n::tr("Channel that plays these notes"), cc ? cc->name : std::string(i18n::tr(none)));
  const bool hov = ImGui::IsItemHovered();
  if (hov) e.a->setHint(std::string(i18n::tr("Channel that plays these notes")) + ": " + (cc ? cc->name : std::string(i18n::tr(none))));
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, cv.d(4.0f));
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(chevX - cv.d(6.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(lg::kFBody));
  const char* label = cc ? cc->name.c_str() : i18n::tr(none);
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y)),
                 cc && !dim ? cv.c.textHi : cv.c.textDim, label);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (ImGui::BeginPopup("##tfpop")) {
    auto pick = [&](ObjectId id) {
      std::vector<ObjectId> tg = targets;
      if (tg.size() <= static_cast<size_t>(slot)) tg.resize(static_cast<size_t>(slot) + 1, e.owner);
      tg[static_cast<size_t>(slot)] = id;
      PluginState st = *e.st;
      st.data = makeNoteFxData(tg, noteFxBody(st.data));
      e.set(st, "route notes", 0);
    };
    if (ImGui::Selectable(i18n::tr(none), !cc)) pick(e.owner);
    for (const auto& c : s.channels)
      if (c.id != e.owner && ImGui::Selectable(c.name.c_str(), c.id == cur)) pick(c.id);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  lg::geo("btn", "target", x, y, w, h);
}

// The colour of note colour group g (0: the channel's own colour; the piano roll's group hues).
inline ImU32 groupColour(const EditTarget& e, int g) {
  if (g <= 0) {
    const Channel* c = e.a->doc.song().channel(e.owner);
    return c ? theme::rgb(c->color) : theme::pal().textDim;
  }
  float r, gg, b;
  ImGui::ColorConvertHSVtoRGB(static_cast<float>(g - 1) / 15.0f, 0.42f, 0.78f, r, gg, b);
  return theme::lit(ImGui::GetColorU32(ImVec4(r, gg, b, 1.0f)));
}

// A note roll in a well: rows lo..hi (low at the bottom), beats 0..span across, notes as bars.
struct RollNote {
  double start, len;
  int pitch;
  float vel;
  ImU32 col;
};
inline void roll(const Canvas& cv, float x, float y, float w, float h, int lo, int hi, double span, const std::vector<RollNote>& notes,
                 double playhead = -1, int beatsPerBar = 4, double gridStep = 0.25) {
  const std::pair<ImVec2, ImVec2> wr_ = dusk::well(cv, x, y, w, h);
  const ImVec2 w0 = wr_.first, w1 = wr_.second;
  const float kx = cv.d(14.0f);  // the key strip at the left
  const float rows = static_cast<float>(std::max(1, hi - lo + 1));
  const float rh = (w1.y - w0.y - cv.d(4.0f)) / rows;
  const float gx0 = w0.x + kx + cv.d(2.0f), gx1 = w1.x - cv.d(4.0f);
  auto X = [&](double b) { return gx0 + static_cast<float>(b / std::max(1e-9, span)) * (gx1 - gx0); };
  auto Y = [&](int p) { return w0.y + cv.d(2.0f) + (static_cast<float>(hi - p)) * rh; };
  const auto& P = theme::pal();
  for (int p = lo; p <= hi; ++p) {
    const float yy = Y(p);
    cv.dl->AddRectFilled(ImVec2(w0.x + cv.d(3.0f), yy + 0.5f), ImVec2(w0.x + kx, yy + rh - 0.5f), isBlack(p) ? P.keyBlack : P.keyWhite);
    if (isBlack(p)) cv.dl->AddRectFilled(ImVec2(gx0, yy), ImVec2(gx1, yy + rh), theme::withAlpha(P.ink, cv.c.dark ? 0.10f : 0.04f));
  }
  for (double b = 0; b <= span + 1e-9; b += gridStep) {
    const bool bar = std::fmod(b + 1e-9, static_cast<double>(beatsPerBar)) < 1e-6;
    const bool beat = std::fmod(b + 1e-9, 1.0) < 1e-6;
    cv.dl->AddLine(ImVec2(X(b), w0.y + cv.d(2.0f)), ImVec2(X(b), w1.y - cv.d(2.0f)), bar ? cv.c.gridLine : beat ? cv.c.gridSub : theme::withAlpha(cv.c.gridSub, 0.5f),
                   1.0f);
  }
  cv.dl->PushClipRect(ImVec2(gx0, w0.y), ImVec2(gx1, w1.y), true);
  for (const RollNote& n : notes) {
    if (n.pitch < lo || n.pitch > hi) continue;
    const float yy = Y(n.pitch);
    const ImVec2 a0(X(n.start) + 1.0f, yy + rh * 0.18f), a1(std::max(X(n.start) + cv.d(3.0f), X(n.start + n.len) - 1.0f), yy + rh * 0.82f);
    cv.dl->AddRectFilled(a0, a1, theme::withAlpha(n.col, 0.35f + 0.65f * std::clamp(n.vel, 0.0f, 1.0f)), cv.d(1.5f));
  }
  if (playhead >= 0 && playhead <= span) cv.dl->AddLine(ImVec2(X(playhead), w0.y + 1.0f), ImVec2(X(playhead), w1.y - 1.0f), cv.c.hot, cv.d(1.5f));
  cv.dl->PopClipRect();
}

// Hover read-out of a graph: tooltip and hint line (as dusk::graphPad shows them); g0..g1: the graph, which the read-out stays in.
inline void readout(App& a, const std::string& r, const char* how, ImVec2 g0, ImVec2 g1) {
  a.setHint(r + "   (" + i18n::tr(how) + ")");
  dusk::graphReadout(r, g0, g1);
}

}  // namespace gl::packs::modulation::nfx

namespace gl::packs::modulation {
// The round 22 editors (notefx_<name>_ui.cpp).
void colourEditorB(EditTarget& e);
void velEditorB(EditTarget& e);
void splitEditorB(EditTarget& e);
void keymapEditorB(EditTarget& e);
void seqEditorB(EditTarget& e);
void chordEditorB(EditTarget& e);
// Note Script: `wide` is its own window (900 x 640: the preview and knobs beside the code).
void scriptEditorB(EditTarget& e, bool wide);
bool scriptDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);
// True while a note processor's own window draws its editor.
bool noteFxDrawingPopout();
// cleanup-079 round 2: while a pop-out window draws, the height (design px) its editor may add beyond its design
// height so it fills the window (0 elsewhere). The Note Sequencer gives it to its lane.
float noteFxPopoutExtraH();
namespace lg = dusk::lg;
void arpEditorB(EditTarget& e);
}  // namespace gl::packs::modulation
