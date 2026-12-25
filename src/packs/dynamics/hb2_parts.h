// Gridline - plugin header B2, phase 2 (group 2 packs: dynamics, autox, creative, flex, utility, edison):
// the editors' own switches drawn on the shared header row (pui::HeaderParts::switches). Interface px, every
// control 22 px tall on the row's centre line, controls 6 px apart. A parameter's control keeps what the band's
// control did: the same values, the same undo step (a plain parameter edit, or one whole-state edit for the
// settings the engine prepares buffers for), the parameter menu on right-click, and the dev / audit hooks.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../app/LayoutAudit.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Params.h"
#include "../../core/PluginInfo.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::hb2 {

inline constexpr float kCtl = 22.0f;  // the header's control height
inline constexpr float kGap = 6.0f;   // between two switches of one editor

// Laid out left to right from the cursor the header gives the switches.
struct Row {
  ImVec2 at;
  float x;
  Row() : at(ImGui::GetCursorScreenPos()), x(at.x) {}
  // Cursor for an item `h` px tall, centred on the row.
  void place(float h) const { ImGui::SetCursorScreenPos(ImVec2(std::round(x), std::round(at.y + (kCtl - h) * 0.5f))); }
  void advance(float w) { x += w + kGap; }
};

inline float captionW(const char* caption) { return caption && *caption ? ImGui::CalcTextSize(i18n::tr(caption)).x + 8.0f : 0.0f; }
inline void caption(Row& r, const char* text) {
  if (!text || !*text) return;
  const char* c = i18n::tr(text);
  ImGui::GetWindowDrawList()->AddText(ImVec2(std::round(r.x), theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), r.at.y, kCtl)),
                                      theme::pal().textDim, c);
  r.x += ImGui::CalcTextSize(c).x + 8.0f;
}

// The parameter edit the band's control made: a plain edit, or (`built`) one whole-state edit.
inline void setValue(App& a, const PluginTarget& t, int param, double v, bool built) {
  if (!built) {
    a.doc.setParam(t.pid(param), v, false);
    return;
  }
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  PluginState ns = *sp;
  normalizePluginState(ns);
  if (param < 0 || static_cast<size_t>(param) >= ns.params.size()) return;
  ns.params[static_cast<size_t>(param)] = static_cast<float>(v);
  setPluginState(a, t, ns, "plugin option");
}
inline void hooks(App& a, const PluginTarget& t, int param) {
  const ParamId pid = t.pid(param);
  audit::bindControl(pid);
  pui::devItemHere(pid);
  (void)a;
}

// One of n (labels in English, translated when drawn): cell i sets valueOf(i) (default i), the lit cell is `cur`
// (default: the stored value rounded).
inline float segW(const char* cap, const char* const* labels, int n) {
  float seg = 0;
  const float pad = ImGui::GetStyle().FramePadding.x;
  for (int i = 0; i < n; ++i) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(labels[i])).x + pad * 2);
  return std::ceil(captionW(cap) + seg * static_cast<float>(n) + 4.0f);
}
inline void seg(App& a, const PluginTarget& t, Row& r, int param, const char* cap, const char* const* labels, int n, const char* hint = nullptr,
                const char* const* hints = nullptr, bool built = false, int cur = -1, const std::function<double(int)>& valueOf = nullptr) {
  const float w = segW(cap, labels, n);
  const float x0 = r.x;
  caption(r, cap);
  if (cur < 0) cur = gl::clampSafe(static_cast<int>(std::lround(pui::paramValue(a, t, param))), 0, std::max(0, n - 1));
  float seg = 0;
  const float pad = ImGui::GetStyle().FramePadding.x;
  for (int i = 0; i < n; ++i) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(labels[i])).x + pad * 2);
  ImGui::PushID(param + 7919);
  r.place(kCtl);
  int idx = cur;
  pui::nameNextSegmented(t.pid(param));  // GSF: …/params/x[#option:k], not hb2seg[#option:k] (two header switches clashed)
  if (ui::Segmented("##hb2seg", labels, n, &idx, seg, kCtl, hints) && idx != cur) setValue(a, t, param, valueOf ? valueOf(idx) : idx, built);
  hooks(a, t, param);
  const ImVec2 r1 = ImGui::GetItemRectMax();
  if (hint && ImGui::IsMouseHoveringRect(ImVec2(x0, r.at.y), ImVec2(r1.x, r.at.y + kCtl))) ui::Hint(hint);
  pui::paramContextMenu(a, t.pid(param), ImVec2(x0, r.at.y), ImVec2(x0 + w, r.at.y + kCtl));
  ImGui::PopID();
  r.x = x0;
  r.advance(w);
}

// An on / off switch (lit while on; `invert`: lit while the parameter is 0).
inline float togW(const char* label) { return std::ceil(ui::TextButtonWidth(label)); }
inline void tog(App& a, const PluginTarget& t, Row& r, int param, const char* label, const char* hint = nullptr, bool built = false, bool invert = false) {
  const bool raw = pui::paramValue(a, t, param) >= 0.5;
  const bool on = raw != invert;
  const float w = togW(label);
  ImGui::PushID(param + 15485863);
  r.place(ImGui::GetFrameHeight());
  if (ui::TextButton(label, on, w, hint)) setValue(a, t, param, raw ? 0.0 : 1.0, built);
  hooks(a, t, param);
  pui::paramMenuItem(a, t.pid(param));
  ImGui::PopID();
  r.advance(w);
}

// A plain push button (not a parameter): returns true when clicked.
inline float buttonW(const char* label) { return std::ceil(ui::TextButtonWidth(label)); }
inline bool button(Row& r, const char* label, const char* hint = nullptr) {
  const float w = buttonW(label);
  r.place(ImGui::GetFrameHeight());
  const bool clicked = ui::TextButton(label, false, w, hint);
  r.advance(w);
  return clicked;
}

// A read-out (dim caption, then the value), not a control.
inline float readoutW(const char* cap, const char* value) { return std::ceil(captionW(cap) + ImGui::CalcTextSize(value).x); }
inline void readout(Row& r, const char* cap, const char* value) {
  caption(r, cap);
  ImGui::GetWindowDrawList()->AddText(ImVec2(std::round(r.x), theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), r.at.y, kCtl)),
                                      theme::pal().text, value);
  r.advance(ImGui::CalcTextSize(value).x);
}

// The switches' width for the header (HeaderParts::switchesW): the n items laid out by Row (their widths plus the
// gaps between them) and 1 px, so the header's rounding of where they start never puts their right edge on the
// window items or the window's edge.
inline float total(std::initializer_list<float> ws) {
  float s = 0;
  int n = 0;
  for (float w : ws)
    if (w > 0) s += w, ++n;
  return n ? std::ceil(s + kGap * static_cast<float>(n - 1)) + 1.0f : 0.0f;
}

// Dev / test (GRIDLINE_HB2_TRACE): one line per editor drawn under the shared header, for tests/hb2_g2_app.cmake:
//   hb2 <type> hdr <0|1> named <0|1> body <top y> <bottom y> row <y0> <y1> strip <0|1> <y1> fold <n> items <name x0 y0 x1 y1 ...>
// `body` is where the editor's visible area starts (screen px, the canvas top after its crop).
inline void trace(const PluginTarget& t, const char* type, float bodyTop, float bodyBottom) {
  static const bool on = std::getenv("GRIDLINE_HB2_TRACE") != nullptr;
  if (!on) return;
  const bool hdr = pui::headerDrawn(t);
  std::string s = std::string("hb2 ") + type + " hdr " + (hdr ? "1" : "0") + " named " + (headerShowedName(t) ? "1" : "0");
  char b[96];
  std::snprintf(b, sizeof b, " body %.0f %.0f", bodyTop, bodyBottom);
  s += b;
  if (const pui::HeaderLayout* L = pui::headerLayout(t); L && hdr) {
    std::snprintf(b, sizeof b, " row %.0f %.0f strip %d %.0f fold %d items", L->rowY0, L->rowY1, L->strip ? 1 : 0, L->stripY1, L->fold);
    s += b;
    for (const auto& [nm, rc] : L->items) {
      std::snprintf(b, sizeof b, " %s %.0f %.0f %.0f %.0f", nm.c_str(), rc.x, rc.y, rc.z, rc.w);
      s += b;
    }
  }
  std::fprintf(stderr, "%s\n", s.c_str());
}
// The same for an editor drawn on one canvas (dusk::Canvas) whose band the header crops (40 design px).
template <class Canvas>
inline void traceCanvas(App& a, const PluginTarget& t, const Canvas& cv) {
  const PluginState* sp = t.state(a.doc.song());
  trace(t, sp ? sp->type.c_str() : "?", cv.p(0, pui::headerDrawn(t) ? 40.0f : 0.0f).y, cv.p(0, cv.h).y);
}

}  // namespace gl::packs::hb2
