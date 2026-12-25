// Gridline - K-619 (user 2026-12-22: "Everything else you sent me is good"): two lists in one field, one above the other, for
// a modulation slot: the source on top, the target below, a line between them. Side by side neither had room for its name.
// Each line is a control of its own: its list opens on a click, the wheel steps it, right-click opens the parameter's menu, the
// hint and the screen reader have the full name. The names are never cut: twoline::widthFor (TwoLineNames.h) says how wide
// the field must be, and a name that does not fit is reported to the draw log.
#pragma once
#include "../core/ClampSafe.h"
#include "DuskGridUi.h"
#include "TwoLineNames.h"

namespace gl::twoline {

struct Line {
  const char* name = "";                              // what it sets ("Mod 1 source"): hint and screen reader
  const std::vector<std::string>* choices = nullptr;  // the full names
  int cur = 0;
};
struct Result {
  int line = -1, value = -1;  // the choice picked this frame (-1: none)
  int hovered = -1;           // the line under the pointer
};

// The width (design px) the field needs so that every one of `names` is whole at this size of the canvas.
inline float widthOf(const dusk::Canvas& cv, const std::vector<std::string>& names) {
  float widest = 0;
  for (const auto& n : names) widest = std::max(widest, ImGui::GetFont()->CalcTextSizeA(cv.font(kText), 1e9f, 0, closedName(n).c_str()).x);
  return std::ceil(widthFor(widest / std::max(0.01f, cv.s)));
}

// The field at (x, y), `w` x `h` design px (`h` at least kLeast). `item(line)` runs after each line's own item: the
// parameter's path, menu and hint.
inline Result draw(const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const Line (&lines)[2],
                   const std::function<void(int)>& item = {}) {
  Result out;
  ImGui::PushID(id);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  bool focus[2] = {};
  ImVec2 a[2], b[2];
  for (int i = 0; i < 2; ++i) {
    const Line& l = lines[i];
    const int n = l.choices ? static_cast<int>(l.choices->size()) : 0;
    const int cur = n ? clampSafe(l.cur, 0, n - 1) : 0;
    a[i] = cv.p(x, y + lineY(h, i)), b[i] = cv.p(x + w, y + lineY(h, i) + lineH(h));
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(a[i]);
    audit::nextJoined();  // the two lines are one box
    if (ImGui::InvisibleButton("##line", ImVec2(std::max(1.0f, b[i].x - a[i].x), std::max(1.0f, b[i].y - a[i].y))) && n) ImGui::OpenPopup("##list");
    const bool hov = ImGui::IsItemHovered();
    focus[i] = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, l.name, n ? (*l.choices)[static_cast<size_t>(cur)] : std::string());
    if (hov) {
      out.hovered = i;
      const float wheel = ImGui::GetIO().MouseWheel;
      const int next = clampSafe(cur + (wheel > 0 ? 1 : wheel < 0 ? -1 : 0), 0, std::max(0, n - 1));
      if (n && next != cur) out.line = i, out.value = next;
    }
    if (item) item(i);
    if (hov) cv.dl->AddRectFilled(a[i], b[i], theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f), r, i ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersTop);
    if (n) {
      const std::string s = closedName((*l.choices)[static_cast<size_t>(cur)]);
      ImGui::PushFont(nullptr, cv.font(kText));
      ImFont* f = ImGui::GetFont();
      const float px = cv.font(kText), room = cv.d(roomIn(w));
      const bool whole = f->CalcTextSizeA(px, 1e9f, 0, s.c_str()).x <= room + 0.5f;
      togglelog::noteFit("twoline", s.c_str(), whole);
      // (the first choice of these lists is "None": nothing is routed, so it stays quiet)
      theme::textEllipsis(cv.dl, f, px, ImVec2(p0.x + cv.d(kPad), theme::textTop(f, px, a[i].y, b[i].y - a[i].y)), room + 0.5f, cur ? cv.c.text : cv.c.textDim, s.c_str());
      ImGui::PopFont();
    }
    ui::drawIcon(cv.dl, ui::Icon::ChevronDown, ImVec2(p1.x - cv.d(kPad + kArrow * 0.5f), (a[i].y + b[i].y) * 0.5f), cv.d(kArrow + 3.0f), cv.c.textDim);
    if (ImGui::BeginPopup("##list")) {
      for (int k = 0; k < n; ++k) {
        ImGui::PushID(k);
        if (ImGui::Selectable((*l.choices)[static_cast<size_t>(k)].c_str(), k == cur) && k != cur) out.line = i, out.value = k;
        if (k == cur && ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus(), ImGui::SetScrollHereY(0.5f);  // a long list opens at its choice
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  const float my = std::round(cv.p(0, y + lineH(h)).y) + 0.5f;
  cv.dl->AddLine(ImVec2(p0.x + cv.d(kPad), my), ImVec2(p1.x - cv.d(kPad), my), cv.c.fieldBorder, 1.0f);
  cv.dl->AddRect(p0, p1, out.hovered >= 0 ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  for (int i = 0; i < 2; ++i)
    if (focus[i]) ui::face::focusRing(cv.dl, a[i], b[i], r);
  ImGui::PopID();
  return out;
}

// The same for two choice parameters of a plugin.
inline bool field(App& app, const PluginTarget& t, const dusk::Canvas& cv, int top, int bottom, float x, float y, float w, float h) {
  const Song& s = app.doc.song();
  const ParamId pid[2] = {t.pid(top), t.pid(bottom)};
  const auto d0 = describeParam(s, pid[0]), d1 = describeParam(s, pid[1]);
  if (!d0 || !d1 || d0->choices.empty() || d1->choices.empty()) return false;
  const ParamDesc* d[2] = {&*d0, &*d1};
  Line l[2];
  for (int i = 0; i < 2; ++i) l[i] = {d[i]->name.c_str(), &d[i]->choices, static_cast<int>(std::lround(getParam(s, pid[i]).value_or(0.0)))};
  char id[32];
  std::snprintf(id, sizeof id, "twoline%d", top);
  const Result r = draw(cv, id, x, y, w, h, l, [&](int i) {
    audit::bindControl(pid[i]);
    pui::devItemHere(pid[i]);
    pui::paramMenuItem(app, pid[i], *d[i]);
    if (ImGui::IsItemHovered())
      app.setHint(keycaps::fill(i18n::N_("%s: %s   (click or scroll \xC2\xB7 right-click for menu)"),
                                {d[i]->name, d[i]->choices[static_cast<size_t>(clampSafe(l[i].cur, 0, static_cast<int>(d[i]->choices.size()) - 1))]}));
  });
  if (r.line < 0) return false;
  app.doc.setParam(pid[r.line], static_cast<double>(r.value), false);
  return true;
}

}  // namespace gl::twoline
