// Gridline - K-538: the graph maths (src/app/GraphPoint.h): a live dot is checked against the drawn line
// (polylineYAt), a dragged value follows the pointer absolutely (DragAnchor).
#include <cmath>
#include <vector>
#include "../../src/app/GraphPoint.h"
#include "../../src/engine/AcidStep.h"
#include "../Check.h"

namespace {
struct P {
  float x, y;
};
bool near(double a, double b, double tol = 1e-4) { return std::fabs(a - b) <= tol; }
}  // namespace

int main() {
  using gl::graphpt::DragAnchor;
  using gl::graphpt::polylineYAt;
  {
    const P line[] = {{0, 10}, {10, 20}, {20, 0}};
    expect(near(polylineYAt(line, 3, 5.0f, -1.0f), 15.0), "polyline: y between two vertices is interpolated, not the nearest vertex");
    expect(near(polylineYAt(line, 3, 15.0f, -1.0f), 10.0), "polyline: the second segment");
    expect(near(polylineYAt(line, 3, 10.0f, -1.0f), 20.0), "polyline: on a vertex");
    expect(near(polylineYAt(line, 3, -4.0f, -1.0f), 10.0) && near(polylineYAt(line, 3, 30.0f, -1.0f), 0.0), "polyline: outside: the nearer end");
    expect(near(polylineYAt(line, 0, 3.0f, -1.0f), -1.0), "polyline: empty: the fallback");
    const P down[] = {{20, 0}, {10, 20}, {0, 10}};
    expect(near(polylineYAt(down, 3, 5.0f, -1.0f), 15.0), "polyline: drawn right to left");
    const P step[] = {{0, 0}, {5, 0}, {5, 10}, {10, 10}};
    const float s = polylineYAt(step, 4, 5.0f, -1.0f);
    expect(s == 0.0f || s == 10.0f, "polyline: a vertical step at x gives one of its ends");
  }
  {
    using gl::graphpt::polylineDist;
    // A wrap drawn across one pixel (Tideline's curve start): a dot on the curve there sits on the steep segment,
    // but the y gap at its x is many pixels: the distance is what says it rides the line.
    const P wrap[] = {{660, 260}, {666, 260}, {672, 260}, {673, 470}, {674, 470}};
    const float dotX = 672.17f, dotY = 265.08f;
    expect(std::fabs(polylineYAt(wrap, 5, dotX, -1.0f) - dotY) > 10.0f, "polylineDist: (the y gap at the dot's x on a steep segment is large)");
    expect(polylineDist(wrap, 5, dotX, dotY) < 1.0f, "polylineDist: a dot on a near-vertical segment is on the line");
    expect(polylineDist(wrap, 5, 664.0f, 275.0f) > 1.0f && polylineDist(wrap, 5, 664.0f, 245.0f) > 1.0f, "polylineDist: a dot off a flat stretch is off the line");
    const P line[] = {{0, 10}, {10, 20}, {20, 0}};
    expect(near(polylineDist(line, 3, 5.0f, 15.0f), 0.0), "polylineDist: on a segment: 0");
    expect(near(polylineDist(line, 3, -4.0f, 10.0f), 4.0), "polylineDist: past the end: to the end vertex");
    expect(polylineDist(line, 0, 0.0f, 0.0f) > 1e6f, "polylineDist: empty: far");
  }
  {
    // A dragged point keeps its grab offset and follows the pointer 1:1 (1 px per 0.01 here).
    DragAnchor d;
    d.begin(0.30, 100.0, 0.01);
    expect(near(d.at(110.0, 0.01, 0.0, 1.0), 0.40), "drag: 10 px right is 0.1");
    // Past the top: clamped; back again: exactly where the pointer is (no drift from the clamp).
    expect(near(d.at(200.0, 0.01, 0.0, 1.0), 1.0), "drag: clamped at the top");
    expect(near(d.at(120.0, 0.01, 0.0, 1.0), 0.50), "drag: back from the clamp: under the pointer again");
    // Many tiny moves add up exactly (a stepped parameter re-read every frame would swallow each one).
    double v = 0;
    for (int k = 1; k <= 30; ++k) v = d.at(100.0 + 0.1 * k, 0.01, 0.0, 1.0);
    expect(near(v, 0.33), "drag: thirty 0.1 px moves make 3 px");
    // Fine (Shift) mid-drag: no jump at the switch, then a tenth of the speed.
    const double atSwitch = d.at(103.0, 0.001, 0.0, 1.0);
    expect(near(atSwitch, 0.33), "drag: switching to fine does not jump");
    expect(near(d.at(113.0, 0.001, 0.0, 1.0), 0.34), "drag: fine moves a tenth");
    // An axis drawn upwards: a negative scale.
    DragAnchor u;
    u.begin(0.5, 50.0, -0.02);
    expect(near(u.at(40.0, -0.02, 0.0, 1.0), 0.7), "drag: upwards axis");
    u.end();
    expect(!u.on, "drag: end");
  }
  {
    // A dragged point moved past its right neighbour: after the sort it is still the dragged one.
    std::vector<P> v = {{0, 0}, {0.6f, 1}, {0.5f, 2}, {1, 3}};  // point 1 (y 1) dragged to 0.6, past 0.5
    const int at = gl::graphpt::sortKeeping(v, 1, [](const P& a, const P& b) { return a.x < b.x; });
    expect(at == 2 && v[2].y == 1.0f && v[1].y == 2.0f, "sortKeeping: the dragged point keeps the drag after passing a neighbour");
    std::vector<P> w = {{0, 0}, {1, 1}};
    expect(gl::graphpt::sortKeeping(w, -1, [](const P& a, const P& b) { return a.x < b.x; }) == -1, "sortKeeping: no drag");
  }
  {
    // gl.acid: the step light and the engine share one clock (AcidStep.h). With Shuffle 100 % the off-beat 16th 1
    // starts half a 16th late: at 1.25 16ths step 0 still plays (the plain 16th count said 1).
    double local = 0;
    const double beat = 1.25 / 4.0;
    expect(gl::acidstep::stepAt(beat, 1.0, local) == 0 && std::fabs(local - 1.25) < 1e-9, "acid step: shuffle holds the on-beat step");
    expect(static_cast<long>(std::floor(beat * 4.0)) == 1, "acid step: (the plain 16th count is already the next step)");
    expect(gl::acidstep::stepAt(1.6 / 4.0, 1.0, local) == 1 && std::fabs(local - 0.1) < 1e-9, "acid step: past the delay the off-beat step plays");
    expect(gl::acidstep::stepAt(1.25 / 4.0, 0.0, local) == 1, "acid step: no shuffle: the plain 16th");
    expect(gl::acidstep::stepIndex(-1, 16) == 15 && gl::acidstep::stepIndex(17, 16) == 1, "acid step: index wraps both ways");
  }
  {  // K-536: a graph's read-out box stays inside its graph, wherever the pointer is, and off the pointer when it can
    bool in = true, clear = true;
    for (float mx = 296; mx <= 832; mx += 1.5f)
      for (float my = 209; my <= 513; my += 1.5f) {
        float x = 0, y = 0;
        gl::graphpt::boxBeside(mx, my, 134, 19, 296, 209, 832, 513, x, y);
        in = in && x >= 296 && y >= 209 && x + 134 <= 832 && y + 19 <= 513;
        clear = clear && !(mx >= x && mx <= x + 134 && my >= y && my <= y + 19);
      }
    expect(in, "read-out box: inside the graph at every pointer position");
    expect(clear, "read-out box: never under the pointer in a graph with room");
    float x = 0, y = 0;
    gl::graphpt::boxBeside(50, 20, 134, 19, 0, 0, 100, 40, x, y);
    expect(x >= 0 && x <= 3 && y >= 0 && y + 19 <= 40, "read-out box: wider than its graph: starts at the graph's left edge");
  }
  return finish();
}
