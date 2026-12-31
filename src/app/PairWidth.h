// Gridline - K-542 (user 2026-12-21): the named [Off | On] pairs of one card are drawn at one width. A pair is at its
// full width, or compact where its name needs the room; as soon as one of a card needs the compact width, all of that
// card's pairs take it (their left edges and sizes line up). The card painters note each card as they draw it, the
// shared On/Off control asks before drawing its pair. The answer uses the card's previous frame, so a card settles on
// its second frame (a window's first frame is not shown).
#pragma once
#include "../../third_party/imgui/imgui.h"

namespace gl::ui::pairs {
// A card (or sub-card) drawn this frame, in screen px.
void card(ImVec2 p0, ImVec2 p1);
// The pair of the control at p0..p1 (screen px) needs the compact width (`needs`): whether to draw it compact, by the
// smallest card that holds it. `name` is for the draw-log ("  pair <name> card <x0 y0 x1 y1> tight|full" lines).
bool compact(ImVec2 p0, ImVec2 p1, bool needs, const char* name);
}  // namespace gl::ui::pairs
