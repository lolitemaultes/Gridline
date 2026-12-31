// Gridline - K-472 V2/V3: when the live copy (crash recovery copy) is written. Pure logic, used by
// app/CrashUi.cpp crashui::frame:
//   - 2 s after the last edit of a burst (quiet), and at least every 5 s while edits go on (most);
//   - never in the middle of a gesture (a drag, a held knob), unless the burst has gone on for 10 s;
//   - a cost guard: after a copy whose interface-thread part took `cost` seconds, the next waits
//     cost x 200, so copies take at most half a percent of the interface's time.
#pragma once

namespace gl::livecopy {

struct Pace {
  double quiet = 2.0, most = 5.0, gesture = 10.0, share = 200.0;
};

struct Burst {
  double lastEdit = 0;    // monotonic seconds of the last edit
  double burstStart = 0;  // first edit since the last copy (0: none)
  double notBefore = 0;   // the cost guard's earliest next copy
};

// Is a copy due now (edits waiting: the caller checks the revision)?
inline bool due(const Pace& p, const Burst& b, double now, bool gestureActive) {
  if (now < b.notBefore) return false;
  if (now - b.lastEdit < p.quiet && now - b.burstStart < p.most) return false;
  if (gestureActive && now - b.burstStart < p.gesture) return false;
  return true;
}

// After a copy whose interface part took `cost` seconds: the earliest next one.
inline double nextAllowed(const Pace& p, double now, double cost) { return now + cost * p.share; }

}  // namespace gl::livecopy
