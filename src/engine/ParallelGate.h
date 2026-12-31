// Gridline: when realtime playback shares a block of the mixer graph out over the worker threads
// (GitHub #66). Waking workers costs what they spend waiting for each other, so a graph that one
// thread finishes in good time runs on the audio thread alone and the workers sleep.
//
// The gate looks at the graph's measured work per block (the sum of its tasks' times) and its heavy
// tasks (the ones worth a thread of their own):
//  * it opens when the work is over `enter` of the block's time (the lines depend on the block's
//    length: linesFor) in two blocks in a row, or over
//    `urgent` in one block with at least two heavy tasks (a sudden load: no block late for it);
//  * one long block alone does not open it: the audio thread preempted inside a task (a busy
//    computer) stretches that one task, not the graph's work;
//  * it closes only after `calmBlocks` blocks in a row under `leave` (below `enter`, so it never
//    flaps on a load near the line).
// Pure logic, no clocks: tests feed it numbers.
#pragma once
#include <cstdint>

namespace gl {

class ParallelGate {
 public:
  static constexpr double kEnter = 0.3, kLeave = 0.2, kUrgent = 0.8;
  static constexpr int kCalmBlocks = 64;
  // K-474 I-9: the lines per buffer class (handoff/k474/RESULTS.md). Blocks of up to 128 frames: waking
  // the workers and waiting for each other costs a large share of so short a block, and a narrow graph
  // (one long chain) shared out takes longer than on one thread, while the work summed over its threads
  // grows and never falls under the usual leave line. So small blocks open later and close sooner (still
  // over `calmBlocks` blocks, so no flapping). 256 frames and more keep the lines above.
  static constexpr int kSmallFrames = 128;
  static constexpr double kEnterSmall = 0.45, kLeaveSmall = 0.4;
  struct Lines {
    double enter, leave;
  };
  static constexpr Lines linesFor(int frames) {
    return frames > 0 && frames <= kSmallFrames ? Lines{kEnterSmall, kLeaveSmall} : Lines{kEnter, kLeave};
  }

  // K-474 M9: waiting is not working. A task that waits for a plugin in its own process (the sandbox)
  // spends that time idle: shared out, the wait overlaps other tasks' work and other waits, so it is a
  // reason to share the block out, never a reason to keep it on one thread. Blocks in which no task
  // waited are judged on their CPU work with their class's lines (above); a block in which a task
  // waited is judged as before M6, on its work and waits together with the usual lines (M6 measured
  // what the small-block lines cost sandboxed plugins: handoff/k474/RESULTS.md).
  static constexpr Lines linesFor(int frames, int waiters) { return waiters > 0 ? Lines{kEnter, kLeave} : linesFor(frames); }

  // One block: `workNs` of CPU work in its tasks, `heavy` of them heavy, in a block of `blockNs`
  // (`frames` long: its class; 0, unknown: the lines for 256 frames and more); `waitNs`: the time
  // `waiters` of its tasks spent waiting for sandboxed plugins (not in `workNs`). True: share the
  // next block out.
  bool update(uint64_t workNs, int heavy, double blockNs, int frames = 0, uint64_t waitNs = 0, int waiters = 0) {
    const double w = static_cast<double>(workNs) + (waiters > 0 ? static_cast<double>(waitNs) : 0.0);
    const Lines l = linesFor(frames, waiters);
    overRun_ = w > l.enter * blockNs ? overRun_ + 1 : 0;
    if (open_) {
      calm_ = w < l.leave * blockNs ? calm_ + 1 : 0;
      if (calm_ >= kCalmBlocks) open_ = false, calm_ = 0;
    } else if (overRun_ >= 2 || (w > kUrgent * blockNs && heavy >= 2)) {
      open_ = true, calm_ = 0;
    }
    return open_;
  }
  bool open() const { return open_; }
  void reset() { open_ = false, overRun_ = 0, calm_ = 0; }

 private:
  bool open_ = false;
  int overRun_ = 0, calm_ = 0;
};

}  // namespace gl
