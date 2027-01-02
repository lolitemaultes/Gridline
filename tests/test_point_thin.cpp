// Gridline - automation points on the same few pixels are drawn once (app/PointThin.h).
#include <cmath>
#include "Check.h"
#include "app/PointThin.h"

using gl::PointThin;

int main() {
  PointThin t;
  t.begin(100, 50, 1100, 450);
  bool all = true;
  for (int i = 0; i < 16; ++i) all = all && t.show(100.0f + static_cast<float>(i) * 60.0f, 60.0f + static_cast<float>(i) * 20.0f);
  expect(all, "points apart are all shown");
  t.begin(100, 50, 1100, 450);
  expect(t.show(200, 100) && !t.show(200.4f, 100.4f), "a second point on the same pixels is not");
  expect(t.show(200, 140), "one straight above it is (a step)");
  t.begin(100, 50, 1100, 450);
  expect(t.show(200, 100), "each frame starts empty");
  int shown = 0;
  for (int i = 0; i < 24576; ++i) {
    const float x = 100.0f + 1000.0f * static_cast<float>(i) / 24576.0f;
    shown += t.show(x, 250.0f + 150.0f * std::sin(x * 0.02f)) ? 1 : 0;
  }
  expect(shown > 300 && shown < 1000, "24576 points along a curve: its outline");
  expect(t.show(-1e9f, 1e9f) && !t.show(-1e9f, 1e9f), "far outside: the edge, no more");
  t.begin(10, 10, 10, 10);
  expect(t.show(10, 10) && !t.show(500, 500), "an area without a size");
  return finish();
}
