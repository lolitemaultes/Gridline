// Gridline - K-476 M3: touch to link (see ModLearn.h).
#include "ModLearn.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "App.h"
#include "HostedUi.h"
#include "ModLearnRule.h"
#include "ModRing.h"

namespace gl::modlearn {

namespace {

double nowS() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct Armed {
  bool on = false;
  mod::ModSourceRef src;
  std::string name;
  PluginTarget scope;
  uint64_t serial = 0;
  double until = 0;
  bool mainLeft = false;  // a plugin's own window had the keyboard since (the main window taking it back ends it)
};
Armed gArmed;
std::string gDragName;  // the source being dragged in the main window now ("" none)
// Dev: the last outcome ("linked <owner> <index>", "timeout", "esc", "main", "dropped <owner>/<slot>").
std::string gLast;

bool sameTarget(const PluginTarget& a, const PluginTarget& b) {
  return a.owner == b.owner && a.slot == b.slot && a.node == b.node && a.noteFx == b.noteFx;
}

// `t` belongs to plugin `scope` (its instrument's or its slot's parameters).
bool inScope(ParamId t, const PluginTarget& scope) {
  if (t.owner != scope.owner) return false;
  if (scope.isChannel()) return t.index >= kChannelPluginBase && t.index < kNoteFxBase;
  if (t.index < kSlotBase) return false;
  const uint32_t rel = t.index - kSlotBase;
  return static_cast<int>(rel / kSlotStride) == scope.slot && rel % kSlotStride < kSlotEnable;
}

}  // namespace

bool nextTouched(App& a, uint64_t& serial, ParamId& out) {
  if (a.doc.touchSerial() == serial) return false;
  serial = a.doc.touchSerial();
  const ParamId t = a.doc.lastTouchedParam();
  if (t.owner == kNoId || t.owner == kSongId) return false;
  out = t;
  return true;
}

void arm(App& a, const mod::ModSourceRef& src, const PluginTarget& scope) {
  gArmed = Armed{};
  gArmed.on = true;
  gArmed.src = src;
  gArmed.name = mod::sourceName(a.doc.song(), src);
  gArmed.scope = scope;
  gArmed.serial = a.doc.touchSerial();
  gArmed.until = nowS() + kTimeoutS;
  gLast = "armed";
}

void cancel() { gArmed = Armed{}; }
bool armed() { return gArmed.on; }
bool armedFor(const PluginTarget& t) { return gArmed.on && sameTarget(gArmed.scope, t); }

std::string barLine(const PluginTarget& t) {
  char b[256];
  if (armedFor(t)) {
    std::snprintf(b, sizeof b, i18n::tr("Move a control in the plugin to link %s (Esc to cancel)"), gArmed.name.c_str());
    return b;
  }
  if (!gDragName.empty()) {
    std::snprintf(b, sizeof b, i18n::tr("Drop here to link %s, then move a control"), gDragName.c_str());
    return b;
  }
  return "";
}

void frame(App& a) {
  // The drag: its name for the plugin windows' bars, and a release over one of them.
  mod::ModSourceRef src;
  const bool dragging = modring::dragSource(a.doc.song(), src);
  gDragName = dragging ? mod::sourceName(a.doc.song(), src) : std::string();
  if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    const ImVec2 m = ImGui::GetIO().MousePos;
    PluginTarget t;
    if ((!pl || !pl->Delivery) && hostedui::pluginWindowAtMainPoint(m.x, m.y, t)) {
      arm(a, src, t);
      gLast = "dropped " + std::to_string(t.owner) + "/" + std::to_string(t.slot);
    }
  }
  if (!gArmed.on) return;
  // Ends: Esc (here or in the plugin's window, which calls cancel), the time-out, back in Gridline.
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    cancel();
    gLast = "esc";
    return;
  }
  if (nowS() > gArmed.until) {
    cancel();
    gLast = "timeout";
    return;
  }
  // Back to Gridline's main window after a plugin's own window had the keyboard (another program
  // taking it, or a sandboxed plugin's window, ends nothing).
  if (focusEnds(hostedui::keyboardWindow(), gArmed.mainLeft)) {
    cancel();
    gLast = "main";
    return;
  }
  ParamId t;
  while (nextTouched(a, gArmed.serial, t)) {
    if (!inScope(t, gArmed.scope)) continue;  // another control: keep waiting for this plugin's
    const Armed was = gArmed;
    cancel();
    a.doc.beginGroup(std::string("Touch-link ") + was.name);
    const mod::LinkId id = mod::add(a.doc, was.src, t, modring::kNewDepth);
    a.doc.endGroup(false);
    gLast = id ? "linked " + std::to_string(t.owner) + " " + std::to_string(t.index) : "refused";
    return;
  }
}

void devCommand(App& a, int frame, const std::vector<std::string>& args) {
  const Song& s = a.doc.song();
  if (args.size() > 3 && args[0] == "arm") {  // arm <lfo n> <mixer index> <slot>
    const size_t n = static_cast<size_t>(std::max(1, std::atoi(args[1].c_str())));
    const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[2].c_str())));
    if (n <= s.lfos.size() && mi < s.mixer.size()) arm(a, mod::boardSource(s, s.lfos[n - 1].id), PluginTarget{s.mixer[mi].id, std::atoi(args[3].c_str())});
  } else if (!args.empty() && args[0] == "cancel") {
    cancel();
  } else if (args.size() > 1 && args[0] == "advance") {  // advance <s>: as if that much time had passed (the time-out)
    if (gArmed.on) gArmed.until -= std::atof(args[1].c_str());
  }
  const double left = gArmed.on ? gArmed.until - nowS() : 0.0;
  int mx = 0, my = 0;
  hostedui::mainWindowOrigin(mx, my);
  std::printf("modlearn frame %d: main at %d %d armed %d source \"%s\" scope %llu/%d left %.1f drag \"%s\" last \"%s\" links %zu undo %zu label \"%s\"\n", frame,
              mx, my, gArmed.on ? 1 : 0, gArmed.name.c_str(), static_cast<unsigned long long>(gArmed.scope.owner), gArmed.scope.slot, left, gDragName.c_str(),
              gLast.c_str(), s.modLinks.size(), a.doc.history().position(), a.doc.history().undoLabel().c_str());
  std::fflush(stdout);
}

}  // namespace gl::modlearn
