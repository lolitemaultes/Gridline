// Gridline — "platter" pack: dev hooks for the end-to-end platter test (tests only; off unless
// their environment variables are set).
//
//   GRIDLINE_PLATTER_HAND=<file>  a hand on deck A's platter, played in wall time: once the editor is
//       ready (and, with a first line "play 1", once deck A plays), the file's pointer events are
//       handed to the interface as the system would hand them: every frame takes the ones whose
//       time has come (several in one frame are merged, as a real frame merges them), in whole
//       pixels. Lines: "<ms> <angle degrees, clockwise from 12 o'clock> <radius, x the platter's>
//       <button 0|1>"; "stall <ms> <length ms>": the interface thread stalls that long there (a
//       dropped frame). After the last event and a second more: devsig "platter-hand-done".
//   GRIDLINE_PLATTER_SDLHAND=<trace>  the same through real SDL events in wall time (sdlHand below).
//   GRIDLINE_PLATTER_TAPE=<prefix>  the setup's output and deck A's motion (platter.h TapeRec)
//       drained every frame to <prefix>.f32 (stereo float) and <prefix>.recs; a line per frame to
//       <prefix>.frames.txt: frame, hub ns, pointer, the turns the hand sent, the drawn angle.
// UI thread only.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif
#include "../../app/DevSignal.h"
#include "../../app/UiWake.h"
#include "../../../third_party/imgui/imgui_internal.h"
#include "platter_ui.h"

namespace gl::packs::platter::pv {

namespace {

struct HandEv {
  double ms = 0, ang = 0, rad = 0;
  int btn = 0;
  double stall = 0;  // > 0: a stall of this many ms
};

struct DevHand {
  bool loaded = false, active = false, done = false, wantPlay = false;
  std::vector<HandEv> ev;
  size_t next = 0;
  int64_t readySince = -1, t0 = 0;
  int btn = 0;
  void load() {
    loaded = true;
    const char* f = std::getenv("GRIDLINE_PLATTER_HAND");
    if (!f || !*f) return;
    FILE* fp = std::fopen(f, "r");
    if (!fp) return;
    char line[256];
    while (std::fgets(line, sizeof line, fp)) {
      HandEv e;
      int play = 0;
      if (std::sscanf(line, "play %d", &play) == 1) {
        wantPlay = play != 0;
      } else if (std::sscanf(line, "stall %lf %lf", &e.ms, &e.stall) == 2) {
        ev.push_back(e);
      } else if (std::sscanf(line, "%lf %lf %lf %d", &e.ms, &e.ang, &e.rad, &e.btn) == 4) {
        ev.push_back(e);
      }
    }
    std::fclose(fp);
    active = !ev.empty();
  }
};

struct DevTape {
  bool loaded = false;
  FILE *audio = nullptr, *recs = nullptr, *frames = nullptr;
  std::vector<TapeRec> rbuf;
  std::vector<float> abuf;
  void load() {
    loaded = true;
    const char* p = std::getenv("GRIDLINE_PLATTER_TAPE");
    if (!p || !*p) return;
    const std::string s(p);
    audio = std::fopen((s + ".f32").c_str(), "wb");
    recs = std::fopen((s + ".recs").c_str(), "wb");
    frames = std::fopen((s + ".frames.txt").c_str(), "w");
    rbuf.resize(4096);
    abuf.resize(2 * 65536);
  }
};

// GRIDLINE_PLATTER_SDLHAND=<trace>: the hand as the system hands it to the program (c080 round 4):
// a thread puts real SDL mouse events (motion, left press and release) into the program's event
// queue at the trace's own times, in whole window pixels, and wakes the interface's loop as the
// system's input does. They then take the program's whole path: the event loop, ImGui's backend
// and input queue, the frames as they come, the platter's widget. Trace lines: "size <W>" (the
// pointer's place is given round the point (W/2, W/2), the platter's centre), "play 1" (wait until
// deck A plays), "<ms> <x> <y> <button 0|1>". After the last event and 1.5 s: devsig
// "platter-hand-done". SDL is looked up at run time (the plugins' interface links none: there the
// hook does nothing).
struct SdlHand {
  bool loaded = false, active = false, wantPlay = false, started = false;
  int size = 200;
  std::vector<HandEv> ev;
  std::atomic<bool> done{false};
  bool reported = false;
  int64_t readySince = -1;
  void load() {
    loaded = true;
    const char* f = std::getenv("GRIDLINE_PLATTER_SDLHAND");
    if (!f || !*f) return;
    FILE* fp = std::fopen(f, "r");
    if (!fp) return;
    char line[256];
    while (std::fgets(line, sizeof line, fp)) {
      int play = 0, x = 0, y = 0, b = 0;
      double ms = 0;
      if (std::sscanf(line, "play %d", &play) == 1) wantPlay = play != 0;
      else if (std::sscanf(line, "size %d", &size) == 1) continue;
      else if (std::sscanf(line, "%lf %d %d %d", &ms, &x, &y, &b) == 4) {
        HandEv e;
        e.ms = ms, e.ang = x, e.rad = y, e.btn = b;
        ev.push_back(e);
      }
    }
    std::fclose(fp);
    active = !ev.empty();
  }
};

#if !defined(_WIN32)
// SDL2's event layout (stable ABI), so this file needs no SDL headers.
struct SdlMotion {
  uint32_t type, timestamp, windowID, which, state;
  int32_t x, y, xrel, yrel;
};
struct SdlButton {
  uint32_t type, timestamp, windowID, which;
  uint8_t button, state, clicks, pad;
  int32_t x, y;
};
union SdlEvent {
  uint32_t type;
  SdlMotion motion;
  SdlButton button;
  uint8_t pad[56];
};
#endif

void sdlHand(App& a, const PluginTarget& t, ImVec2 c, float R) {
  static SdlHand h;
  if (!h.loaded) h.load();
  if (!h.active) return;
  if (h.done.load() && !h.reported) {
    h.reported = true;
    devsig::reach("platter-hand-done");
    std::printf("platter: sdl hand done %zu events\n", h.ev.size());
    std::fflush(stdout);
  }
  if (h.started) return;
  const LiveView lv = live(a, t, 0);
  const int64_t now = hub::nowNs();
  if (h.readySince < 0) {
    if (devsig::reached("platter-ready") && lv.loaded && (!h.wantPlay || lv.playing)) h.readySince = now;
    return;
  }
  if (now - h.readySince < 300'000'000LL) return;
  h.started = true;
#if !defined(_WIN32)
  using PushFn = int (*)(SdlEvent*);
  using CurWinFn = void* (*)();
  using WinIdFn = uint32_t (*)(void*);
  auto push = reinterpret_cast<PushFn>(dlsym(RTLD_DEFAULT, "SDL_PushEvent"));
  auto curWin = reinterpret_cast<CurWinFn>(dlsym(RTLD_DEFAULT, "SDL_GL_GetCurrentWindow"));
  auto winId = reinterpret_cast<WinIdFn>(dlsym(RTLD_DEFAULT, "SDL_GetWindowID"));
  if (!push || !curWin || !winId) {
    std::printf("platter: sdl hand: no SDL in this program\n");
    std::fflush(stdout);
    return;
  }
  const uint32_t wid = winId(curWin());
  const ImVec2 vp = ImGui::GetMainViewport()->Pos;
  const double cx = static_cast<double>(c.x - vp.x), cy = static_cast<double>(c.y - vp.y);
  const int64_t t0 = hub::nowNs();
  std::printf("platter: sdl hand: window %u centre %.1f %.1f radius %.1f size %d t0 %lld\n", wid, cx, cy, static_cast<double>(R), h.size, static_cast<long long>(t0));
  std::fflush(stdout);
  SdlHand* hp = &h;
  std::thread([hp, push, wid, cx, cy, t0] {
    int btn = 0, lx = 0, ly = 0;
    const double half = hp->size * 0.5;
    for (const HandEv& v : hp->ev) {
      const int64_t at = t0 + static_cast<int64_t>(v.ms * 1e6);
      while (hub::nowNs() < at) std::this_thread::sleep_for(std::chrono::microseconds(std::min<int64_t>(500, std::max<int64_t>(1, (at - hub::nowNs()) / 1000))));
      const int x = static_cast<int>(std::lround(cx + v.ang - half)), y = static_cast<int>(std::lround(cy + v.rad - half));
      SdlEvent e{};
      if (x != lx || y != ly || v.btn == btn) {
        e.motion.type = 0x400;  // SDL_MOUSEMOTION
        e.motion.windowID = wid;
        e.motion.state = btn ? 1u : 0u;  // SDL_BUTTON_LMASK
        e.motion.x = x, e.motion.y = y, e.motion.xrel = x - lx, e.motion.yrel = y - ly;
        push(&e);
        lx = x, ly = y;
      }
      if (v.btn != btn) {
        SdlEvent b{};
        b.button.type = v.btn ? 0x401u : 0x402u;  // SDL_MOUSEBUTTONDOWN / UP
        b.button.windowID = wid;
        b.button.button = 1, b.button.state = v.btn ? 1 : 0, b.button.clicks = 1;
        b.button.x = x, b.button.y = y;
        push(&b);
        btn = v.btn;
      }
      uiwake::poke();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    hp->done.store(true);
    uiwake::poke();
  }).detach();
#else
  (void)c, (void)R;
#endif
}

}  // namespace

void devHand(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 c, float R, double drawnTurns) {
  static DevHand h;
  static DevTape tp;
  static ImVec2 lastInj(0, 0);
  if (!h.loaded) h.load();
  if (!tp.loaded) tp.load();
  if (d == 0) sdlHand(a, t, c, R);
  if (d != 0 || (!h.active && !tp.audio)) return;
  const int64_t now = hub::nowNs();
  if (tp.audio) {  // drain the tape
    if (Generator* g = deckGen(a, t)) {
      for (;;) {
        int fr = 0;
        const int n = drainTape(g, tp.rbuf.data(), static_cast<int>(tp.rbuf.size()), tp.abuf.data(), static_cast<int>(tp.abuf.size() / 2), fr);
        if (n > 0) std::fwrite(tp.rbuf.data(), sizeof(TapeRec), static_cast<size_t>(n), tp.recs);
        if (fr > 0) std::fwrite(tp.abuf.data(), sizeof(float), static_cast<size_t>(2 * fr), tp.audio);
        if (n < static_cast<int>(tp.rbuf.size()) && fr < static_cast<int>(tp.abuf.size() / 2)) break;
      }
      std::fflush(tp.recs);
      std::fflush(tp.audio);
    }
    const ImVec2 mp = ImGui::GetIO().MousePos;
    const DeckUi& u = e.d[0];
    const LiveView lv0 = live(a, t, 0);
    const ImGuiWindow* hw = ImGui::GetCurrentContext()->HoveredWindow;
    std::fprintf(tp.frames, "%d %lld %.1f %.1f %d %.9f %.9f %d %s %.1f %.1f %.3f %lld %.5f %lld\n", ImGui::GetFrameCount(), static_cast<long long>(now), static_cast<double>(mp.x),
                 static_cast<double>(mp.y), u.platterDrag ? 1 : 0, u.grip.sent, drawnTurns, ImGui::IsMouseDown(0) ? 1 : 0, hw ? hw->Name : "-", static_cast<double>(lastInj.x), static_cast<double>(lastInj.y), lv0.pos, static_cast<long long>(lv0.posNs), lv0.speed, static_cast<long long>(frameNs()));
    std::fflush(tp.frames);
  }
  if (!h.active || h.done) return;
  const LiveView lv = live(a, t, 0);
  if (h.readySince < 0) {
    if (devsig::reached("platter-ready") && lv.loaded && (!h.wantPlay || lv.playing)) h.readySince = now;
    return;
  }
  ImGuiIO& io = ImGui::GetIO();
  // (while it waits: where a pointer the system puts on the platter's centre shows in the editor;
  // the editor's window may sit away from where the system has it: the hand is put there)
  // (it starts once two probes at different places, one after the other, show the same way off: the
  // pointer it reads is then its own probe's. On a loaded machine the 700 ms are two frames, and what
  // shows after the first is still an older pointer)
  static ImVec2 probe(-1e9f, -1e9f), off(-1e9f, -1e9f);
  static bool arrived = false;
  static int probes = 0;
  if (h.next == 0 && h.t0 == 0 && (!arrived || now - h.readySince < 700'000'000LL)) {
    if (probe.x > -1e8f && io.MousePos.x > -1e8f) {
      const ImVec2 o(io.MousePos.x - probe.x, io.MousePos.y - probe.y);
      arrived = std::fabs(o.x - off.x) < 0.5f && std::fabs(o.y - off.y) < 0.5f;
      off = o;
    }
    if (!arrived || now - h.readySince < 700'000'000LL) {
      probe = ImVec2(std::round(c.x) + static_cast<float>(4 * (++probes % 2)), std::round(c.y));
      io.AddMousePosEvent(probe.x, probe.y);
      return;
    }
  }
  if (h.next == 0 && h.t0 == 0) h.t0 = now;
  const double ms = static_cast<double>(now - h.t0) * 1e-6;
  bool moved = false;
  ImVec2 pos;
  while (h.next < h.ev.size() && h.ev[h.next].ms <= ms) {
    const HandEv& v = h.ev[h.next++];
    if (v.stall > 0) {
      std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int64_t>(v.stall * 1000)));
      continue;
    }
    const double th = v.ang * 3.14159265358979323846 / 180.0;
    // (where that point of the editor shows, in whole pixels of the system's pointer)
    pos = ImVec2(std::round(c.x + static_cast<float>(std::sin(th) * v.rad) * R - off.x), std::round(c.y - static_cast<float>(std::cos(th) * v.rad) * R - off.y));
    moved = true;
    lastInj = pos;
    if (v.btn != h.btn) {  // (a press or release lands where the pointer is)
      io.AddMousePosEvent(pos.x, pos.y);
      io.AddMouseButtonEvent(0, v.btn != 0);
      h.btn = v.btn;
      moved = false;
    }
  }
  if (moved) io.AddMousePosEvent(pos.x, pos.y);
  if (h.next >= h.ev.size() && ms > h.ev.back().ms + 1000.0) {
    h.done = true;
    devsig::reach("platter-hand-done");
    std::printf("platter: hand done %zu events\n", h.ev.size());
    std::fflush(stdout);
  }
}

}  // namespace gl::packs::platter::pv
