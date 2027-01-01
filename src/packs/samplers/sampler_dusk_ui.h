// Gridline - "samplers" pack: helpers for the Option A editors of Folio, Multisampler and the preset
// stand-in, on top of app/DuskGridUi.h and synths/synths_dusk_ui.h (read-only there; kept in this pack so the
// shared headers stay untouched). Every colour comes from the theme (theme::pal, theme::litRole).
//   - switches and segmented choices over values kept in a plugin's data (not parameters): drawn like the
//     parameter switches, one undo step per click through the caller's commit;
//   - a knob over a free value (a zone's root, tune, gain ...): drag, Shift for fine, double-click resets,
//     scroll steps; the caller commits with a merge key and the drag ends the gesture on release;
//   - small text helpers (note names, a right-aligned caption, an info line that cuts with an ellipsis).
#pragma once
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include "../synths/synths_dusk_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs {
namespace duskx = synths::duskx;
}
namespace gl::packs::samplerui {

using dusk::Canvas;

// An item id carrying its visible label before the "##" (dev scripts find the item by its label).
inline std::string labelledId(const char* label, const char* id) { return std::string(label ? label : "") + id; }

inline std::string noteName(int n) {
  static const char* nm[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  n = std::clamp(n, 0, 127);
  return std::string(nm[n % 12]) + std::to_string(n / 12 - 1);
}
inline bool isBlackKey(int n) {
  const int pc = ((n % 12) + 12) % 12;
  return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

// The face of a switch (lit: tinted fill, border and bottom bar in `tone`; off: raised), with an optional LED.
inline void switchFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* label, ImU32 tone, bool led,
                       float fontPt = 10.0f, bool dimmed = false) {
  // K-542: the soft tint of the tone when on, a plain face when off; no lit border, no underline (dimmed: as a disabled one)
  const theme::FaceLook look = ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, false, dimmed, tone, "samplerui::switchFace");
  const float fsz = cv.font(std::max(9.0f, fontPt));
  ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
  const ImU32 tc = look.text;
  if (led) {
    const ImVec2 lc(p0.x + cv.d(8.5f), (p0.y + p1.y) * 0.5f);
    const float lr = cv.d(2.8f);
    if (on) {
      if (cv.c.dark) cv.dl->AddCircleFilled(lc, lr * 2.0f, theme::withAlpha(tone, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, lr, tone, 14);
    } else {
      cv.dl->AddCircleFilled(lc, lr, cv.c.fieldBg, 14);
      cv.dl->AddCircle(lc, lr, cv.c.textFaint, 14, 1.0f);
    }
    const float ty = theme::textTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y);
    const float tx0 = p0.x + cv.d(15.0f);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(tx0, ty), std::max(4.0f, p1.x - cv.d(3.5f) - tx0), tc, label);
  } else {
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, p1, tc, label);
  }
  ImGui::PopFont();
}

// A switch over a value in the plugin's data: returns true when clicked (the caller flips and commits).
inline bool dataToggle(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, ImU32 tone,
                       const std::string& hint, bool led = true, float fontPt = 10.0f) {
  if (led) {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name (true: the caller flips the value)
    dusk::OnOffOpts o;
    o.accent = tone, o.fontPt = std::max(9.0f, fontPt);
    const int pick = dusk::onOffDraw(cv, labelledId(label, id).c_str(), x, y, w, h, label, on, o, [&](int side) {
      if (side < 0) gsf::live::autoItem(id);  // K-482 H1: the switch keeps its name
      if (ImGui::IsItemHovered()) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click Off or On)") : i18n::N_("%s: off   (click Off or On)"), {hint}));
    });
    return pick >= 0;
  }
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(labelledId(label, id).c_str(), ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered();
  switchFace(cv, p0, p1, on, hov, label, tone, led, fontPt);
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {hint}));
  return clicked;
}

// A segmented choice over a value in the plugin's data: returns the clicked option (or the one scrolled to), else -1.
inline int dataSeg(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int cur, ImU32 tone,
                   const std::string& hint, float fontPt = 10.0f, float gap = 3.0f) {
  int out = -1;
  ImGui::PushID(id);
  // K-544 (user 12-18: "everywhere there's a mono, poly... control should be that joined bar ... like we did with
  // plasma"): one track with a segment per choice, not boxes `gap` apart (gap is kept for callers; unused)
  (void)gap;
  const float cw = w / static_cast<float>(n);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool dsHit = ImGui::InvisibleButton(labelledId(labels[i], "##ds").c_str(), ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::autoItem(id, {}, "#option:" + std::to_string(i)); if (dsHit && i != cur) out = i;
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    dusk::segInTrack(cv, ta, tb, n, i, i == cur, hov, held, false, tone, labels[i], fontPt, "samplerui::dataSeg");
    if (hov) {
      a.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll)"), {hint, labels[i]}));
      if (ImGui::GetIO().MouseWheel != 0.0f) {
        const int next = gl::clampSafe(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, n - 1);
        if (next != cur) out = next;
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  return out;
}

// A plain action button (raised face, centred text). `active` lights it like a switch.
inline bool actionButton(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, const std::string& hint,
                         bool active = false, float fontPt = 10.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(labelledId(label, id).c_str(), ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool hov = ImGui::IsItemHovered();
  switchFace(cv, p0, p1, active, hov, label, cv.c.hot, false, fontPt);
  if (hov && !hint.empty()) a.setHint(hint);
  return clicked;
}

// Knob over a free value (no parameter): drawn like duskx::knobCompact. Vertical drag over 150 px of travel
// (Shift: a tenth), double-click resets to d.def, scroll steps by `step` (or 1/100 of the travel). Returns true
// while it changed `v`. The drag ends the undo gesture on release.
inline bool freeKnob(App& a, const Canvas& cv, const char* id, double& v, const ParamDesc& d, float cx, float y, float diam, const char* label, float cellW,
                     ImU32 tone, const std::function<std::string(double)>& fmt = {}, double step = 0.0, bool dimmed = false) {
  ImGui::PushID(id);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(center.x - r, center.y - r));
  ImGui::InvisibleButton(labelledId(label, "##fk").c_str(), ImVec2(r * 2.0f, r * 2.0f));
  gsf::live::autoItem(id);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  ImGuiIO& io = ImGui::GetIO();
  // The drag's position in the travel, kept across frames so a stepped value follows slow drags too.
  static ImGuiID dragId = 0;
  static double dragNorm = 0.0;
  if (ImGui::IsItemActivated()) dragId = ImGui::GetItemID(), dragNorm = d.toNormalized(v);
  bool changed = false;
  double nv = v;
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    nv = d.def;
  } else if (act && io.MouseDelta.y != 0.0f) {
    if (dragId != ImGui::GetItemID()) dragId = ImGui::GetItemID(), dragNorm = d.toNormalized(v);
    dragNorm = std::clamp(dragNorm - static_cast<double>(io.MouseDelta.y) / (150.0 * cv.s) * (io.KeyShift ? 0.1 : 1.0), 0.0, 1.0);
    nv = d.fromNormalized(dragNorm);
  } else if (hov && io.MouseWheel != 0.0f) {
    if (step > 0) nv = d.clamp(v + (io.MouseWheel > 0 ? step : -step));
    else nv = d.fromNormalized(std::clamp(d.toNormalized(v) + (io.MouseWheel > 0 ? 0.01 : -0.01), 0.0, 1.0));
  }
  if (nv != v) {  // a user edit only (a stored value off the step is shown as it is, never rewritten)
    if (step > 0) nv = d.clamp(std::round(nv / step) * step);
    if (nv != v) v = nv, changed = true;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  const std::string vs = fmt ? fmt(v) : d.format(v);
  if (hov) a.setHint(keycaps::fill(i18n::N_("%s: %s   (drag, Shift for fine, double-click to reset, scroll)"), {std::string(d.name), vs}));

  const float norm = static_cast<float>(std::clamp(d.toNormalized(v), 0.0, 1.0));
  const bool bipolar = d.min < 0.0 && d.max > 0.0;
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, an = a0 + norm * (a1 - a0);
  const float from = bipolar ? (a0 + a1) * 0.5f : a0;
  const float th = cv.d(diam >= 36.0f ? 3.0f : diam >= 26.0f ? 2.4f : 2.1f);
  const float rr = r - th * 0.5f;
  const ImU32 vc = duskx::dimmedCol(cv, tone ? tone : cv.c.accent, dimmed);
  cv.dl->PathArcTo(ImVec2(center.x, center.y + cv.d(0.6f)), rr, a0, a1, 28);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(center, rr, a0, a1, 28);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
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
  cv.dl->AddCircle(center, cr, (act || hov) ? vc : cv.c.fieldBorder, 24, 1.0f);
  cv.dl->AddLine(ImVec2(center.x + std::cos(an) * cr * 0.24f, center.y + std::sin(an) * cr * 0.24f),
                 ImVec2(center.x + std::cos(an) * cr * 0.84f, center.y + std::sin(an) * cr * 0.84f), dimmed ? cv.c.textDim : act ? vc : cv.c.textHi,
                 cv.d(1.7f));
  const float cw = cv.d(cellW), lx0 = center.x - cw * 0.5f;
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 2.5f);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(28.0f)), true);
  ImGui::PushFont(nullptr, cv.font(9.8f));
  const ImVec2 lsz = ui::TextSizeExact(label);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), act ? vc : cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.2f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), lp.y + cv.d(12.0f)), act ? cv.c.textHi : cv.c.text, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

// One line of text in the theme's text font at a design position, cut with an ellipsis at `w`.
inline void line(const Canvas& cv, float x, float y, float w, const char* text, ImU32 col, float pt = 10.0f, bool mono = false, bool bold = false) {
  ImFont* f = mono ? (bold ? app().fontMonoBold : app().fontMono) : (bold ? app().fontBold : nullptr);
  ImGui::PushFont(f, cv.font(pt));
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(pt), cv.p(x, y), cv.d(w), col, text);
  ImGui::PopFont();
}

// Width of a text in design px.
inline float textW(const Canvas& cv, const char* text, float pt = 10.0f, bool mono = false) {
  ImGui::PushFont(mono ? app().fontMono : nullptr, cv.font(pt));
  const float w = ui::TextSizeExact(text).x / cv.s;
  ImGui::PopFont();
  return w;
}

}  // namespace gl::packs::samplerui
