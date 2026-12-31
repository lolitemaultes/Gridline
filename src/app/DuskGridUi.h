// Gridline — Dusk Grid Visual-First vector UI kit (K-401 Option B).
// Theme-compliant: every colour derives from theme::pal() and theme::litRole(theme::role::k*)
// with zero hard-coded light/neutral literals, so editors stay crisp in Studio Dark,
// Studio Light, Night, and Tinted themes.
#pragma once
#include "A11yGraphUi.h"  // K-475
#include "A11yTree.h"  // K-475 A8b
#include "ButtonFace.h"
#include "ColourKeep.h"  // K-598
#include "OnOffPair.h"
#include "PairWidth.h"
#include "ToggleLog.h"
#include "GraphPoint.h"
#include "LayoutAudit.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "GsfLive.h"
#include "../core/GsfPath.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Params.h"
#include "App.h"
#include "LayoutAudit.h"
#include "PluginSkin.h"
#include "PluginUI.h"
#include "PlotLine.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl::dusk {

struct Palette {
  bool dark = true;
  ImU32 stageBg = 0, stageBorder = 0;
  ImU32 cardTop = 0, cardBot = 0, cardBorder = 0, cardSelBorder = 0, cardSheen = 0;
  ImU32 wellBg = 0, wellBorder = 0;
  ImU32 meterWell = 0;  // K-518: an empty level meter's slot (Dark: the field; Light: a recessed well, not a white slab)
  ImU32 fieldBg = 0, fieldBorder = 0;
  ImU32 raisedTop = 0, raisedBot = 0, raisedBorder = 0;
  ImU32 onTop = 0, onBot = 0, onBorder = 0;
  ImU32 hot = 0, accent = 0, led = 0, mod = 0, danger = 0;
  ImU32 textHi = 0, text = 0, textDim = 0, textFaint = 0;
  // K-491: button labels. hotText: a lit label (the lit colour, moved only as far as needed to read at AA on a lit
  // face and in a field, whatever lit colour the theme has); textOff: an enabled button's label at rest (AA on a
  // raised face: off is not disabled).
  ImU32 hotText = 0, textOff = 0;
  ImU32 knobRail = 0, knobCapTop = 0, knobCapBot = 0, knobShadow = 0;
  ImU32 gridLine = 0, gridSub = 0;
  ImU32 meterLow = 0, meterMid = 0, meterHigh = 0;
};

// K-492: a face is kept dark enough (light enough, on light faces) for its text side to read on it at AA: a theme's
// brightness and a light lit colour could make lit faces mid-grey, where neither white nor the text reached 4.5:1.
inline ImU32 clearFace(bool dark, ImU32 f) {
  const ImU32 side = dark ? IM_COL32_WHITE : IM_COL32_BLACK, back = dark ? IM_COL32_BLACK : IM_COL32_WHITE;
  for (int i = 0; i < 40 && theme::contrastRatio(side, f | IM_COL32_A_MASK) < 4.8f; ++i) f = theme::mix(f, back, 0.05f);
  return f;
}

// The lit face of a raised button in lit colour `lc` (top and bottom stops of its gradient), cleared for its text.
inline ImU32 litFaceOf(const Palette& c, ImU32 lc, bool top) {
  return clearFace(c.dark, theme::mix(top ? c.raisedTop : c.raisedBot, lc, c.dark ? (top ? 0.20f : 0.12f) : (top ? 0.14f : 0.08f)));
}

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
  // (K-492: the faces text sits on are cleared for it, below)
  c.onBorder = theme::withAlpha(P.hot, P.dark ? 0.68f : 0.80f);
  c.hot = P.hot;
  c.accent = P.accent;
  c.led = P.led;
  c.mod = theme::litRole(theme::role::kPaint);
  c.danger = P.danger;
  // K-492: the editors' text reads at AA (4.5:1) on every face it is drawn on (stage, cards, buttons, fields,
  // wells), whatever the theme and its tweaks: each colour moves only as far as it must (captions on the cards were
  // 3.8:1 even in the stock theme). Faint text is a disabled control's: quieter, at 3:1.
  for (ImU32* f : {&c.stageBg, &c.cardTop, &c.cardBot, &c.raisedTop, &c.raisedBot, &c.fieldBg, &c.wellBg, &c.onTop, &c.onBot}) *f = clearFace(P.dark, *f);
  const ImU32 faces[] = {c.stageBg, c.cardTop, c.cardBot, c.raisedTop, c.raisedBot, c.fieldBg, c.wellBg};
  auto aa = [&](ImU32 col) { return theme::readableOnEach(col, {faces[0], faces[1], faces[2], faces[3], faces[4], faces[5], faces[6]}); };
  c.textHi = aa(P.dark ? P.paper : P.text);
  c.text = aa(P.text);
  c.textDim = aa(P.textDim);
  c.textFaint = theme::readableOnEach(P.textFaint, {faces[0], faces[1], faces[2], faces[3], faces[4], faces[5], faces[6]}, 3.0f);  // quiet, never lost
  {  // K-492: on every face a lit word sits on: lit button faces (both stops), lit segments, fields
    c.hotText = theme::readableOnEach(P.hot, {litFaceOf(c, P.hot, true), litFaceOf(c, P.hot, false), c.onTop, c.onBot, c.fieldBg});
  }
  c.textOff = theme::readableOn(theme::readableOn(P.textDim, c.raisedTop), c.raisedBot);
  // K-518: in Light the field is near white, so a field rail vanished on the cards (1.05:1); there the rail
  // takes the skins' Light rail, moved only as far as it must to read at 2.8:1 on the cards and the stage. Dark is unchanged.
  c.knobRail = P.dark ? P.field : theme::readableOnEach(theme::mix(P.textFaint, P.surface600, 0.12f), {c.cardTop, c.cardBot, c.stageBg}, 2.8f);
  c.meterWell = P.dark ? c.fieldBg : theme::mix(c.wellBg, P.textFaint, 0.25f);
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
  theme::quietInk(cv.c.textFaint);  // K-492: its disabled words stay quiet (3:1) in the Light text pass and the ink audit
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
  ui::pairs::card(p0, p1);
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
    ui::plotLine(dl, pts, n, theme::withAlpha(col, 0.14f), thick + 3.0f);
  }
  ui::plotLine(dl, pts, n, col, thick);
}

inline void glowDot(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool dark = true) {
  if (dark) dl->AddCircleFilled(c, r * 2.1f, theme::withAlpha(col, 0.22f), 16);
  dl->AddCircleFilled(c, r, col, 16);
}

// The screen baseline of a sans word of `refPt` centred in the row box [rowY, rowY + rowH] (design px): where a switch's
// name and words sit in that row, so a read-out beside them can be set on the same line.
inline float baselineInRow(const Canvas& cv, float refPt, float rowY, float rowH) {
  ImFont* f = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  const float px = cv.font(refPt), top = cv.p(0, rowY).y;
  return theme::baselineOf(f, px, theme::textTop(f, px, top, cv.d(rowH)));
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
  colourlog::keep(ImVec2(c.x - r * 1.6f, c.y - r * 1.6f), ImVec2(c.x + r * 1.6f, c.y + r * 1.6f), "power");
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
// K-545 (tests): notes the room between a field's name (`nameW` wide, screen px) and the longest value it can show, in the
// font pushed now. `room`: from the name's left edge to the value's right edge.
inline void noteFieldRoom(const char* who, const Canvas& cv, const ParamDesc& d, const std::function<std::string(double)>& fmt, double now,
                          const char* label, float nameW, float room) {
  if (!togglelog::armed()) return;
  float widest = 0;
  for (const double v : {now, d.def, d.min, d.max, d.min + (d.max - d.min) * 0.01, d.min + (d.max - d.min) * 0.49, d.min + (d.max - d.min) * 0.99})
    widest = std::max(widest, ui::TextSizeExact((fmt ? fmt(v) : d.format(v)).c_str()).x);
  togglelog::noteField(who, label, (room - nameW - widest) / cv.d(1.0f));
}

// How far under the line top the capitals of `font` stand at `size`, as drawn (glyphs are baked at a whole size and
// scaled to the one asked for).
inline float drawnBase(ImFont* font, float size) {
  ImFontBaked* b = font ? font->GetFontBaked(size) : nullptr;
  const ImFontGlyph* cap = b ? b->FindGlyph('H') : nullptr;
  return cap ? cap->Y1 * size / std::max(1.0f, b->Size) : size * 0.8f;
}
// The baseline of a field: the one its name, a list's word, an Off | On pair and a button of that row have, the UI face
// centred by its capitals at `pt` (text of a pushed font is drawn at a whole size: 17.25 px as 17). A value in the mono face is put on it (fieldTop): centred by its own capitals it stood
// 1 px off its name (K-536).
inline float fieldBase(const Canvas& cv, float pt, float top, float h) {
  ImFont* sans = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  const float px = std::round(cv.font(pt));
  return theme::textTop(sans, px, top, h) + drawnBase(sans, px);
}
// The line top of the pushed font on that baseline, at the whole size it is drawn at (counted with 16.5 px for text drawn at
// 17 a value stood 1 px under its name).
inline float fieldTop(float base) { return std::round(base - drawnBase(ImGui::GetFont(), ImGui::GetFontSize())); }

// A value field's name begins this far from the field's edge and its value ends as far from the other one, in every
// editor: clear of the level's own inset, so a small level never ends right at the name's first letter.
inline constexpr float kBarPad = 8.0f;
// Whether the name (at `pt`) and the value fit the field with those margins and 6 px between them (tests).
inline void noteBar(const Canvas& cv, ImVec2 p0, ImVec2 p1, const char* name, float pt, float valueW) {
  if (!name || !*name) return;
  ImFont* sans = app().fontRegular ? app().fontRegular : ImGui::GetFont();
  const float w = sans->CalcTextSizeA(cv.font(pt), FLT_MAX, 0.0f, name).x;
  togglelog::noteFit("value field", name, w + valueW + cv.d(2.0f * kBarPad + 6.0f) <= p1.x - p0.x + 0.5f);
}

using FieldFormat = std::function<std::string(double)>;

// Where a field's level starts (0..1 along it): at the setting's zero when it goes both ways, else at the left edge.
// Some settings are stored as 0..1 and shown as -100..+100 %: their own words tell (below zero at the start, "+0" halfway).
inline float levelZero(const ParamDesc& d, const FieldFormat* fmt) {
  // (K-545: a range that starts at -1 for "none", like a send target, is no bipolar one)
  if (d.min < 0.0) return d.max > 0.0 ? static_cast<float>(d.toNormalized(0.0)) : 0.0f;
  if (!d.choices.empty()) return 0.0f;
  const double mid = (d.min + d.max) * 0.5;
  const auto text = [&](double v) { return fmt && *fmt ? (*fmt)(v) : d.format(v); };
  const std::string lo = text(d.min);
  if (lo.empty() || lo[0] != '-' || lo.find_first_of("123456789") == std::string::npos) return 0.0f;
  return text(mid).find_first_of("123456789") == std::string::npos ? static_cast<float>(d.toNormalized(mid)) : 0.0f;
}

// K-536 (user 2026-12-23): the ground, the edge and the level of a value field, for every field of every editor: the
// caller only writes its name and value on it, in the colours given back. `quiet`: the setting does not apply now (it
// wakes under the pointer). `ground`: 0 = the usual field.
inline theme::BarLook barField(const Canvas& cv, ImVec2 p0, ImVec2 p1, float r, const ParamDesc& d, float norm, ImU32 accent, bool hov, bool act, bool quiet = false,
                               ImU32 ground = 0, bool level = true, const FieldFormat* fmt = nullptr) {
  const ImU32 rest = ground ? ground : cv.c.fieldBg, bg = hov || act ? theme::mix(rest, cv.c.raisedTop, 0.28f) : rest;
  const theme::BarLook l = theme::barLook(theme::pal(), bg, accent ? accent : cv.c.hot, hov, act, quiet && !hov && !act, rest);
  cv.dl->AddRectFilled(p0, p1, bg, r);
  cv.dl->AddRect(p0, p1, act ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float zero = levelZero(d, fmt);
  if (level && togglelog::armed() && d.choices.empty()) {  // a setting that goes both ways and stands at 0 shows no level (tests)
    const auto text = [&](double v) { return fmt && *fmt ? (*fmt)(v) : d.format(v); };
    const double now = d.fromNormalized(norm);
    const std::string lo = text(d.min), hi = text(d.max), at = text(now);
    if (!lo.empty() && lo[0] == '-' && !hi.empty() && hi[0] != '-' && hi.find_first_of("123456789") != std::string::npos && at.find_first_of("123456789") == std::string::npos)
      togglelog::noteFit("level at zero", (d.name + " " + at).c_str(), std::fabs(norm - (zero > 0.02f ? zero : 0.0f)) < 0.02f);
  }
  if (level) ui::face::level(cv.dl, p0, p1, r, zero > 0.02f ? zero : 0.0f, norm, l, cv.d(1.0f));
  return l;
}

// Dusk Grid horizontal value-bar field (label left, mono value right, its level behind them: barField).
inline bool valueBar(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                     ImU32 accentCol = 0, const std::function<std::string(double)>& fmt = {}, bool quiet = false) {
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
  ImGui::InvisibleButton("##dvb", cv.sz(w, h));
  pui::nameParamItem(t.pid(param));  // K-482 H1
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);

  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, accentCol, hov, act, quiet, 0, true, &fmt);

  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y);
  togglelog::noteBase("dusk::valueBar.name", p0.y, p1.y, ly + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  cv.dl->AddText(ImVec2(p0.x + cv.d(dusk::kBarPad), ly), look.name, lbl);
  const float nameW = ui::TextSizeExact(lbl).x;
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(10.2f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  noteFieldRoom("dusk::valueBar", cv, *desc, fmt, disp, lbl, nameW, p1.x - p0.x - cv.d(2.0f * dusk::kBarPad));
  const float vy = fieldTop(fieldBase(cv, 10.2f, p0.y, p1.y - p0.y));  // on the name's line
  noteBar(cv, p0, p1, lbl, 10.2f, vsz.x);
  togglelog::noteBase("dusk::valueBar", p0.y, p1.y, vy + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  cv.dl->AddText(ImVec2(p1.x - cv.d(dusk::kBarPad) - vsz.x, vy), look.value, vs.c_str());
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
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  if (ImGui::InvisibleButton("##dcf", cv.sz(w, h))) ImGui::OpenPopup("##dcf_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) {
      a.doc.setParam(pid, static_cast<double>(next), false);
      changed = true;
    }
  }
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll to change)"), {i18n::trParam(desc->name), i18n::tr(desc->choices[static_cast<size_t>(cur)].c_str())}));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);

  // K-544 / Q-16: the value and the list in the language shown (they were the parameter's English choice names)
  const char* curStr = i18n::tr(shortLabels ? shortLabels[cur] : desc->choices[static_cast<size_t>(cur)].c_str());
  const float chevX = p1.x - cv.d(10.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(chevX - cv.d(5.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y);
  togglelog::noteBase("dusk::comboField", p0.y, p1.y, ty + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  // K-545 (b15 catalogues): the name beside the value only when both fit; otherwise the value alone (the name stays the
  // field's hint) — pt_BR's "Passo" ran into "1 compasso"
  const bool named = label && *label &&
                     ui::TextSizeExact(i18n::tr(label)).x + cv.d(8.0f) + ui::TextSizeExact(curStr).x <= (chevX - cv.d(10.0f)) - (p0.x + cv.d(7.0f));
  if (named) {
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
      if (ImGui::Selectable(i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()), i == cur)) {
        a.doc.setParam(pid, static_cast<double>(i), false);
        changed = true;
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

// A button face on its own (a lone choice, a push button that shows a state): K-542, the soft accent tint with the
// label in the accent when `on`, a plain raised face otherwise; a neutral hairline, no lit border, no underline.
// Returns the face's look: a caller that draws the label itself uses its `text` (AA on this face).
inline theme::FaceLook segFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* lbl, float fontPt, ImU32 accent = 0) {
  const theme::FaceLook l = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, false, false, accent, "dusk::segFace");
  if (lbl && *lbl) {
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, p1, l.text, lbl);
    ImGui::PopFont();
  }
  return l;
}

// K-542: a choice row is one track; segment `i` of `n` over the track [a, b] (the hit cell is the whole slice, the face
// is inset 2 px from the track and 2 px from its neighbours). Draws the face and the label; returns the face's look.
inline void segTrack(const Canvas& cv, ImVec2 a, ImVec2 b) {
  togglelog::noteBox("track", "", a, b);
  ui::face::track(cv.dl, a, b, cv.d(4.0f));
}
// K-544 (user 12-18: "a three part button like we've been replacing the close together buttons with"): one cell of a
// row the caller lays out itself (its own hit slices, labels or glyphs), drawn inside the row's segTrack: the face inset
// 2 px top and bottom and 1 px a side, so neighbours read as segments of one control, not boxes butted together.
inline theme::FaceLook segCell(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, ImU32 accent = 0, const char* who = "dusk::segCell") {
  const ImVec2 f0(p0.x + cv.d(1.0f), p0.y + cv.d(2.0f)), f1(p1.x - cv.d(1.0f), p1.y - cv.d(2.0f));
  return ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, false, false, accent, who);
}
// K-545: where the cells of a choice row begin (design px from its left edge; x[n] is its width). Equal cells, unless a
// word does not fit its equal cell while all of them fit the row together: then each cell is as wide as its word (as
// drawn when chosen, bold) and an equal margin.
struct SegSplit {
  static constexpr int kMax = 16;
  float x[kMax + 1] = {};
  bool own = false;  // the cells have their words' widths
};
inline SegSplit segSplit(const Canvas& cv, float w, int n, float fontPt, const std::function<const char*(int)>& word) {
  SegSplit sp;
  if (n < 1 || n > SegSplit::kMax) return sp;
  ImFont* f = app().fontBold ? app().fontBold : ImGui::GetFont();
  float need[SegSplit::kMax] = {}, sum = 0.0f;
  bool cut = false;
  // the room segInTrack gives a word in an equal cell
  const float room = (w - 4.0f - 2.0f * static_cast<float>(n - 1)) / static_cast<float>(n) - 8.0f;
  for (int i = 0; i < n; ++i) {
    const char* s = word(i);
    // the word, 4 px a side inside the face, and the face's inset
    need[i] = f->CalcTextSizeA(cv.font(fontPt), 1e9f, 0.0f, s ? s : "").x / std::max(0.01f, cv.d(1.0f)) + 8.0f + 3.0f;
    sum += need[i];
    cut |= need[i] - 11.0f > room + 0.01f;
  }
  sp.own = cut && sum <= w;
  for (int i = 0; i < n; ++i) sp.x[i + 1] = sp.own ? sp.x[i] + need[i] + (w - sum) / static_cast<float>(n) : w * static_cast<float>(i + 1) / static_cast<float>(n);
  return sp;
}
inline theme::FaceLook segInTrack(const Canvas& cv, ImVec2 a, ImVec2 b, int n, int i, bool on, bool hov, bool held, bool disabled, ImU32 accent,
                                  const char* lbl, float fontPt, const char* who, const SegSplit* split = nullptr) {
  ImVec2 f0, f1;
  ui::face::segmentRect(a, b, n, i, cv.d(2.0f), &f0, &f1, cv.d(2.0f));
  if (split && split->own) {
    f0.x = a.x + cv.d(split->x[i] + (i > 0 ? 1.0f : 2.0f));
    f1.x = a.x + cv.d(split->x[i + 1] - (i + 1 < n ? 1.0f : 2.0f));
  }
  const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, held, disabled, accent, who);
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
  // K-544: a label too long for its face is cut with "..." inside the face's inner padding (4 px a side), never up to
  // the face's edge where it met the next segment
  const std::string shown = theme::fitTextAt(ImGui::GetFont(), cv.font(fontPt), lbl ? lbl : "", std::max(4.0f, f1.x - f0.x - 2.0f * cv.d(4.0f)));
  if (togglelog::armed() && !shown.empty()) {  // the label's ink as centreText places it: its room to the face's sides
    float x0 = 0, x1 = 0;
    theme::inkX(ImGui::GetFont(), cv.font(fontPt), shown.c_str(), &x0, &x1);
    const float x = std::round((f0.x + f1.x) * 0.5f - (x0 + x1) * 0.5f);
    togglelog::noteSegLabel(who, lbl, std::min(x + x0 - f0.x, f1.x - (x + x1)));
  }
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), f0, f1, l.text, shown.c_str());
  ImGui::PopFont();
  return l;
}

// K-544 (user 12-18: "really everywhere there's a mono, poly... control should be that joined bar and the switch buttons
// like we did with plasma"): the voice mode as one joined bar over its on/off parameters. Poly | Mono over `monoParam`;
// with `legatoParam` (>= 0; a legato that only counts in mono) Poly | Mono | Legato, the two parameters set together in
// one undo step. True when the mode changed.
inline bool voiceModeBar(App& a, const PluginTarget& t, const Canvas& cv, int monoParam, int legatoParam, float x, float y, float w, float h,
                         ImU32 tone, float fontPt = 9.6f) {
  const Song& s = a.doc.song();
  const ParamId pm = t.pid(monoParam);
  const bool hasLeg = legatoParam >= 0;
  const ParamId pl = hasLeg ? t.pid(legatoParam) : pm;
  const bool mono = getParam(s, pm).value_or(0.0) >= 0.5;
  const bool leg = hasLeg && getParam(s, pl).value_or(0.0) >= 0.5;
  const int n = hasLeg ? 3 : 2;
  const int cur = !mono ? 0 : leg ? 2 : 1;
  static const char* const kLbl[3] = {i18n::N_("Poly"), i18n::N_("Mono"), i18n::N_("Legato")};
  static const char* const kHint[3] = {i18n::N_("Poly: every note its own voice"), i18n::N_("Mono: one note at a time"),
                                       i18n::N_("Legato: one note at a time; a note played while another is held carries on without restarting")};
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  segTrack(cv, ta, tb);
  bool changed = false;
  const float cw = w / static_cast<float>(n);
  ImGui::PushID("##voicemode");
  ImGui::PushID(monoParam);
  for (int i = 0; i < n; ++i) {
    const ImVec2 p0 = cv.p(x + cw * static_cast<float>(i), y), p1 = cv.p(x + cw * static_cast<float>(i + 1), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool hit = ImGui::InvisibleButton("##vm", ImVec2(p1.x - p0.x, p1.y - p0.y));
    // K-482 H1: the mono parameter's options; Legato names the legato one. Each announced by its own word, selected
    // exactly when it is the one shown (not by its parameter: Legato on without Mono shows Poly)
    pui::nameParamOption(i == 2 ? pl : pm, i == 2 ? 1 : i, i18n::tr(kLbl[i]), i18n::tr("Voice mode"), i == cur, i != 1);  // (Poly carries Mono's overlay, Legato its own)
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    pui::paramMenuItem(a, i == 2 ? pl : pm);  // automation, MIDI link and macro menu
    if (hit && i != cur) {
      if (!hasLeg) {
        a.doc.setParam(pm, i == 1 ? 1.0 : 0.0, false);
      } else if (const PluginState* st = t.state(s)) {
        PluginState ns = *st;
        const size_t need = static_cast<size_t>(std::max(monoParam, legatoParam)) + 1;
        if (ns.params.size() < need) ns.params.resize(need, 0.0f);
        ns.params[static_cast<size_t>(monoParam)] = i > 0 ? 1.0f : 0.0f;
        ns.params[static_cast<size_t>(legatoParam)] = i == 2 ? 1.0f : 0.0f;
        setPluginState(a, t, ns, i18n::tr("play mode"));
      }
      changed = true;
    }
    segInTrack(cv, ta, tb, n, i, i == cur, hov, held, false, tone, i18n::tr(kLbl[i]), fontPt, "dusk::voiceModeBar");
    if (hov) a.setHint(i18n::tr(kHint[i]));
    ImGui::PopID();
  }
  ImGui::PopID();
  ImGui::PopID();
  return changed;
}

// Dusk Grid segmented pill selector (active pill has warm amber fill + bottom glow bar).
inline bool segSwitch(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h,
                      const char* const* labels = nullptr, int count = 0, float fontPt = 10.0f, ImU32 accent = 0,
                      bool dimmed = false) {  // (dimmed: does not apply now, drawn as a disabled one; still switches)
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const auto word = [&](int i) { return labels ? i18n::tr(labels[i]) : desc->choices[static_cast<size_t>(i)].c_str(); };
  const SegSplit split = segSplit(cv, w, n, fontPt, word);
  const float cw = w / static_cast<float>(n);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  segTrack(cv, ta, tb);  // K-542: one track
  for (int i = 0; i < n; ++i) {
    const float sx = x + (split.own ? split.x[i] : cw * static_cast<float>(i)), sw = split.own ? split.x[i + 1] - split.x[i] : cw;
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + sw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##dseg", ImVec2(p1.x - p0.x, p1.y - p0.y));
    pui::nameParamItem(t.pid(param), i);  // K-482 H1
    if (segHit && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur), held = ImGui::IsItemActive();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);  // automation, MIDI link and macro menu on every segment
    segInTrack(cv, ta, tb, n, i, on, hov, held, dimmed, accent, word(i), fontPt, "dusk::segSwitch", &split);
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));  // the whole word
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// K-542 (user 2026-12-17): an on/off setting is an explicit [Off | On] pair in its section's colour, never one button
// with an LED dot. In the rectangle the old pill took: the setting's name on the left (clicking it switches too) and
// the pair, one track, on the right; with no name, the pair fills the rectangle. The chosen side is the soft tint
// (On in the section's colour, Off in a neutral grey) with its word in that colour.
struct OnOffOpts {
  ImU32 accent = 0;           // the section's colour (0 = the lit colour)
  bool dimmed = false;        // the setting does not apply now: drawn as a disabled one (still switches)
  float fontPt = 10.0f;
  float pairW = 0.0f;         // the pair's width in design px (0 = fitted to "Off" and "On")
  // the line top of the name and of the pair's words for (font, size, top, height): the caller's row rule, so they sit
  // on the baseline the other texts of their row use. nullptr: theme::textTop (each face's own cap-centred line);
  // &dusk::rowTextTop: the Dusk row baseline (duskfree / Kerf rows, whose fields put their values on it)
  float (*textTop)(ImFont*, float, float, float) = nullptr;
  // design px taken off the bottom of the box before the name and the words are centred: the row of a field that
  // centres its text above its bottom bar (dusk::valueBar: 2)
  float textTrim = 0.0f;
  bool markDev = true;        // the scripted tests find the control here
  float nameGap = 0.0f;       // design px: the name ends this far before its pair (0 = the name at the box's left edge)
  const char* name = nullptr; // what is switched, when no label is drawn (the section's title): "<name> on/off" is the
                              // control's spoken name and keyboard focus label
};
// The pair's fitted width (design px) at `fontPt`.
// The line top for `font` at `size` so its baseline is the Dusk row baseline: the mono face's cap-centred line in the
// box (the value read-outs sit on it), so a caption, a value and a switch's words in one row share one baseline
// whatever their face (duskfree::rowTop is this rule).
inline float rowTextTop(ImFont* font, float size, float top, float h) {
  ImFont* mono = app().fontMono ? app().fontMono : font;
  ImFontBaked* mb = mono ? mono->GetFontBaked(size) : nullptr;
  ImFontBaked* fb = font ? font->GetFontBaked(size) : nullptr;
  const ImFontGlyph* mc = mb ? mb->FindGlyph('H') : nullptr;
  const ImFontGlyph* fc = fb ? fb->FindGlyph('H') : nullptr;
  if (!mc || !fc) return theme::textTop(font, size, top, h);
  return std::round(theme::textTop(mono, size, top, h) + mc->Y1 - fc->Y1);
}
// Advance width of `s` in `font` (the current one when null) at exactly `px` pixels: the size the pair and its name
// are drawn at (ImGui::GetFontSize() after a push can report another, scaled size, so the measure must not use it).
inline float textWAt(ImFont* font, float px, const char* s) {
  if (!font) font = ImGui::GetFont();
  return font && s ? font->CalcTextSizeA(px, 1e9f, 0.0f, s).x : 0.0f;
}

// K-545: a row of equal cells (knobs, tabs); where a language's longer name needs more than its cell, the cells share the
// same row by what each name needs. cells[i]: left edge and width; the name's room in a cell is its width less `inner`.
struct NamedCell {
  float x, w;
  float cx() const { return x + w * 0.5f; }
};
template <size_t N>
std::array<NamedCell, N> cellsByName(const Canvas& cv, const char* const (&names)[N], float x0, float step, ImFont* font, float pt, float inner,
                                     bool level = false) {
  std::array<NamedCell, N> out{};
  std::array<float, N> need{};
  const float row = step * static_cast<float>(N);
  float sum = 0.0f, most = 0.0f;
  for (size_t i = 0; i < N; ++i) {
    need[i] = std::ceil(textWAt(font, cv.font(pt), i18n::tr(names[i])) / std::max(0.01f, cv.d(1.0f))) + 1.0f + inner;
    sum += need[i], most = std::max(most, need[i]);
  }
  const bool even = most <= step || sum > row;
  if (level && !even) {  // K-545: `level`: only the cells whose names need more than their share grow; the others stay alike
    float share = step;
    for (size_t pass = 0; pass < N; ++pass) {
      float wide = 0.0f;
      size_t others = 0;
      for (size_t i = 0; i < N; ++i)
        if (need[i] > share) wide += need[i];
        else ++others;
      if (others) share = (row - wide) / static_cast<float>(others);
    }
    for (size_t i = 0; i < N; ++i) out[i] = {x0, std::max(need[i], share)}, x0 += out[i].w;
    return out;
  }
  for (size_t i = 0; i < N; ++i) {
    out[i] = {x0, even ? step : need[i] + (row - sum) / static_cast<float>(N)};
    x0 += out[i].w;
  }
  return out;
}
// The wider of "Off" / "On" in canvas units, at the pair's font size.
inline float onOffWordW(const Canvas& cv, float fontPt) {
  const float px = cv.font(fontPt);
  return std::max(textWAt(nullptr, px, i18n::tr("Off")), textWAt(nullptr, px, i18n::tr("On"))) / std::max(0.01f, cv.d(1.0f));
}
inline float onOffPairW(const Canvas& cv, float fontPt) { return 2.0f * (onOffWordW(cv, fontPt) + 18.0f) + 6.0f; }
// The compact pair a tight row falls back to (one card's pairs take it together: PairWidth.h).
inline float onOffCompactW(const Canvas& cv, float fontPt) { return 2.0f * (onOffWordW(cv, fontPt) + 10.0f) + 6.0f; }
// One pair width for named switches `w` wide standing side by side in one row (OnOffOpts::pairW): 0 (each fits itself)
// when every name has room beside the full pair, else the compact pair for all of them, so a row never mixes the two
// (K-542). Also 0 when a name has no room beside even the compact pair (it becomes a worded face).
inline float onOffRowPairW(const Canvas& cv, float fontPt, float w, std::initializer_list<const char*> names) {
  ImFont* f = app().fontBold ? app().fontBold : ImGui::GetFont();
  float nameW = 0;
  for (const char* n : names) nameW = std::max(nameW, textWAt(f, cv.font(fontPt), i18n::tr(n)) / std::max(0.01f, cv.d(1.0f)) + 8.0f);
  if (nameW + onOffPairW(cv, fontPt) <= w) return 0.0f;
  for (const char* n : names)
    if (textWAt(nullptr, cv.font(fontPt), i18n::tr(n)) / std::max(0.01f, cv.d(1.0f)) + 6.0f + onOffCompactW(cv, fontPt) > w) return 0.0f;
  return onOffCompactW(cv, fontPt);
}
// K-545: the width a switch needs for its whole name (as drawn when on, bold) beside the compact pair, in the interface
// language: a tight row gives a longer word this much.
inline float onOffNeedW(const Canvas& cv, const char* label, float fontPt) {
  ImFont* f = app().fontBold ? app().fontBold : ImGui::GetFont();
  return std::ceil(textWAt(f, cv.font(fontPt), i18n::tr(label)) / std::max(0.01f, cv.d(1.0f)) + 9.0f + onOffCompactW(cv, fontPt));
}
// K-545: how `n` names (`widest`: the longest when on, bold, with 8 of margin) and a pair share `w`: the full
// pair; the compact one; a name that still misses by a little takes up to 6 px from the pair's margins ("Off" and "On"
// stay apart; with more they read as one word), then is set up to 15 % smaller. A name that misses by more is shortened
// beside the compact pair.
// True: the name takes from the pair or is set smaller.
inline bool onOffFit(const Canvas& cv, float w, float widest, float fontPt, float& pairW, float& nameK) {
  pairW = std::min(w, onOffPairW(cv, fontPt)), nameK = 1.0f;
  if (widest + pairW <= w) return false;
  // one step, not the leftover: switches stacked in a column keep one pair width and one left edge (K-542 alignment)
  pairW = std::min(pairW, onOffCompactW(cv, fontPt));
  const float over = widest + pairW - w, text = widest - 8.0f, byName = text * 0.15f;
  if (over <= 1.5f || over > 6.0f + byName) return false;  // (a name drawn has 6 of margin: up to 1.5 over, it shows whole as it is)
  pairW -= std::min(over, 6.0f);  // never more: Off and On would read as one word
  nameK = std::min(1.0f, (w - pairW - 8.0f) / std::max(1.0f, text));
  return true;
}
inline float onOffNameW(const Canvas& cv, const char* label, float fontPt) {
  return textWAt(app().fontBold ? app().fontBold : ImGui::GetFont(), cv.font(fontPt), i18n::tr(label)) / std::max(0.01f, cv.d(1.0f)) + 8.0f;
}
// True: the name fits whole beside its pair in the regular weight (6 px: the name's 2 px inset and the 4 px before the pair).
inline bool onOffNameFits(const Canvas& cv, const char* label, float w, float pairW, float nameK, float fontPt) {
  const float nameW = textWAt(nullptr, cv.font(fontPt) * nameK, i18n::tr(label)) / std::max(0.01f, cv.d(1.0f)) + 6.0f;
  return nameW + pairW <= w + 0.01f;
}
// K-545: switches standing under each other in one block, at `x` and `w` wide: declared before they are drawn, for as long
// as it lives. When one of the names takes from its pair or is set smaller, all of them do, so they keep one pair width,
// one split and one name size in every language; otherwise nothing changes. It knows the names beforehand, so nothing moves
// after the first frame, and it reaches the switches through whatever helper draws them, but no switch outside the block.
class OnOffBlock {
 public:
  static constexpr int kMax = 12;
  OnOffBlock(float x, float w, std::initializer_list<const char*> names = {}) : x_(x), w_(w), up_(top()) {
    for (const char* n : names) add(n);
    top() = this;
  }
  ~OnOffBlock() { top() = up_; }
  OnOffBlock(const OnOffBlock&) = delete;
  OnOffBlock& operator=(const OnOffBlock&) = delete;
  void add(const char* name) {
    if (name && n_ < kMax) names_[n_++] = name;
  }
  // Also one pair width where a name only needs the compact pair (switches side by side in one row).
  void even() { even_ = true; }
  // Also one style: where one of the names has no room beside its pair and is drawn as a worded face, all of them are.
  void oneFace() { oneFace_ = true; }
  // True: the switch at `x`, `w` wide, stands in such a block and one of the block's names has no room beside its pair.
  static bool worded(const Canvas& cv, float x, float w, float fontPt) {
    const OnOffBlock* b = at(x, w);
    if (!b || !b->oneFace_) return false;
    for (int i = 0; i < b->n_; ++i) {
      float pw = 0, k = 1;
      fit(cv, x, w, onOffNameW(cv, b->names_[i], fontPt), fontPt, pw, k);
      if (!onOffNameFits(cv, b->names_[i], w, pw, k, fontPt)) return true;
    }
    return false;
  }
  // The pair width and name size of the switch at `x`, `w` wide, whose own name needs `widest`.
  static void fit(const Canvas& cv, float x, float w, float widest, float fontPt, float& pairW, float& nameK) {
    float column = onOffFit(cv, w, widest, fontPt, pairW, nameK) ? widest : 0.0f;
    const OnOffBlock* b = at(x, w);
    if (!b) return;
    float least = pairW;
    for (int i = 0; i < b->n_; ++i) {
      float pw = 0, k = 1;
      const float need = onOffNameW(cv, b->names_[i], fontPt);
      if (onOffFit(cv, w, need, fontPt, pw, k)) column = std::max(column, need);
      least = std::min(least, pw);
    }
    if (column > 0.0f) onOffFit(cv, w, column, fontPt, pairW, nameK);
    else if (b->even_) pairW = least;
  }

 private:
  static OnOffBlock*& top() {  // the innermost block (UI thread)
    static OnOffBlock* t = nullptr;
    return t;
  }
  static const OnOffBlock* at(float x, float w) {  // the block a switch at `x`, `w` wide, stands in (null: none)
    const OnOffBlock* b = top();
    while (b && (std::fabs(b->x_ - x) > 0.01f || std::fabs(b->w_ - w) > 0.01f)) b = b->up_;
    return b;
  }
  float x_, w_;
  const char* names_[kMax] = {};
  int n_ = 0;
  bool even_ = false, oneFace_ = false;
  OnOffBlock* up_;
};
// A switch in a row of controls (an editor's strip): its name ends kStripNameGap before its own pair, so it reads with
// it, and the caller starts the name kStripGap after the control before it. The width of name and pair in design px.
inline constexpr float kStripNameGap = 8.0f, kStripGap = 20.0f;
inline float onOffStripW(const Canvas& cv, const char* label, float fontPt) {
  const float px = cv.font(fontPt), d = std::max(0.01f, cv.d(1.0f));
  const char* tl = i18n::tr(label);
  const float nameW = std::max(textWAt(nullptr, px, tl), textWAt(app().fontBold, px, tl)) / d;  // (bold when on: the box keeps still)
  return std::ceil(nameW + 2.0f) + kStripNameGap + std::ceil(onOffPairW(cv, fontPt));
}
// The drawing and clicks, for a parameter or a state of the plugin's data. Returns the side picked this frame
// (0 off, 1 on) or -1. `nameItem` names the label item for the GSF path (a parameter's own path).
inline int onOffDraw(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, const OnOffOpts& o,
                     const std::function<void(int)>& perItem = nullptr) {
  int pick = -1;
  ImGui::PushID(id);
  // a label that only says "On" (the section's title says what is switched) is the pair alone
  if (label && (!std::strcmp(label, "On") || !std::strcmp(label, "ON") || !std::strcmp(label, "on"))) label = nullptr;
  // one control for the keyboard and for a screen reader: one focus stop (Space / Enter switches it), named
  // "<what> on/off", with the theme's focus ring round the whole control while the keyboard is on it
  const std::string spoken = ui::onOffName(label && *label ? label : o.name);
  // K-482 H1: every item of the control has a path by default (the name, each side its option, a power switch the
  // whole control), from the name (else the spoken name, else the id); a caller's explicit name for the same item (a
  // parameter's own path, pui::nameParamItem) replaces the default. The sides were all ".../side" before: duplicates.
  const char* gsfName = label && *label ? label : (o.name && *o.name ? o.name : id);
  const auto named = [&](int side) {
    if (side < 0) gsf::live::autoItem(gsfName);
    else gsf::live::autoItem(gsfName, {}, "#option:" + std::to_string(side));
    if (perItem) perItem(side);
  };
  const auto keyFocus = [] { return ImGui::IsItemFocused() && GImGui->NavCursorVisible; };
  // a one- or two-letter name (M, S, R, a sign) is a letter switch, as a mixer's mute and solo: the letter on a face
  // that takes the tint when on (no dot, no pair: there is no room for a name beside one)
  if (label && *label && std::strlen(label) <= 2 && (static_cast<unsigned char>(label[0]) >= 0x80 || std::strlen(label) == 1 || label[1] != ' ')) {
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    togglelog::noteName("dusk::onOff", spoken.c_str());
    if (ImGui::InvisibleButton((std::string(i18n::tr(label)) + "###letter").c_str(), ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) pick = on ? 0 : 1;
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), focus = keyFocus();
    named(-1);
    const theme::FaceLook l = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, o.dimmed, o.accent, "dusk::onOff");
    if (focus) ui::face::focusRing(cv.dl, p0, p1, cv.d(3.0f));
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(o.fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(o.fontPt), p0, p1, l.text, i18n::tr(label));
    ImGui::PopFont();
    ImGui::PopID();
    return pick;
  }
  // K-542 option A (user decision): a switch with no name beside it, too narrow for a readable [Off | On] pair (a slot
  // or strip's power), is a power switch: one face, the tint with a lit power glyph when on, a plain face when off
  if (!(label && *label)) {
    if (w < onOffCompactW(cv, o.fontPt)) {
      const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
      ImGui::SetCursorScreenPos(p0);
      togglelog::noteName("dusk::onOff", spoken.c_str());
      if (ImGui::InvisibleButton((spoken + "###power").c_str(), ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) pick = on ? 0 : 1;
      const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), focus = keyFocus();
      gsf::live::autoItem(gsfName);  // the power switch: the control itself
      if (perItem) perItem(on ? 0 : 1);  // the side a click picks
      ui::powerFace(cv.dl, p0, p1, on, hov, held, "dusk::onOff");  // the one power painter (mixer strips and slots too)
      if (focus) ui::face::focusRing(cv.dl, p0, p1, theme::radiusSm());
      ImGui::PopID();
      return pick;
    }
  }
  float pw = label && *label ? std::min(w, o.pairW > 0 ? o.pairW : onOffPairW(cv, o.fontPt)) : w;
  float nameK = 1.0f;  // K-545: the name's size, a little smaller where the whole word needs it
  // the name as drawn when on (bold): the split does not move when the switch flips
  if (label && *label && o.pairW <= 0) {
    OnOffBlock::fit(cv, x, w, onOffNameW(cv, label, o.fontPt), o.fontPt, pw, nameK);
    // and one card has one pair width (K-542, PairWidth.h): as soon as one of its names needs the compact pair, all take it
    if (ui::pairs::compact(cv.p(x, y), cv.p(x + w, y + h), pw + 0.5f < onOffPairW(cv, o.fontPt), i18n::tr(label))) pw = std::min(pw, onOffCompactW(cv, o.fontPt));
  }
  // K-542 (ja crawl, coordinator 12-18): a name with no room beside even the fitted pair (in Japanese the pair's own
  // words are wider; Twin String's "Neg", Hybrid Synth's "Retrigger") is a worded switch face: the name on one face,
  // the tint when on, rather than a name squeezed to nothing or a pair too narrow for its words. Only then (sweep
  // 12-21): the pair is the rule, so a name that fits whole in the regular weight keeps it (or its block takes one face)
  if (label && *label && o.pairW <= 0) {
    if (!onOffNameFits(cv, label, w, pw, nameK, o.fontPt) || OnOffBlock::worded(cv, x, w, o.fontPt)) {
      const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
      ImGui::SetCursorScreenPos(p0);
      togglelog::noteName("dusk::onOff", spoken.c_str());
      if (ImGui::InvisibleButton((std::string(i18n::tr(label)) + "###worded").c_str(), ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))))
        pick = on ? 0 : 1;
      const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), focus = keyFocus();
      named(-1);
      const theme::FaceLook l = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, o.dimmed, o.accent, "dusk::onOff");
      if (focus) ui::face::focusRing(cv.dl, p0, p1, cv.d(3.0f));
      const float fsz = cv.font(o.fontPt);
      ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
      const char* tl = i18n::tr(label);
      const std::string shown = theme::fitTextAt(ImGui::GetFont(), fsz, tl, std::max(4.0f, p1.x - p0.x - cv.d(8.0f)));
      togglelog::noteFit("dusk::onOff", tl, shown == tl, "word");
      theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, l.text, shown.c_str());
      ImGui::PopFont();
      ImGui::PopID();
      return pick;
    }
  }
  const bool tightPair = pw + 0.5f < onOffPairW(cv, o.fontPt);  // (for the draw-log; measured before the name's font is pushed)
  const float px = x + w - pw;
  if (label && *label) {  // the name: on the card, not a face; clicking it switches
    const ImVec2 l0 = cv.p(x, y), l1 = cv.p(px - 4.0f, y + h);
    ImGui::SetCursorScreenPos(l0);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);  // the keyboard's stop is the pair
    audit::nextJoined();  // K-544: the name is part of the pair to its right (approved by the design owner 12-17)
    // labelled with the name (same id): the name is a click target the scripted tests and the GSF tools can find by it
    if (ImGui::InvisibleButton((std::string(i18n::tr(label)) + "###name").c_str(), ImVec2(std::max(1.0f, l1.x - l0.x), std::max(1.0f, l1.y - l0.y)))) pick = on ? 0 : 1;
    ImGui::PopItemFlag();
    const bool hov = ImGui::IsItemHovered();
    named(-1);
    const float fsz = cv.font(o.fontPt) * nameK;
    const char* tl = i18n::tr(label);
    const float avail = l1.x - l0.x - cv.d(2.0f);
    // on: bold, unless only the regular weight fits whole (a name is never cut to be bold; the pair shows the state)
    const bool bold = on && !o.dimmed && app().fontBold && textWAt(app().fontBold, fsz, tl) <= avail;
    ImGui::PushFont(bold ? app().fontBold : nullptr, fsz);
    // fitted once, at the font and the size drawn (ImGui::GetFontSize() after the push can report another, scaled size):
    // the string drawn is the string the fit log reports on
    const std::string shown = theme::fitTextAt(ImGui::GetFont(), fsz, tl, std::max(4.0f, avail));
    togglelog::noteFit("dusk::onOff", tl, shown == tl, tightPair ? "tight" : nullptr);
    // the row's rule, at the pair's size: a smaller name stands on the same baseline
    float ty = (o.textTop ? o.textTop : &theme::textTop)(ImGui::GetFont(), cv.font(o.fontPt), l0.y, l1.y - l0.y - cv.d(o.textTrim));
    if (nameK < 1.0f) {
      // as drawn: glyphs are baked at a whole size and scaled to the one asked for (theme::baselineOf is of the baked one)
      const auto base = [](float px) { return theme::baselineOf(ImGui::GetFont(), px, 0.0f) * px / std::max(1.0f, ImGui::GetFont()->GetFontBaked(px)->Size); };
      ty += std::round(base(cv.font(o.fontPt)) - base(fsz));
    }
    const float tw = textWAt(nullptr, fsz, shown.c_str());
    const float tx = o.nameGap > 0.0f ? std::max(l0.x, std::round(cv.p(px - o.nameGap, y).x - tw)) : l0.x + cv.d(2.0f);
    if (togglelog::armed()) {
      togglelog::noteBox("onoff-name", tl, ImVec2(tx, l0.y), ImVec2(tx + tw, l1.y));
      togglelog::noteBox("onoff-pair", tl, cv.p(px, y), cv.p(x + w, y + h));
    }
    if (!shown.empty())
      cv.dl->AddText(ImGui::GetFont(), fsz, ImVec2(tx, ty), o.dimmed ? cv.c.textFaint : hov ? cv.c.textHi : on ? cv.c.textHi : cv.c.text,
                     shown.c_str());
    ImGui::PopFont();
  }
  ui::OnOffStyle st;
  st.trackRound = cv.d(4.0f), st.inset = cv.d(2.0f), st.faceRound = cv.d(3.0f), st.fontPx = cv.font(o.fontPt);
  st.chosenFont = app().fontBold, st.accent = o.accent, st.dimmed = o.dimmed;
  st.textTop = o.textTop;  // the words on the same rule as the name
  if (o.textTrim > 0.0f) st.textBoxTop = cv.p(px, y).y, st.textBoxH = cv.d(h) - cv.d(o.textTrim);
  if (const int p = ui::onOffPair(cv.dl, cv.p(px, y), cv.p(x + w, y + h), on, spoken, st, named, "dusk::onOff"); p >= 0) pick = p;
  ImGui::PopID();
  return pick;
}
// An on/off parameter (on at >= 0.5; writes 0 / 1). Returns true when it changed.
inline bool onOff(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                  const OnOffOpts& o = OnOffOpts()) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  bool first = true;
  OnOffOpts oo = o;
  if (!oo.name) oo.name = desc->name.c_str();
  const int pick = onOffDraw(cv, ("##onoff" + std::to_string(param)).c_str(), x, y, w, h, label ? label : desc->name.c_str(), on, oo, [&](int side) {
    if (side < 0) pui::nameParamItem(pid);  // K-482 H1: the name keeps the parameter's own path
    else pui::nameParamItem(pid, side);
    // the scripted tests' aim point: the name (a click on it switches), else the side that switches it now (a click
    // on the side already chosen changes nothing)
    if (first && o.markDev && (side < 0 || side == (on ? 0 : 1))) {
      pui::devItemHere(pid), audit::bindControl(pid);
      first = false;
    }
    pui::paramMenuItem(a, pid, *desc);
    if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click Off or On)") : i18n::N_("%s: off   (click Off or On)"), {i18n::trParam(desc->name)}));
  });
  if (pick >= 0) a.doc.setParam(pid, pick == 1 ? 1.0 : 0.0, false);
  return pick >= 0;
}

// The same in a row of controls (an editor's strip), its name starting at x: returns the x its pair ends at.
inline float onOffStrip(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float h, const char* label, OnOffOpts o) {
  const float w = onOffStripW(cv, label, o.fontPt);
  o.nameGap = kStripNameGap, o.pairW = std::ceil(onOffPairW(cv, o.fontPt));
  onOff(a, t, cv, param, x, y, w, h, label, o);
  return x + w;
}

// Dusk Grid illuminated toggle pill (with optional glowing LED on the left).
inline bool togglePill(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       bool withLed = true, ImU32 ledCol = 0) {
  if (withLed) {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name
    OnOffOpts o;
    o.accent = ledCol;
    return onOff(a, t, cv, param, x, y, w, h, label, o);
  }
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##dtog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  // K-542: the soft tint when on (in the LED's colour when one is given), a plain face when off; no lit border, no underline
  const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, held, false, ledCol, "dusk::togglePill");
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
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
    cv.dl->PushClipRect(ImVec2(p0.x + cv.d(17.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
    cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), ty), look.text, lbl);
    cv.dl->PopClipRect();
  } else {
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, look.text, lbl);
  }
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {i18n::trParam(desc->name)}));
  ImGui::PopID();
  return clicked;
}

// Dusk Grid sleek vertical meter (IN/OUT green->amber->red from bottom; GR amber/orange from top).
inline void meterBar(const Canvas& cv, float x, float y, float w, float h, float db, bool reduction = false, float rangeDb = 60.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  colourlog::keep(p0, p1, "meter");
  cv.dl->AddRectFilled(p0, p1, cv.c.meterWell, cv.d(2.0f));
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
// K-538: a pad's drag measured from the press (graphpt::DragAnchor per axis), not frame deltas added to the
// stored value: past an edge and back the value is where the pointer is again, and a stepped parameter
// moves once the pointer has travelled a step (re-reading it every frame swallowed every small move).
struct PadDrag {
  graphpt::DragAnchor x, y;
};
inline PadDrag& padDrag(ImGuiID id) {
  static std::map<ImGuiID, PadDrag> m;
  return m[id];
}
// The normalised travel of a plugin parameter, and setting it (merged into the gesture's undo step).
inline double padNorm(App& a, const PluginTarget& t, int param) {
  if (param < 0) return 0.0;
  const auto d = describeParam(a.doc.song(), t.pid(param));
  const auto v = getParam(a.doc.song(), t.pid(param));
  return d && v ? d->toNormalized(*v) : 0.0;
}
inline bool padSet(App& a, const PluginTarget& t, int param, double n) {
  if (param < 0) return false;
  const ParamId pid = t.pid(param);
  const auto d = describeParam(a.doc.song(), pid);
  const auto v = getParam(a.doc.song(), pid);
  if (!d || !v) return false;
  const double nv = d->clamp(d->fromNormalized(std::clamp(n, 0.0, 1.0)));
  if (nv == *v) return false;
  a.doc.setParam(pid, nv, true);
  return true;
}

// K-475: a pad from the keyboard: a graph of one point at (px, py), each on its own normalised travel, whose words are
// the parameters' names and values. The item just drawn is the pad.
inline bool padKeys(App& a, const PluginTarget& t, ImVec2 p0, ImVec2 p1, int px, int py, bool invertY = false) {
  if (!a11ygraph::on() || (px < 0 && py < 0)) return false;
  a11ygraph::Graph g;
  a11y::GraphPoint p;
  auto step = [&](int param) {
    const auto d = describeParam(a.doc.song(), t.pid(param));
    if (!d) return 0.01;
    const size_t n = d->kind == ParamKind::Toggle ? 1 : d->kind == ParamKind::Choice && d->choices.size() > 1 ? d->choices.size() - 1 : static_cast<size_t>(std::max(0, d->steps));
    return n ? 1.0 / static_cast<double>(n) : 0.01;
  };
  p.moveX = px >= 0, p.moveY = py >= 0 && py != px, p.removable = false;
  if (p.moveX) p.x = padNorm(a, t, px), g.shape.stepX = step(px);
  if (p.moveY) p.y = invertY ? 1.0 - padNorm(a, t, py) : padNorm(a, t, py), g.shape.stepY = step(py);
  g.pts = {p};
  g.shape.minPoints = g.shape.maxPoints = 1;
  std::string words;
  for (const int k : {px, p.moveY ? py : -1})
    if (const auto d = k >= 0 ? describeParam(a.doc.song(), t.pid(k)) : std::nullopt) {
      const std::string name = i18n::tr(d->name.c_str());
      g.name += (g.name.empty() ? "" : " / ") + name;
      words += (words.empty() ? "" : ", ") + name + " " + d->format(getParam(a.doc.song(), t.pid(k)).value_or(d->def));
    }
  g.words = [words](int, const a11y::GraphPoint&) { return words; };
  return a11ygraph::run(a, ImGui::GetItemID(), p0, p1, g, [&](const a11ygraph::Edit& e) {
    if (p.moveX) padSet(a, t, px, e.pts[0].x);
    if (p.moveY) padSet(a, t, py, invertY ? 1.0 - e.pts[0].y : e.pts[0].y);
  });
}

// (K-538: `s0`..`s1`, when given, is the span the values travel over, where the point is drawn: an inset plot inside
// a larger hit area; by default the hit area itself.)
inline bool graphDrag(App& a, const PluginTarget& t, const char* id, ImVec2 p0, ImVec2 p1, int px, int py, const std::string& hint,
                      const ImVec2* s0 = nullptr, const ImVec2* s1 = nullptr) {
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  if (a11ytree::collecting()) {  // K-475 A8g: a graph, called by what it changes ("Cutoff / Resonance")
    std::string said;
    for (const int p : {px, py})
      if (const auto d = p >= 0 ? describeParam(a.doc.song(), t.pid(p)) : std::nullopt) said += (said.empty() ? "" : " / ") + std::string(i18n::trParam(d->name));
    a11ytree::node(a11y::Role::Image, said);
  }
  const bool hov = ImGui::IsItemHovered();
  bool changed = false;
  PadDrag& pd = padDrag(ImGui::GetItemID());
  if (ImGui::IsItemActivated()) pd.x.end(), pd.y.end();
  if (ImGui::IsItemActive()) {
    const ImGuiIO& io = ImGui::GetIO();
    const double fine = io.KeyShift ? 0.15 : 1.0;
    const ImVec2 m0 = s0 && s1 ? *s0 : p0, m1 = s0 && s1 ? *s1 : p1;
    const double perX = fine / std::max(1.0f, m1.x - m0.x), perY = -fine / std::max(1.0f, m1.y - m0.y);
    if (px >= 0) {
      if (!pd.x.on) pd.x.begin(padNorm(a, t, px), io.MousePos.x, perX);
      changed |= padSet(a, t, px, pd.x.at(io.MousePos.x, perX, 0.0, 1.0));
    }
    if (py >= 0) {
      if (!pd.y.on) pd.y.begin(padNorm(a, t, py), io.MousePos.y, perY);
      changed |= padSet(a, t, py, pd.y.at(io.MousePos.y, perY, 0.0, 1.0));
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture(), pd.x.end(), pd.y.end();
  if (hov || ImGui::IsItemActive()) a.setHint(keycaps::fill(i18n::N_("%s   (Shift: fine)"), {hint}));
  changed |= padKeys(a, t, p0, p1, px, py);  // K-475
  return changed;
}

// The value read-out of a graph under the pointer: a small tooltip in mono type (graphPad shows it; graphs
// with their own gestures, such as an EQ's band tokens, call it directly so every graph reads the same way).
inline void graphReadout(const std::string& r, ImVec2 g0, ImVec2 g1) {
  if (r.empty()) return;
  // K-536 (guideline G6): the box stays inside the graph g0..g1 (screen px), beside the pointer and not under it; a
  // text wider than the graph is wrapped to the graph's width.
  const ImVec2 pad(7, 4), m = ImGui::GetIO().MousePos;
  ImGui::PushFont(app().fontMono, 11.0f);
  const float wrap = std::max(40.0f, g1.x - g0.x - 2.0f * pad.x - 2.0f);
  const bool wide = ImGui::CalcTextSize(r.c_str()).x > wrap;
  const ImVec2 ts = ImGui::CalcTextSize(r.c_str(), nullptr, false, wide ? wrap : -1.0f);
  ImGui::PopFont();
  float bx = 0, by = 0;
  graphpt::boxBeside(m.x, m.y, std::ceil(ts.x) + 2.0f * pad.x, std::ceil(ts.y) + 2.0f * pad.y, g0.x, g0.y, g1.x, g1.y, bx, by);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
  ImGui::SetNextWindowPos(ImVec2(bx, by));
  ImGui::BeginTooltip();
  ImGui::PushFont(app().fontMono, 11.0f);
  if (wide) ImGui::PushTextWrapPos(pad.x + wrap);
  ImGui::TextUnformatted(r.c_str());
  if (wide) ImGui::PopTextWrapPos();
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
  if (px >= 0) { pui::devItemHere(t.pid(px), p0, p1); pui::nameParamChild(t.pid(px), "graph"); }  // GSF: the pad is a second control of px: params/x/graph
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
  // K-538: measured from the press (PadDrag), so the value stays with the pointer past an edge and on stepped parameters.
  PadDrag& pd = padDrag(gid);
  if (ImGui::IsItemActivated()) {
    pd.x.end(), pd.y.end();
    if (jump && !io.KeyShift) {
      const double jx = (io.MousePos.x - p0.x) / w, jy = invertY ? (io.MousePos.y - p0.y) / h : (p1.y - io.MousePos.y) / h;
      if (px >= 0) setNorm(px, jx, true), pd.x.begin(std::clamp(jx, 0.0, 1.0), io.MousePos.x, 1.0 / w);
      if (py >= 0) setNorm(py, jy, true), pd.y.begin(std::clamp(jy, 0.0, 1.0), io.MousePos.y, (invertY ? 1.0 : -1.0) / h);
    }
  }
  if (act) {
    const double fine = io.KeyShift ? 0.15 : 1.0;
    const double perX = fine / w, perY = (invertY ? 1.0 : -1.0) * fine / h;
    if (px >= 0) {
      if (!pd.x.on) pd.x.begin(norm(px), io.MousePos.x, perX);
      const double n = pd.x.at(io.MousePos.x, perX, 0.0, 1.0);
      if (std::fabs(n - norm(px)) > 1e-12) setNorm(px, n, true);
    }
    if (py >= 0) {
      if (!pd.y.on) pd.y.begin(norm(py), io.MousePos.y, perY);
      const double n = pd.y.at(io.MousePos.y, perY, 0.0, 1.0);
      if (std::fabs(n - norm(py)) > 1e-12) setNorm(py, n, true);
    }
  }
  if (ImGui::IsItemDeactivated()) pd.x.end(), pd.y.end();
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
    graphReadout(r, p0, p1);
  }
  changed |= padKeys(a, t, p0, p1, px, py, invertY);  // K-475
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
// A role colour as text on ui::face::plate over a section, readable whatever the theme.
inline ImU32 plateInk(const Canvas& cv, ImU32 col) {
  const auto& P = theme::pal();
  return theme::readableOnEach(col, {theme::mix(cv.c.cardBot, P.dark ? P.ink : P.text, P.dark ? 0.16f : 0.06f)});
}

// K-536 (user 2026-12-22): a value that is only shown: its name left, the value right (either may be empty: the other
// one is centred), on a quiet flat plate. No edge, no level, so it does not look like a field to drag or a button.
// Every read-out below and in the editors forwards here. A name that would meet the value is cut with an ellipsis.
inline void plainReadout(const Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, ImU32 valCol = 0,
                         float fontPt = 9.4f, bool dimmed = false, float pad = 7.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ui::face::plate(cv.dl, p0, p1, cv.d(3.0f));
  const float fsz = cv.font(fontPt);
  const ImU32 vc = dimmed ? cv.c.textDim : plateInk(cv, valCol ? valCol : cv.c.text);
  const bool name = label && *label, val = value && *value;
  // small type stands on the line of the 11.5 px words of the buttons and fields in its row
  const float base = fieldBase(cv, std::max(fontPt, 11.5f), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  float vx = p1.x - cv.d(pad);
  if (val) {
    ImGui::PushFont(app().fontMono, fsz);
    if (name) {
      vx -= ui::TextSizeExact(value).x;
      const float vy = fieldTop(base);
      togglelog::noteBase("dusk::plainReadout", p0.y, p1.y, vy + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
      cv.dl->AddText(ImVec2(vx, vy), vc, value);
    } else {
      theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, vc, value);
    }
    ImGui::PopFont();
  }
  if (name) {
    ImGui::PushFont(nullptr, fsz);
    const float ly = std::round(base - drawnBase(ImGui::GetFont(), fsz));  // (textEllipsis draws at the exact size)
    togglelog::noteBase("dusk::plainReadout.name", p0.y, p1.y, ly + drawnBase(ImGui::GetFont(), fsz));
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(pad), ly), std::max(0.0f, vx - (val ? cv.d(6.0f) : 0.0f) - p0.x - cv.d(pad)),
                        dimmed ? cv.c.textFaint : cv.c.textDim, i18n::tr(label));
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
}

// A display-only value with its caption (plainReadout; `frac` and `fillCol` drew a bar, which a read-out no longer has).
inline void infoBar(const Canvas& cv, float x, float y, float w, float h, const char* leftTxt, const char* rightTxt, float frac, ImU32 fillCol,
                    ImU32 valCol, float fontPt = 8.9f) {
  (void)frac, (void)fillCol;
  plainReadout(cv, x, y, w, h, leftTxt, rightTxt, valCol, fontPt, false, 6.0f);
}

// Options of the tinted switches below (set with the chained setters).
struct TintOpts {
  bool dimmed = false;          // the control does not apply now (drawn faded)
  const char* idTag = nullptr;  // an extra ImGui id scope, for a parameter drawn twice
  int idSalt = 0;               // or an id offset
  bool markDev = true;          // the scripted tests find the control here
  ImU32 altLastCol = 0;         // a tint for the last segment
  ImU32 ledCol = 0;             // a toggle's LED colour (0 = the tint)
  float pairW = 0.0f;           // a toggle's [Off | On] width in design px (0 = fitted): OnOffOpts::pairW
  TintOpts& dim(bool v) { dimmed = v; return *this; }
  TintOpts& tag(const char* v) { idTag = v; return *this; }
  TintOpts& salt(int v) { idSalt = v; return *this; }
  TintOpts& dev(bool v) { markDev = v; return *this; }
  TintOpts& lastCol(ImU32 v) { altLastCol = v; return *this; }
  TintOpts& led(ImU32 v) { ledCol = v; return *this; }
  TintOpts& pair(float v) { pairW = v; return *this; }
};

// A segmented choice switch lit in its own tint (one segment per choice, or the first `count`).
inline bool tintSeg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels,
                    int count, ImU32 col, float fontPt = 9.3f, const TintOpts& o = TintOpts()) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const float cw = w / static_cast<float>(n);
  bool changed = false;
  if (o.idTag) ImGui::PushID(o.idTag);
  ImGui::PushID(param + o.idSalt);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  segTrack(cv, ta, tb);  // K-542: one track; the chosen segment is the soft tint of its colour
  for (int i = 0; i < n; ++i) {
    const ImU32 base = (o.altLastCol && i == n - 1) ? o.altLastCol : col;
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##tseg", ImVec2(p1.x - p0.x, p1.y - p0.y));
    pui::nameParamItem(t.pid(param), i);  // K-482 H1
    if (segHit && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur), held = ImGui::IsItemActive();
    pui::paramMenuItem(a, pid, *desc);
    if (o.markDev && i == 0) pui::devItemHere(pid);
    const char* lbl = labels ? i18n::tr(labels[i]) : desc->choices[static_cast<size_t>(i)].c_str();
    segInTrack(cv, ta, tb, n, i, on, hov, held, o.dimmed, base, lbl, fontPt, "dusk::tintSeg");  // dimmed: drawn as a disabled one
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));
    ImGui::PopID();
  }
  ImGui::PopID();
  if (o.idTag) ImGui::PopID();
  return changed;
}

// An on/off toggle with an LED and a title, lit in its own tint. Returns true when clicked.
inline bool tintToggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                       ImU32 col, float fontPt = 9.2f, const TintOpts& o = TintOpts()) {
  {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name, in the section's colour
    if (o.idTag) ImGui::PushID(o.idTag);
    ImGui::PushID(param + o.idSalt);
    OnOffOpts oo;
    oo.accent = col, oo.dimmed = o.dimmed, oo.fontPt = std::max(9.0f, fontPt), oo.markDev = o.markDev, oo.pairW = o.pairW;
    const bool r = onOff(a, t, cv, param, x, y, w, h, label, oo);
    ImGui::PopID();
    if (o.idTag) ImGui::PopID();
    return r;
  }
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
  pui::nameParamItem(t.pid(param));  // K-482 H1
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  const pui::KnobTravel tv = pui::knobTravel(a, pid, *desc);
  const bool changed = pui::dragParamItem(a, pid, *desc, v, 150.0f, false);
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

// Display-only read-out: label left, value right in `valCol`, else `barCol`, else the text colour; `dimmed` greys it for an
// idle section (plainReadout: f0 and f1 drew a bar, which a read-out no longer has).
inline void readoutSpan(const Canvas& cv, float x, float y, float w, float h, const char* label, const char* value, float f0, float f1,
                        ImU32 barCol, ImU32 valCol = 0, bool dimmed = false) {
  (void)f0, (void)f1;
  plainReadout(cv, x, y, w, h, label, value, valCol ? valCol : barCol, 9.4f, dimmed);
}

// The same with the callers' older arguments.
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
  ui::pairs::card(p0, p1);
}

// K-539: the first `shown` of a list's entries in one line, then how many more there are ("A, B, +3"): a list too long for its
// field is shortened by whole entries, never cut.
inline std::string listLine(const std::vector<std::string>& parts, const char* sep, size_t shown) {
  std::string out;
  for (size_t i = 0; i < std::min(shown, parts.size()); ++i) out += (i ? sep : "") + parts[i];
  if (shown < parts.size()) out += (shown ? std::string(sep) : std::string()) + "+" + std::to_string(parts.size() - shown);
  return out;
}

// K-660: the left end of a hint `w` wide in the plot [x0, x1]: in the middle, or, where one of the upright lines a person can
// drag stands there, in the gap between them nearest the middle. The middle again when no gap is wide enough.
inline float clearX(float x0, float x1, float w, std::initializer_list<float> lines, float gap) {
  const float mid = std::round((x0 + x1 - w) * 0.5f);
  float best = mid, dist = 1e9f;
  auto free = [&](float x) {
    for (float l : lines)
      if (l > x - gap && l < x + w + gap) return false;
    return x >= x0 + gap && x + w <= x1 - gap;
  };
  auto test = [&](float x) {
    if (free(x) && std::fabs(x - mid) < dist) best = x, dist = std::fabs(x - mid);
  };
  test(mid);
  for (float l : lines) test(std::ceil(l + gap)), test(std::floor(l - gap - w));
  return best;
}

// K-660: a word that has to stand inside a graph, drawn after the curves: a small ground in the graph's own colour (no
// frame) 2 px round its letters, so nothing runs through it. `ground`: the graph's colour where it is not the well's. A scale
// has its own strip beside the plot instead. Uses the current font, at `size` where it is given (a pushed font has whole
// sizes only).
inline void plotLabel(ImDrawList* dl, ImVec2 at, ImU32 col, const char* text, ImU32 ground = 0, float size = 0) {
  ImFont* font = ImGui::GetFont();
  ImFontBaked* fb = size > 0 ? font->GetFontBaked(size) : ImGui::GetFontBaked();
  float top = 1e9f, bot = -1e9f;
  for (const char* s = text; *s;) {
    unsigned int ch = 0;
    s += ImTextCharFromUtf8(&ch, s, nullptr);
    const ImFontGlyph* g = fb ? fb->FindGlyph(static_cast<ImWchar>(ch)) : nullptr;
    if (g && g->Visible) top = std::min(top, g->Y0), bot = std::max(bot, g->Y1);
  }
  if (bot <= top) return;
  const float w = size > 0 ? font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x : ui::TextSizeExact(text).x;
  dl->AddRectFilled(ImVec2(std::floor(at.x) - 2.0f, std::floor(at.y + top) - 2.0f), ImVec2(std::ceil(at.x + w) + 2.0f, std::ceil(at.y + bot) + 2.0f),
                    ground ? ground : colors().wellBg, 2.0f);
  dl->AddText(font, size > 0 ? size : ImGui::GetFontSize(), at, col, text);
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
  const float x1 = tx + ui::TextSizeExact(text).x;
  audit::legend(at, ImVec2(x1, at.y + h));
  return x1 + cv.d(10.0f);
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

// The plugin's own pages (K-451 standard, level 2; `compact` for level 3 sub-tabs), K-633: one track, the
// tabs touching in it, the chosen one the tinted face in the plugin's family colour (no bar). Page
// choice is view state (never a parameter, never undone, never synced): the caller keeps `*index`.
// `id` keeps each row's buttons apart from any other button with the same text. When `w` > 0 every
// tab gets the same width (w - gaps) / count. Returns true when the page changed.
inline bool pageTabs(const Canvas& cv, const char* id, const char* const* labels, int count, int* index, ImU32 family, float x, float y,
                     bool compact = false, float w = 0.0f, const char* const* hints = nullptr) {
  const float h = compact ? 22.0f : 26.0f, gap = 8.0f;
  const float fpt = compact ? 12.0f : 13.0f;
  const float even = w > 0.0f ? (w - gap * static_cast<float>(count - 1)) / static_cast<float>(count) : 0.0f;
  bool changed = false;
  ImGui::PushID(id);
  // (the row is as wide as it was with gaps: what the gaps took is shared among the tabs)
  const float share = gap * static_cast<float>(count - 1) / static_cast<float>(std::max(1, count));
  float trackW = 0.0f;
  for (int i = 0; i < count; ++i) trackW += (even > 0.0f ? even : pageTabWidth(cv, labels[i], compact)) + share;
  segTrack(cv, cv.p(x, y), cv.p(x + trackW, y + h));
  float cx = x;
  for (int i = 0; i < count; ++i) {
    const float tw = (even > 0.0f ? even : pageTabWidth(cv, labels[i], compact)) + share;
    const ImVec2 p0 = cv.p(cx, y), p1 = cv.p(cx + tw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool ptabHit = ImGui::InvisibleButton("##ptab", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::item(((std::strstr(id, "pages") ? std::string("pages") : gsf::camel(id)) + "/page[#option:" + std::to_string(i) + "]").c_str());  // K-482 H1; GSF: a second row of tabs is named by its id (##curveKind -> curveKind/page[#option:i])
    if (a11ytree::collecting()) {  // K-475 A8b: a page tab named by its text; the shown page is selected
      a11ytree::node(a11y::Role::Tab, a11y::labelText(labels[i]));
      if (*index == i) a11ytree::states(a11y::state::Selected);
    }
    if (ptabHit && *index != i) {
      *index = i;
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), sel = *index == i;
    const ImVec2 f0(p0.x + cv.d(i == 0 ? 2.0f : 1.0f), p0.y + cv.d(2.0f)), f1(p1.x - cv.d(i + 1 == count ? 2.0f : 1.0f), p1.y - cv.d(2.0f));
    const theme::FaceLook look = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), sel, hov, ImGui::IsItemActive(), false, family, "dusk::pageTabs");
    ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(fpt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), p0, p1, look.text, labels[i]);
    ImGui::PopFont();
    if (hov && hints && hints[i]) app().setHint(hints[i]);
    ImGui::PopID();
    cx += tw;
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
  if (a11ytree::collecting()) {  // K-475 A8g
    a11ytree::node(a11y::Role::Button, a11y::buttonName(label, hint));
    a11ytree::states(static_cast<uint16_t>((on ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
  }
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
  if (tracing()) std::fprintf(stderr, "editorgeo %s %s %.1f %.1f %.1f %.1f\n", kind, i18n::contextFree(name), x, y, x + w, y + h);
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
  u = i18n::upper(u);
  return u;
}
inline void text(const Canvas& cv, ImFont* f, float pt, float x, float y, ImU32 col, const char* s) {
  ImGui::PushFont(f, cv.font(pt));
  cv.dl->AddText(cv.p(x, y), col, s);
  ImGui::PopFont();
}
// Text in a row box [y, y + h] (design px) on the Dusk row baseline: level with the values of the fields beside it.
inline void textInRow(const Canvas& cv, ImFont* f, float pt, float x, float y, float h, ImU32 col, const char* s) {
  ImGui::PushFont(f, cv.font(pt));
  cv.dl->AddText(ImVec2(cv.p(x, y).x, rowTextTop(ImGui::GetFont(), cv.font(pt), cv.p(x, y).y, cv.d(h))), col, s);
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
  {  // K-542: the title is a heading (the layout audit's caption: no knob's label), told from the source
    const ImVec2 tsz = ui::TextSizeExact(i18n::tr(title));
    audit::control(ImVec2(cv.p(tx, 0).x, ty), ImVec2(cv.p(tx, 0).x + tsz.x, ty + cv.font(kFTitle)), "header");
  }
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
  pui::nameParamItem(t.pid(param));  // K-482 H1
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

// Face of a button or lone segment (K-542): the soft tint of `tint` when on, a plain raised face otherwise; a neutral
// hairline, no lit border, no underline.
inline void face(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, ImU32 tint) {
  ui::face::toggle(cv.dl, p0, p1, cv.d(4.0f), on, hov, false, false, tint, "dusk::lg::face");
}
inline void faceLabel(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, ImU32 tint, const char* s, float pt = kFBody) {
  const ImU32 tc = theme::switchLook(theme::pal(), on, hov, false, false, tint).text;  // AA on its face, the accent when on
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
  togglelog::noteBase("lg::face", p0.y, p1.y, theme::textTop(ImGui::GetFont(), cv.font(pt), p0.y, p1.y - p0.y) + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, tc, s);  // lit or not: one baseline
  ImGui::PopFont();
}

// One segment of a choice switch over `param` at index `i` of `n` (`raw`: the parameter is a 0..1 value
// read as round(v * (n - 1)), the stereo reference engine's normalised choices). Returns true when chosen.
inline bool segment(App& a, const PluginTarget& t, const Canvas& cv, int param, int i, int n, int cur, float x, float y, float w, float h,
                    const char* label, bool raw, ImU32 tint, const char* gname, float pt = kFBody, const ImVec2* track = nullptr,
                    const dusk::SegSplit* split = nullptr, int cell = -1, int cells = 0) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::PushID(i);
  ImGui::SetCursorScreenPos(p0);
  bool changed = false;
  const bool segHit = ImGui::InvisibleButton("##lgs", ImVec2(p1.x - p0.x, p1.y - p0.y));
  pui::nameParamItem(t.pid(param), i);  // K-482 H1
  if (segHit && i != cur) {
    a.doc.setParam(pid, raw ? (n > 1 ? static_cast<double>(i) / (n - 1) : 0.0) : static_cast<double>(i), false);
    changed = true;
  }
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (i == 0) pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (track) {  // K-542: inside its row's track (track[0], track[1]); in a block of rows it is cell `cell` of `cells`
    dusk::segInTrack(cv, track[0], track[1], cells > 0 ? cells : n, cells > 0 ? cell : i, i == cur, hov, held, false, tint, i18n::tr(label), pt, "dusk::lg::seg", split);
  } else {
    face(cv, p0, p1, i == cur, hov, tint);
    faceLabel(cv, p0, p1, i == cur, hov, tint, i18n::tr(label), pt);
  }
  if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(label));
  ImGui::PopID();
  geo("btn", gname ? gname : "seg", x, y, w, h);
  return changed;
}
// The current index of a choice parameter (see segment()).
inline int choiceOf(App& a, const PluginTarget& t, int param, int n, bool raw) {
  const double v = getParam(a.doc.song(), t.pid(param)).value_or(0.0);
  return gl::clampSafe(static_cast<int>(std::lround(raw ? v * (n - 1) : v)), 0, std::max(0, n - 1));
}
// A choice switch: `n` equal segments in one row, 4 px apart.
inline bool seg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int n,
                bool raw = false, ImU32 tint = 0, bool dead = false, const char* gname = nullptr, float pt = kFBody) {
  if (n <= 0 || !describeParam(a.doc.song(), t.pid(param))) return false;
  const int cur = choiceOf(a, t, param, n, raw);
  bool changed = false;
  ImGui::PushID(param + 104729);
  if (dead) ImGui::BeginDisabled();
  // the hit cells touch (one control for the keyboard, the crowding check and the pointer); the faces are drawn inside
  // the one track by segInTrack, so how they look does not change
  const float gap = 0.0f, cw = w / static_cast<float>(n);
  const ImVec2 track[2] = {cv.p(x, y), cv.p(x + w, y + h)};
  dusk::segTrack(cv, track[0], track[1]);  // K-542: one track
  const dusk::SegSplit split = dusk::segSplit(cv, w, n, pt, [&](int i) { return i18n::tr(labels[i]); });
  for (int i = 0; i < n; ++i)
    changed |= segment(a, t, cv, param, i, n, cur, split.own ? x + split.x[i] : x + (cw + gap) * static_cast<float>(i), y,
                       split.own ? split.x[i + 1] - split.x[i] : cw, h, labels[i], raw, tint, gname, pt, track, &split);
  if (dead) ImGui::EndDisabled();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  return changed;
}

// On / off setting (on at >= 0.5; writes 0 / 1). K-542 (user 2026-12-17): an [Off | On] pair beside the name, in the
// section's colour (no LED-dot switch).
inline bool toggle(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 tint = 0,
                   bool dead = false, const char* gname = nullptr) {
  if (!describeParam(a.doc.song(), t.pid(param))) return false;
  ImGui::PushID(param + 15485863);
  if (dead) ImGui::BeginDisabled();
  OnOffOpts o;
  o.accent = tint, o.fontPt = kFBody;
  const bool changed = onOff(a, t, cv, param, x, y, w, h, label, o);
  if (dead) ImGui::EndDisabled();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  geo("btn", gname ? gname : (label ? label : "toggle"), x, y, w, h);
  return changed && !dead;
}

// A plain push button that is not a parameter.
inline bool button(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on = false, const char* hint = nullptr,
                   ImU32 tint = 0) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  if (a11ytree::collecting()) {  // K-475 A8g
    a11ytree::node(a11y::Role::Button, a11y::buttonName(i18n::tr(label), hint ? i18n::tr(hint) : nullptr));
    a11ytree::states(on ? a11y::state::Pressed : 0);
    a11ytree::hint(hint);
  }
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
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting())  // K-475 A8g: its hint names it, unless the caller does
    a11ytree::node(chevron ? a11y::Role::ComboBox : a11y::Role::Button, hint ? a11y::firstSentence(i18n::tr(hint)) : std::string(), value);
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

// A parameter as a horizontal value bar: label left, value right, its level behind them.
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
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  ImGui::InvisibleButton("##lgv", ImVec2(p1.x - p0.x, p1.y - p0.y));
  pui::nameParamItem(t.pid(param));  // K-482 H1
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = !dead && pui::dragParamTrack(a, pid, *desc, v, p0.x, p1.x - p0.x, true);
  if (dead) ImGui::EndDisabled();
  const double disp = changed ? v : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(4.0f);
  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, tint, hov, act, dead, 0, true, &fmt);
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  togglelog::noteBase("lg::valueBar.name", p0.y, p1.y, ly + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  cv.dl->AddText(ImVec2(p0.x + cv.d(dusk::kBarPad), ly), look.name, lbl);
  const float nameW = ui::TextSizeExact(lbl).x;
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(kFValue));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  noteFieldRoom("lg::valueBar", cv, *desc, fmt, disp, lbl, nameW, p1.x - p0.x - cv.d(2.0f * dusk::kBarPad));
  const float vy = fieldTop(fieldBase(cv, kFBody, p0.y, p1.y - p0.y));  // on the name's line
  noteBar(cv, p0, p1, lbl, kFBody, vsz.x);
  togglelog::noteBase("lg::valueBar", p0.y, p1.y, vy + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  cv.dl->AddText(ImVec2(p1.x - cv.d(dusk::kBarPad) - vsz.x, vy), look.value, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  if (dead) dimCover(cv, x, y, w, h);
  geo("btn", lbl, x, y, w, h);
  return changed;
}

// A choice parameter as a drop-down field (label left, value right, chevron; scroll steps through it).
// `textTop`: the rule its words stand on (nullptr: theme::textTop, the line of the value bars, pairs and buttons of its row).
inline bool combo(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label,
                  float (*textTop)(ImFont*, float, float, float) = nullptr) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param + 49979687);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();  // K-544: a field (the crowding check takes an even section grid of fields as layout)
  if (ImGui::InvisibleButton("##lgc", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##lgc_pop");
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
    if (next != cur) a.doc.setParam(pid, static_cast<double>(next), false), changed = true;
  }
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll to change)"), {i18n::trParam(desc->name), i18n::tr(desc->choices[static_cast<size_t>(cur)].c_str())}));
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(chevX - cv.d(6.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  // the name and the chosen word on the line of the value bars, pairs and buttons of their row (`textTop`: a caller's own row rule)
  const float ty = (textTop ? textTop : &theme::textTop)(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  if (label && *label) {
    togglelog::noteBase("lg::combo.name", p0.y, p1.y, ty + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
    cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ty), cv.c.textDim, i18n::tr(label));
  }
  ImGui::PopFont();
  const char* cs = desc->choices[static_cast<size_t>(cur)].c_str();
  ImGui::PushFont(nullptr, cv.font(kFBody));  // K-544: a drop-down's value in the UI sans, as every other drop-down
  const ImVec2 vsz = ui::TextSizeExact(cs);
  const float vy = ty;
  togglelog::noteBase("lg::combo", p0.y, p1.y, vy + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
  if (togglelog::armed()) {
    float widest = 0;
    for (const auto& c : desc->choices) widest = std::max(widest, ui::TextSizeExact(c.c_str()).x);
    const bool named = label && *label;  // (a list with no name beside it: only its arrow)
    const float room = chevX - cv.d(19.0f) - p0.x - (named ? ui::TextSizeExact(i18n::tr(label)).x : 0.0f) - widest;
    togglelog::noteField("lg::combo", named ? i18n::tr(label) : cs, named ? room / cv.d(1.0f) : 99.0f, 10.0f - 3.4f);
  }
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
  if (hov) a.setHint(keycaps::fill(hint ? i18n::N_("%s  \xC2\xB7  %s   (click \xC2\xB7 right-click for menu)") : i18n::N_("%s   (click \xC2\xB7 right-click for menu)"),
                                   {i18n::tr(label), hint ? std::string(i18n::tr(hint)) : std::string()}));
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
    const double nv = gl::clampSafe(static_cast<double>(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1)), desc->min, desc->max);
    if (static_cast<int>(nv) != cur) a.doc.setParam(pid, nv, false), changed = true;
  }
  const std::string vs = text(cur);
  if (hov) a.setHint(keycaps::fill(hint ? i18n::N_("%s: %s  \xC2\xB7  %s   (click to pick \xC2\xB7 scroll \xC2\xB7 right-click to type)") : i18n::N_("%s: %s   (click to pick \xC2\xB7 scroll \xC2\xB7 right-click to type)"),
                                   {i18n::trParam(desc->name), vs, hint ? std::string(i18n::tr(hint)) : std::string()}));
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(11.0f);
  chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.4f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(chevX - cv.d(6.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(kFBody), p0.y, p1.y - p0.y);
  if (label && *label) {
    togglelog::noteBase("lg::routeField.name", p0.y, p1.y, ty + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
    cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), ty), cv.c.textDim, i18n::tr(label));
  }
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(kFValue));  // a route number or "none": the read-out face
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = fieldTop(fieldBase(cv, kFBody, p0.y, p1.y - p0.y));  // on the name's line
  togglelog::noteBase("lg::routeField", p0.y, p1.y, vy + drawnBase(ImGui::GetFont(), ImGui::GetFontSize()));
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
