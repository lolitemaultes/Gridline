// Gridline — K-504 (GitHub #49): the interface side of Shuttle following Kerf (engine/ShuttleKerf.h).
#pragma once

namespace gl {
class App;
namespace shuttlekerfui {

// Once a frame: every Shuttle with Follow Kerf on is brought up to date with its Kerf channel when
// the song changed (Kerf's regions or loop, the tempo, the link's settings) or a loop finished
// reading. The pattern goes into the step that caused it (Document::amendStep), so one undo
// takes both back.
void tick(App& a);

}  // namespace shuttlekerfui
}  // namespace gl
