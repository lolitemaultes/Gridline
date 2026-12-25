// Gridline tests: K-475, a graph's points from the keyboard (core/A11yPoints.h).
//  * arrows choose a point; past the ends they say so; Up and Down say to pick it up first;
//  * Enter picks it up, arrows move it (fine: a tenth), within the range and between its neighbours; Enter keeps the
//    move as one undo step, Escape puts it back; picked up and put down in place is no step;
//  * a point that keeps its time or level says which move it cannot make, before and when the key is pressed;
//  * Insert: half way to the next (from the last, back to the one before); Delete; both refused, with why, on a fixed
//    number of points, a full or a crowded graph, a needed point;
//  * the read-out of a held arrow: at once, then every 0.6 s, and the last value once the key is up.
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/A11yPoints.h"

using namespace gl;
using a11y::GraphPoint;
using a11y::GraphShape;
using a11y::PointCursor;
using a11y::PointEdit;
using a11y::PointKey;
using a11y::PointWhy;
using a11y::ringCentre;

namespace {

bool at(const GraphPoint& p, double x, double y) { return std::fabs(p.x - x) < 1e-9 && std::fabs(p.y - y) < 1e-9; }
std::vector<GraphPoint> three() { return {{0, 0}, {0.5, 1}, {1, 0.4}}; }
bool quiet(const PointEdit& e) { return !e.chose && !e.changed && !e.commit; }

void choosing() {
  std::vector<GraphPoint> p = three();
  PointCursor c;
  const GraphShape g;
  expect(pointKey(p, c, g, PointKey::Right).chose && c.sel == 1, "Right chooses the next point");
  expect(pointKey(p, c, g, PointKey::Last).chose && c.sel == 2, "End chooses the last point");
  PointEdit e = pointKey(p, c, g, PointKey::Right);
  expect(quiet(e) && e.why == PointWhy::AtLast && c.sel == 2, "past the last point: it stays and says so");
  expect(pointKey(p, c, g, PointKey::First).chose && c.sel == 0, "Home chooses the first point");
  expect(pointKey(p, c, g, PointKey::Left).why == PointWhy::AtFirst, "before the first point: it says so");
  e = pointKey(p, c, g, PointKey::Up);
  expect(quiet(e) && e.why == PointWhy::PickUpFirst && at(p[0], 0, 0), "Up moves nothing before Enter");
  c.sel = 40;
  pointKey(p, c, g, PointKey::Left);
  expect(c.sel == 1, "points went since: the cursor comes back into the list");
  std::vector<GraphPoint> none;
  expect(pointKey(none, c, g, PointKey::Enter).why == PointWhy::NoPoints && !c.moving, "a graph with no points says so");
}

void moving() {
  std::vector<GraphPoint> p = three();
  PointCursor c;
  c.sel = 1;
  GraphShape g;
  g.gap = 0.01;
  PointEdit e = pointKey(p, c, g, PointKey::Enter);
  expect(e.pickedUp && c.moving && !e.commit, "Enter picks the point up");
  e = pointKey(p, c, g, PointKey::Right);
  expect(e.changed && !e.commit && at(p[1], 0.51, 1), "Right moves it a step, not yet an undo step");
  pointKey(p, c, g, PointKey::Down, true);
  expect(at(p[1], 0.51, 0.999), "fine moves a tenth of a step");
  e = pointKey(p, c, g, PointKey::Enter);
  expect(e.commit && !c.moving && at(p[1], 0.51, 0.999), "Enter keeps the moves as one step");
  pointKey(p, c, g, PointKey::Enter);
  for (int i = 0; i < 5; ++i) pointKey(p, c, g, PointKey::Left);
  e = pointKey(p, c, g, PointKey::Escape);
  expect(e.putBack && e.changed && !e.commit && at(p[1], 0.51, 0.999), "Escape puts it back, with no undo step");
  pointKey(p, c, g, PointKey::Enter);
  expect(!pointKey(p, c, g, PointKey::Enter).commit, "picked up and put down in place: nothing to undo");
  pointKey(p, c, g, PointKey::Enter);
  for (int i = 0; i < 200; ++i) e = pointKey(p, c, g, PointKey::Right);
  expect(at(p[1], 0.99, 0.999) && e.why == PointWhy::NextToPoint && !e.changed, "it stops a gap before the next point and says why");
  for (int i = 0; i < 200; ++i) e = pointKey(p, c, g, PointKey::Down);
  expect(at(p[1], 0.99, 0) && e.why == PointWhy::AtLimit, "it stops at the end of the range and says so");
  e = pointKey(p, c, g, PointKey::Last);
  expect(e.commit && e.chose && c.sel == 2 && !c.moving, "End while moving keeps the move and goes on");
  pointKey(p, c, g, PointKey::Enter);
  pointKey(p, c, g, PointKey::Down);
  expect(pointLeave(p, c).commit && !c.moving && !pointLeave(p, c).commit, "leaving the graph keeps the move, once");
  pointKey(p, c, g, PointKey::Enter);
  p.pop_back();  // an undo from elsewhere
  e = pointKey(p, c, g, PointKey::Escape);
  expect(p.size() == 2 && !c.moving && quiet(e), "points gone while moving: Escape does not bring them back");
  std::vector<GraphPoint> near = {{0.5, 0}, {0.505, 0}};
  PointCursor n;
  n.moving = true, n.before = near;
  expect(pointKey(near, n, g, PointKey::Right).why == PointWhy::NextToPoint && at(near[0], 0.5, 0), "nearer than the gap already: Right does not push it left");
}

void crossing() {
  std::vector<GraphPoint> p = {{0.2, 0}, {0.21, 0}};
  PointCursor c;
  GraphShape g;
  g.ordered = false;
  pointKey(p, c, g, PointKey::Enter);
  for (int i = 0; i < 3; ++i) pointKey(p, c, g, PointKey::Right);
  expect(at(p[0], 0.23, 0) && c.sel == 0, "bands pass each other and keep their numbers");
}

void fixedShape() {
  std::vector<GraphPoint> p = three();
  p[0].moveX = false;                    // a start: level only
  p[2].moveY = false;                    // an end: time only
  GraphPoint still;
  still.moveX = still.moveY = false;
  GraphShape g;
  g.minPoints = g.maxPoints = 3;
  expect(std::string(pointMovesText(pointMoves(p[0]))) == "Moves up and down only", "the first point says it keeps its time");
  expect(std::string(pointMovesText(pointMoves(p[2]))) == "Moves left and right only", "the last point says it keeps its level");
  expect(std::string(pointMovesText(pointMoves(p[1]))).empty(), "a free point says nothing about it");
  PointCursor c;
  pointKey(p, c, g, PointKey::Enter);
  PointEdit e = pointKey(p, c, g, PointKey::Right);
  expect(quiet(e) && e.why == PointWhy::KeepsX && at(p[0], 0, 0), "Right on it says it cannot");
  expect(pointKey(p, c, g, PointKey::Up).changed, "Up moves it");
  pointKey(p, c, g, PointKey::Enter);
  c.sel = 2;
  pointKey(p, c, g, PointKey::Enter);
  expect(pointKey(p, c, g, PointKey::Up).why == PointWhy::KeepsY, "Up on the last point says it cannot");
  pointKey(p, c, g, PointKey::Escape);
  expect(pointKey(p, c, g, PointKey::Insert).why == PointWhy::FixedCount && p.size() == 3, "a fixed number of points: Insert says so");
  expect(pointKey(p, c, g, PointKey::Delete).why == PointWhy::FixedCount && p.size() == 3, "and Delete");
  p[1] = still;
  c.sel = 1;
  e = pointKey(p, c, g, PointKey::Enter);
  expect(!c.moving && !e.pickedUp && e.why == PointWhy::Fixed, "a point that moves neither way is not picked up");
}

void addAndRemove() {
  std::vector<GraphPoint> p = three();
  p[0].removable = false;
  PointCursor c;
  GraphShape g;
  g.maxPoints = 5;
  PointEdit e = pointKey(p, c, g, PointKey::Insert);
  expect(p.size() == 4 && c.sel == 1 && at(p[1], 0.25, 0.5) && e.commit && e.chose, "Insert: half way to the next point, one step, chosen");
  c.sel = 3;
  pointKey(p, c, g, PointKey::Insert);
  expect(p.size() == 5 && c.sel == 3 && at(p[3], 0.75, 0.7), "from the last point: half way back");
  expect(pointKey(p, c, g, PointKey::Insert).why == PointWhy::Full && p.size() == 5, "a full graph says so");
  c.sel = 4;
  e = pointKey(p, c, g, PointKey::Delete);
  expect(p.size() == 4 && c.sel == 3 && e.commit && e.chose, "Delete the last: the one before is chosen");
  c.sel = 0;
  expect(pointKey(p, c, g, PointKey::Delete).why == PointWhy::Needed && p.size() == 4, "a point the graph needs stays");
  p = {{0, 0}, {1, 0}};
  c.sel = 1;
  expect(pointKey(p, c, g, PointKey::Delete).why == PointWhy::Needed, "no fewer than the graph's least");
  p = {{0.5, 0}, {0.5, 1}};
  c.sel = 0;
  expect(pointKey(p, c, g, PointKey::Insert).why == PointWhy::NoRoom && p.size() == 2, "two points at one place: no room between them");
  p.clear();
  c = {};
  g.minPoints = 0;
  expect(pointKey(p, c, g, PointKey::Insert).commit && p.size() == 1 && at(p[0], 0.5, 0.5), "an empty graph's first point is in the middle");
  p[0].x = 0.2;
  pointKey(p, c, g, PointKey::Insert);
  expect(p.size() == 2 && at(p[1], 0.6, 0.5), "one point: the next is half way to the end");
  pointKey(p, c, g, PointKey::Enter);
  pointKey(p, c, g, PointKey::Up);
  e = pointKey(p, c, g, PointKey::Delete);
  expect(p.size() == 1 && e.commit && !c.moving, "Delete while moving removes it");
}

void sliding() {
  auto p = three();
  PointCursor c;
  GraphShape g;
  g.x1 = 1.5, g.stepX = 0.1, g.slide = true;
  c.sel = 1;
  pointKey(p, c, g, PointKey::Enter);
  expect(pointKey(p, c, g, PointKey::Right).changed && at(p[1], 0.6, 1) && at(p[2], 1.1, 0.4) && at(p[0], 0, 0), "slide: the later points come along, the earlier stay");
  for (int i = 0; i < 9; ++i) pointKey(p, c, g, PointKey::Right);
  expect(at(p[2], 1.5, 0.4) && at(p[1], 1.0, 1), "until the last one is at the end");
  expect(pointKey(p, c, g, PointKey::Right).why == PointWhy::AtLimit && at(p[1], 1.0, 1), "and says so");
  for (int i = 0; i < 20; ++i) pointKey(p, c, g, PointKey::Left);
  expect(at(p[1], 0, 1) && at(p[2], 0.5, 0.4), "back as far as the point before");
  pointKey(p, c, g, PointKey::Escape);
  expect(at(p[1], 0.5, 1) && at(p[2], 1, 0.4), "Escape puts all of them back");
}

void unordered() {
  std::vector<GraphPoint> p = {{0.8, 0.2}, {0.4, 0.6}};
  PointCursor c;
  GraphShape g;
  g.ordered = false;
  const PointEdit e = pointKey(p, c, g, PointKey::Insert);
  expect(e.commit && p.size() == 3 && c.sel == 1 && at(p[1], 0.6, 0.4), "bands in any order: a new one lies half way to the next number");
}

void readOut() {
  a11y::HeldReadOut r;
  r.reset("a");
  std::string out;
  expect(!r.step("a", false, 0, out), "what was just read is not said again");
  expect(r.step("b", true, 1, out) && out == "b", "the first change is said at once");
  int said = 0;
  for (int i = 1; i <= 120; ++i) said += r.step("v" + std::to_string(i), true, 1 + i / 60.0, out);  // two seconds, a new value each frame
  expect(said == 3, "held: every 0.6 s, not every frame");
  expect(r.step("v120", false, 3.01, out) && out == "v120", "the key is up: the value it stopped on");
  expect(!r.step("v120", false, 4, out), "once");
}

void words() {
  for (int w = 1; w <= static_cast<int>(PointWhy::Needed); ++w) expect(*pointWhyText(static_cast<PointWhy>(w)) != 0, ("every reason has words (" + std::to_string(w) + ")").c_str());
}

void ring() {
  expect(ringCentre(50, 10, 0, 100) == 50, "ring: on its point");
  expect(ringCentre(0, 10, 0, 100) == 10 && ringCentre(97, 10, 0, 100) == 90, "ring: moved in at an edge, whole");
  expect(ringCentre(3, 10, 0, 12) == 6, "ring: no room for it, the middle");
}

}  // namespace

int main() {
  choosing();
  moving();
  crossing();
  fixedShape();
  addAndRemove();
  sliding();
  unordered();
  readOut();
  words();
  ring();
  return finish();
}
