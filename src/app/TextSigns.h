// Gridline — K-560: the flat and sharp signs of the interface text. Inter has none, and the CJK font's are as wide as a kanji:
// they come from JetBrains Mono, set close.
#pragma once
#include <cmath>
#include <vector>
#include "imgui.h"

namespace gl::textsigns {

// Adds them to the font added last. The atlas reads `mono` as long as it lives. False: not a font.
inline bool add(ImFontAtlas& atlas, const std::vector<unsigned char>& mono, float size) {
  if (mono.empty()) return false;
  static const ImWchar kAllButSigns[] = {0x1, 0x266C, 0x266E, 0x266E, 0x2670, IM_UNICODE_CODEPOINT_MAX, 0};
  ImFontConfig signs;
  signs.MergeMode = true;
  signs.OversampleH = 2;
  signs.FontDataOwnedByAtlas = false;
  signs.GlyphExcludeRanges = kAllButSigns;
  signs.GlyphMaxAdvanceX = std::round(size * 0.45f);
  return atlas.AddFontFromMemoryTTF(const_cast<unsigned char*>(mono.data()), static_cast<int>(mono.size()), size, &signs) != nullptr;  // (read only)
}

}  // namespace gl::textsigns
