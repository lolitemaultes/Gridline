// Gridline — worker threads for the parallel mixer graph. The audio thread
// publishes a job (a function over task indices), wakes some workers through a
// semaphore (posting never blocks) and works on the job itself; tasks are
// handed out through atomics only (no locks on the audio thread). Workers
// sleep on the semaphore between blocks.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace gl {

// Counting semaphore (dispatch_semaphore on macOS, POSIX sem_t elsewhere).
class Semaphore {
 public:
  Semaphore();
  ~Semaphore();
  Semaphore(const Semaphore&) = delete;
  Semaphore& operator=(const Semaphore&) = delete;
  void post();  // never blocks
  void wait();
  // K-546: waits at most `ns` (a fallback bound; Windows rounds up to whole milliseconds). False on timeout.
  bool waitFor(uint64_t ns);

 private:
  void* h_ = nullptr;
};

// K-546: where threads with nothing to do inside a job park instead of spinning. Parking counts the
// thread in and checks its condition once more before it sleeps; waking (any thread, the audio thread
// too) is lock-free and never allocates: one fence and one load when nobody is parked, else an atomic
// exchange and one semaphore post per parked thread. A parked thread also wakes after `timeoutNs`.
class Parking {
 public:
  // Wakes every parked thread. Call after publishing what they wait for.
  void wakeAll() {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (parked_.load(std::memory_order_relaxed) == 0) return;
    const int k = parked_.exchange(0, std::memory_order_acq_rel);
    if (k <= 0) return;
    postedNs_.store(steadyNs(), std::memory_order_relaxed);
    for (int i = 0; i < k; ++i) sem_.post();
  }
  // Sleeps unless `ready()` is true (checked after counting in); returns after a wake or the timeout.
  template <class Ready>
  void park(Ready ready, uint64_t timeoutNs) {
    parked_.fetch_add(1, std::memory_order_seq_cst);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    parks_.fetch_add(1, std::memory_order_relaxed);
    if (ready()) {
      unpark();
      return;
    }
    if (sem_.waitFor(timeoutNs)) {
      noteWake();
      return;
    }
    timeouts_.fetch_add(1, std::memory_order_relaxed);
    unpark();
  }
  // Diagnostics (tests, bench): parks, wakes by a post, timeouts, and the wake latency (post to running):
  // bucket b < 64 holds [b, b+1) us, then bucket 64 + k holds [64 * 2^k, 64 * 2^(k+1)) us (the last: longer).
  static constexpr int kBuckets = 80;
  static uint64_t bucketLowUs(int b) { return b < 64 ? static_cast<uint64_t>(b) : 64ull << (b - 64); }
  uint64_t parks() const { return parks_.load(std::memory_order_relaxed); }
  uint64_t wakes() const { return wakes_.load(std::memory_order_relaxed); }
  uint64_t timeouts() const { return timeouts_.load(std::memory_order_relaxed); }
  uint64_t latencyBucket(int b) const { return b >= 0 && b < kBuckets ? lat_[b].load(std::memory_order_relaxed) : 0; }
  static uint64_t steadyNs();

 private:
  // Counted in but not sleeping: leave the count, unless a waker already took it (its post is on the
  // way: take it, so no post is left over for a later park).
  void unpark() {
    int v = parked_.load(std::memory_order_relaxed);
    while (v > 0)
      if (parked_.compare_exchange_weak(v, v - 1, std::memory_order_acq_rel)) return;
    sem_.wait();
    noteWake();
  }
  void noteWake() {
    wakes_.fetch_add(1, std::memory_order_relaxed);
    const uint64_t at = postedNs_.load(std::memory_order_relaxed), now = steadyNs();
    const uint64_t us = now > at ? (now - at) / 1000 : 0;
    int b = static_cast<int>(us);
    if (us >= 64) {
      b = 64;
      while (b < kBuckets - 1 && us >= (64ull << (b - 63))) ++b;
    }
    lat_[b].fetch_add(1, std::memory_order_relaxed);
  }
  std::atomic<int> parked_{0};
  Semaphore sem_;
  std::atomic<uint64_t> postedNs_{0}, parks_{0}, wakes_{0}, timeouts_{0};
  std::atomic<uint64_t> lat_[kBuckets] = {};
};

class WorkerPool {
 public:
  static constexpr int kMaxThreads = 16;  // including the audio thread

  // Runs `run(ctx, worker)` on up to `workers` pool threads plus the calling
  // thread (worker 0) until `run` returns; returns when every engaged pool
  // thread has left the job. `run` must itself return only when the job is
  // complete from its point of view (see AudioEngine's task claiming).
  using JobFn = void (*)(void* ctx, int worker);

  WorkerPool() = default;
  ~WorkerPool();
  // Before the first ensureThreads: false keeps the pool threads at normal priority. An offline
  // render has no deadline and runs flat out for minutes; at real-time priority it would starve the
  // interface, the graphics driver and the rest of the system.
  void setRealtime(bool on) { realtimeWanted_.store(on, std::memory_order_relaxed); }
  // UI thread: makes sure `count` pool threads exist (never shrinks).
  void ensureThreads(int count);
  int threads() const { return spawned_.load(std::memory_order_acquire); }
  // Pool threads running with real-time scheduling (diagnostics / tests).
  int realtimeThreads() const { return realtime_.load(std::memory_order_acquire); }
  // Times a pool thread woke from its semaphore (diagnostics / tests: an idle graph wakes none).
  uint64_t wakeups() const { return wakeups_.load(std::memory_order_relaxed); }
  // K-474 I-3: the audio buffer's length the workers keep time with (any thread, lock-free). A new value
  // bumps a generation; each real-time worker applies it at its next wake (never on a timer, so an idle
  // pool stays asleep). macOS uses it for the time-constraint policy; elsewhere it is recorded only.
  void setPeriod(uint64_t ns);
  uint64_t periodNs() const { return periodNs_.load(std::memory_order_relaxed); }
  uint64_t periodGeneration() const { return periodGen_.load(std::memory_order_relaxed); }
  // Times a worker applied a new period (tests).
  uint64_t periodApplies() const { return periodApplies_.load(std::memory_order_relaxed); }

  // Audio thread.
  void run(JobFn fn, void* ctx, int workers);

 private:
  void loop(int index);
  std::vector<std::thread> threads_;
  std::atomic<int> spawned_{0};
  std::atomic<int> realtime_{0};
  std::atomic<bool> realtimeWanted_{true};
  Semaphore sem_;
  std::atomic<bool> quit_{false};
  std::atomic<bool> open_{false};
  std::atomic<int> inside_{0};
  std::atomic<JobFn> fn_{nullptr};
  std::atomic<void*> ctx_{nullptr};
  std::atomic<int> nextWorker_{1};
  std::atomic<uint64_t> wakeups_{0};
  std::atomic<uint64_t> periodNs_{0}, periodGen_{0}, periodApplies_{0};  // K-474 I-3
};

}  // namespace gl
