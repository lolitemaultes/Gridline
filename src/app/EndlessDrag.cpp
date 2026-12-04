// Gridline: GitHub #93, the endless drag of a held value field (EndlessDragUi.h).
#include "EndlessDragUi.h"

namespace gl::endlessdrag {
namespace {

// The program's own system (EndlessDragSdl.cpp) is installed by the program; the interface code is
// also built into the plugins, which have none: there the session has no system and a drag stays as
// it was before.
Platform* gSystem = nullptr;
bool gSimOn = false;

// Hidden runs: nothing real moves; the requests are kept for the dev report.
SimState gSim;
bool gSimRefuse = false;
struct SimPlatform final : Platform {
  bool setRelative(bool on) override {
    if (on && gSimRefuse) return false;
    gSim.relative = on;
    return true;
  }
  void warp(Uint32 window, int x, int y) override {
    ++gSim.warps;
    gSim.window = window, gSim.x = x, gSim.y = y;
  }
};

SimPlatform gSimPlatform;
Session gSession(nullptr);
float gScale = 1.0f;

}  // namespace

Session& session() { return gSession; }
const SimState& simulated() { return gSim; }

void setSimulated(bool on) {
  gSession.end();
  gSimOn = on;
  gSession.setPlatform(on ? static_cast<Platform*>(&gSimPlatform) : gSystem);
}

void setSystemPlatform(Platform* p) {
  gSession.end();
  gSystem = p;
  if (!gSimOn) gSession.setPlatform(p);
}

void setSimulatedRefusal(bool on) { gSimRefuse = on; }

bool filterEvent(const SDL_Event& e) { return gSession.filter(e); }

void newFrame(float uiScale) {
  gScale = uiScale > 0 ? uiScale : 1.0f;
  gSession.frame();
}

void shutdown() { gSession.end(); }

ImVec2 heldDelta(bool held) {
  if (!held) return ImVec2(0, 0);
  const ImVec2 d = ImGui::GetIO().MouseDelta;
  if (gSession.active()) {
    gSession.keep();
    float dx = 0, dy = 0;
    gSession.take(dx, dy);
    // (The interface's own pointer stays put meanwhile: the system's motion events are the session's.
    // A scripted run's pointer, set straight in the interface, still moves the value.)
    return ImVec2(dx / gScale + d.x, dy / gScale + d.y);
  }
  // The drag's first motion: from the next one on, the pointer is hidden and held (a plain click or
  // double-click never hides it).
  if ((d.x != 0 || d.y != 0) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) gSession.begin();
  return d;
}

}  // namespace gl::endlessdrag
