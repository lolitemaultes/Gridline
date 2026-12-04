// Gridline, GitHub #93: a held value's drag past the window's edge (src/app/EndlessDrag.h). Runs
// without a window: synthetic SDL events and a stand-in system that records what it is asked.
#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include "Check.h"
#include "app/EndlessDrag.h"
#include <SDL.h>
#include <algorithm>

using namespace gl::endlessdrag;

namespace {

struct FakeSystem final : Platform {
  bool refuse = false, relative = false;
  int warps = 0, x = -1, y = -1;
  Uint32 window = 0;
  bool setRelative(bool on) override {
    if (on && refuse) return false;
    relative = on;
    return true;
  }
  void warp(Uint32 w, int px, int py) override { ++warps, window = w, x = px, y = py; }
};

constexpr int kW = 800, kH = 600;
int gX = 0, gY = 0;  // where the system shows the pointer (it stops at the window's edge)

SDL_Event motion(int dx, int dy) {
  gX = std::clamp(gX + dx, 0, kW - 1), gY = std::clamp(gY + dy, 0, kH - 1);
  SDL_Event e{};
  e.type = SDL_MOUSEMOTION;
  e.motion.windowID = 1;
  e.motion.x = gX, e.motion.y = gY, e.motion.xrel = dx, e.motion.yrel = dy;
  return e;
}
SDL_Event button(bool down) {
  SDL_Event e{};
  e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
  e.button.windowID = 1, e.button.button = SDL_BUTTON_LEFT, e.button.x = gX, e.button.y = gY;
  return e;
}
SDL_Event window(Uint8 what) {
  SDL_Event e{};
  e.type = SDL_WINDOWEVENT, e.window.windowID = 1, e.window.event = what;
  return e;
}
SDL_Event key(SDL_Keycode k) {
  SDL_Event e{};
  e.type = SDL_KEYDOWN, e.key.windowID = 1, e.key.keysym.sym = k;
  return e;
}

// A tempo as the top bar's whole-number zone moves it: 4 px a BPM, kept in 10..522.
struct Tempo {
  double bpm = 120, startBpm = 120, px = 0;
  void drag(float dy) {
    px -= static_cast<double>(dy) / 4.0;
    bpm = std::clamp(startBpm + static_cast<double>(static_cast<long long>(px)), 10.0, 522.0);
  }
};

// One drag: press at (x, y), `steps` motions of dy, every motion one frame. Returns the tempo.
double drag(Session& s, Tempo& t, int x, int y, int steps, int dy, bool endless = true) {
  gX = x, gY = y;
  s.filter(motion(0, 0));
  s.filter(button(true));
  t.startBpm = t.bpm, t.px = 0;
  for (int i = 0; i < steps; ++i) {
    s.frame();
    const int prevY = gY;
    const SDL_Event m = motion(0, dy);
    const bool taken = s.filter(m);
    float d = 0;
    if (s.active()) {
      s.keep();
      float dx = 0;
      s.take(dx, d);
    } else if (!taken) {
      d = static_cast<float>(gY - prevY);  // the interface's own pointer: stops at the edge
      if (endless && d != 0) s.begin();
    }
    t.drag(d);
  }
  return t.bpm;
}

}  // namespace

int main() {
  FakeSystem sys;
  Session s(&sys);

  {  // 1. the drag goes on past the window's top edge
    Tempo t;
    const double bpm = drag(s, t, 100, 20, 30, -10);  // 300 px up from 20 px under the edge
    expect(s.active(), "a moving drag holds the pointer (relative mode on)");
    expect(sys.relative, "the system was asked for the relative mode");
    expect(bpm > 120.0 + 60.0, "the tempo kept rising past the window's edge");
    expect(gY == 0, "the system's pointer stopped at the edge meanwhile");
    s.filter(button(false));
    expect(!s.active() && !sys.relative, "the release lets go of the pointer");
    expect(sys.x == 100 && sys.y == 20 && sys.window == 1, "the pointer shows again where the drag started");
    expect(s.begins() == 1 && s.ends() == 1, "one session for the drag");
  }
  {  // 2. today's drag (no endless mode) stops at the edge: the reason for all this
    FakeSystem off;
    off.refuse = true;
    Session r(&off);
    Tempo t;
    const double bpm = drag(r, t, 100, 20, 30, -10);
    expect(!r.active() && r.refusals() >= 1, "a refused relative mode leaves the drag as it was");
    expect(bpm <= 125.0, "refused: the tempo stops with the pointer at the edge (the old drag)");
    expect(off.warps == 0, "refused: the pointer is never moved");
    r.filter(button(false));
  }
  {  // 3. it clamps at the tempo's limits
    Tempo t;
    t.bpm = 500;
    expect(drag(s, t, 50, 50, 200, -40) == 522.0, "a long drag up stops at 522 BPM");
    s.filter(button(false));
    expect(drag(s, t, 50, 550, 300, 40) == 10.0, "a long drag down stops at 10 BPM");
    s.filter(button(false));
    expect(!s.active(), "released after the clamps");
  }
  // 4. every way the pointer could stay hidden lets go of it
  const struct {
    SDL_Event e;
    const char* name;
  } enders[] = {{window(SDL_WINDOWEVENT_FOCUS_LOST), "the window losing the keys ends it"},
                {window(SDL_WINDOWEVENT_HIDDEN), "the window hidden ends it"},
                {window(SDL_WINDOWEVENT_MINIMIZED), "the window minimised ends it"},
                {window(SDL_WINDOWEVENT_CLOSE), "the window closed ends it"},
                {key(SDLK_ESCAPE), "Escape ends it"},
                {[] { SDL_Event q{}; q.type = SDL_QUIT; return q; }(), "quit ends it"}};
  for (const auto& en : enders) {
    Tempo t;
    drag(s, t, 200, 200, 3, -5);
    const bool was = s.active();
    s.filter(en.e);
    expect(was && !s.active() && !sys.relative && sys.x == 200 && sys.y == 200, en.name);
    s.filter(button(false));
  }
  {  // 5. a frame where no field holds it ends it
    Tempo t;
    drag(s, t, 300, 300, 3, -5);
    s.frame();  // kept during the last frame
    expect(s.active(), "kept last frame: still held");
    s.frame();  // nobody kept it
    expect(!s.active() && !sys.relative, "a frame no field held it lets go");
    s.filter(button(false));
  }
  {  // 6. motion while held never reaches the interface; motion after the release does
    Tempo t;
    drag(s, t, 10, 10, 2, -3);
    expect(s.filter(motion(5, 5)), "motion while held is the session's");
    s.filter(button(false));
    expect(!s.filter(motion(5, 5)), "motion after the release goes to the interface");
  }
  {  // 7. a second begin while one runs is no new session; end is safe twice
    Tempo t;
    drag(s, t, 10, 10, 2, -3);
    const int b = s.begins();
    expect(!s.begin() && s.begins() == b, "no second session while one runs");
    s.end();
    s.end();
    expect(!s.active() && !sys.relative, "end twice is harmless");
    s.filter(button(false));
  }
  return finish();
}
