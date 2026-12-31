// Gridline - K-475: the points of a graph from the keyboard and a screen reader, with no interface code (test_k475_points).
//
// A graph (an envelope, a curve, an EQ) is a list of points. Left and Right choose one; Enter picks it up, then the
// arrows move it (fine: a tenth of a step), and Enter keeps the move or Escape puts everything back: one undo step.
// Insert adds a point half way to the next one, Delete removes the chosen one. What a key cannot do it says why:
// a point that keeps its place, the end of a range, a graph with a fixed number of points.
// Nothing here is saved, drawn or translated: PointEdit says what changed and why not, and the caller commits, words
// the value in the graph's own units ("250 ms, -6 dB") and translates pointWhyText / pointMovesText (English).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::a11y {

struct GraphPoint {
  double x = 0, y = 0;
  bool moveX = true, moveY = true;  // a fixed shape's first point keeps its time, its last often its level
  bool removable = true;
};
// The graph the points lie on. Points are in order of x; a move keeps `gap` to the neighbours.
struct GraphShape {
  double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
  double stepX = 0.01, stepY = 0.01;  // one arrow press (fine: a tenth)
  double gap = 0;
  int minPoints = 2, maxPoints = 64;  // equal: a fixed number of points
  bool ordered = true;                // false: an EQ's bands, which pass each other and keep their numbers
  bool slide = false;                 // moving a point sideways takes every later one along
};
struct PointCursor {
  int sel = 0;
  bool moving = false;              // picked up
  std::vector<GraphPoint> before;   // what Escape puts back
};
enum class PointKey : uint8_t { Left, Right, Up, Down, First, Last, Enter, Escape, Insert, Delete };
// Why a key did nothing.
enum class PointWhy : uint8_t { None, NoPoints, AtFirst, AtLast, KeepsX, KeepsY, Fixed, AtLimit, NextToPoint, PickUpFirst, FixedCount, Full, NoRoom, Needed };
struct PointEdit {
  bool chose = false;    // another point is the chosen one: read it out
  bool changed = false;  // the points changed: show them (while moving, not yet an undo step)
  bool commit = false;   // the change is finished: one undo step
  bool pickedUp = false, putBack = false;
  PointWhy why = PointWhy::None;
};
// One key. `pts` and `c` change in place; the cursor is kept inside the list first (points may have gone since).
PointEdit pointKey(std::vector<GraphPoint>& pts, PointCursor& c, const GraphShape& g, PointKey k, bool fine = false);
// The graph lost the key focus: a move under way is kept, as Enter keeps it.
PointEdit pointLeave(const std::vector<GraphPoint>& pts, PointCursor& c);

// Which moves a point cannot make, for its description: both, sideways only, up and down only.
enum class PointMoves : uint8_t { All, OnlyY, OnlyX, None };
PointMoves pointMoves(const GraphPoint& p);
const char* pointMovesText(PointMoves m);  // English, "" for All
const char* pointWhyText(PointWhy w);      // English, "" for None

// Where the ring around a point has its centre on one axis: on the point, or as far in as keeps the whole ring
// (`outer`, its outer radius) between lo and hi, so it never crosses the graph's focus outline.
float ringCentre(float point, float outer, float lo, float hi);

// What is read out while an arrow is held: at once, then no more often than every `gap` seconds; the last value is
// always said once the key is up, so what was heard last is what the point has.
class HeldReadOut {
 public:
  explicit HeldReadOut(double gap = 0.6) : gap_(gap) {}
  // Each frame: the words of the value now, whether an arrow is down. True: say `out`.
  bool step(const std::string& words, bool held, double now, std::string& out);
  // The words it starts from (the point was just read out): not said again.
  void reset(const std::string& words) { said_ = words; }

 private:
  std::string said_;
  double gap_, last_ = -1e9;
};

}  // namespace gl::a11y
