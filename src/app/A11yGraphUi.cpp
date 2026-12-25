// Gridline - K-475: the points inside a graph from the keyboard (see A11yGraphUi.h).
#include "A11yGraphUi.h"
#include <cmath>
#include <cstdio>
#include <map>
#include "imgui_internal.h"
#include "../core/A11y.h"
#include "../core/I18n.h"
#include "A11yKeys.h"
#include "A11yTree.h"
#include "App.h"

namespace gl::a11ygraph {
namespace {

bool gOn = false;
struct State {
  a11y::PointCursor c;
  std::vector<a11y::GraphPoint> live;  // the points as moved here (a rounded parameter would lose a fine step)
  std::vector<a11y::GraphPoint> echo;  // what the graph showed after the last change
  bool waitEcho = false, focused = false;
  a11y::HeldReadOut read;
  std::string said;
  uint64_t serial0 = 0;  // the history when the point was picked up
};
std::map<ImGuiID, State> gStates;
ImGuiID gMoving = 0;
int gMovingFrame = 0;

bool same(const std::vector<a11y::GraphPoint>& a, const std::vector<a11y::GraphPoint>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::fabs(a[i].x - b[i].x) > 1e-6 || std::fabs(a[i].y - b[i].y) > 1e-6) return false;
  return true;
}

std::string pointName(const Graph& g, int i, int n) {
  if (g.called) return g.called(i);
  if (n < 2) return {};
  char b[96];
  std::snprintf(b, sizeof b, i18n::tr("Point %d of %d"), i + 1, n);
  return b;
}
void add(std::string& s, const std::string& t) {
  if (!t.empty()) s += (s.empty() ? "" : ", ") + t;
}
// The point as read out: its name, its value and which way it cannot go.
std::string sentence(const Graph& g, const State& s) {
  const int n = static_cast<int>(s.live.size());
  if (!n) return i18n::tr("No points");
  const a11y::GraphPoint& p = s.live[static_cast<size_t>(s.c.sel)];
  std::string out = pointName(g, s.c.sel, n);
  if (g.words) add(out, g.words(s.c.sel, p));
  if (!s.c.moving)
    if (const char* m = a11y::pointMovesText(a11y::pointMoves(p)); *m) add(out, i18n::tr(m));
  return out;
}

void put(State& s, ImGuiID item) {
  if (gMoving == item) gMoving = 0;
  s.waitEcho = false;
}

}  // namespace

bool on() { return gOn; }
void setOn(bool v) { gOn = v; }
bool moving() { return gMoving && ImGui::GetFrameCount() - gMovingFrame <= 1; }
void choose(ImGuiID item, int sel) { gStates[item].c.sel = sel; }

bool run(App& a, ImGuiID item, ImVec2 mn, ImVec2 mx, const Graph& g, const std::function<void(const Edit&)>& apply) {
  if (!gOn || !item || (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled)) return false;  // (a picture that takes no input)
  State& s = gStates[item];
  const a11ykeys::GraphInput in = a11ykeys::graphKeys(item, mn, mx, s.c.moving);
  if (a11ytree::collecting()) a11ytree::nodeFor(item, a11y::Role::Grid, g.name);
  if (s.c.moving && s.waitEcho) {
    s.echo = g.pts;
    s.waitEcho = false;
  } else if (s.c.moving && !same(s.echo, g.pts)) {  // something else changed them (an undo, a collaborator): theirs stand
    s.c.moving = false;
    s.c.before.clear();
    put(s, item);
  }
  if (!s.c.moving) s.live = g.pts;
  s.c.sel = std::max(0, std::min(s.c.sel, static_cast<int>(s.live.size()) - 1));
  if (!in.focused) {
    if (s.c.moving) a11y::pointLeave(s.live, s.c), put(s, item);  // Tab or a click: the move is kept
    s.focused = false;
    return false;
  }
  bool changed = false;
  std::string say;
  if (in.has) {
    Edit e;
    const int was = s.c.sel;
    const size_t n = s.live.size();
    if (!s.c.moving) s.serial0 = a.doc.history().stateSerial();
    const a11y::PointEdit r = a11y::pointKey(s.live, s.c, g.shape, in.key, in.fine);
    if (r.pickedUp) {
      a.doc.endGesture();
      a.doc.beginPointerGesture();
      s.echo = g.pts;
      s.waitEcho = false;
      gMoving = item;
      say = i18n::tr("Moving");
    }
    bool restored = false;
    if (r.putBack) {
      // The step the move made is undone and forgotten; only when it is not the newest one the old places are written back.
      const auto& h = a.doc.history();
      if (r.changed && h.stateSerial() != s.serial0 && a.doc.undo()) {
        restored = h.stateSerial() == s.serial0;
        if (restored) a.doc.discardStepsFrom(h.position());
        else a.doc.redo();
      }
      say = i18n::tr("Put back");
    }
    if (restored) changed = true;
    else if (r.changed) {
      e.sel = s.c.sel;
      if (s.live.size() > n) e.inserted = s.c.sel;
      if (s.live.size() < n) e.removed = was;
      e.pts = s.live;
      apply(e);
      s.waitEcho = true;
      changed = true;
      if (e.inserted >= 0) say = i18n::tr("Point added");
      if (e.removed >= 0) say = i18n::tr("Point removed");
    }
    if (!s.c.moving) {
      if (gMoving == item) {
        put(s, item);
        if (!r.putBack && say.empty()) say = i18n::tr("Kept");
      }
      if (changed) a.doc.endGesture();
    }
    if (r.why != a11y::PointWhy::None) say = i18n::tr(a11y::pointWhyText(r.why));
  }
  if (gMoving == item) gMovingFrame = ImGui::GetFrameCount();
  if (!say.empty()) a11y::announcer().push(say, a.now);
  if (changed || g.pts.size() != s.live.size()) {  // `g` is from before the change: its words and places come with the next frame
    a11ykeys::keepPoint(s.c.moving);
    return changed;
  }
  const std::string now = sentence(g, s);
  std::string out;
  if (!s.focused) s.read.reset(""), s.focused = true;
  if (s.read.step(now, in.held, a.now, out)) s.said = out;
  a11ykeys::setGridSummary(s.said);
  const ImVec2 at = g.at && !s.live.empty() ? g.at(s.c.sel, s.live[static_cast<size_t>(s.c.sel)]) : ImVec2(-1, -1);
  a11ykeys::showPoint(now, at, g.at != nullptr && !s.live.empty(), s.c.moving, static_cast<int>(s.live.size()), g.shape.minPoints != g.shape.maxPoints);
  return changed;
}

}  // namespace gl::a11ygraph
