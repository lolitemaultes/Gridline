// Gridline — free-state controls in the Dusk Grid look (DuskGridUi.h) for editors whose
// controls are not slot parameters: view switches, session actions, read-outs, cards with a
// title. Used by Loupe's stage-and-inspector form and Kerf's stage-region-tabs form. Every
// colour comes from the canvas palette (theme roles), so Dark and Light both follow the theme.
#pragma once
#include "A11yTree.h"  // K-475 A8b
#include "app/GsfLive.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include "DuskGridUi.h"

namespace gl::duskfree {
using dusk::Canvas;

// The top for `font` at `size` so its baseline is the box's shared baseline: the mono face's
// cap-centred line (dusk's value read-outs sit on it), so a caption, a value and a toggle's word in
// one row share one baseline whatever their face.
inline float rowTop(ImFont* font, float size, float top, float h) { return dusk::rowTextTop(font, size, top, h); }

// Raised (or lit) face of a button.
// K-542: a lit face is the one switch face (the soft tint, no lit edge); returns its colours (text: the label's ink).
inline theme::FaceLook face(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool lit, bool hov, bool act, ImU32 litCol = 0) {
  const float r = cv.d(3.0f);
  if (lit) return ui::face::toggle(cv.dl, p0, p1, r, true, hov, act, false, litCol ? litCol : cv.c.hot, "duskfree::face");
  if (act) {
    cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
  }
  return theme::FaceLook{0, 0, hov ? cv.c.textHi : cv.c.text};
}

// Icon button. `right` is set on a right click. Returns true on a left click.
inline bool iconBtn(const Canvas& cv, const char* id, float x, float y, float w, float h, ui::Icon icon, bool lit, bool enabled, const char* hint,
                    bool* right = nullptr, ImU32 litCol = 0, float glyph = 15.0f) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  if (a11ytree::collecting()) {  // K-475 A8b: named by its hint (shown on hover); lit = pressed
    a11ytree::node(a11y::Role::Button, "");
    a11ytree::hint(hint);
    a11ytree::states(static_cast<uint16_t>((lit ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
  }
  const bool hov = ImGui::IsItemHovered() && enabled, act = ImGui::IsItemActive() && enabled && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  if (right) *right = enabled && ImGui::IsItemClicked(ImGuiMouseButton_Right);
  face(cv, p0, p1, lit, hov, act, litCol);
  const ImU32 gc = !enabled ? theme::withAlpha(cv.c.textFaint, 0.7f) : lit ? (litCol ? litCol : cv.c.hot) : hov ? cv.c.textHi : cv.c.text;
  ui::drawIcon(cv.dl, icon, ImVec2(std::round((p0.x + p1.x) * 0.5f), std::round((p0.y + p1.y) * 0.5f)), cv.d(glyph), gc);
  if (ImGui::IsItemHovered() && hint && *hint) app().setHint(i18n::tr(hint));
  return enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
}

// Text button (centred label, an optional leading icon). `flat`: no face at rest (menu words).
inline bool textBtn(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool lit, bool enabled, const char* hint,
                    bool flat = false, float pt = 10.5f, ui::Icon lead = ui::Icon::Count) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  if (a11ytree::collecting()) {  // K-475 A8b: named by its text; the hint describes it
    a11ytree::node(a11y::Role::Button, a11y::labelText(label));
    a11ytree::hint(hint);
    a11ytree::states(static_cast<uint16_t>((lit ? a11y::state::Pressed : 0) | (enabled ? 0 : a11y::state::Disabled)));
  }
  const bool hov = ImGui::IsItemHovered() && enabled, act = ImGui::IsItemActive() && enabled;
  theme::FaceLook fl{0, 0, 0};
  if (!flat || lit || hov || act) fl = face(cv, p0, p1, lit && !flat, hov, act);
  const ImU32 tc = !enabled ? cv.c.textFaint : lit ? (fl.text ? fl.text : cv.c.hotText) : hov ? cv.c.textHi : cv.c.text;
  ImGui::PushFont(nullptr, cv.font(pt));
  if (lead != ui::Icon::Count) {
    const float tw = ui::TextSizeExact(label).x, gw = cv.d(14.0f), gap = cv.d(6.0f);
    const float sx = std::round((p0.x + p1.x - tw - gw - gap) * 0.5f);
    ui::drawIcon(cv.dl, lead, ImVec2(sx + gw * 0.5f, std::round((p0.y + p1.y) * 0.5f)), cv.d(13.0f), tc);
    cv.dl->AddText(ImVec2(sx + gw + gap, rowTop(ImGui::GetFont(), cv.font(pt), p0.y, p1.y - p0.y)), tc, label);
  } else {
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, tc, label);
  }
  ImGui::PopFont();
  if (ImGui::IsItemHovered() && hint && *hint) app().setHint(i18n::tr(hint));
  return enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
}

// Segmented switch over free state: n equal cells; returns the clicked cell or -1.
inline int seg(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int cur, bool enabled = true,
               const char* const* hints = nullptr, float pt = 10.0f) {
  int out = -1;
  ImGui::PushID(id);
  const float cw = w / static_cast<float>(n);
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));  // K-544: one track, its cells inside (not boxes butted together)
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool cellHit = ImGui::InvisibleButton("##s", ImVec2(std::max(1.0f, cv.p(sx + cw, 0).x - p0.x), std::max(1.0f, p1.y - p0.y))); gsf::live::autoItem(id, {}, "#option:" + std::to_string(i)); if (cellHit && enabled && i != cur) out = i;
    if (a11ytree::collecting()) {  // K-475 A8b: an option named by its text, selected when chosen
      a11ytree::node(a11y::Role::Radio, a11y::labelText(labels[i]));
      a11ytree::states(static_cast<uint16_t>((i == cur ? a11y::state::Selected : 0) | (enabled ? 0 : a11y::state::Disabled)));
      if (hints) a11ytree::hint(hints[i]);
    }
    const bool hov = ImGui::IsItemHovered() && enabled;
    const bool on = i == cur && enabled;
    const theme::FaceLook look = dusk::segCell(cv, p0, p1, on, hov, 0, "duskfree::seg");  // the face; the word on the row's shared baseline
    {
      const float fsz = cv.font(pt);
      ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
      const float tw = ImGui::GetFont()->CalcTextSizeA(fsz, FLT_MAX, 0.0f, labels[i]).x;
      cv.dl->AddText(ImVec2(std::round((p0.x + p1.x - tw) * 0.5f), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)),
                     !enabled ? cv.c.textFaint : look.text, labels[i]);  // K-542: the face's own ink
      ImGui::PopFont();
    }
    if (ImGui::IsItemHovered() && hints && hints[i]) app().setHint(i18n::tr(hints[i]));
    ImGui::PopID();
  }
  ImGui::PopID();
  return out;
}

// An on/off switch over free state (K-542: the [Off | On] pair); true on click.
inline bool toggle(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, bool enabled, const char* hint,
                   ImU32 ledCol = 0) {
  {  // K-542 (user 2026-12-17): no LED-dot switch: an [Off | On] pair beside the name (true: the caller flips the state)
    dusk::OnOffOpts o;
    o.accent = ledCol, o.dimmed = !enabled, o.textTop = &rowTop;  // the row baseline of the other duskfree fields
    ImGui::BeginDisabled(!enabled);
    const int pick = dusk::onOffDraw(cv, id, x, y, w, h, label, on, o, [&](int side) {
      if (side < 0) gsf::live::autoItem(id);
      if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
    });
    ImGui::EndDisabled();
    return pick >= 0 && enabled;
  }
}

// Read-out field: the caption on the left (cut with "..." when it would meet the value), the value on
// the right (or at the left with no caption). With an id it is an item: true on a click when `clickable`.
inline bool field(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, const char* value, ImU32 valCol = 0,
                  bool clickable = false, bool chevron = false, const char* hint = nullptr) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  bool hit = false, hov = false;
  if (id) {
    ImGui::SetCursorScreenPos(p0);
    hit = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && clickable;
    hov = ImGui::IsItemHovered();
    if (hov && hint && *hint) app().setHint(i18n::tr(hint));
    if (a11ytree::collecting()) {  // K-475 A8b: a read-out named by its caption (else its hint), its value as value
      a11ytree::node(clickable ? (chevron ? a11y::Role::ComboBox : a11y::Role::Button) : a11y::Role::Status, label ? a11y::labelText(label) : std::string(),
                     value ? std::string(value) : std::string());
      a11ytree::hint(hint);
    }
  }
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov && clickable ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov && clickable ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float fsz = cv.font(10.0f);
  const float rx = chevron ? p1.x - cv.d(20.0f) : p1.x - cv.d(8.0f);
  if (chevron) dusk::chevronDown(cv.dl, ImVec2(p1.x - cv.d(10.0f), (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(app().fontMono, fsz);
  const bool hasLabel = label && *label;
  const float valRoom = std::max(0.0f, rx - p0.x - cv.d(8.0f));
  const ImVec2 vsz = ui::TextSizeExact(value);
  const float vx = hasLabel ? rx - std::min(vsz.x, valRoom) : p0.x + cv.d(8.0f);
  theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(std::round(vx), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)),
                      hasLabel ? valRoom : std::max(0.0f, rx - vx),
                      // K-492: a value in a role colour (a slice's blue, the lit colour) reads at AA in the field and its hover
                      // (a disabled grey, the faint colour, stays quiet)
                      !valCol ? cv.c.text : valCol == cv.c.textFaint ? valCol
                              : theme::readableOnEach(valCol, {cv.c.fieldBg, theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f)}),
                      value);
  ImGui::PopFont();
  if (hasLabel) {
    ImGui::PushFont(nullptr, fsz);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fsz, ImVec2(p0.x + cv.d(8.0f), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)),
                        std::max(0.0f, vx - p0.x - cv.d(14.0f)), cv.c.textDim, label);
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
  return hit;
}

// Small caps caption at (x, y).
inline void caps(const Canvas& cv, float x, float y, const char* text, ImU32 col = 0, float pt = 9.0f) {
  ImGui::PushFont(app().fontMonoBold, cv.font(pt));
  cv.dl->AddText(cv.p(x, y), col ? col : cv.c.textFaint, text);
  ImGui::PopFont();
}

// Text in a box (align 0 left, 1 centre, 2 right), centred vertically, clipped to the box.
inline void label(const Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col, float pt = 10.0f, int align = 0,
                  ImFont* font = nullptr) {
  const float fsz = cv.font(pt);
  ImGui::PushFont(font, fsz);
  const ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fsz, FLT_MAX, 0.0f, text);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float tx = align == 0 ? p0.x : align == 1 ? std::round((p0.x + p1.x - sz.x) * 0.5f) : p1.x - sz.x;
  // A text that fits its box is never cut: the clip ends on a whole pixel, which took the last letter's right edge.
  cv.dl->PushClipRect(p0, ImVec2(p1.x + (sz.x <= p1.x - p0.x ? 2.0f : 0.0f), p1.y), true);
  cv.dl->AddText(ImGui::GetFont(), fsz, ImVec2(std::max(p0.x, tx), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)), col, text);
  cv.dl->PopClipRect();
  ImGui::PopFont();
}

// A card with a title row (title left, an optional note right in mono) and an optional stripe on top.
inline void titledCard(const Canvas& cv, float x, float y, float w, float h, const char* title, const char* note = nullptr, ImU32 stripe = 0) {
  dusk::card(cv, x, y, w, h);
  if (stripe) dusk::cardStripe(cv, x, y, w, stripe);
  if (title) {
    label(cv, x + 10, y + 6, w - 20, 18, title, cv.c.textHi, 11.0f, 0, app().fontBold);
    if (note && *note) label(cv, x + 10, y + 6, w - 20, 18, note, cv.c.textDim, 9.5f, 2, app().fontMono);
  }
}

// Horizontal level meter (lv linear): green to amber to red, from the meter roles.
inline void hMeter(const Canvas& cv, float x, float y, float w, float h, float lv) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  colourlog::keep(p0, p1, "meter");
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(2.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(2.0f), 0, 1.0f);
  const float db = lv > 1e-6f ? 20.f * std::log10(lv) : -90.f;
  const float n = std::clamp((db + 60.f) / 60.f, 0.f, 1.f);
  if (n > 0.004f) {
    const float x1 = p0.x + cv.d(1.5f) + (p1.x - p0.x - cv.d(3.0f)) * n;
    const ImU32 hc = db > -1.0f ? cv.c.meterHigh : db > -10.0f ? cv.c.meterMid : cv.c.meterLow;
    cv.dl->AddRectFilledMultiColor(ImVec2(p0.x + cv.d(1.5f), p0.y + cv.d(1.5f)), ImVec2(x1, p1.y - cv.d(1.5f)), cv.c.meterLow, hc, hc, cv.c.meterLow);
  }
}

// A slot parameter as a value bar (drag sideways; double-click / right-click as every parameter
// control): the caption left, the value right, both on the row's shared baseline (a field's look),
// the value's position as the shared level (dusk::barField).
inline bool paramBar(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label) {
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
  ImGui::InvisibleButton("##dfpb", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, 0, hov, act);
  const std::string vs = desc->format(disp);
  const float fsz = cv.font(10.0f);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(dusk::kBarPad), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)), look.name, label ? label : desc->name.c_str());
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, fsz);
  const float vw = ImGui::GetFont()->CalcTextSizeA(fsz, FLT_MAX, 0.0f, vs.c_str()).x;
  dusk::noteBar(cv, p0, p1, label ? label : desc->name.c_str(), 10.0f, vw);
  cv.dl->AddText(ImVec2(std::round(p1.x - cv.d(dusk::kBarPad) - vw), rowTop(ImGui::GetFont(), fsz, p0.y, p1.y - p0.y)), look.value,
                 vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

}  // namespace gl::duskfree
