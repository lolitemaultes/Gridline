// Gridline - K-525 polish: a scrolling area whose content runs on past an edge fades into that edge,
// so a row or a strip is never simply cut by the edge of its pane. Call inside the scrolling window,
// after its content; bg is the colour behind the content.
#pragma once
#include "../../third_party/imgui/imgui.h"

struct ImGuiWindow;

namespace gl::edgefade {

// Top / bottom edges of the current window (vertical scrolling).
void vertical(ImU32 bg, float size = 28.0f);
// Left / right edges of the current window (horizontal scrolling).
void horizontal(ImU32 bg, float size = 32.0f);

// How far the fades of a window reach in from its edges (0: it draws none): what must be seen stays clear of them.
float verticalReach(const ImGuiWindow* w);
float horizontalReach(const ImGuiWindow* w);

}  // namespace gl::edgefade
