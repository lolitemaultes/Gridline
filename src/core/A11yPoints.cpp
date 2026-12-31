// Gridline - K-475: the points of a graph from the keyboard (core/A11yPoints.h).
#include "A11yPoints.h"
#include <algorithm>
#include <cmath>
#include "ClampSafe.h"
#include "I18n.h"

namespace gl::a11y {
namespace {

constexpr double kEps = 1e-9;

// Moves v by d inside [lo, hi]. False: it was at that end already (or there is no room).
bool shift(double& v, double d, double lo, double hi) {
  if (hi < lo) return false;
  const double n = gl::clampSafe(v + d, lo, hi);
  if (std::fabs(n - v) <= kEps) return false;
  v = n;
  return true;
}

bool samePlaces(const std::vector<GraphPoint>& a, const std::vector<GraphPoint>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::fabs(a[i].x - b[i].x) > kEps || std::fabs(a[i].y - b[i].y) > kEps) return false;
  return true;
}

void choose(PointCursor& c, PointEdit& e, int to, int n, PointWhy past) {
  if (to < 0 || to >= n || to == c.sel) {
    e.why = past;
    return;
  }
  c.sel = to;
  e.chose = true;
}

void move(std::vector<GraphPoint>& pts, const PointCursor& c, const GraphShape& g, PointKey k, bool fine, PointEdit& e) {
  const size_t i = static_cast<size_t>(c.sel);
  GraphPoint& p = pts[i];
  const double f = fine ? 0.1 : 1.0;
  if (k == PointKey::Up || k == PointKey::Down) {
    if (!p.moveY) e.why = PointWhy::KeepsY;
    else if (shift(p.y, (k == PointKey::Up ? 1 : -1) * g.stepY * f, g.y0, g.y1)) e.changed = true;
    else e.why = PointWhy::AtLimit;
    return;
  }
  if (!p.moveX) {
    e.why = PointWhy::KeepsX;
    return;
  }
  const bool right = k == PointKey::Right;
  double lo = g.x0, hi = g.x1;
  bool byPoint = false;
  if (g.ordered && !right && i > 0 && pts[i - 1].x + g.gap > lo) lo = pts[i - 1].x + g.gap, byPoint = true;
  if (g.slide && right) hi = std::max(p.x, g.x1 - (pts.back().x - p.x));  // the last one stops at the end
  if (g.ordered && !g.slide && right && i + 1 < pts.size() && pts[i + 1].x - g.gap < hi) hi = pts[i + 1].x - g.gap, byPoint = true;
  const double from = p.x;
  // a point already nearer than the gap stays where it is rather than jumping away from the arrow
  if ((right && p.x >= hi) || (!right && p.x <= lo) || !shift(p.x, (right ? 1 : -1) * g.stepX * f, lo, hi)) e.why = byPoint ? PointWhy::NextToPoint : PointWhy::AtLimit;
  else e.changed = true;
  if (g.slide)
    for (size_t k = i + 1; k < pts.size(); ++k) pts[k].x += p.x - from;
}

void insert(std::vector<GraphPoint>& pts, PointCursor& c, const GraphShape& g, PointEdit& e) {
  const int n = static_cast<int>(pts.size());
  if (g.minPoints >= g.maxPoints) e.why = PointWhy::FixedCount;
  else if (n >= g.maxPoints) e.why = PointWhy::Full;
  if (e.why != PointWhy::None) return;
  GraphPoint p;
  if (n == 0) {
    p.x = (g.x0 + g.x1) / 2, p.y = (g.y0 + g.y1) / 2;
    pts.push_back(p);
    c.sel = 0;
  } else {
    // half way to the next point; from the last one, half way back to the one before it (or to the range's end)
    const size_t i = static_cast<size_t>(c.sel);
    const size_t a = i + 1 < pts.size() || i == 0 ? i : i - 1;
    const bool end = a + 1 >= pts.size();
    const double bx = end ? g.x1 : pts[a + 1].x, by = end ? pts[a].y : pts[a + 1].y;
    if (g.ordered && bx - pts[a].x < std::max(2 * g.gap, kEps)) {
      e.why = PointWhy::NoRoom;
      return;
    }
    p.x = (pts[a].x + bx) / 2, p.y = (pts[a].y + by) / 2;
    pts.insert(pts.begin() + static_cast<std::ptrdiff_t>(a + 1), p);
    c.sel = static_cast<int>(a + 1);
  }
  e.chose = e.changed = e.commit = true;
}

void erase(std::vector<GraphPoint>& pts, PointCursor& c, const GraphShape& g, PointEdit& e) {
  if (g.minPoints >= g.maxPoints) e.why = PointWhy::FixedCount;
  else if (!pts[static_cast<size_t>(c.sel)].removable || static_cast<int>(pts.size()) <= g.minPoints) e.why = PointWhy::Needed;
  if (e.why != PointWhy::None) return;
  pts.erase(pts.begin() + c.sel);
  c.sel = gl::clampSafe(c.sel, 0, std::max(0, static_cast<int>(pts.size()) - 1));
  e.chose = e.changed = e.commit = true;
}

}  // namespace

PointEdit pointKey(std::vector<GraphPoint>& pts, PointCursor& c, const GraphShape& g, PointKey k, bool fine) {
  PointEdit e;
  const int n = static_cast<int>(pts.size());
  if (c.moving && c.before.size() != pts.size()) c.moving = false, c.before.clear();  // the points changed under it (an undo)
  c.sel = gl::clampSafe(c.sel, 0, std::max(0, n - 1));
  if (n == 0 && k != PointKey::Insert) {
    e.why = PointWhy::NoPoints;
    return e;
  }
  if (c.moving) {
    switch (k) {
      case PointKey::Left: case PointKey::Right: case PointKey::Up: case PointKey::Down: move(pts, c, g, k, fine, e); return e;
      case PointKey::Enter: return pointLeave(pts, c);
      case PointKey::Escape:
        e.changed = !samePlaces(pts, c.before);
        pts = c.before;
        e.putBack = true;
        c.moving = false;
        c.before.clear();
        return e;
      default: {  // the move is kept, then the key does its own work: the two are one change
        const bool moved = pointLeave(pts, c).commit;
        e = pointKey(pts, c, g, k, fine);
        e.commit = e.commit || moved;
        return e;
      }
    }
  }
  switch (k) {
    case PointKey::Left: choose(c, e, c.sel - 1, n, PointWhy::AtFirst); break;
    case PointKey::Right: choose(c, e, c.sel + 1, n, PointWhy::AtLast); break;
    case PointKey::First: choose(c, e, 0, n, PointWhy::AtFirst); break;
    case PointKey::Last: choose(c, e, n - 1, n, PointWhy::AtLast); break;
    case PointKey::Up: case PointKey::Down: e.why = PointWhy::PickUpFirst; break;
    case PointKey::Enter:
      if (pointMoves(pts[static_cast<size_t>(c.sel)]) == PointMoves::None) {
        e.why = PointWhy::Fixed;
        break;
      }
      c.moving = true;
      c.before = pts;
      e.pickedUp = true;
      break;
    case PointKey::Escape: break;  // the caller's: it leaves the graph
    case PointKey::Insert: insert(pts, c, g, e); break;
    case PointKey::Delete: erase(pts, c, g, e); break;
  }
  return e;
}

PointEdit pointLeave(const std::vector<GraphPoint>& pts, PointCursor& c) {
  PointEdit e;
  if (!c.moving) return e;
  e.commit = !samePlaces(pts, c.before);  // picked up and put down where it was: nothing to undo
  c.moving = false;
  c.before.clear();
  return e;
}

PointMoves pointMoves(const GraphPoint& p) {
  return p.moveX && p.moveY ? PointMoves::All : p.moveY ? PointMoves::OnlyY : p.moveX ? PointMoves::OnlyX : PointMoves::None;
}
const char* pointMovesText(PointMoves m) {
  switch (m) {
    case PointMoves::All: return "";
    case PointMoves::OnlyY: return i18n::N_("Moves up and down only");
    case PointMoves::OnlyX: return i18n::N_("Moves left and right only");
    case PointMoves::None: return i18n::N_("This point cannot move");
  }
  return "";
}
const char* pointWhyText(PointWhy w) {
  switch (w) {
    case PointWhy::None: return "";
    case PointWhy::NoPoints: return i18n::N_("No points");
    case PointWhy::AtFirst: return i18n::N_("First point");
    case PointWhy::AtLast: return i18n::N_("Last point");
    case PointWhy::KeepsX: return i18n::N_("This point cannot move left or right");
    case PointWhy::KeepsY: return i18n::N_("This point cannot move up or down");
    case PointWhy::Fixed: return i18n::N_("This point cannot move");
    case PointWhy::AtLimit: return i18n::N_("End of the range");
    case PointWhy::NextToPoint: return i18n::N_("Another point is in the way");
    case PointWhy::PickUpFirst: return i18n::N_("Press Enter to move this point");
    case PointWhy::FixedCount: return i18n::N_("The number of points is fixed");
    case PointWhy::Full: return i18n::N_("No more points fit");
    case PointWhy::NoRoom: return i18n::N_("No room for a point here");
    case PointWhy::Needed: return i18n::N_("This point cannot be removed");
  }
  return "";
}

bool HeldReadOut::step(const std::string& words, bool held, double now, std::string& out) {
  if (words == said_ || (held && now - last_ < gap_)) return false;
  out = said_ = words;
  last_ = now;
  return true;
}

float ringCentre(float point, float outer, float lo, float hi) {
  if (hi - lo < 2 * outer) return (lo + hi) * 0.5f;
  return std::min(std::max(point, lo + outer), hi - outer);
}

}  // namespace gl::a11y
