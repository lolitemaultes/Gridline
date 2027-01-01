// Gridline - K-598 (user 12-22: "over colored UI or not uniformly colored"): which colours each plugin editor draws.
//
// A dev-only output of the editor audit: `GRIDLINE_COLOUR_LOG=<file> gridline-app --layout-audit <dir> --binding-crawl`
// writes, for the first page of every editor and every page the crawl opens, one line per drawn shape with a colour (read
// back from the draw lists), per control, per text run and per panel. tools/colour_map.py reads it.
// GRIDLINE_COLOUR_LOG_ON=1 first turns every switch of the plugin on, because a section that is off hides its colour.
//
//   P  type  state  w  h  dark|light          a page (window size, logical px)
//   S  kind  x y w h  area  RRGGBB  alpha      a shape: glyph, line, solid or image; area in px, before anything covers it
//   C  kind  x y w h  what                     a control (align::Kind)
//   F  x y w h  what                           a panel, section or well
//   T  x y w h  text                           a text run
//   K  x y w h  what                           a box with colours of its own (ColourKeep.h)
#pragma once
#include <string>
#include "LayoutAudit.h"

namespace gl::colourlog {
const char* path();   // GRIDLINE_COLOUR_LOG, or null
bool allOn();         // GRIDLINE_COLOUR_LOG_ON
void begin();         // an editor starts to draw: forgets the boxes noted before (nothing without a log)
void page(const std::string& type, const std::string& state, ImVec2 pos, ImVec2 size, bool dark, const audit::Report& r);
}  // namespace gl::colourlog
