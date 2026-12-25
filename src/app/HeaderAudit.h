#pragma once
// Gridline - the header check (tests, GL_HEADER_CHECK with the dev command "fitall"): the title row of every built-in plugin
// window as it stands in the finished frame. The overlap crawl draws an editor alone, without its window, so it never sees the
// row. The words and items are read back from the frame; an editor has nothing to report.
#include <string>

namespace gl::hdraudit {
bool on();
// Before the frame's windows: collects their items.
void begin();
// Once every window of the frame is drawn: checks the header shown now (a note processor's whole panel).
void finish(bool wholeWindow);
// The findings of the last finished frame, on stderr: "HDRCHECK <type> <words> words <items> items" and one
// "HDROVER <type> <what>" each.
void print(const std::string& type);
}  // namespace gl::hdraudit
