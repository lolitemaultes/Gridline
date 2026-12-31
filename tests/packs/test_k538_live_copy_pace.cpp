// Gridline - K-472 V3: the live copy's pace (core/LiveCopyPace.h, used by crashui::frame): 2 s after the last edit
// of a burst, at least every 5 s while edits go on, never mid-gesture unless the burst has gone on for 10 s, and a
// cost guard that keeps copies at or under half a percent of the interface thread's time.
#include "../Check.h"
#include "core/LiveCopyPace.h"

using namespace gl::livecopy;

int main() {
  const Pace p;
  // A single edit at t = 100.
  Burst b{100.0, 100.0, 0.0};
  expect(!due(p, b, 101.0, false), "1 s after an edit: not yet");
  expect(due(p, b, 102.0, false), "2 s after the last edit: a copy");
  // A burst of edits every second from 100: the last at 104.5.
  b = {104.5, 100.0, 0.0};
  expect(!due(p, b, 104.9, false), "edits still going, 4.9 s into the burst: not yet");
  expect(due(p, b, 105.0, false), "5 s into a burst: a copy even while edits go on");
  // A gesture (a drag) holds it back, at most 10 s.
  b = {100.0, 100.0, 0.0};
  expect(!due(p, b, 103.0, true), "mid-gesture: held back");
  expect(!due(p, b, 109.9, true), "still held at 9.9 s");
  expect(due(p, b, 110.0, true), "10 s into the burst: written even mid-gesture");
  expect(due(p, b, 103.0, false), "the gesture over: written");
  // The cost guard: a copy whose interface part took 4 ms waits 0.8 s before the next.
  const double next = nextAllowed(p, 200.0, 0.004);
  expect(next > 200.79 && next < 200.81, "after a 4 ms copy, the next waits 0.8 s");
  b = {150.0, 150.0, next};
  expect(!due(p, b, 200.5, false), "the cost guard holds a copy that is otherwise due");
  expect(due(p, b, 200.81, false), "then it goes");
  // Over a long run of copies, the interface's share stays at or under 0.5 %.
  double t = 0, busy = 0;
  for (int i = 0; i < 1000; ++i) {
    const double cost = 0.02;  // a heavy song copy: 20 ms
    busy += cost;
    t = nextAllowed(p, t + cost, cost);
  }
  expect(busy / t <= 0.005 + 1e-9, "copies take at most half a percent of the interface's time");
  return finish();
}
