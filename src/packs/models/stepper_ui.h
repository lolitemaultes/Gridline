// Gridline - models pack: a stepper (K-544, coordinator review 12-17): "<" value ">" is one control, so it is drawn as one:
// a single field-coloured box with one border, the two step buttons fused to the value (hairline dividers, touching hit
// cells), never three boxes a few px apart.
#pragma once
#include <algorithm>
#include "../../app/DuskGridUi.h"
#include "../../app/Theme.h"
#include "../../core/I18n.h"

namespace gl::packs::models {

// Returns -1 when the left button was clicked, +1 for the right one, 0 otherwise. `bw` is each button's width, `mw` the
// value's; the whole control is bw + mw + bw wide (design px). `down` / `up` are the button glyphs.
inline int stepper(const dusk::Canvas& cv, const char* id, float x, float y, float bw, float mw, float h, const char* value,
                   const char* hintDown, const char* hintUp, const char* hintValue, const char* down = "<", const char* up = ">") {
  const auto& C = cv.c;
  const float r = cv.d(4.0f);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + bw * 2 + mw, y + h);
  cv.dl->AddRectFilled(p0, p1, C.fieldBg, r);
  gl::audit::track(p0, p1);  // K-544: down, value and up are one box (crowd::joined)
  int pick = 0;
  ImGui::PushID(id);
  const float xs[4] = {x, x + bw, x + bw + mw, x + bw * 2 + mw};
  for (int part = 0; part < 3; ++part) {
    const ImVec2 a = cv.p(xs[part], y), b = cv.p(xs[part + 1], y + h);
    ImGui::SetCursorScreenPos(a);
    const bool hit = ImGui::InvisibleButton(part == 0 ? "##dn" : part == 1 ? "##val" : "##up", ImVec2(std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)));
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    // K-475 A8f: the step buttons are named by what they do (their hint), the value between them by its hint, read only
    a11ytree::hint(part == 0 ? hintDown : part == 1 ? hintValue : hintUp);
    if (part == 1) a11ytree::node(a11y::Role::Label, {}, value);
    if (part != 1) {
      if (hov || held)  // a quiet lift on the step button under the pointer, inside the one border
        cv.dl->AddRectFilled(a, b, theme::withAlpha(C.raisedTop, held ? 0.55f : 0.35f), r, part == 0 ? ImDrawFlags_RoundCornersLeft : ImDrawFlags_RoundCornersRight);
      if (hit) pick = part == 0 ? -1 : 1;
      ImGui::PushFont(app().fontBold, cv.font(11.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(11.0f), a, b, hov ? C.textHi : C.text, part == 0 ? down : up);
      ImGui::PopFont();
      if (hov) app().setHint(i18n::tr(part == 0 ? hintDown : hintUp));
    } else {
      ImGui::PushFont(app().fontMonoBold, cv.font(12.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(12.0f), a, b, C.textHi, value);
      ImGui::PopFont();
      if (hov && hintValue) app().setHint(i18n::tr(hintValue));
    }
  }
  ImGui::PopID();
  for (int k = 1; k < 3; ++k) {  // hairline dividers between the parts
    const float dx = std::round(cv.p(xs[k], 0).x) + 0.5f;
    cv.dl->AddLine(ImVec2(dx, p0.y + cv.d(4.0f)), ImVec2(dx, p1.y - cv.d(4.0f)), C.fieldBorder, 1.0f);
  }
  cv.dl->AddRect(p0, p1, C.fieldBorder, r, 0, 1.0f);
  return pick;
}

}  // namespace gl::packs::models
