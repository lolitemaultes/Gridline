// Gridline: GitHub #93, the endless drag's real system: SDL's relative mouse mode and pointer warp.
// The program only (the plugins' interface has no SDL windows of its own): see EndlessDrag.cpp.
#include "EndlessDragUi.h"
#include <cstdlib>

namespace gl::endlessdrag {
namespace {

// SDL's relative mouse mode (it hides the pointer and reports raw motion) and its pointer warp.
// GRIDLINE_ENDLESS_DRAG=0 turns the endless drag off (the drag as before).
struct SdlPlatform final : Platform {
  bool setRelative(bool on) override {
    if (on) {
      static const bool off = [] {
        const char* v = std::getenv("GRIDLINE_ENDLESS_DRAG");
        return v && v[0] == '0';
      }();
      if (off || !SDL_GetKeyboardFocus()) return false;  // (a window of Gridline's has the keys: the press was ours)
    }
    return SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE) == 0 || !on;
  }
  void warp(Uint32 window, int x, int y) override {
    if (SDL_Window* w = SDL_GetWindowFromID(window)) SDL_WarpMouseInWindow(w, x, y);
  }
};

SdlPlatform gSdl;

}  // namespace

void installSdlPlatform() { setSystemPlatform(&gSdl); }

}  // namespace gl::endlessdrag
