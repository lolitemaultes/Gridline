// Gridline - the Scribe pool: the background threads Scribe's analysis and renderer share for work that splits
// into independent pieces (analysis frames in chunks, render segments).
//
//   * Size: min(4, cores / 2) threads, at least one, the calling thread included; one thread (the caller alone)
//     while the transport plays or records (setQuiet), so Scribe never competes with the audio engine.
//   * Threads start on first use, run at background priority (platform::backgroundThisThread) and sleep between
//     jobs. Several jobs may run at once (an analysis and a render); each job's caller works on its own job too,
//     so a job always finishes even when every pool thread is busy elsewhere.
//   * Determinism is the caller's part: tasks are pure functions of their index that write their own slots (by
//     index), never into shared state in claim order. Then the result is the same for any thread count.
// Worker threads only (it locks and may start threads). Never call it from the audio thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace gl::pitch {

class ScribePool {
 public:
  static constexpr int kMaxThreads = 16;
  static ScribePool& get();  // one per process, never destroyed (its threads outlive static destruction)

  // Threads a job may use now: the configured count, 1 while quiet.
  int threads() const;
  // The configured count: 0 = the default min(4, cores / 2); else 1..kMaxThreads (tests, the bench).
  void setThreads(int n);
  // True while the transport plays or records (the app's UI thread sets it every few frames).
  void setQuiet(bool quiet);
  bool quiet() const { return quiet_.load(std::memory_order_relaxed); }

  // Runs task(i, slot) for every i in [0, count): on the calling thread and up to threads() - 1 pool threads
  // (maxThreads > 0 caps that further). slot is 0..threads-1, unique among the threads working on this job at
  // once (for per-thread scratch). Tasks are claimed in index order. Returns when every task has finished; with
  // `cancel` set, tasks not yet claimed are skipped (returns false then).
  bool run(int count, const std::function<void(int task, int slot)>& task, const std::atomic<bool>* cancel = nullptr, int maxThreads = 0);

  // Tests: pool threads started so far; jobs run so far that were allowed more than one thread.
  int started() const;
  uint64_t parallelJobs() const;

 private:
  ScribePool();
  struct State;
  std::shared_ptr<State> st_;
  std::atomic<bool> quiet_{false};
  std::atomic<int> want_{0};
};

}  // namespace gl::pitch
