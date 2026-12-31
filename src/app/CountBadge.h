// Gridline - K-626: the small round count on a macro's knob (how many controls it moves): a smooth disc at every interface
// scale and a figure that reads on it at 4.5:1 in every palette, dark on the orange.
#pragma once
#include <cmath>
#include <string>
#include "Theme.h"
#include "../../third_party/imgui/imgui.h"

namespace gl::ui {

inline constexpr float kCountBadgeR = 7.0f;
inline ImU32 countBadgeInk(const theme::Palette& p) {
  const ImU32 dark = p.dark ? p.surface950 : p.ink;
  return theme::readableOn(theme::contrastRatio(dark, p.accent) >= theme::contrastRatio(p.paper, p.accent) ? dark : p.paper, p.accent);
}
inline void CountBadge(ImDrawList* dl, ImFont* font, ImVec2 c, int n) {
  const theme::Palette& P = theme::pal();
  dl->AddCircleFilled(c, kCountBadgeR, P.accent, 40);  // (the draw list's own choice of sides ignores the interface scale)
  const std::string s = std::to_string(n);
  const ImVec2 ts = font->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, s.c_str());
  dl->AddText(font, theme::kFontLabel, ImVec2(std::round(c.x - ts.x * 0.5f), theme::textTop(font, theme::kFontLabel, c.y - kCountBadgeR, 2 * kCountBadgeR)), countBadgeInk(P), s.c_str());
}

}  // namespace gl::ui
