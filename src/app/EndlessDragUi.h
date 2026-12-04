// Gridline: GitHub #93, the endless drag of a held value field (EndlessDrag.h) in the program.
//
// A field calls heldDelta(itemActive) every frame instead of reading io.MouseDelta: while the field is
// held it returns the pointer's motion in logical pixels, and from the drag's first motion on that
// motion has no edge (the pointer hidden and held where the drag started, shown there again at the
// release). The main loop hands every SDL event to filterEvent() first and calls newFrame() once a
// frame. Fields that use it: the tempo display of every layout's top bar and control bar, and the
// Tracker's Tempo steppers.
#pragma once
#include <SDL.h>
#include "imgui.h"
#include "EndlessDrag.h"

namespace gl::endlessdrag {

// Hidden and scripted runs (tests): a stand-in system that moves and hides no real pointer.
void setSimulated(bool on);
// The program installs its own system (SDL: EndlessDragSdl.cpp); without one a drag stays as before.
void setSystemPlatform(Platform* p);
void installSdlPlatform();
// Dev: the stand-in system refuses the relative mode (the fallback: the drag as before).
void setSimulatedRefusal(bool on);
// True: the event is the endless drag's (pointer motion while it runs); the caller drops it.
bool filterEvent(const SDL_Event& e);
// Once a frame before the interface; `uiScale` maps window coordinates to logical pixels.
void newFrame(float uiScale);
// At exit (and whenever the program lets go of the pointer): ends a running session.
void shutdown();
// A held field's pointer motion this frame in logical pixels (none when `held` is false).
ImVec2 heldDelta(bool held);
Session& session();

// What the stand-in system was asked last (dev report).
struct SimState {
  bool relative = false;
  int warps = 0;
  Uint32 window = 0;
  int x = 0, y = 0;
};
const SimState& simulated();

}  // namespace gl::endlessdrag
