// Gridline - K-474 (0.8.0): which audio device callbacks missed their deadline. A callback has as long
// as its buffer lasts (frames / sample rate) to hand the buffer back; one that takes longer is a dropout
// (the device plays a gap or repeats), and one over `kNearShare` of it came close. Pure logic, no clocks:
// the engine feeds it each callback's measured time (AudioEngine::CallbackClock) and tests feed it numbers.
#pragma once
#include <cstdint>

namespace gl {

struct DeadlineCounter {
  static constexpr double kNearShare = 0.8;
  enum Verdict : int { InTime = 0, Near = 1, Missed = 2 };
  // `busySec`: what the callback took; `periodSec`: how long its buffer lasts. A period of 0 or less
  // (no deadline: an offline or freewheeling run) is always in time.
  static Verdict judge(double busySec, double periodSec) {
    if (!(periodSec > 0) || !(busySec >= 0)) return InTime;
    if (busySec > periodSec) return Missed;
    if (busySec > kNearShare * periodSec) return Near;
    return InTime;
  }
};

// K-474 I-1: the Performance window's "Dropouts: N (since play)". The engine counts from its start; this
// keeps the counts (dropouts, and JACK's xruns when on JACK) at the moment playback last began, read on
// the interface thread. Pure logic: tests feed it numbers.
struct DropoutsSincePlay {
  uint64_t missedBase = 0, xrunBase = 0;
  bool wasPlaying = false;
  void update(bool playing, uint64_t missed, uint64_t xruns) {
    if (playing && !wasPlaying) missedBase = missed, xrunBase = xruns;
    wasPlaying = playing;
  }
  uint64_t dropouts(uint64_t missed) const { return missed >= missedBase ? missed - missedBase : missed; }
  uint64_t xruns(uint64_t now) const { return now >= xrunBase ? now - xrunBase : now; }
};

}  // namespace gl
