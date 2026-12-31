// Gridline - K-535: an LFO's position dot on its mini graph (the board's rows, its large graph) keeps its centre at
// least its radius inside the plot at the wrap: at phase 0 and phase 1 it hung half outside, at the left or right edge.
#include <string>
#include "Check.h"
#include "app/PlotDot.h"

int main() {
  const float r = 5.0f;
  for (const float w : {84.f, 168.f, 300.f}) {  // the row's graph at 100 % and 200 %, a board graph
    const float x0 = 1000, x1 = x0 + w;
    for (const double ph : {0.0, 1.0, 1e-6, 1.0 - 1e-6}) {
      const float px = gl::plotdot::x(x0, x1, ph, r);
      expect(px >= x0 + r - 1e-3f && px <= x1 - r + 1e-3f,
             ("phase " + std::to_string(ph) + ", plot " + std::to_string(static_cast<int>(w)) + " px: the dot's centre is a radius inside").c_str());
    }
    const float mid = gl::plotdot::x(x0, x1, 0.5, r);
    expect(mid == x0 + w * 0.5f, ("the middle stays where it was (" + std::to_string(static_cast<int>(w)) + " px)").c_str());
    expect(gl::plotdot::fracAt(x0, x1, gl::plotdot::x(x0, x1, 0.25, r)) == 0.25, "the line is read where the dot is");
  }
  const float tiny = gl::plotdot::x(0, 6, 1.0, r);
  expect(tiny == 3.0f, "a plot under two radii: the dot in its middle");
  return finish();
}
