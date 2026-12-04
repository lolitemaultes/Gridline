// Gridline: GitHub #93, a value dragged past the edge of the window or the screen.
//
// Dragging the tempo display moved it by the pointer's travel, so a drag stopped once the pointer
// reached the window's (or the screen's) edge. Here a held value field works like a hardware
// encoder: once the drag starts moving, the pointer is hidden and held in place (SDL's relative mouse
// mode: raw motion on Windows and X11, a pointer lock on Wayland, a disconnected cursor on macOS), the
// value follows the motion with no edge, and when the button is let go the pointer shows again where
// the drag started. A system that refuses the relative mode leaves the drag as it was before.
//
// The pointer can never stay hidden: the session ends on the button's release, the window losing the
// keys, Escape, the window hidden, minimised or closed, a quit, a frame where no field holds it, and
// at exit.
//
// Header only, SDL only: the program (EndlessDrag.cpp, main.cpp) and the test
// (tests/test_endless_drag.cpp) share Session; the system calls go through Platform.
#pragma once
#include <SDL.h>

namespace gl::endlessdrag {

// What the session asks of the system (the program's own: SDL's relative mode and pointer warp;
// hidden runs and the test: a stand-in that touches no real pointer).
struct Platform {
  virtual ~Platform() = default;
  // The relative mode on or off; false when the system refuses it.
  virtual bool setRelative(bool on) = 0;
  // The pointer to (x, y) in window `window`'s coordinates (where the system can move it).
  virtual void warp(Uint32 window, int x, int y) = 0;
};

class Session {
 public:
  explicit Session(Platform* p = nullptr) : p_(p) {}
  void setPlatform(Platform* p) { p_ = p; }

  bool active() const { return active_; }
  int begins() const { return begins_; }
  int ends() const { return ends_; }
  int refusals() const { return refusals_; }
  Uint32 startWindow() const { return startWin_; }
  int startX() const { return startX_; }
  int startY() const { return startY_; }

  // Every event goes through here first. True: the event is the session's (a pointer motion while
  // it runs: its travel is gathered here, the interface's pointer stays where the drag started).
  // The events that end a session end it and still go on to the interface.
  bool filter(const SDL_Event& e) {
    switch (e.type) {
      case SDL_MOUSEBUTTONDOWN:
        if (e.button.button == SDL_BUTTON_LEFT) havePress_ = true, pressWin_ = e.button.windowID, pressX_ = e.button.x, pressY_ = e.button.y;
        break;
      case SDL_MOUSEMOTION:
        if (active_) {
          dx_ += static_cast<float>(e.motion.xrel);
          dy_ += static_cast<float>(e.motion.yrel);
          return true;
        }
        lastWin_ = e.motion.windowID, lastX_ = e.motion.x, lastY_ = e.motion.y;
        break;
      case SDL_MOUSEBUTTONUP:
        if (e.button.button == SDL_BUTTON_LEFT) end();
        break;
      case SDL_KEYDOWN:
        if (e.key.keysym.sym == SDLK_ESCAPE) end();
        break;
      case SDL_WINDOWEVENT:
        switch (e.window.event) {
          case SDL_WINDOWEVENT_FOCUS_LOST:
          case SDL_WINDOWEVENT_HIDDEN:
          case SDL_WINDOWEVENT_MINIMIZED:
          case SDL_WINDOWEVENT_CLOSE:
            end();
            break;
          default:
            break;
        }
        break;
      case SDL_QUIT:
      case SDL_APP_TERMINATING:
      case SDL_APP_WILLENTERBACKGROUND:
        end();
        break;
      default:
        break;
    }
    return false;
  }

  // A held field's drag has started moving: hide and hold the pointer. False when the system refused
  // (the drag goes on as before) or a session runs already.
  bool begin() {
    if (active_ || !p_) return false;
    // Where the drag started: the left button's press (else the pointer's last place).
    startWin_ = havePress_ ? pressWin_ : lastWin_;
    startX_ = havePress_ ? pressX_ : lastX_;
    startY_ = havePress_ ? pressY_ : lastY_;
    if (!p_->setRelative(true)) {
      ++refusals_;
      return false;
    }
    active_ = true;
    kept_ = true;
    dx_ = dy_ = 0;
    ++begins_;
    return true;
  }

  // The field still holds the drag this frame (see frame()).
  void keep() { kept_ = true; }

  // The motion gathered since the last take, in window coordinates.
  void take(float& dx, float& dy) {
    dx = dx_, dy = dy_;
    dx_ = dy_ = 0;
  }

  // Once a frame, before the interface: a session no field held last frame ends.
  void frame() {
    if (active_ && !kept_) end();
    kept_ = false;
  }

  // Shows the pointer again where the drag started. (While the relative mode is on, SDL takes the
  // warp as its own idea of the pointer's place, and puts the pointer there when the mode ends; the
  // warp after it is for the systems that place it themselves. Wayland moves no pointer: there the
  // locked pointer never left that place.)
  void end() {
    if (!active_) return;
    active_ = false;
    ++ends_;
    dx_ = dy_ = 0;
    if (!p_) return;
    p_->warp(startWin_, startX_, startY_);
    p_->setRelative(false);
    p_->warp(startWin_, startX_, startY_);
  }

 private:
  Platform* p_ = nullptr;
  bool active_ = false, kept_ = false, havePress_ = false;
  float dx_ = 0, dy_ = 0;
  Uint32 pressWin_ = 0, lastWin_ = 0, startWin_ = 0;
  int pressX_ = 0, pressY_ = 0, lastX_ = 0, lastY_ = 0, startX_ = 0, startY_ = 0;
  int begins_ = 0, ends_ = 0, refusals_ = 0;
};

}  // namespace gl::endlessdrag
