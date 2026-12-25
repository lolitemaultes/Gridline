// Gridline - the Scribe pool. See ScribePool.h.
#include "ScribePool.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include "../../core/Platform.h"
#include "../../core/ThreadName.h"

namespace gl::pitch {

namespace {

struct Job {
  int count = 0, cap = 1;
  const std::function<void(int, int)>* task = nullptr;
  const std::atomic<bool>* cancel = nullptr;
  std::atomic<int> next{0}, finished{0};
  int slots = 1;  // slot 0 is the caller's (lock held)
  bool skipped = false;
};

}  // namespace

struct ScribePool::State {
  std::mutex mu;
  std::condition_variable work, done;
  std::deque<std::shared_ptr<Job>> jobs;  // jobs with tasks left to claim and room for another thread
  int threads = 0;  // pool threads started (detached; they live as long as the process)
  std::atomic<int> started{0};
  std::atomic<uint64_t> parallel{0};

  // Claims and runs tasks of `j` until none are left (any thread).
  void drain(Job& j, int slot) {
    for (;;) {
      const int i = j.next.fetch_add(1, std::memory_order_relaxed);
      if (i >= j.count) break;
      if (j.cancel && j.cancel->load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(mu);
        j.skipped = true;
      } else {
        (*j.task)(i, slot);
      }
      if (j.finished.fetch_add(1, std::memory_order_acq_rel) + 1 == j.count) {
        std::lock_guard<std::mutex> lk(mu);
        done.notify_all();
      }
    }
  }
  void loop() {
    gl::threads::setName("gl-scribe");
    platform::backgroundThisThread();
    std::unique_lock<std::mutex> lk(mu);
    for (;;) {
      work.wait(lk, [&] { return !jobs.empty(); });
      std::shared_ptr<Job> j = jobs.front();
      const int slot = j->slots++;
      if (j->slots >= j->cap || j->next.load(std::memory_order_relaxed) >= j->count) jobs.pop_front();
      lk.unlock();
      drain(*j, slot);
      lk.lock();
      auto it = std::find(jobs.begin(), jobs.end(), j);
      if (it != jobs.end() && j->next.load(std::memory_order_relaxed) >= j->count) jobs.erase(it);
    }
  }
};

ScribePool::ScribePool() : st_(std::make_shared<State>()) {}

ScribePool& ScribePool::get() {
  static ScribePool* p = new ScribePool();  // never destroyed (see the header)
  return *p;
}

int ScribePool::threads() const {
  if (quiet()) return 1;
  const int w = want_.load(std::memory_order_relaxed);
  if (w > 0) return std::min(w, kMaxThreads);
  const int cores = static_cast<int>(std::thread::hardware_concurrency());
  return std::clamp(cores / 2, 1, 4);
}

void ScribePool::setThreads(int n) { want_.store(std::clamp(n, 0, kMaxThreads), std::memory_order_relaxed); }
void ScribePool::setQuiet(bool q) { quiet_.store(q, std::memory_order_relaxed); }
int ScribePool::started() const { return st_->started.load(std::memory_order_relaxed); }
uint64_t ScribePool::parallelJobs() const { return st_->parallel.load(std::memory_order_relaxed); }

bool ScribePool::run(int count, const std::function<void(int, int)>& task, const std::atomic<bool>* cancel, int maxThreads) {
  if (count <= 0) return !(cancel && cancel->load(std::memory_order_relaxed));
  int cap = std::min(threads(), count);
  if (maxThreads > 0) cap = std::min(cap, maxThreads);
  auto j = std::make_shared<Job>();
  j->count = count, j->cap = std::max(1, cap), j->task = &task, j->cancel = cancel;
  State& s = *st_;
  if (j->cap > 1) {
    std::lock_guard<std::mutex> lk(s.mu);
    // Enough pool threads for this job (never shrinks).
    for (; s.threads < j->cap - 1; ++s.threads) {
      std::shared_ptr<State> keep = st_;
      std::thread([keep] { keep->loop(); }).detach();
      s.started.fetch_add(1, std::memory_order_relaxed);
    }
    s.jobs.push_back(j);
    s.parallel.fetch_add(1, std::memory_order_relaxed);
    s.work.notify_all();
  }
  s.drain(*j, 0);
  {
    std::unique_lock<std::mutex> lk(s.mu);
    s.done.wait(lk, [&] { return j->finished.load(std::memory_order_acquire) >= j->count; });
    auto it = std::find(s.jobs.begin(), s.jobs.end(), j);
    if (it != s.jobs.end()) s.jobs.erase(it);
    return !j->skipped;
  }
}

}  // namespace gl::pitch
