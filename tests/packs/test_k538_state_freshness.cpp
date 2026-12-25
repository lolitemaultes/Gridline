// Gridline - K-472 V3: StateFreshness (core/StateFreshness.h): since when a hosted plugin's stored state is behind
// its last change, and the slow plugins' timed capture (once per 60 s, only idle: 2 s without input, transport
// stopped, editor closed; over 50 ms back to save-only).
#include "../Check.h"
#include "core/StateFreshness.h"

using namespace gl;

int main() {
  StateFreshness f;
  expect(f.stale().empty() && !f.isStale(1), "nothing behind at first");
  f.changed(7, 1000);
  f.changed(7, 1005);  // a second change keeps the first time
  f.changed(3, 1002);
  expect(f.isStale(7) && f.staleSince(7) == 1000, "a reported change: behind since the first one");
  const auto s = f.stale();
  expect(s.size() == 2 && s[0].first == 7 && s[1].first == 3, "listed oldest first");
  f.stored(7);
  expect(!f.isStale(7) && f.stale().size() == 1, "a capture makes it current");
  f.changed(7, 1100);
  expect(f.staleSince(7) == 1100, "a new change after the capture starts a new time");

  // The timed capture of a slow plugin.
  expect(!f.idleCaptureDue(9, 100, 5, false, false), "not behind: no capture");
  f.changed(9, 1200);
  expect(f.idleCaptureDue(9, 100, 5, false, false), "behind and idle: due");
  expect(!f.idleCaptureDue(9, 100, 1.5, false, false), "input less than 2 s ago: not yet");
  expect(!f.idleCaptureDue(9, 100, 5, true, false), "transport playing: not now");
  expect(!f.idleCaptureDue(9, 100, 5, false, true), "its editor open: not now");
  f.idleCaptured(9, 100, 20);
  f.changed(9, 1300);
  expect(!f.idleCaptureDue(9, 150, 5, false, false), "at most once per 60 s");
  expect(f.idleCaptureDue(9, 160, 5, false, false), "again after 60 s");
  f.idleCaptured(9, 160, 75);
  expect(f.saveOnly(9) && !f.idleCaptureDue(9, 1000, 50, false, false), "over 50 ms: back to save-only");
  f.forget(9);
  expect(!f.isStale(9) && !f.saveOnly(9), "a removed plugin is forgotten");
  return finish();
}
