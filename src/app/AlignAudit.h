// Gridline — J-128 panel alignment audit (--align-audit <file>): on the last
// frame of an off-screen run every ImGui item (through the item hook) and every
// text run (read back from the draw lists) of each visible window is checked by
// AlignCheck.h; the findings go to <file> (TSV: window, rule, px, rect, detail).
#pragma once
#include <cstdint>
#include <string>
#include "../../third_party/imgui/imgui.h"

namespace gl::alignaudit {

// Starts collecting items for this frame (call after ImGui::NewFrame()).
void begin();
// True when the font texture was replaced since begin(): text drawn before that has no place in the new one, so finish()
// would miss it. The caller audits the next frame instead.
bool textureReplaced();
// The kind (align::Kind) of the next item (default: a button); a no-op unless collecting.
void nextKind(uint8_t kind);
// K-544: the next item is one cell of a cell grid (step buttons, mixer strip plates), not a button in a row: the
// crowding check (CrowdCheck.h) does not compare two neighbouring cells. A no-op unless collecting.
void nextGridCell();
// K-544: the next item is part of the control to its right (audit::nextJoined calls this too).
void nextJoined();
// K-544: the next item is a field (audit::nextField calls this too).
void nextField();
// K-544: a painted choice track in the current window (audit::track calls this too).
void track(ImVec2 p0, ImVec2 p1);
// Checks every window drawn this frame (call before ImGui::Render()) and
// writes the findings; returns their number.
int finish(const std::string& path);

}  // namespace gl::alignaudit
