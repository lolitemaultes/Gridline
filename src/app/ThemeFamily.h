// Gridline - GSF G2 (K-530): a plugin type's family and its accent, from the theme roles.
// A plugin's family is the one its wordmark tile is coloured in (tools/wordmarks/plugins.py, one row per built-in
// plugin), read once per type and kept (the SVG is not parsed again each frame, as the per-pack helpers did).
// Theme.h holds the roles themselves (theme::Family, familyRole, familyAccent(Family)); this header adds the
// lookup by type, which needs the embedded wordmarks.
#pragma once
#include <string>
#include <unordered_map>
#include "Theme.h"
#include "icons/Wordmark.h"

namespace gl::theme {

// The family of a plugin type ("gl.eq" -> Tone); None for a type with no wordmark or a tile outside the seven
// families. The Gridline Suite Mini has the same families (K-598). UI thread.
inline Family familyOf(const std::string& type) {
  static std::unordered_map<std::string, Family> cache;
  const auto it = cache.find(type);
  if (it != cache.end()) return it->second;
  const ImU32 m = icons::wordmark::markColour(type);
  const uint32_t rrggbb = m ? ((m & 0xFFu) << 16) | (m & 0xFF00u) | ((m >> 16) & 0xFFu) : 0;  // (ImU32 is ABGR)
  const Family f = m ? familyFromColour(rrggbb) : Family::None;
  cache.emplace(type, f);
  return f;
}

// A plugin type's accent for the current palette: its family's role (deepened on light faces); a tile outside the
// families keeps its own colour by the same rule; no wordmark: the palette's hot accent.
inline ImU32 familyAccent(const std::string& type, float alpha = 1.0f) {
  const Family f = familyOf(type);
  if (f != Family::None) return familyAccent(f, alpha);
  const ImU32 m = icons::wordmark::markColour(type);
  return m ? lit(withAlpha(m, alpha)) : withAlpha(pal().hot, alpha);
}

// A plugin type's second colour (theme::familyPartner(Family)): only where two things share one graph or list.
inline ImU32 familyPartner(const std::string& type, float alpha = 1.0f) { return familyPartner(familyOf(type), alpha); }

}  // namespace gl::theme
