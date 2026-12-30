// Gridline — Dusk Grid Visual-First vector UI kit (K-401 Option B).
// Theme-compliant: every colour derives from theme::pal() and theme::litRole(theme::role::k*)
// with zero hard-coded light/neutral literals, so editors stay crisp in Studio Dark,
// Studio Light, Night, and Tinted themes.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Params.h"
#include "App.h"
#include "LayoutAudit.h"
#include "PluginSkin.h"
#include "PluginUI.h"
#include "LfoUi.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::dusk {

struct Palette {
  bool dark = true;
  ImU32 stageBg = 0, stageBorder = 0;
  ImU32 cardTop = 0, cardBot = 0, cardBorder = 0, cardSelBorder = 0, cardSheen = 0;
  ImU32 wellBg = 0, wellBorder = 0;
  ImU32 fieldBg = 0, fieldBorder = 0;
  ImU32 raisedTop = 0, raisedBot = 0, raisedBorder = 0;
  ImU32 onTop = 0, onBot = 0, onBorder = 0;
  ImU32 hot = 0, accent = 0, led = 0, mod = 0, danger = 0;
  ImU32 textHi = 0, text = 0, textDim = 0, textFaint = 0;
  ImU32 knobRail = 0, knobCapTop = 0, knobCapBot = 0, knobShadow = 0;
  ImU32 gridLine = 0, gridSub = 0;
  ImU32 meterLow = 0, meterMid = 0, meterHigh = 0;
};

inline Palette colors() {
  const auto& P = theme::pal();
  Palette c;
  c.dark = P.dark;
  c.stageBg = P.surface900;
  c.stageBorder = P.line;
  c.cardTop = P.dark ? theme::mix(P.surface800, P.surface700, 0.25f) : theme::mix(P.surface800, P.paper, 0.35f);
  c.cardBot = P.dark ? theme::mix(P.surface900, P.surface800, 0.65f) : P.surface800;
  c.cardBorder = P.line;
  c.cardSelBorder = theme::withAlpha(P.hot, P.dark ? 0.62f : 0.78f);
  c.cardSheen = theme::withAlpha(P.paper, P.dark ? 0.055f : 0.30f);
  c.wellBg = P.well;
  c.wellBorder = P.line;
  c.fieldBg = P.field;
  c.fieldBorder = P.line;
  c.raisedTop = P.surface700;
  c.raisedBot = theme::mix(P.surface800, P.surface700, 0.35f);
  c.raisedBorder = P.line;
  c.onTop = theme::mix(P.surface800, P.hot, P.dark ? 0.22f : 0.16f);
  c.onBot = theme::mix(P.surface900, P.hot, P.dark ? 0.15f : 0.10f);
  c.onBorder = theme::withAlpha(P.hot, P.dark ? 0.68f : 0.80f);
  c.hot = P.hot;
  c.accent = P.accent;
  c.led = P.led;
  c.mod = theme::litRole(theme::role::kPaint);
  c.danger = P.danger;
  c.textHi = P.dark ? P.paper : P.text;
  c.text = P.text;
  c.textDim = P.textDim;
  c.textFaint = P.textFaint;
  c.knobRail = P.field;
  c.knobCapTop = P.dark ? P.surface600 : P.surface700;
  c.knobCapBot = P.dark ? P.surface900 : P.surface800;
  c.knobShadow = theme::withAlpha(P.ink, P.dark ? 0.42f : 0.18f);
  c.gridLine = theme::withAlpha(P.text, P.dark ? 0.12f : 0.14f);
  c.gridSub = theme::withAlpha(P.text, P.dark ? 0.055f : 0.07f);
  c.meterLow = P.meterLow;
  c.meterMid = P.meterMid;
  c.meterHigh = P.meterHigh;
  return c;
}

struct Canvas {
  ImDrawList* dl = nullptr;
  ImVec2 o{0, 0};
  float s = 1.0f;
  float w = 660.0f, h = 420.0f;
  Palette c;

  ImVec2 p(float x, float y) const { return ImVec2(o.x + x * s, o.y + y * s); }
  ImVec2 sz(float ww, float hh) const { return ImVec2(ww * s, hh * s); }
  float d(float v) const { return v * s; }
  float font(float pt) const { return std::max(7.5f, pt * s); }
};

// `cropTop` (design px, < 0: the plugin header's pending band crop) is left out at the canvas top.
inline Canvas begin(float width, float designW, float designH, float cropTop = -1.0f) {
  Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  cv.o = ImGui::GetCursorScreenPos();
  cv.w = designW;
  cv.h = designH;
  cv.s = designW > 0 ? width / designW : 1.0f;
  cv.c = colors();
  // B2: an editor whose title band carries nothing but the name (the header shows it) starts under the
  // band: the canvas moves up by the band and its top `crop` design px lie above the editor's area.
  const float pending = pui::takeBandCrop();  // (consumed by the first canvas either way)
  const float crop = cropTop >= 0 ? cropTop : pending;
  cv.o.y -= std::round(crop * cv.s);
  const ImVec2 p0 = cv.p(0, crop), p1 = cv.p(designW, designH);
  cv.dl->AddRectFilled(p0, p1, cv.c.stageBg, cv.d(5.0f));
  cv.dl->AddRect(p0, p1, cv.c.stageBorder, cv.d(5.0f), 0, 1.0f);
  return cv;
}

inline void end(const Canvas& cv) {
  ImGui::SetCursorScreenPos(cv.o);
  ImGui::Dummy(cv.sz(cv.w, cv.h));
}

inline void vgradRect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 top, ImU32 bot, float rounding) {
  if (rounding <= 0.5f) {
    dl->AddRectFilledMultiColor(p0, p1, top, top, bot, bot);
    return;
  }
  skin::gradientRect(dl, p0, p1, top, bot, rounding);
}

inline void card(const Canvas& cv, float x, float y, float w, float h, bool selected = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(5.0f);
  if (cv.c.dark) cv.dl->AddRectFilled(ImVec2(p0.x, p0.y + cv.d(1.5f)), ImVec2(p1.x, p1.y + cv.d(2.0f)), cv.c.knobShadow, r);
  vgradRect(cv.dl, p0, p1, cv.c.cardTop, cv.c.cardBot, r);
  cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
  cv.dl->AddRect(p0, p1, selected ? cv.c.cardSelBorder : cv.c.cardBorder, r, 0, 1.0f);
  audit::frame(p0, p1, "section");
}

inline std::pair<ImVec2, ImVec2> well(const Canvas& cv, float x, float y, float w, float h) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.wellBg, r);
  cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), theme::withAlpha(theme::pal().ink, cv.c.dark ? 0.35f : 0.08f), 1.0f);
  cv.dl->AddRect(p0, p1, cv.c.wellBorder, r, 0, 1.0f);
  audit::frame(p0, p1, "display");
  return {p0, p1};
}

inline void dashedLine(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float dash = 3.5f, float gap = 3.5f, float thick = 1.0f) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len = std::hypot(dx, dy);
  if (len < 1.0f) return;
  const float ux = dx / len, uy = dy / len;
  const float step = std::max(2.0f, dash + gap);
  for (float t = 0.0f; t < len; t += step) {
    const float t1 = std::min(len, t + dash);
    dl->AddLine(ImVec2(a.x + ux * t, a.y + uy * t), ImVec2(a.x + ux * t1, a.y + uy * t1), col, thick);
  }
}

inline void fillUnder(ImDrawList* dl, const ImVec2* pts, int n, float baseY, ImU32 col, float aTop = 0.26f, float aBot = 0.0f, float topY = 0.0f) {
  if (n < 2) return;
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  float minY = topY;
  if (minY == 0.0f) {
    minY = pts[0].y;
    for (int i = 1; i < n; ++i) minY = std::min(minY, pts[i].y);
  }
  const float span = std::max(1.0f, std::fabs(baseY - minY));
  auto colAt = [&](float y) {
    const float t = std::clamp(std::fabs(y - minY) / span, 0.0f, 1.0f);
    return theme::withAlpha(col, aTop + (aBot - aTop) * t);
  };
  dl->PrimReserve((n - 1) * 6, (n - 1) * 4);
  for (int i = 0; i < n - 1; ++i) {
    const ImVec2 a = pts[i], b = pts[i + 1];
    const ImDrawIdx idx = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(a, uv, colAt(a.y));
    dl->PrimWriteVtx(b, uv, colAt(b.y));
    dl->PrimWriteVtx(ImVec2(b.x, baseY), uv, colAt(baseY));
    dl->PrimWriteVtx(ImVec2(a.x, baseY), uv, colAt(baseY));
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 1));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 3));
  }
}

inline void glowPoly(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float thick = 1.6f, bool dark = true) {
  if (n < 2) return;
  if (dark) {
    dl->AddPolyline(pts, n, theme::withAlpha(col, 0.14f), 0, thick + 3.0f);
  }
  dl->AddPolyline(pts, n, col, 0, thick);
}

inline void glowDot(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool dark = true) {
  if (dark) dl->AddCircleFilled(c, r * 2.1f, theme::withAlpha(col, 0.22f), 16);
  dl->AddCircleFilled(c, r, col, 16);
}

inline void caption(const Canvas& cv, float x, float y, float w, const char* left, const char* right = nullptr, ImU32 rightCol = 0) {
  ImGui::PushFont(app().fontMonoBold, cv.font(9.5f));
  const ImVec2 p0 = cv.p(x, y);
  cv.dl->AddText(p0, cv.c.textFaint, i18n::tr(left));
  ImGui::PopFont();
  if (right && *right) {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const ImVec2 ts = ui::TextSizeExact(right);
    cv.dl->AddText(ImVec2(cv.p(x + w, y).x - ts.x, p0.y), rightCol ? rightCol : cv.c.textDim, right);
    ImGui::PopFont();
  }
}

inline void powerIcon(ImDrawList* dl, ImVec2 c, float r, bool on, ImU32 onCol, ImU32 offCol, bool dark) {
  const ImU32 col = on ? onCol : offCol;
  if (on && dark) dl->AddCircleFilled(c, r * 1.6f, theme::withAlpha(col, 0.18f), 16);
  constexpr float kPi = 3.14159265f;
  dl->PathArcTo(c, r, -kPi * 0.25f, kPi * 1.25f, 16);
  dl->PathStroke(col, 0, std::max(1.4f, r * 0.34f));
  dl->AddLine(ImVec2(c.x, c.y - r * 1.05f), ImVec2(c.x, c.y - r * 0.05f), col, std::max(1.4f, r * 0.34f));
}

inline void cardTitle(const Canvas& cv, float x, float y, const char* title, bool on = true, bool showPower = true, ImU32 col = 0) {
  float tx = x;
  if (showPower) {  // K-401 review: a status light, not a power switch glyph (it is not a control)
    const ImVec2 c = cv.p(x + 4.0f, y + 7.5f);
    const ImU32 lc = col ? col : cv.c.led;
    if (on) {
      if (cv.c.dark) cv.dl->AddCircleFilled(c, cv.d(5.0f), theme::withAlpha(lc, 0.22f), 16);
      cv.dl->AddCircleFilled(c, cv.d(3.0f), lc, 16);
    } else {
      cv.dl->AddCircleFilled(c, cv.d(3.0f), cv.c.fieldBg, 16);
      cv.dl->AddCircle(c, cv.d(3.0f), cv.c.textFaint, 16, 1.0f);
    }
    tx += 13.0f;
  }
  ImGui::PushFont(app().fontBold, cv.font(11.5f));
  cv.dl->AddText(cv.p(tx, y), on ? cv.c.textHi : cv.c.textDim, i18n::tr(title));
  ImGui::PopFont();
}

inline void chevronDown(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
  ImVec2 pts[3] = {ImVec2(c.x - s, c.y - s * 0.45f), ImVec2(c.x, c.y + s * 0.55f), ImVec2(c.x + s, c.y - s * 0.45f)};
  dl->AddPolyline(pts, 3, col, 0, std::max(1.2f, s * 0.35f));
}

// Dusk Grid rotary knob: machined cap, 270-degree track + value arc, centered label + mono readout.
inline bool knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float diam, const char* label, float cellW,
                 ImU32 accentCol = 0, bool selected = false, const std::function<std::string(double)>& fmt = {}) {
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
  ImGui::InvisibleButton("##dk", ImVec2(r * 2.0f, r * 2.0f));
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
  const float th = cv.d(diam >= 42.0f ? 3.2f : diam >= 30.0f ? 2.6f : 2.2f);
  const float rr = r - th * 0.5f;
  const ImU32 vc = accentCol ? accentCol : (selected || act || hov ? cv.c.hot : cv.c.accent);

  // Recessed rail + subtle sheen
  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.7f)), rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, center, rr, a0, a1, tv.magnets, vc, norm);
  // Active value arc
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 32);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  // Cap shadow + machined cap
  const float cr = r * 0.71f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 28);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 28);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 28);
  cv.dl->PathArcTo(center, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 16);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, (selected || act || hov) ? cv.c.hot : cv.c.fieldBorder, 28, 1.0f);
  // Pointer line
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, (selected || act) ? cv.c.hot : cv.c.textHi, cv.d(diam >= 42.0f ? 2.2f : 1.8f));
  if (pui::paramLinked(a, pid))
    cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.4f), cv.c.hot, 12);

  // Label + mono readout below
  const float cw = cv.d(cellW);
  const float lx0 = center.x - cw * 0.5f;
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 3.0f);
  ImGui::PushFont(selected ? app().fontBold : nullptr, cv.font(10.0f));
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(29.0f)), true);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), selected || act ? cv.c.hot : cv.c.textDim, lbl);
  ImGui::PopFont();

  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, cv.font(9.8f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = lp.y + cv.d(13.0f);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), vy), selected || act ? cv.c.textHi : cv.c.text, vs.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

// Dusk Grid horizontal value-bar field (label left, mono value right, bottom progress accent bar).
inline bool valueBar(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                     ImU32 accentCol = 0, const std::function<std::string(double)>& fmt = {}) {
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
  ImGui::InvisibleButton("##dvb", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const ImU32 fillCol = accentCol ? accentCol : cv.c.hot;

  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  // Bottom progress fill bar
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(3.0f), by1 = p1.y - cv.d(1.0f);
  if (bip) {
    const float z = bx0 + bw * static_cast<float>(desc->toNormalized(0.0));
    const float vx = bx0 + bw * norm;
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), theme::withAlpha(fillCol, 0.85f), 1.0f);
  } else if (norm > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * norm, by1), theme::withAlpha(fillCol, 0.85f), 1.0f);
  }

  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ly), cv.c.textDim, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(10.2f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - vsz.x, vy), act ? cv.c.textHi : fillCol, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// Dusk Grid compact choice dropdown (field look + popup menu + wheel stepping).
inline bool comboField(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                       const char* label = nullptr, ImU32 valCol = 0, const char* const* shortLabels = nullptr) {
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
  if (ImGui::InvisibleButton("##dcf", cv.sz(w, h))) ImGui::OpenPopup("##dcf_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(cur)] + "   (click or scroll to change)");
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);

  const char* curStr = shortLabels ? shortLabels[cur] : desc->choices[static_cast<size_t>(cur)].c_str();
  const float chevX = p1.x - cv.d(10.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(chevX - cv.d(5.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y);
  if (label && *label) {
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), cv.c.textDim, i18n::tr(label));
    const ImVec2 vsz = ui::TextSizeExact(curStr);
    cv.dl->AddText(ImVec2(chevX - cv.d(10.0f) - vsz.x, ty), valCol ? valCol : cv.c.text, curStr);
  } else {
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), valCol ? valCol : cv.c.text, curStr);
  }
  ImGui::PopFont();
  cv.dl->PopClipRect();

  if (ImGui::BeginPopup("##dcf_pop")) {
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

// One segment of a segmented selector: lit (warm fill, bottom bar) when `on`, raised otherwise.
inline void segFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* lbl, float fontPt) {
  const float r = cv.d(3.0f);
  if (on) {
    vgradRect(cv.dl, p0, p1, cv.c.onTop, cv.c.onBot, r);
    cv.dl->AddRect(p0, p1, cv.c.onBorder, r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), cv.c.hot, 1.0f);
  } else {
    vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                    on ? cv.c.hot : hov ? cv.c.text : cv.c.textDim, lbl);
  ImGui::PopFont();
}

// Dusk Grid segmented pill selector (active pill has warm amber fill + bottom glow bar).
inline bool segSwitch(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                      const char* const* labels = nullptr, int count = 0, float fontPt = 10.0f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##dseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);  // automation, MIDI link and macro menu on every segment
    segFace(cv, p0, p1, on, hov, labels ? i18n::tr(labels[i]) : desc->choices[static_cast<size_t>(i)].c_str(), fontPt);
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// Dusk Grid illuminated toggle pill (with optional glowing LED on the left).
inline bool togglePill(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       bool withLed = true, ImU32 ledCol = 0) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dtog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const float r = cv.d(3.0f);
  if (on) {
    vgradRect(cv.dl, p0, p1, cv.c.onTop, cv.c.onBot, r);
    cv.dl->AddRect(p0, p1, cv.c.onBorder, r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), cv.c.hot, 1.0f);
  } else {
    vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const float fsz = cv.font(10.0f);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  if (withLed) {
    const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(3.0f);
    const ImU32 lcCol = ledCol ? ledCol : cv.c.led;
    if (on) {
      if (cv.c.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(lcCol, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, lcCol, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
    }
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, lbl);
    cv.dl->PopClipRect();
  } else {
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? cv.c.hot : hov ? cv.c.text : cv.c.textDim, lbl);
  }
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
  ImGui::PopID();
  return clicked;
}

// Dusk Grid sleek vertical meter (IN/OUT green->amber->red from bottom; GR amber/orange from top).
inline void meterBar(const Canvas& cv, float x, float y, float w, float h, float db, bool reduction = false, float rangeDb = 60.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const float pad = cv.d(1.2f);
  const float ix0 = p0.x + pad, ix1 = p1.x - pad, iy0 = p0.y + pad, iy1 = p1.y - pad;
  const float ih = std::max(1.0f, iy1 - iy0);
  if (reduction) {
    const float frac = std::clamp(-db / rangeDb, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, iy0), ImVec2(ix1, iy0 + fh), cv.c.danger, cv.c.danger, cv.c.hot, cv.c.hot);
    }
  } else {
    const float frac = std::clamp((db + rangeDb) / rangeDb, 0.0f, 1.0f);
    if (frac > 0.004f) {
      const float fh = std::max(cv.d(2.0f), ih * frac);
      const float fy0 = iy1 - fh;
      const ImU32 topCol = db > -1.0f ? cv.c.danger : db > -10.0f ? cv.c.hot : cv.c.meterLow;
      cv.dl->AddRectFilledMultiColor(ImVec2(ix0, fy0), ImVec2(ix1, iy1), topCol, topCol, cv.c.meterLow, cv.c.meterLow);
    }
  }
}

// K-401 review: a graph used as an XY pad. Dragging moves parameter `px` with the mouse's x and `py`
// with its y (-1: none), relative to where the drag started (a click never makes the values jump),
// in each parameter's own normalised travel (log ranges move evenly); Shift drags finely. One undo
// step per drag. Returns true while it changed something.
inline bool graphDrag(App& a, const PluginTarget& t, const char* id, ImVec2 p0, ImVec2 p1, int px, int py, const std::string& hint) {
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const bool hov = ImGui::IsItemHovered();
  bool changed = false;
  if (ImGui::IsItemActive()) {
    const ImGuiIO& io = ImGui::GetIO();
    const float fine = io.KeyShift ? 0.15f : 1.0f;
    const Song& s = a.doc.song();
    auto move = [&](int param, float delta, float span) {
      if (param < 0 || delta == 0.0f) return;
      const ParamId pid = t.pid(param);
      const auto d = describeParam(s, pid);
      const auto v = getParam(s, pid);
      if (!d || !v) return;
      const double n = std::clamp(d->toNormalized(*v) + static_cast<double>(delta / std::max(1.0f, span) * fine), 0.0, 1.0);
      const double nv = d->clamp(d->fromNormalized(n));
      if (nv != *v) a.doc.setParam(pid, nv, true), changed = true;
    };
    move(px, io.MouseDelta.x, p1.x - p0.x);
    move(py, -io.MouseDelta.y, p1.y - p0.y);
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (hov || ImGui::IsItemActive()) a.setHint(hint + "   (Shift: fine)");
  return changed;
}

// The value read-out of a graph under the pointer: a small tooltip in mono type (graphPad shows it; graphs
// with their own gestures, such as an EQ's band tokens, call it directly so every graph reads the same way).
inline void graphReadout(const std::string& r) {
  if (r.empty()) return;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7, 4));
  ImGui::BeginTooltip();
  ImGui::PushFont(app().fontMono, 11.0f);
  ImGui::TextUnformatted(r.c_str());
  ImGui::PopFont();
  ImGui::EndTooltip();
  ImGui::PopStyleVar();
}

// K-401 round 21 (user rule for graphs that set parameters): a graph as a full pad. Dragging left and
// right moves `px`, up and down moves `py`, the wheel steps `pw` (-1: none for any of them), each in its
// parameter's own normalised travel; Shift drags and scrolls finely; a double-click resets px and py;
// hovering shows `readout()` in a tooltip and on the hint line. With `jump`, a press (without Shift) puts
// px / py under the pointer first (an X / Y position pad); otherwise a drag never makes the values jump.
// A press .. release is one undo step (the pointer gesture), and so is one run of wheel steps (it ends when
// the wheel rests for 0.4 s or the pointer leaves). Edits go through Document::setParam, so they reach
// collaborators. Records the pad as px's control for the scripted tests ("atparam"). Returns true on a change.
// Optional (round 21, batch 3): `dev` names the pad for the scripted pointer ("sdlpt <dev> <x> <v>"), `menu`
// gives it the right-click parameter menu of px (else py), `invertY` makes py grow downwards.
inline bool graphPad(App& a, const PluginTarget& t, const char* id, ImVec2 p0, ImVec2 p1, int px, int py, int pw, bool jump,
                     const std::function<std::string()>& readout, const char* dev = nullptr, bool menu = false, bool invertY = false,
                     int pwShift = -1) {
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const ImGuiID gid = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  // The wheel is the pad's while the pointer is on it (claimed every hovered frame: a claim made only when
  // the wheel turns comes a frame late, and the window scrolls the pad away from under the pointer first).
  if (hov && pw >= 0) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  if (hov && pwShift >= 0) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
  if (px >= 0) pui::devItemHere(t.pid(px), p0, p1);
  if (menu && (px >= 0 || py >= 0)) pui::paramMenuItem(a, t.pid(px >= 0 ? px : py));
  if (dev) {
    pui::DevPoints g;
    g.x0 = p0.x, g.y0 = p0.y, g.x1 = p1.x, g.y1 = p1.y;
    g.drag = act ? 0 : -1;
    pui::devPointsSet(dev, g);
  }
  const ImGuiIO& io = ImGui::GetIO();
  const Song& s = a.doc.song();
  bool changed = false;
  auto norm = [&](int param) -> double {
    const auto d = describeParam(s, t.pid(param));
    const auto v = getParam(s, t.pid(param));
    return d && v ? d->toNormalized(*v) : 0.0;
  };
  auto setNorm = [&](int param, double n, bool merge) {
    if (param < 0) return;
    const ParamId pid = t.pid(param);
    const auto d = describeParam(a.doc.song(), pid);
    const auto v = getParam(a.doc.song(), pid);
    if (!d || !v) return;
    const double nv = d->clamp(d->fromNormalized(std::clamp(n, 0.0, 1.0)));
    if (nv != *v) a.doc.setParam(pid, nv, merge), changed = true;
  };
  const float w = std::max(1.0f, p1.x - p0.x), h = std::max(1.0f, p1.y - p0.y);
  if (ImGui::IsItemActivated() && jump && !io.KeyShift) {
    if (px >= 0) setNorm(px, (io.MousePos.x - p0.x) / w, true);
    if (py >= 0) setNorm(py, invertY ? (io.MousePos.y - p0.y) / h : (p1.y - io.MousePos.y) / h, true);
  } else if (act) {
    const double fine = io.KeyShift ? 0.15 : 1.0;
    if (px >= 0 && io.MouseDelta.x != 0.0f) setNorm(px, norm(px) + io.MouseDelta.x / w * fine, true);
    if (py >= 0 && io.MouseDelta.y != 0.0f) setNorm(py, norm(py) + (invertY ? 1.0 : -1.0) * io.MouseDelta.y / h * fine, true);
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    a.doc.endGesture();
    for (int param : {px, py})
      if (param >= 0)
        if (const auto d = describeParam(a.doc.song(), t.pid(param))) setNorm(param, d->toNormalized(d->def), true);
    a.doc.endGesture();
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  // Wheel steps: one undo step per run of steps.
  static std::map<ImGuiID, double> wheelAt;
  auto it = wheelAt.find(gid);
  // (cleanup-079: with `pwShift`, Shift + wheel, or a sideways wheel, steps that parameter instead: the X / Y pads
  // take Y on the wheel and X on Shift + wheel; Shift is then the axis, not the fine step)
  const bool sideways = pwShift >= 0 && (io.MouseWheelH != 0.0f || (io.KeyShift && io.MouseWheel != 0.0f));
  const int wheelParam = sideways ? pwShift : pw;
  const float wheelAmt = !sideways ? io.MouseWheel : io.MouseWheel != 0.0f ? io.MouseWheel : -io.MouseWheelH;
  if (hov && !act && wheelParam >= 0 && wheelAmt != 0.0f) {
    if (it == wheelAt.end()) a.doc.endGesture();
    const auto d = describeParam(a.doc.song(), t.pid(wheelParam));
    const double step = d && d->kind == ParamKind::Choice ? 1.0 / std::max<size_t>(1, d->choices.size() > 1 ? d->choices.size() - 1 : 1)
                                                          : (io.KeyShift && pwShift < 0 ? 0.005 : 0.025);
    setNorm(wheelParam, norm(wheelParam) + wheelAmt * step, true);
    wheelAt[gid] = a.now;
  } else if (it != wheelAt.end() && (!hov || a.now - it->second > 0.4)) {
    a.doc.endGesture();
    wheelAt.erase(it);
  }
  if (hov || act) {
    const std::string r = readout ? readout() : std::string();
    a.setHint(r + "   (" + i18n::tr(pwShift >= 0 ? "drag (Shift: fine), scroll: Y, Shift + scroll: X, double-click: reset"
                                                    : "drag, scroll, Shift: fine, double-click: reset") + ")");
    graphReadout(r);
  }
  return changed;
}

// ---- Shared by the Option A editors (added in the K-401 review: one copy instead of one per editor) ----

// A thin coloured stripe along a card's top edge.
inline void cardStripe(const Canvas& cv, float x, float y, float w, ImU32 col) {
  cv.dl->AddRectFilled(cv.p(x + 1.0f, y + 1.0f), cv.p(x + w - 1.0f, y + 3.5f), theme::withAlpha(col, cv.c.dark ? 0.84f : 0.90f), cv.d(3.0f),
                       ImDrawFlags_RoundCornersTop);
}
// A card with a short stripe inset along its top.
inline void stripeCard(const Canvas& cv, float x, float y, float w, float h, ImU32 col) {
  card(cv, x, y, w, h);
  cv.dl->AddRectFilled(cv.p(x + 2.0f, y + 0.5f), cv.p(x + w - 2.0f, y + 2.4f), theme::withAlpha(col, cv.c.dark ? 0.88f : 0.92f), cv.d(1.5f));
}
// Engraved divider lines (border plus sheen), across and down.
inline void rule(const Canvas& cv, float x, float y, float w) {
  const ImVec2 a = cv.p(x, y), b = cv.p(x + w, y);
  cv.dl->AddLine(a, b, cv.c.cardBorder, 1.0f);
  cv.dl->AddLine(ImVec2(a.x, a.y + 1.0f), ImVec2(b.x, b.y + 1.0f), cv.c.cardSheen, 1.0f);
}
inline void vrule(const Canvas& cv, float x, float y, float h) {
  const ImVec2 a = cv.p(x, y), b = cv.p(x, y + h);
  cv.dl->AddLine(a, b, cv.c.cardBorder, 1.0f);
  cv.dl->AddLine(ImVec2(a.x + 1.0f, a.y), ImVec2(b.x + 1.0f, b.y), cv.c.cardSheen, 1.0f);
}
// A display-only field: a caption on the left, a value on the right, a level bar along the bottom.
inline void infoBar(const Canvas& cv, float x, float y, float w, float h, const char* leftTxt, const char* rightTxt, float frac, ImU32 fillCol,
                    ImU32 valCol, float fontPt = 8.9f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  if (frac > 0.002f) {
    const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f);
    const float bw = std::max(1.0f, bx1 - bx0) * std::clamp(frac, 0.0f, 1.0f);
    cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(2.8f)), ImVec2(bx0 + bw, p1.y - cv.d(1.0f)), theme::withAlpha(fillCol, 0.86f), 1.0f);
  }
  const float fsz = cv.font(fontPt);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(p1.x - cv.d(3.0f), p1.y), true);
  ImGui::PushFont(nullptr, fsz);
  const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.5f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), cv.c.textDim, i18n::tr(leftTxt));
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, fsz);
  const ImVec2 vsz = ui::TextSizeExact(rightTxt);
  const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(1.5f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), valCol, rightTxt);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

// Options of the tinted switches below (set with the chained setters).
struct TintOpts {
  bool dimmed = false;          // the control does not apply now (drawn faded)
  const char* idTag = nullptr;  // an extra ImGui id scope, for a parameter drawn twice
  int idSalt = 0;               // or an id offset
  bool markDev = true;          // the scripted tests find the control here
  ImU32 altLastCol = 0;         // a tint for the last segment
  ImU32 ledCol = 0;             // a toggle's LED colour (0 = the tint)
  TintOpts& dim(bool v) { dimmed = v; return *this; }
  TintOpts& tag(const char* v) { idTag = v; return *this; }
  TintOpts& salt(int v) { idSalt = v; return *this; }
  TintOpts& dev(bool v) { markDev = v; return *this; }
  TintOpts& lastCol(ImU32 v) { altLastCol = v; return *this; }
  TintOpts& led(ImU32 v) { ledCol = v; return *this; }
};

// A segmented choice switch lit in its own tint (one segment per choice, or the first `count`).
inline bool tintSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
                    int count, ImU32 col, float fontPt = 9.3f, const TintOpts& o = TintOpts()) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  const auto& P = theme::pal();
  bool changed = false;
  if (o.idTag) ImGui::PushID(o.idTag);
  ImGui::PushID(param + o.idSalt);
  for (int i = 0; i < n; ++i) {
    const ImU32 base = (o.altLastCol && i == n - 1) ? o.altLastCol : col;
    const ImU32 tc = o.dimmed ? theme::mix(cv.c.textDim, base, 0.42f) : base;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##tseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    pui::paramMenuItem(a, pid, *desc);
    if (o.markDev && i == 0) pui::devItemHere(pid);
    if (on) {
      vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? (o.dimmed ? 0.14f : 0.22f) : (o.dimmed ? 0.09f : 0.16f)),
                theme::mix(P.surface900, tc, cv.c.dark ? (o.dimmed ? 0.08f : 0.14f) : (o.dimmed ? 0.05f : 0.10f)), r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? (o.dimmed ? 0.42f : 0.68f) : (o.dimmed ? 0.48f : 0.80f)), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
    } else {
      vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = labels ? i18n::tr(labels[i]) : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? tc : hov ? cv.c.text : (o.dimmed ? cv.c.textFaint : cv.c.textDim), lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  if (o.idTag) ImGui::PopID();
  return changed;
}

// An on/off toggle with an LED and a title, lit in its own tint. Returns true when clicked.
inline bool tintToggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       ImU32 col, float fontPt = 9.2f, const TintOpts& o = TintOpts()) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  const ImU32 tc = o.dimmed ? theme::mix(cv.c.textDim, col, 0.42f) : col;
  const ImU32 led = o.ledCol ? o.ledCol : tc;
  if (o.idTag) ImGui::PushID(o.idTag);
  ImGui::PushID(param + o.idSalt);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##ttog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  pui::paramMenuItem(a, pid, *desc);
  if (o.markDev) pui::devItemHere(pid);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const float r = cv.d(3.0f);
  const auto& P = theme::pal();
  if (on) {
    vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.22f : 0.16f), theme::mix(P.surface900, tc, cv.c.dark ? 0.14f : 0.10f), r);
    cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
  } else {
    vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
  const float lr = cv.d(2.9f);
  if (on) {
    if (cv.c.dark && !o.dimmed) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(led, 0.26f), 14);
    cv.dl->AddCircleFilled(lc, lr, led, 14);
  } else {
    cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
  }
  const float fsz = cv.font(fontPt);
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - (on ? cv.d(1.5f) : 0.0f));
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), on ? (o.dimmed ? cv.c.textDim : cv.c.textHi) : hov ? cv.c.text : cv.c.textDim,
                 label ? i18n::tr(label) : desc->name.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
  ImGui::PopID();
  if (o.idTag) ImGui::PopID();
  return clicked;
}

// Knob drawn in its role colour: the value arc, the rim when hovered or selected, the pointer while
// dragged and the selected title all use `tint`. `idSalt` separates two knobs of the same parameter.
inline bool tintKnob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float diam, const char* label,
                     float cellW, ImU32 tint, bool selected = false, const std::function<std::string(double)>& fmt = {},
                     int idSalt = 0) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param + idSalt * 1000);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(center.x - r, center.y - r));
  ImGui::InvisibleButton("##tk", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  pui::paramMenuItem(a, pid, *desc);  // automation, MIDI link and macro menu on the knob
  lfoui::knobOverlay(a, pid, center, r, act);
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, v, 150.0f, false);
  lfoui::knobOverlay(a, pid, center, r, act);  // LFO swing/drop/Alt-drag on Kerf knobs
  pui::paramMenuItem(a, pid, *desc);
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  const bool bipolar = desc->min < 0.0 && desc->max > 0.0;

  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + norm * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(diam >= 36.0f ? 2.8f : 2.5f);
  const float rr = r - th * 0.5f;
  const ImU32 vc = tint ? tint : cv.c.hot;
  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.7f)), rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 32);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, center, rr, a0, a1, tv.magnets, vc, norm);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 32);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  const float cr = r * 0.71f;
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 28);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 28);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 28);
  cv.dl->PathArcTo(center, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 16);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, (selected || act || hov) ? vc : cv.c.fieldBorder, 28, 1.0f);
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, (selected || act) ? vc : cv.c.textHi, cv.d(1.9f));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.4f), cv.c.hot, 12);

  const float cw = cv.d(cellW);
  const float lx0 = center.x - cw * 0.5f;
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 3.0f);
  ImGui::PushFont(selected ? app().fontBold : nullptr, cv.font(9.8f));
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(29.0f)), true);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), selected || act ? vc : cv.c.textDim, lbl);
  ImGui::PopFont();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, cv.font(9.6f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), lp.y + cv.d(13.0f)), selected || act ? cv.c.textHi : cv.c.text,
                 vs.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  ImGui::PopID();
  return changed;
}

// Display-only read-out field: label at the left (cut with an ellipsis when it would meet the value),
// value at the right, a thin bar along the bottom from f0 to f1 (0..1) in `barCol` (none when 0). The value
// is drawn in `valCol`, else `barCol`, else the text colour; `dimmed` greys the field for an idle section.
inline void readoutSpan(const Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, float f0, float f1,
                        ImU32 barCol, ImU32 valCol = 0, bool dimmed = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  const ImU32 bc = dimmed && barCol ? theme::mix(cv.c.textFaint, barCol, 0.38f) : barCol;
  const float u0 = std::clamp(std::min(f0, f1), 0.0f, 1.0f), u1 = std::clamp(std::max(f0, f1), 0.0f, 1.0f);
  if (bc && u1 - u0 > 0.002f) {
    const float bx0 = p0.x + cv.d(2.0f), bw = std::max(1.0f, p1.x - cv.d(2.0f) - bx0);
    cv.dl->AddRectFilled(ImVec2(bx0 + bw * u0, p1.y - cv.d(3.0f)), ImVec2(bx0 + bw * u1, p1.y - cv.d(1.0f)), theme::withAlpha(bc, 0.85f), 1.0f);
  }
  const float fsz = cv.font(9.4f);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(app().fontMono, fsz);
  const ImVec2 vsz = ui::TextSizeExact(value);
  const float vy = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(2.0f));
  const float vx = p1.x - cv.d(7.0f) - vsz.x;
  const ImU32 vc = dimmed ? cv.c.textDim : valCol ? valCol : bc ? bc : cv.c.text;
  cv.dl->AddText(ImVec2(vx, vy), vc, value);
  ImGui::PopFont();
  if (label && *label) {
    ImGui::PushFont(nullptr, fsz);
    const float ly = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y - cv.d(2.0f));
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(7.0f), ly), std::max(0.0f, vx - p0.x - cv.d(15.0f)),
                        dimmed ? cv.c.textFaint : cv.c.textDim, i18n::tr(label));
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
}

// The same field with the bar filled from the left to `fill` (from the centre when `bipolar`).
inline void readout(const Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, float fill, ImU32 barCol,
                    bool bipolar = false, ImU32 valCol = 0, bool dimmed = false) {
  readoutSpan(cv, x, y, w, h, label, value, bipolar ? 0.5f : 0.0f, fill, barCol, valCol, dimmed);
}

// A section inside a card: a slightly recessed panel, with an optional coloured top edge.
inline void subCard(const Canvas& cv, float x, float y, float w, float h, ImU32 topAccent = 0) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.dark ? theme::mix(cv.c.stageBg, cv.c.cardBot, 0.55f) : theme::mix(cv.c.stageBg, cv.c.cardTop, 0.55f), r);
  if (topAccent) cardStripe(cv, x, y, w, topAccent);
  cv.dl->AddRect(p0, p1, cv.c.cardBorder, r, 0, 1.0f);
  audit::frame(p0, p1, "section");
}

// One legend entry for a graph: a short line sample in the curve's own colour (dashed when the curve
// is), then its name in the current font. Returns the x where the next entry can start (one 10 px gap on).
inline float legendItem(const Canvas& cv, ImVec2 at, ImU32 col, bool dashed, const char* text, ImU32 textCol) {
  const float h = ImGui::GetFontSize();
  const float ly = std::round(at.y + h * 0.5f) + 0.5f, sw = cv.d(14.0f);
  if (dashed) dashedLine(cv.dl, ImVec2(at.x, ly), ImVec2(at.x + sw, ly), col, cv.d(3.0f), cv.d(2.0f), cv.d(1.5f));
  else cv.dl->AddLine(ImVec2(at.x, ly), ImVec2(at.x + sw, ly), col, cv.d(2.0f));
  const float tx = at.x + sw + cv.d(4.0f);
  cv.dl->AddText(ImVec2(tx, at.y), textCol, text);
  return tx + ui::TextSizeExact(text).x + cv.d(10.0f);
}

// ---- Added for the batch 11 editors (page tabs and plain buttons that are not parameters) ----

// Width of one page tab for `label` (K-451 page tab standard: 12 px side padding, 26 px tall;
// compact sub-tabs: 10 px padding, 22 px tall).
inline float pageTabWidth(const Canvas& cv, const char* label, bool compact = false) {
  ImGui::PushFont(app().fontBold, cv.font(compact ? 12.0f : 13.0f));
  const float w = ui::TextSizeExact(label).x / std::max(0.01f, cv.s);
  ImGui::PopFont();
  return std::ceil(w) + (compact ? 20.0f : 24.0f);
}

// The plugin's own pages (K-451 standard, level 2; `compact` for level 3 sub-tabs): no fill when not
// selected, the selected one on a raised face with a 2 px bar in the plugin's family colour. Page
// choice is view state (never a parameter, never undone, never synced): the caller keeps `*index`.
// `id` keeps each row's buttons apart from any other button with the same text. When `w` > 0 every
// tab gets the same width (w - gaps) / count. Returns true when the page changed.
inline bool pageTabs(const Canvas& cv, const char* id, const char* const* labels, int count, int* index, ImU32 family, float x, float y,
                     bool compact = false, float w = 0.0f, const char* const* hints = nullptr) {
  const auto& P = theme::pal();
  const float h = compact ? 22.0f : 26.0f, gap = 8.0f;
  const float fpt = compact ? 12.0f : 13.0f;
  const float even = w > 0.0f ? (w - gap * static_cast<float>(count - 1)) / static_cast<float>(count) : 0.0f;
  bool changed = false;
  ImGui::PushID(id);
  float cx = x;
  for (int i = 0; i < count; ++i) {
    const float tw = even > 0.0f ? even : pageTabWidth(cv, labels[i], compact);
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + tw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##ptab", ImVec2(p1.x - p0.x, p1.y - p0.y)) && *index != i) {
      *index = i;
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), sel = *index == i;
    const float r = cv.d(theme::kRadius);
    if (sel) {
      cv.dl->AddRectFilled(p0, p1, P.dark ? P.surface800 : theme::mix(P.surface800, P.paper, 0.6f), r);
      cv.dl->AddRect(p0, p1, P.line, r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(1.0f), p1.y - cv.d(2.0f)), ImVec2(p1.x - cv.d(1.0f), p1.y), family, cv.d(1.0f));
    } else if (hov) {
      cv.dl->AddRectFilled(p0, p1, theme::mix(P.surface900, P.surface800, 0.5f), r);
    }
    ImGui::PushFont(app().fontBold, cv.font(fpt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), p0, ImVec2(p1.x, p1.y - (sel ? cv.d(1.0f) : 0.0f)), sel || hov ? P.text : P.textDim,
                      labels[i]);
    ImGui::PopFont();
    if (hov && hints && hints[i]) app().setHint(hints[i]);
    ImGui::PopID();
    cx += tw + gap;
  }
  ImGui::PopID();
  return changed;
}

// A plain push button that is not a parameter (load, clear, reset, previous / next): raised face,
// lit face while `on`. Returns true when clicked. `id` must be unique in the editor.
inline bool button(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on = false,
                   const char* hint = nullptr, float fontPt = 10.0f, bool enabled = true) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && enabled;
  const bool hov = ImGui::IsItemHovered() && enabled;
  segFace(cv, p0, p1, on, hov, label, std::max(9.0f, fontPt));
  if (!enabled) cv.dl->AddRectFilled(p0, p1, theme::withAlpha(cv.c.stageBg, 0.45f), cv.d(3.0f));
  if (hov && hint) app().setHint(hint);
  return clicked;
}

// Computes live peak dB from a ScopeTap (UI thread only; lock-free read).
inline float tapPeakDb(const ScopeTap* tap) {
  if (!tap) return -120.0f;
  float buf[256];
  if (!tap->read(buf, 256)) return -120.0f;
  float pk = 0.0f;
  for (float v : buf) pk = std::max(pk, std::fabs(v));
  return pk > 1e-6f ? 20.0f * std::log10(pk) : -120.0f;
}

// ---- Large-type faces (c080: the Tracer and Graticule editors) ----
// The same machined knob, raised switches and dark fields as above, at the flagship editors' type
// sizes (labels 11.5 px, values 11 px, card titles 13 px at design size) and on one control height.
// A control can be `dead` (an older engine has no use for it): it stays bound to its parameter, is
// drawn under a faded cover and takes no input (ImGui's disabled state), as the editors did before.
// Geometry trace for alignment checks: with GRIDLINE_EDITOR_GEO set, every rect placed here prints
// "editorgeo <kind> <name> x0 y0 x1 y1" (design px from the canvas origin) on stderr.
namespace lg {

constexpr float kCtl = 26;     // every button / switch / field row
constexpr float kM = 14;       // outer margin
constexpr float kGap = 10;     // between cards
constexpr float kPad = 12;     // inside a card
constexpr float kTitleH = 34;  // card title row (controls start below it)
constexpr float kFTitle = 13.0f, kFLabel = 11.5f, kFValue = 11.0f, kFBody = 11.5f, kFCap = 10.0f;

inline bool tracing() {
  static const bool on = std::getenv("GRIDLINE_EDITOR_GEO") != nullptr;
  return on;
}
// One rect of the layout, in design px from the canvas origin (only while tracing).
inline void geo(const char* kind, const char* name, float x, float y, float w, float h) {
  if (tracing()) std::fprintf(stderr, "editorgeo %s %s %.1f %.1f %.1f %.1f\n", kind, name, x, y, x + w, y + h);
}
// The canvas itself (and its screen rect, for cropping shots), once per frame while tracing.
inline void traceCanvas(const Canvas& cv) {
  if (!tracing()) return;
  const ImVec2 p1 = cv.p(cv.w, cv.h);
  std::fprintf(stderr, "editorrect %.0f %.0f %.0f %.0f\n", cv.o.x, cv.o.y, p1.x, p1.y);
  geo("canvas", "canvas", 0, 0, cv.w, cv.h);
}

inline std::string upper(const char* s) {
  std::string u = s ? s : "";
  for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return u;
}
inline void text(const Canvas& cv, ImFont* f, float pt, float x, float y, ImU32 col, const char* s) {
  ImGui::PushFont(f, cv.font(pt));
  cv.dl->AddText(cv.p(x, y), col, s);
  ImGui::PopFont();
}
inline float textW(const Canvas& cv, ImFont* f, float pt, const char* s) {
  ImGui::PushFont(f, cv.font(pt));
  const float w = ui::TextSizeExact(s).x / std::max(0.01f, cv.s);
  ImGui::PopFont();
  return w;
}
inline void textRight(const Canvas& cv, ImFont* f, float pt, float xr, float y, ImU32 col, const char* s) {
  text(cv, f, pt, xr - textW(cv, f, pt, s), y, col, s);
}

// A card with a title row: a lit dot in the section's tint, the title, an optional right-aligned note.
inline void card(const Canvas& cv, const char* name, float x, float y, float w, float h, const char* title = nullptr, ImU32 tint = 0,
                 const char* note = nullptr, bool lit = true) {
  dusk::card(cv, x, y, w, h);
  geo("card", name, x, y, w, h);
  if (!title || !*title) return;
  float tx = x + kPad;
  if (tint) {
    const ImVec2 c = cv.p(x + kPad + 3.5f, y + 17.0f);
    if (lit) {
      if (cv.c.dark) cv.dl->AddCircleFilled(c, cv.d(5.5f), theme::withAlpha(tint, 0.22f), 16);
      cv.dl->AddCircleFilled(c, cv.d(3.2f), tint, 16);
    } else {
      cv.dl->AddCircle(c, cv.d(3.2f), cv.c.textFaint, 16, 1.0f);
    }
    tx += 13.0f;
  }
  ImGui::PushFont(app().fontBold, cv.font(kFTitle));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFTitle), cv.p(0, y + 6.0f).y, cv.d(22.0f));
  cv.dl->AddText(ImVec2(cv.p(tx, 0).x, ty), lit ? cv.c.textHi : cv.c.textDim, i18n::tr(title));
  ImGui::PopFont();
  if (note && *note) {
    ImGui::PushFont(app().fontMono, cv.font(kFValue));
    const float ny = theme::textTop(ImGui::GetFont(), cv.font(kFValue), cv.p(0, y + 6.0f).y, cv.d(22.0f));
    const float nw = ui::TextSizeExact(note).x;
    cv.dl->AddText(ImVec2(cv.p(x + w - kPad, 0).x - nw, ny), cv.c.textDim, note);
    ImGui::PopFont();
  }
}

// A caption heading a row of controls (a slim card's title): lit dot and bold title on the row's centre line.
inline void rowCaption(const Canvas& cv, float x, float y, float h, const char* title, ImU32 tint) {
  const ImVec2 c = cv.p(x + 3.5f, y + h * 0.5f);
  if (cv.c.dark) cv.dl->AddCircleFilled(c, cv.d(5.5f), theme::withAlpha(tint, 0.22f), 16);
  cv.dl->AddCircleFilled(c, cv.d(3.2f), tint, 16);
  ImGui::PushFont(app().fontBold, cv.font(kFTitle));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFTitle), cv.p(0, y).y, cv.d(h));
  cv.dl->AddText(ImVec2(cv.p(x + 13.0f, 0).x, ty), cv.c.textHi, i18n::tr(title));
  ImGui::PopFont();
}

// Faded cover over a control the state's engine has no use for.
inline void dimCover(const Canvas& cv, float x, float y, float w, float h) {
  cv.dl->AddRectFilled(cv.p(x - 2, y - 2), cv.p(x + w + 2, y + h + 2), theme::withAlpha(cv.c.cardBot, 0.70f), cv.d(4.0f));
}

// Rotary knob with the larger type: label 11.5 px under the knob, the value 11 px mono under the label.
// Cell: diam + 34 px tall (diam + 20 when `fmt` returns an empty value), cellW wide, centred on cx.
inline bool knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, float diam, const char* label, float cellW,
                 ImU32 tint = 0, const std::function<std::string(double)>& fmt = {}, bool dead = false, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param + 7919);
  if (dead) ImGui::BeginDisabled();
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(center.x - r, center.y - r));
  ImGui::InvisibleButton("##lgk", ImVec2(r * 2.0f, r * 2.0f));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = !dead && pui::dragParamItem(a, pid, *desc, v, 150.0f, false);
  if (dead) ImGui::EndDisabled();
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(tv.pos(*desc, disp), 0.0, 1.0));
  const bool bipolar = desc->min < 0.0 && desc->max > 0.0;
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + norm * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(diam >= 60.0f ? 4.0f : diam >= 42.0f ? 3.2f : 2.6f);
  const float rr = r - th * 0.5f;
  const ImU32 vc = tint ? tint : cv.c.hot;
  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.7f)), rr, a0, a1, 40);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 40);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (!tv.magnets.empty()) pui::magnetTicks(cv.dl, center, rr, a0, a1, tv.magnets, vc, norm);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(center, rr, std::min(from, an), std::max(from, an), 40);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(center.x + std::cos(an) * rr, center.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  const float cr = r * (diam >= 60.0f ? 0.74f : 0.71f);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 36);
  cv.dl->AddCircleFilled(center, cr, cv.c.knobCapBot, 36);
  cv.dl->AddCircleFilled(ImVec2(center.x, center.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 36);
  cv.dl->PathArcTo(center, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 20);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(center, cr, (act || hov) ? vc : cv.c.fieldBorder, 36, 1.0f);
  const ImVec2 pt0(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f);
  const ImVec2 pt1(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f);
  cv.dl->AddLine(pt0, pt1, act ? vc : cv.c.textHi, cv.d(diam >= 60.0f ? 2.6f : 2.0f));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(ImVec2(center.x + r * 0.78f, center.y - r * 0.78f), cv.d(2.4f), cv.c.hot, 12);
  const float cw = cv.d(cellW), lx0 = center.x - cw * 0.5f;
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 4.0f);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(31.0f)), true);
  ImGui::PushFont(nullptr, cv.font(kFLabel));
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(std::round(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f)), lp.y), act ? vc : cv.c.textDim, lbl);
  ImGui::PopFont();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(std::round(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f)), lp.y + cv.d(15.0f)), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  const float cellH = vs.empty() ? diam + 20.0f : diam + 34.0f;
  if (dead) dimCover(cv, cx - cellW * 0.5f, y, cellW, cellH);
  geo("knob", gname ? gname : (label ? label : "knob"), cx - diam * 0.5f, y, diam, diam);
  geo("cell", gname ? gname : (label ? label : "knob"), cx - cellW * 0.5f, y, cellW, cellH);
  return changed;
}

// Face of a button or segment: raised, or lit in `tint` when on.
inline void face(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, ImU32 tint) {
  const float r = cv.d(4.0f);
  const auto& P = theme::pal();
  if (on) {
    const ImU32 tc = tint ? tint : cv.c.hot;
    vgradRect(cv.dl, p0, p1, theme::mix(P.surface800, tc, cv.c.dark ? 0.22f : 0.16f), theme::mix(P.surface900, tc, cv.c.dark ? 0.14f : 0.10f), r);
    cv.dl->AddRect(p0, p1, theme::withAlpha(tc, cv.c.dark ? 0.68f : 0.80f), r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(5.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(5.0f), p1.y - cv.d(1.0f)), tc, 1.0f);
  } else {
    vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
}
inline void faceLabel(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, ImU32 tint, const char* s, float pt = kFBody) {
  const ImU32 tc = tint ? tint : cv.c.hot;
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, on ? tc : hov ? cv.c.text : cv.c.textDim, s);  // lit or not: one baseline
  ImGui::PopFont();
}

// One segment of a choice switch over `param` at index `i` of `n` (`raw`: the parameter is a 0..1 value
// read as round(v * (n - 1)), the stereo reference engine's normalised choices). Returns true when chosen.
inline bool segment(App& a, const PluginTarget& t, const Canvas& cv, int param, int i, int n, int cur, float x, float y, float w, float h,
                    const char* label, bool raw, ImU32 tint, const char* gname, float pt = kFBody) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::PushID(i);
  ImGui::SetCursorScreenPos(p0);
  bool changed = false;
  if (ImGui::InvisibleButton("##lgs", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
    a.doc.setParam(pid, raw ? (n > 1 ? static_cast<double>(i) / (n - 1) : 0.0) : static_cast<double>(i), false);
    changed = true;
  }
  const bool hov = ImGui::IsItemHovered();
  if (i == 0) pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  face(cv, p0, p1, i == cur, hov, tint);
  faceLabel(cv, p0, p1, i == cur, hov, tint, i18n::tr(label), pt);
  if (hov) a.setHint(desc->name + ": " + i18n::tr(label));
  ImGui::PopID();
  geo("btn", gname ? gname : "seg", x, y, w, h);
  return changed;
}
// The current index of a choice parameter (see segment()).
inline int choiceOf(App& a, const PluginTarget& t, int param, int n, bool raw) {
  const double v = getParam(a.doc.song(), t.pid(param)).value_or(0.0);
  return std::clamp(static_cast<int>(std::lround(raw ? v * (n - 1) : v)), 0, std::max(0, n - 1));
}
// A choice switch: `n` equal segments in one row, 4 px apart.
inline bool seg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int n,
                bool raw = false, ImU32 tint = 0, bool dead = false, const char* gname = nullptr, float pt = kFBody) {
  if (n <= 0 || !describeParam(a.doc.song(), t.pid(param))) return false;
  const int cur = choiceOf(a, t, param, n, raw);
  bool changed = false;
  ImGui::PushID(param + 104729);
  if (dead) ImGui::BeginDisabled();
  const float gap = 4.0f, cw = (w - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
  for (int i = 0; i < n; ++i) changed |= segment(a, t, cv, param, i, n, cur, x + (cw + gap) * static_cast<float>(i), y, cw, h, labels[i], raw, tint, gname, pt);
  if (dead) ImGui::EndDisabled();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  return changed;
}

// On / off switch with an LED (on at >= 0.5; writes 0 / 1).
inline bool toggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 tint = 0,
                   bool dead = false, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param + 15485863);
  if (dead) ImGui::BeginDisabled();
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##lgt", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  if (dead) ImGui::EndDisabled();
  const ImU32 tc = tint ? tint : cv.c.led;
  face(cv, p0, p1, on, hov, tint ? tint : cv.c.hot);
  const ImVec2 lc(p0.x + cv.d(12.0f), (p0.y + p1.y) * 0.5f);
  if (on) {
    if (cv.c.dark) cv.dl->AddCircleFilled(lc, cv.d(6.0f), theme::withAlpha(tc, 0.25f), 14);
    cv.dl->AddCircleFilled(lc, cv.d(3.2f), tc, 14);
  } else {
    cv.dl->AddCircleFilled(lc, cv.d(3.2f), cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, cv.d(3.2f), cv.c.textFaint, 14, 1.0f);
  }
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(20.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(22.0f), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, label ? i18n::tr(label) : desc->name.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (hov) a.setHint(desc->name + ": " + (on ? "on" : "off") + "   (click to switch)");
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  geo("btn", gname ? gname : (label ? label : "toggle"), x, y, w, h);
  return clicked && !dead;
}

// A plain push button that is not a parameter.
inline bool button(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on = false, const char* hint = nullptr,
                   ImU32 tint = 0) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const bool hov = ImGui::IsItemHovered();
  face(cv, p0, p1, on, hov, tint);
  faceLabel(cv, p0, p1, on, hov, tint, i18n::tr(label));
  if (hov && hint) app().setHint(i18n::tr(hint));
  geo("btn", label, x, y, w, h);
  return clicked;
}

// A value field (dark, mono text centred; a chevron when it opens a menu). Returns true when clicked.
inline bool field(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* value, bool chevron, ImU32 col = 0,
                  const char* hint = nullptr, float pt = 12.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered() && chevron;
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float right = chevron ? p1.x - cv.d(18.0f) : p1.x;
  if (chevron) chevronDown(cv.dl, ImVec2(p1.x - cv.d(11.0f), (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  ImGui::PushFont(app().fontMonoBold, cv.font(pt));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), ImVec2(p0.x + (chevron ? cv.d(6.0f) : 0.0f), p0.y), ImVec2(right, p1.y), col ? col : cv.c.textHi, value);
  ImGui::PopFont();
  if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
  geo("btn", id, x, y, w, h);
  return clicked;
}

// A parameter as a horizontal value bar: label left, value right, a level line along the bottom.
inline bool valueBar(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 tint = 0,
                     const std::function<std::string(double)>& fmt = {}, bool dead = false) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param + 32452843);
  if (dead) ImGui::BeginDisabled();
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##lgv", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = !dead && pui::dragParamTrack(a, pid, *desc, v, p0.x, p1.x - p0.x, true);
  if (dead) ImGui::EndDisabled();
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const ImU32 fc = tint ? tint : cv.c.hot;
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, r);
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float bx0 = p0.x + cv.d(2.0f), bw = std::max(1.0f, p1.x - cv.d(2.0f) - bx0);
  const float z = bip ? bx0 + bw * static_cast<float>(desc->toNormalized(0.0)) : bx0, vx = bx0 + bw * norm;
  cv.dl->AddRectFilled(ImVec2(std::min(z, vx), p0.y + cv.d(2.0f)), ImVec2(std::max(z, vx), p1.y - cv.d(2.0f)), theme::withAlpha(fc, cv.c.dark ? 0.13f : 0.16f), cv.d(2.5f));
  cv.dl->AddRectFilled(ImVec2(std::min(z, vx), p1.y - cv.d(3.0f)), ImVec2(std::max(z, vx) + 1.0f, p1.y - cv.d(1.0f)), fc, 1.0f);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ly), cv.c.textDim, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(kFValue), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(p1.x - cv.d(9.0f) - vsz.x, vy), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  geo("btn", lbl, x, y, w, h);
  return changed;
}

// A choice parameter as a drop-down field (label left, value right, chevron; scroll steps through it).
inline bool combo(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param + 49979687);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##lgc", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##lgc_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) a.doc.setParam(pid, static_cast<double>(next), false), changed = true;
  }
  if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(cur)] + "   (click or scroll to change)");
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(chevX - cv.d(6.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  if (label && *label) cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ty), cv.c.textDim, i18n::tr(label));
  ImGui::PopFont();
  const char* cs = desc->choices[static_cast<size_t>(cur)].c_str();
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(cs);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(kFValue), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(label && *label ? chevX - cv.d(10.0f) - vsz.x : p0.x + cv.d(9.0f), vy), cv.c.textHi, cs);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (ImGui::BeginPopup("##lgc_pop")) {
    for (int i = 0; i < n; ++i)
      if (ImGui::Selectable(desc->choices[static_cast<size_t>(i)].c_str(), i == cur)) a.doc.setParam(pid, static_cast<double>(i), false), changed = true;
    ImGui::EndPopup();
  }
  ImGui::PopID();
  geo("btn", label ? label : "combo", x, y, w, h);
  return changed;
}

// ---- Added for the round 21 effect editors (Pinch, Reverb, Hit Repeater, Stereo Matrix, Band Splitter) ----

// A parameter as a vertical fader: the value (11 px mono) over the track, the label (11.5 px) under it. The
// track is a recessed slot filled from the bottom (bipolar: from the centre) in `tint`, with a raised cap at
// the value. Drag keeps the cap under the pointer (Shift fine), wheel steps, double-click resets, right-click
// opens the parameter menu (pui::dragParamTrack). Cell: w wide, h tall from y (value row 18, label row 22).
inline bool levelFader(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 tint = 0,
                  const std::function<std::string(double)>& fmt = {}, bool dead = false, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double v = *cur;
  const double shown = pui::shownValue(a, pid, v);
  ImGui::PushID(param + 86028121);
  if (dead) ImGui::BeginDisabled();
  constexpr float kCapH = 10.0f;
  const float ty0 = y + 18.0f + kCapH * 0.5f, ty1 = y + h - 22.0f - kCapH * 0.5f;  // the cap's centre: ty1 (min) .. ty0 (max)
  const float cx = x + w * 0.5f;
  const ImVec2 hit0 = cv.p(cx - 14.0f, ty0 - kCapH * 0.5f), hit1 = cv.p(cx + 14.0f, ty1 + kCapH * 0.5f);
  ImGui::SetCursorScreenPos(hit0);
  ImGui::InvisibleButton("##lgf", ImVec2(std::max(1.0f, hit1.x - hit0.x), std::max(1.0f, hit1.y - hit0.y)));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImVec2 t0 = cv.p(0, ty0), t1 = cv.p(0, ty1);
  const bool changed = !dead && pui::dragParamTrack(a, pid, *desc, v, t0.y, t1.y - t0.y, false);
  if (dead) ImGui::EndDisabled();
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(pui::knobTravel(a, pid, *desc).pos(*desc, disp), 0.0, 1.0));
  const ImU32 fc = tint ? tint : cv.c.hot;
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const ImVec2 s0 = cv.p(cx - 3.0f, ty0 - kCapH * 0.5f), s1 = cv.p(cx + 3.0f, ty1 + kCapH * 0.5f);
  cv.dl->AddRectFilled(s0, s1, cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(s0, s1, cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
  const float yv = ty1 - (ty1 - ty0) * norm;
  const float yz = bip ? ty1 - (ty1 - ty0) * static_cast<float>(desc->toNormalized(0.0)) : ty1 + kCapH * 0.5f - 1.0f;
  if (std::fabs(yz - yv) > 0.5f) cv.dl->AddRectFilled(cv.p(cx - 2.0f, std::min(yz, yv)), cv.p(cx + 2.0f, std::max(yz, yv)), fc, cv.d(2.0f));
  if (bip) cv.dl->AddLine(cv.p(cx - 9.0f, yz), cv.p(cx - 5.0f, yz), cv.c.textFaint, 1.0f);
  const ImVec2 c0 = cv.p(cx - 11.0f, yv - kCapH * 0.5f), c1 = cv.p(cx + 11.0f, yv + kCapH * 0.5f);
  vgradRect(cv.dl, c0, c1, hov || act ? theme::mix(cv.c.raisedTop, cv.c.text, 0.10f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(2.5f));
  cv.dl->AddRect(c0, c1, act || hov ? fc : cv.c.raisedBorder, cv.d(2.5f), 0, 1.0f);
  cv.dl->AddLine(cv.p(cx - 6.0f, yv), cv.p(cx + 6.0f, yv), act ? fc : cv.c.textHi, cv.d(1.5f));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(cv.p(cx + 9.0f, ty0 - kCapH * 0.5f - 3.0f), cv.d(2.4f), cv.c.hot, 12);
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(cv.p(x, y), cv.p(x + w, y + h), true);
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(std::round(cv.p(cx, 0).x - vsz.x * 0.5f), cv.p(0, y).y), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  ImGui::PushFont(nullptr, cv.font(kFLabel));
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(std::round(cv.p(cx, 0).x - lsz.x * 0.5f), cv.p(0, y + h - 16.0f).y), act ? fc : cv.c.textDim, lbl);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  geo("fader", gname ? gname : (label ? label : "fader"), x, y, w, h);
  return changed;
}

// A momentary button over a 0 / 1 parameter whose engine acts on the rising edge (a retrigger, a clear): the
// press writes 1, the release writes 0, both in the press's pointer gesture (one undo step). Lit while held.
// Right-click opens the parameter menu. Returns true on the press.
inline bool momentaryButton(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 tint = 0,
                      const char* hint = nullptr, const char* gname = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param + 67867967);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##lgm", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  bool fired = false;
  if (ImGui::IsItemActivated()) {
    if (on) a.doc.setParam(pid, 0.0, true);  // a value left at 1 (a menu or an old state): an edge again
    a.doc.setParam(pid, 1.0, true), fired = true;
  }
  if (ImGui::IsItemDeactivated()) {
    a.doc.setParam(pid, 0.0, true);
    a.doc.endGesture();
  }
  face(cv, p0, p1, act || on, hov, tint);
  faceLabel(cv, p0, p1, act || on, hov, tint, i18n::tr(label));
  if (hov) a.setHint(std::string(i18n::tr(label)) + (hint ? std::string("  \xC2\xB7  ") + i18n::tr(hint) : std::string()) + "   (click \xC2\xB7 right-click for menu)");
  ImGui::PopID();
  geo("btn", gname ? gname : label, x, y, w, h);
  return fired;
}

// A whole-number parameter as a picker field (a route number, a mixer track): label left, the value's text
// right (`text` of the value), a chevron. Click opens a list of `count` values from `first`, the wheel steps by
// one, right-click opens the parameter menu (type a value for any other number). One undo step per pick.
inline bool routeField(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                     const std::function<std::string(int)>& text, int first, int count, const char* hint = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const int cur = static_cast<int>(std::lround(getParam(s, pid).value_or(desc->def)));
  bool changed = false;
  ImGui::PushID(param + 15487469);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##lgi", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) ImGui::OpenPopup("##lgi_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const double nv = std::clamp(static_cast<double>(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1)), desc->min, desc->max);
    if (static_cast<int>(nv) != cur) a.doc.setParam(pid, nv, false), changed = true;
  }
  const std::string vs = text(cur);
  if (hov) a.setHint(desc->name + ": " + vs + (hint ? std::string("  \xC2\xB7  ") + i18n::tr(hint) : std::string()) + "   (click to pick \xC2\xB7 scroll \xC2\xB7 right-click to type)");
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(chevX - cv.d(6.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  if (label && *label) cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ty), cv.c.textDim, i18n::tr(label));
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(kFValue), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(label && *label ? chevX - cv.d(10.0f) - vsz.x : p0.x + cv.d(9.0f), vy), cv.c.textHi, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (ImGui::BeginPopup("##lgi_pop")) {
    for (int i = first; i < first + count && i <= static_cast<int>(desc->max); ++i)
      if (ImGui::Selectable(text(i).c_str(), i == cur) && i != cur) a.doc.setParam(pid, static_cast<double>(i), false), changed = true;
    ImGui::EndPopup();
  }
  ImGui::PopID();
  geo("btn", label ? label : "field", x, y, w, h);
  return changed;
}

}  // namespace lg

}  // namespace gl::dusk
