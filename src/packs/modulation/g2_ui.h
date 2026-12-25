// Gridline: "modulation" pack: the shared pieces of the round 22 G2 editors (option B), drawn on the Dusk Grid kit
// (app/DuskGridUi.h, spacefx/k401fx_ui.h) so every colour comes from the theme:
//   controllers (Peak Follower, X-Y Pad, X-Y-Z Pad, Formula Mod, Control Deck): one 56 px knob grid (40 px knobs),
//   the title band, the cards with a coloured top rule and a small-caps caption, the monitor well (live output
//   lanes) and the Outputs strip (one readout per output, lit in the output's colour);
//   routing (Mixer Send, Bus Send, Bus Return): the Path card's node chips joined by wires that carry their level,
//   the coloured bus pill and switches (the LFO board's eight colours), and the Levels card.
// Grid: 12 px canvas margin, 10 px between cards, 12 px inside a card, caption row 28 px (knobs start 32 px down).
// UI thread only.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../../app/DuskGridUi.h"
#include "../../app/ModRing.h"
#include "../models/b21_ui.h"
#include "../spacefx/k401fx_ui.h"
#include "g2_model.h"
#include "modulation.h"
#include "modulation_widgets.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation::g2ui {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = gl::packs::models::b21;

inline constexpr float kM = 12.0f;     // canvas edge to the cards
inline constexpr float kG = 10.0f;     // between cards
inline constexpr float kIn = 12.0f;    // inside a card
inline constexpr float kTop = 48.0f;   // first card under the title band
inline constexpr float kP = 56.0f;     // knob grid pitch
inline constexpr float kKnob = 40.0f;  // knob diameter
inline constexpr float kKy = 32.0f;    // knob row below a card's top
inline constexpr float kCtl = 26.0f;   // switch / field / button height
inline constexpr float kKnobCardH = 112.0f;  // caption + one knob row

// Output colours of the controller family.
inline ImU32 colSum() { return dusk::colors().textHi; }
inline ImU32 colHot() { return theme::pal().hot; }
inline ImU32 colPaint() { return theme::litRole(theme::role::kPaint); }
inline ImU32 colZ() { return theme::litRole(theme::role::kLfo[3]); }
inline ImU32 colOut() { return theme::pal().led; }
// Bus k (0..7): the LFO board's colour k.
inline ImU32 busColour(int k) { return theme::litRole(theme::role::kLfo[std::clamp(k, 0, g2::kBusCount - 1)]); }

inline std::string fmt(const char* f, double v) {
  char b[64];
  std::snprintf(b, sizeof b, f, v);
  return b;
}
inline std::string pct(double v) { return fmt("%.0f%%", v * 100.0); }
inline std::string dbText(double g) { return g <= 1e-6 ? std::string("-inf dB") : fmt("%.1f dB", 20.0 * std::log10(g)); }
inline std::string panText(double p) {
  if (std::fabs(p) < 0.005) return "C";
  return fmt(p < 0 ? "L%.0f" : "R%.0f", std::fabs(p) * 100.0);
}

// A card with its role colour along the top, a small-caps caption and an optional note at the right.
inline void card(const Canvas& cv, const char* name, float x, float y, float w, float h, const char* title, const char* note, ImU32 rule,
                 ImU32 noteCol = 0) {
  dusk::card(cv, x, y, w, h);
  lg::geo("card", name, x, y, w, h);
  if (rule) dusk::cardStripe(cv, x, y, w, rule);
  if (title && *title) {
    const std::string cap = lg::upper(i18n::tr(title));
    k401fx::heading(cv, x + kIn, y + 10.0f, w - 2 * kIn, cap.c_str(), note && *note ? i18n::tr(note) : nullptr, noteCol ? noteCol : cv.c.textFaint);
  }
}

// A knob on the family grid: 40 px, label 11.5 px, value 11 px mono, a `cellW` cell centred on cx.
inline bool knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, const char* label, ImU32 tint,
                 const std::function<std::string(double)>& f = {}, float cellW = kP) {
  return lg::knob(a, t, cv, param, cx, y, kKnob, label, cellW, tint, f);
}

// A read-out field: the name in its colour (mono bold, small caps) at the left, the value (mono) at the right.
inline void outField(const Canvas& cv, float x, float y, float w, float h, const char* name, const std::string& value, ImU32 col) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(4.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
  cv.dl->PushClipRect(ImVec2(p0.x + 1, p0.y), ImVec2(p1.x - 1, p1.y), true);
  ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
  const ImVec2 vs = ui::TextSizeExact(value.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(lg::kFValue), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(p1.x - cv.d(9.0f) - vs.x, vy), cv.c.textHi, value.c_str());
  ImGui::PopFont();
  ImGui::PushFont(app().fontMonoBold, cv.font(10.0f));
  const std::string cap = lg::upper(i18n::tr(name));
  const float ny = theme::textTop(ImGui::GetFont(), cv.font(10.0f), p0.y, p1.y - p0.y);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(p0.x + cv.d(9.0f), ny), std::max(0.0f, p1.x - cv.d(17.0f) - vs.x - p0.x - cv.d(9.0f)), col,
                      cap.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  lg::geo("field", name, x, y, w, h);
}

// The family's Outputs strip (64 px): one read-out per output; `extraW` px at the right are left for the caller
// (returns their x). The hover hint says how to link an output.
struct OutItem {
  const char* name;
  float value;
  ImU32 col;
};
// K-476 M1: a controller output's drag source (ModRing.h sourceItem): drag it onto any control to link it.
inline void outputDragSource(ObjectId owner, int slot, int output, const char* name, ImVec2 p0 = ImVec2(), ImVec2 p1 = ImVec2()) {
  if (owner != kNoId) modring::sourceItem(mod::controllerSource(owner, slot, output), name, p0, p1);
}

inline float outputsStrip(App& a, const Canvas& cv, float x, float y, float w, const std::vector<OutItem>& items, float extraW = 0,
                          const char* caption = "Outputs", const char* note = "link: right-click a knob \xE2\x80\xBA Modulate",
                          ObjectId owner = kNoId, int slot = -1) {
  card(cv, "outputs", x, y, w, 64, caption, note, colOut());
  const int n = static_cast<int>(items.size());
  const float fw = (w - 2 * kIn - extraW - (extraW > 0 ? 8.0f : 0.0f) - 8.0f * static_cast<float>(n - 1)) / static_cast<float>(std::max(1, n));
  for (int i = 0; i < n; ++i) {
    const float fx = x + kIn + static_cast<float>(i) * (fw + 8.0f);
    outField(cv, fx, y + 28, fw, kCtl, items[static_cast<size_t>(i)].name, pct(items[static_cast<size_t>(i)].value), items[static_cast<size_t>(i)].col);
    b21::hintOver(a, cv, fx, y + 28, fw, kCtl,
                  std::string(i18n::tr("Output")) + " " + i18n::tr(items[static_cast<size_t>(i)].name) + ": " + pct(items[static_cast<size_t>(i)].value) +
                      "   (" + (owner != kNoId ? i18n::tr("Drag onto a control to modulate it, or right-click the knob, Modulate, Controller plugin")
                                              : i18n::tr("to move a knob with it: right-click the knob, Modulate, Controller plugin")) + ")");
    outputDragSource(owner, slot, i, items[static_cast<size_t>(i)].name, cv.p(fx, y + 28), cv.p(fx + fw, y + 28 + kCtl));
  }
  return x + w - kIn - extraW;
}

// Grid lines across a well's inside: nx columns, ny rows.
inline void wellGrid(const Canvas& cv, ImVec2 p0, ImVec2 p1, int nx, int ny) {
  for (int i = 1; i < nx; ++i) {
    const float gx = p0.x + (p1.x - p0.x) * static_cast<float>(i) / static_cast<float>(nx);
    cv.dl->AddLine(ImVec2(gx, p0.y + 1), ImVec2(gx, p1.y - 1), cv.c.gridSub, 1.0f);
  }
  for (int i = 1; i < ny; ++i) {
    const float gy = p0.y + (p1.y - p0.y) * static_cast<float>(i) / static_cast<float>(ny);
    cv.dl->AddLine(ImVec2(p0.x + 1, gy), ImVec2(p1.x - 1, gy), cv.c.gridSub, 1.0f);
  }
}

// The monitor well: the outputs' live values over the last frames (newest at the right), one lane each.
struct Lane {
  int lane;
  ImU32 col;
  float thick;
};
inline std::pair<ImVec2, ImVec2> monitor(const Canvas& cv, float x, float y, float w, float h, uint64_t key, const std::vector<Lane>& lanes) {
  const auto pw = dusk::well(cv, x, y, w, h);
  wellGrid(cv, pw.first, pw.second, 8, 4);
  const ImVec2 in(pw.first.x + cv.d(4.0f), pw.first.y + cv.d(5.0f)), sz(pw.second.x - pw.first.x - cv.d(8.0f), pw.second.y - pw.first.y - cv.d(10.0f));
  cv.dl->PushClipRect(pw.first, pw.second, true);
  for (const Lane& l : lanes) w::drawHistory(cv.dl, in, sz, key, l.lane, l.col, cv.d(l.thick));
  cv.dl->PopClipRect();
  lg::geo("well", "monitor", x, y, w, h);
  return {in, ImVec2(in.x + sz.x, in.y + sz.y)};
}

// A curve y(u) 0..1 over u 0..1 inside [p0, p1], with a soft fill under it.
inline void curveIn(const Canvas& cv, ImVec2 p0, ImVec2 p1, const std::function<double(double)>& f, ImU32 col, int n = 64, bool fill = true,
                    bool steps = false) {
  std::vector<ImVec2> pts;
  pts.reserve(static_cast<size_t>(n * 2 + 2));
  for (int i = 0; i <= n; ++i) {
    const double u = static_cast<double>(i) / n;
    const float y = p1.y - static_cast<float>(std::clamp(f(u), 0.0, 1.0)) * (p1.y - p0.y);
    const float x = p0.x + static_cast<float>(u) * (p1.x - p0.x);
    if (steps && !pts.empty()) pts.push_back(ImVec2(x, pts.back().y));
    pts.push_back(ImVec2(x, y));
  }
  k401fx::curve(cv, pts, p1.y, col, 1.7f, fill);
}

// A small square tile (40 px) that is a parameter: the face, a picture drawn by `draw` inside, the label and
// value under it like a knob's. Click: `onClick`; right-click: the parameter menu; scroll: steps the parameter.
inline bool tile(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, const char* label, const std::string& value, bool on,
                 const std::function<void(ImVec2, ImVec2, ImU32)>& draw, const char* hint, ImU32 tint, float cellW = kP) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const ImVec2 p0 = cv.p(cx - kKnob * 0.5f, y), p1 = cv.p(cx + kKnob * 0.5f, y + kKnob);
  ImGui::PushID(param + 7351);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f && desc->kind == ParamKind::Choice) {
    const double cur = getParam(s, pid).value_or(0.0);
    const double nv = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? -1.0 : 1.0), desc->min, desc->max);
    if (nv != cur) a.doc.setParam(pid, nv, false);
  }
  lg::face(cv, p0, p1, on, hov, tint);
  draw(ImVec2(p0.x + cv.d(7.0f), p0.y + cv.d(9.0f)), ImVec2(p1.x - cv.d(7.0f), p1.y - cv.d(9.0f)), on || hov ? tint : cv.c.textDim);
  const float cw = cellW;
  const char* lbl = i18n::tr(label);
  lg::text(cv, nullptr, lg::kFLabel, cx - std::min(cw, lg::textW(cv, nullptr, lg::kFLabel, lbl)) * 0.5f, y + kKnob + 4.0f, cv.c.textDim, lbl);
  lg::text(cv, app().fontMono, lg::kFValue, cx - lg::textW(cv, app().fontMono, lg::kFValue, value.c_str()) * 0.5f, y + kKnob + 19.0f, cv.c.text,
           value.c_str());
  if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + value + "  \xC2\xB7  " + i18n::tr(hint));
  ImGui::PopID();
  lg::geo("knob", label, cx - kKnob * 0.5f, y, kKnob, kKnob);
  return clicked;
}

// ---- routing: the Path card's parts

// A node chip: a field with a colour bar at its left; `own` (this track) gets a lit outline; `chevron` marks a
// picker. Returns true when clicked (pickers only).
inline bool node(const Canvas& cv, const char* id, float x, float y, float w, float h, const std::string& label, ImU32 col, bool own, bool chevron,
                 const char* hint = nullptr) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  bool clicked = false, hov = false;
  if (chevron) {
    ImGui::SetCursorScreenPos(p0);
    clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
    hov = ImGui::IsItemHovered();
    if (hov && hint) app().setHint(i18n::tr(hint));
  }
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.3f) : cv.c.fieldBg, r);
  cv.dl->AddRectFilled(p0, ImVec2(p0.x + cv.d(4.0f), p1.y), col, r, ImDrawFlags_RoundCornersLeft);
  cv.dl->AddRect(p0, p1, own ? theme::withAlpha(colHot(), 0.85f) : hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, own ? 1.5f : 1.0f);
  const float right = chevron ? p1.x - cv.d(20.0f) : p1.x - cv.d(8.0f);
  if (chevron) dusk::chevronDown(cv.dl, ImVec2(p1.x - cv.d(11.0f), (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  ImGui::PushFont(nullptr, cv.font(lg::kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), ImVec2(p0.x + cv.d(12.0f), ty), std::max(0.0f, right - p0.x - cv.d(12.0f)), cv.c.textHi,
                      label.c_str());
  ImGui::PopFont();
  lg::geo("btn", id, x, y, w, h);
  return clicked;
}

// A wire from (x0, y0) to (x1, y1): out, across at the middle, in, with an arrow head; `label` (mono 10.5 px)
// over or under its last run, centred on the whole wire.
inline void wire(const Canvas& cv, float x0, float y0, float x1, float y1, ImU32 col, const std::string& label = {}, bool above = true,
                 float thick = 1.6f) {
  const float xm = std::round((x0 + x1) * 0.5f);
  ImVec2 pts[4] = {cv.p(x0, y0), cv.p(xm, y0), cv.p(xm, y1), cv.p(x1 - 6.0f, y1)};
  cv.dl->AddPolyline(pts, 4, col, 0, cv.d(thick));
  const ImVec2 tip = cv.p(x1, y1);
  cv.dl->AddTriangleFilled(tip, cv.p(x1 - 7.0f, y1 - 4.0f), cv.p(x1 - 7.0f, y1 + 4.0f), col);
  if (!label.empty()) {
    ImGui::PushFont(app().fontMono, cv.font(10.5f));
    const float tw = ui::TextSizeExact(label.c_str()).x / cv.s;
    const float lx = std::max(std::min(x0, x1) + 4.0f, std::min((x0 + x1) * 0.5f - tw * 0.5f, x1 - tw - 10.0f));  // over the whole run, clear of the head
    cv.dl->AddText(cv.p(lx, above ? y1 - 18.0f : y1 + 5.0f), cv.c.textDim, label.c_str());
    ImGui::PopFont();
  }
}

// A path text's width in design px (mono 10.5 px, the cable labels and notes).
inline float pathTextW(const Canvas& cv, const std::string& s) {
  ImGui::PushFont(app().fontMono, cv.font(10.5f));
  const float w = ui::TextSizeExact(s.c_str()).x / cv.s;
  ImGui::PopFont();
  return w;
}
// K-544: a row's name to its left, on the row's centre line (textTop over the row's height, as the row's own text).
inline void rowLabel(const Canvas& cv, float x, float y, float h, const char* s, ImU32 col, float pt = lg::kFLabel) {
  ImGui::PushFont(nullptr, cv.font(pt));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(pt), cv.p(0, y).y, cv.d(h));
  cv.dl->AddText(ImVec2(cv.p(x, 0).x, std::round(ty)), col, s);
  ImGui::PopFont();
}

// A cable label or note at its laid-out box (g2::busPathGeo / sendPathGeo): mono 10.5 px, traced as "label".
inline void pathText(const Canvas& cv, const char* name, const g2::Rect& r, const std::string& s, ImU32 col) {
  lg::text(cv, app().fontMono, 10.5f, r.x, r.y, col, s.c_str());
  lg::geo("label", name, r.x, r.y, r.w, r.h);
}

// The bus pill: a rounded chip in the bus colour with "Bus n".
inline void busPill(const Canvas& cv, float cx, float cy, int bus, float w = 66.0f, float h = 28.0f) {
  const ImVec2 p0 = cv.p(cx - w * 0.5f, cy - h * 0.5f), p1 = cv.p(cx + w * 0.5f, cy + h * 0.5f);
  const ImU32 bc = busColour(bus);
  const auto& P = theme::pal();
  cv.dl->AddRectFilled(p0, p1, theme::mix(P.surface800, bc, P.dark ? 0.28f : 0.20f), cv.d(h * 0.5f));
  cv.dl->AddRect(p0, p1, bc, cv.d(h * 0.5f), 0, cv.d(1.5f));
  const std::string s = fmt("%.0f", bus + 1.0);
  const std::string lbl = std::string(i18n::tr("Bus")) + " " + s;
  ImGui::PushFont(app().fontBold, cv.font(lg::kFBody));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), p0, p1, cv.c.textHi, lbl.c_str());
  ImGui::PopFont();
  lg::geo("pill", "bus", cx - w * 0.5f, cy - h * 0.5f, w, h);
}

// The eight bus switches over the Bus choice: each with its colour bar on top; click picks (one undo step),
// right-click opens the parameter menu, scroll steps.
inline bool busSwitches(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, g2::kBusCount - 1);
  // K-544 (batch 5): one of eight is one control: one track, the cells joined (they were boxes 6 px apart); each bus
  // keeps its colour stripe, and the chosen one is the soft tint of its colour
  const float bw = w / g2::kBusCount;
  bool changed = false;
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));
  ImGui::PushID(param + 90127);
  for (int i = 0; i < g2::kBusCount; ++i) {
    const float bx = x + static_cast<float>(i) * bw;
    const ImVec2 p0 = cv.p(bx, y), p1 = cv.p(bx + bw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool busHit = ImGui::InvisibleButton("##bus", ImVec2(p1.x - p0.x, p1.y - p0.y));
    pui::nameParamItem(pid, i);  // K-482 H1
    if (busHit && i != cur) a.doc.setParam(pid, static_cast<double>(i), false), changed = true;
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
      const int nx = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? -1 : 1), 0, g2::kBusCount - 1);
      if (nx != cur) a.doc.setParam(pid, static_cast<double>(nx), false), changed = true;
    }
    const ImU32 bc = busColour(i);
    const ImVec2 f0(p0.x + cv.d(i == 0 ? 2.0f : 1.0f), p0.y + cv.d(2.0f)), f1(p1.x - cv.d(i == g2::kBusCount - 1 ? 2.0f : 1.0f), p1.y - cv.d(2.0f));
    const theme::FaceLook l = gl::ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), i == cur, hov, ImGui::IsItemActive(), false, bc, "g2::busSwitches");
    cv.dl->AddRectFilled(ImVec2(f0.x + cv.d(4.0f), f0.y + cv.d(2.0f)), ImVec2(f1.x - cv.d(4.0f), f0.y + cv.d(5.0f)), bc, cv.d(1.5f));
    const std::string lbl = fmt("%.0f", i + 1.0);
    ImGui::PushFont(i == cur ? app().fontBold : nullptr, cv.font(lg::kFBody));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), ImVec2(f0.x, f0.y + cv.d(3.0f)), f1, l.text, lbl.c_str());
    ImGui::PopFont();
    if (hov) a.setHint(std::string(i18n::tr("Bus")) + " " + lbl + "   (" + i18n::tr("click to use it, scroll to step, right-click for the menu") + ")");
    ImGui::PopID();
    lg::geo("btn", "bus", bx, y, bw, h);
  }
  ImGui::PopID();
  return changed;
}

}  // namespace gl::packs::modulation::g2ui
