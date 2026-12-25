// Gridline: B2 plugin header, small switches for the synths, modulation and seltmann editors (phase 2).
// Each control is 22 px tall on the header's centre line, drawn at the ImGui cursor inside the
// header's switches group (pui::HeaderParts::switches). Parameter edits go through pui::setParamValue
// (one undo step, shared in a collaboration), and right-click opens the parameter's own menu.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include "../../core/I18n.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::hdr {

inline constexpr float kCtl = 22.0f;  // the header's control height
inline constexpr float kGap = 6.0f;   // between two switches of one editor
// The switches' width as reported to the header (HeaderParts::switchesW): whole px plus 1 px, so the header's
// rounded placement never puts the group's right edge past the room it was given (it folds to the strip instead).
inline float width(float drawn) { return std::ceil(drawn) + 1.0f; }

// A toggle parameter as a lit text button (its label), `w` px wide (0: the label's width).
inline float toggleW(const char* label) {
  return std::ceil(ImGui::CalcTextSize(i18n::tr(label)).x + ImGui::GetStyle().FramePadding.x * 2 + 8);
}
// Draws at the cursor and moves the cursor `kGap` past its right edge on the same line.
inline void toggle(App& a, const PluginTarget& t, int param, const char* label, const char* hint = nullptr, float w = 0) {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool on = pui::paramValue(a, t, param) >= 0.5;
  const float bw = w > 0 ? w : toggleW(label);
  ImGui::SetCursorScreenPos(ImVec2(at.x, std::round(at.y + (kCtl - ImGui::GetFrameHeight()) * 0.5f)));
  ImGui::PushID(param);
  if (ui::TextButton(i18n::tr(label), on, bw, hint)) pui::setParamValue(a, t, param, on ? 0.0 : 1.0);
  ImGui::PopID();
  pui::paramContextMenu(a, t.pid(param), at, ImVec2(at.x + bw, at.y + kCtl));
  ImGui::SetCursorScreenPos(ImVec2(at.x + bw + kGap, at.y));
}

// A choice parameter as a segmented control with the editor's own short labels (the stored choice
// names can be longer), after a dim caption.
inline float segW(const char* caption, const char* const* labels, int n) {
  const float pad = ImGui::GetStyle().FramePadding.x;
  float seg = 0;
  for (int i = 0; i < n; ++i) seg = std::max(seg, ImGui::CalcTextSize(i18n::tr(labels[i])).x + pad * 2);
  const float cap = caption && *caption ? ImGui::CalcTextSize(i18n::tr(caption)).x + 8 : 0.0f;
  return std::ceil(cap + seg * static_cast<float>(n) + 4);
}
inline void seg(App& a, const PluginTarget& t, int param, const char* caption, const char* const* labels, int n, const char* hint = nullptr) {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  float x = at.x;
  if (caption && *caption) {
    const char* c = i18n::tr(caption);
    ImGui::GetWindowDrawList()->AddText(ImVec2(x, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, kCtl)), theme::pal().textDim, c);
    x += ImGui::CalcTextSize(c).x + 8;
  }
  int idx = gl::clampSafe(static_cast<int>(std::lround(pui::paramValue(a, t, param))), 0, n - 1);
  ImGui::SetCursorScreenPos(ImVec2(x, at.y));
  ImGui::PushID(param);
  pui::nameNextSegmented(t.pid(param));  // GSF: …/params/x[#option:k], not hseg[#option:k]
  if (ui::Segmented("##hseg", labels, n, &idx, 0, kCtl)) pui::setParamValue(a, t, param, idx);
  ImGui::PopID();
  const ImVec2 r1 = ImGui::GetItemRectMax();
  if (hint && ImGui::IsMouseHoveringRect(at, ImVec2(r1.x, at.y + kCtl))) ui::Hint(hint);
  pui::paramContextMenu(a, t.pid(param), ImVec2(x, at.y), ImVec2(r1.x, at.y + kCtl));
  ImGui::SetCursorScreenPos(ImVec2(r1.x + kGap, at.y));
}

// A live status text (dim), `w` px wide, right-aligned in it, on the centre line. Not interactive.
inline float textW(const std::string& s) { return std::ceil(ImGui::CalcTextSize(s.c_str()).x); }
inline void text(const std::string& s, float w, bool lit, const char* hint = nullptr) {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float tw = ImGui::CalcTextSize(s.c_str()).x;
  const auto& P = theme::pal();
  ImGui::GetWindowDrawList()->AddText(ImVec2(std::round(at.x + w - tw), theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, kCtl)),
                                      lit ? P.textDim : P.textFaint, s.c_str());
  if (hint && ImGui::IsMouseHoveringRect(at, ImVec2(at.x + w, at.y + kCtl))) ui::Hint(hint);
  ImGui::SetCursorScreenPos(ImVec2(at.x + w + kGap, at.y));
}
// K-518 (user approved 2026-12-11): a live value as a framed readout (a field: its label dim at the left, the value at the right),
// `w` px wide, on the centre line. Not interactive. Reads as part of the header, where bare text floated.
inline float readoutW(const std::string& label, const std::string& value) {
  return std::ceil(ImGui::CalcTextSize(label.c_str()).x + ImGui::CalcTextSize(value.c_str()).x) + 22.0f;
}
inline void readout(const std::string& label, const std::string& value, float w, ImU32 valueCol = 0, const char* hint = nullptr) {
  const ImVec2 at = ImGui::GetCursorScreenPos(), p1(at.x + w, at.y + kCtl);
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(at, p1, P.field, 4.0f);
  dl->AddRect(at, p1, P.line, 4.0f, 0, 1.0f);
  const float ty = theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, kCtl);
  dl->AddText(ImVec2(std::round(at.x + 8.0f), ty), P.textDim, label.c_str());
  const float vw = ImGui::CalcTextSize(value.c_str()).x;
  dl->AddText(ImVec2(std::round(p1.x - 8.0f - vw), ty), valueCol ? valueCol : P.text, value.c_str());
  if (hint && ImGui::IsMouseHoveringRect(at, p1)) ui::Hint(hint);
  ImGui::SetCursorScreenPos(ImVec2(at.x + w + kGap, at.y));
}
// The group's end: an empty item at the last control's right edge (the gap after it taken back), so the
// header's EndGroup measures exactly what was drawn.
inline void end() {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(ImVec2(at.x - kGap, at.y));
  ImGui::Dummy(ImVec2(0, kCtl));
}

// The frame an editor last drew its own title band with its switches (drawn alone, without the header).
// Read by the "hb2" dev command (hb2_dev_ui.cpp): under the header no converted editor draws it.
inline std::map<std::string, int>& ownBandFrames() {
  static std::map<std::string, int> m;
  return m;
}
inline void noteOwnBand(const char* type) { ownBandFrames()[type] = ImGui::GetFrameCount(); }

}  // namespace gl::packs::hdr
