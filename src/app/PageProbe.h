// Gridline — K-522: the channel window's page probe (ChannelSettings.cpp, dev "plugwin miscgeo"): while the
// next Misc or Envelope page is drawn, its pages mark what the probe cannot find on its own. No-ops otherwise.
#pragma once
#include "../../third_party/imgui/imgui.h"

namespace gl::pageprobe {

void head(const char* title = nullptr);    // the last item (a ui::Label) is a section header (its title, when known)
void headAt(ImVec2 at, float w, float h);  // a header drawn straight to the draw list at `at`
void card(ImVec2 p0, ImVec2 p1);           // a section's card
void graph(ImVec2 p0, ImVec2 p1);          // a graph (drawn, not an item)
void strictEnd();                          // the page's own settings end here (macros and note processors follow)

}  // namespace gl::pageprobe
