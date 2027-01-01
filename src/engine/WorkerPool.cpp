#include "WorkerPool.h"
#include "../core/ThreadJoin.h"
#include "../core/RealtimeThread.h"
#include "../core/ThreadName.h"
#include "Denormals.h"
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <thread>
#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <sys/qos.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <cerrno>
#endif

namespace gl {

#if defined(__APPLE__)
Semaphore::Semaphore() : h_(dispatch_semaphore_create(0)) {}
Semaphore::~Semaphore() { dispatch_release(static_cast<dispatch_semaphore_t>(h_)); }
void Semaphore::post() { dispatch_semaphore_signal(static_cast<dispatch_semaphore_t>(h_)); }
void Semaphore::wait() { dispatch_semaphore_wait(static_cast<dispatch_semaphore_t>(h_), DISPATCH_TIME_FOREVER); }
bool Semaphore::waitFor(uint64_t ns) {
  return dispatch_semaphore_wait(static_cast<dispatch_semaphore_t>(h_), dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(ns))) == 0;
}
#elif defined(_WIN32)
Semaphore::Semaphore() : h_(CreateSemaphoreW(nullptr, 0, 0x7fffffff, nullptr)) {}
Semaphore::~Semaphore() { CloseHandle(static_cast<HANDLE>(h_)); }
void Semaphore::post() { ReleaseSemaphore(static_cast<HANDLE>(h_), 1, nullptr); }
void Semaphore::wait() { WaitForSingleObject(static_cast<HANDLE>(h_), INFINITE); }
bool Semaphore::waitFor(uint64_t ns) {
  const DWORD ms = static_cast<DWORD>((ns + 999999) / 1000000);
  return WaitForSingleObject(static_cast<HANDLE>(h_), ms == 0 ? 1 : ms) == WAIT_OBJECT_0;
}
#else
Semaphore::Semaphore() : h_(new sem_t) { sem_init(static_cast<sem_t*>(h_), 0, 0); }
Semaphore::~Semaphore() {
  sem_destroy(static_cast<sem_t*>(h_));
  delete static_cast<sem_t*>(h_);
}
void Semaphore::post() { sem_post(static_cast<sem_t*>(h_)); }
void Semaphore::wait() {
  while (sem_wait(static_cast<sem_t*>(h_)) != 0) {
  }
}
bool Semaphore::waitFor(uint64_t ns) {
  if (sem_trywait(static_cast<sem_t*>(h_)) == 0) return true;
  timespec ts{};
  clock_gettime(CLOCK_REALTIME, &ts);  // (sem_timedwait's clock)
  const uint64_t t = static_cast<uint64_t>(ts.tv_nsec) + ns;
  ts.tv_sec += static_cast<time_t>(t / 1000000000ull);
  ts.tv_nsec = static_cast<long>(t % 1000000000ull);
  while (sem_timedwait(static_cast<sem_t*>(h_), &ts) != 0)
    if (errno != EINTR) return false;
  return true;
}
#endif

uint64_t Parking::steadyNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

WorkerPool::~WorkerPool() {
  quit_.store(true);
  for (size_t i = 0; i < threads_.size(); ++i) sem_.post();
  for (auto& t : threads_) gl::threads::safeJoin(t);
}

void WorkerPool::ensureThreads(int count) {
  count = count < 0 ? 0 : count > kMaxThreads - 1 ? kMaxThreads - 1 : count;
  (void)gl::threads::realtimeAllowed();  // reads the environment here, not in a worker the audio thread may wait for
  while (static_cast<int>(threads_.size()) < count) {
    int index = static_cast<int>(threads_.size()) + 1;
    threads_.emplace_back([this, index] { gl::threads::setName("gl-audio-pool"); loop(index); });
  }
  spawned_.store(static_cast<int>(threads_.size()), std::memory_order_release);
}


void WorkerPool::setPeriod(uint64_t ns) {
  if (ns == 0 || periodNs_.load(std::memory_order_relaxed) == ns) return;
  periodNs_.store(ns, std::memory_order_relaxed);
  periodGen_.fetch_add(1, std::memory_order_release);
}

void WorkerPool::loop(int index) {
  flushDenormals();  // same float mode as the audio thread (identical output for any thread count)
  uint64_t gen = periodGen_.load(std::memory_order_acquire);
  const bool rt = realtimeWanted_.load(std::memory_order_relaxed) &&
                  gl::threads::makeRealtime(index, static_cast<double>(periodNs_.load(std::memory_order_relaxed)) * 1e-9);
  if (rt) realtime_.fetch_add(1);
  for (;;) {
    sem_.wait();
    if (quit_.load()) return;
    // K-474 I-3: a new buffer length since this worker last looked: where the policy is built from the
    // period (macOS), it follows (at a wake only). Elsewhere the policy has no period: nothing to redo.
    if (const uint64_t g = periodGen_.load(std::memory_order_acquire); g != gen) {
      gen = g;
      if (rt && gl::threads::policyUsesPeriod()) {
        (void)gl::threads::makeRealtime(index, static_cast<double>(periodNs_.load(std::memory_order_relaxed)) * 1e-9);
        periodApplies_.fetch_add(1, std::memory_order_relaxed);
      }
    }
    gl::threads::woke();  // K-142: CPU report
    wakeups_.fetch_add(1, std::memory_order_relaxed);
    // Dekker-style handshake with run(): either this thread sees the job
    // closed, or run() sees it inside and waits for it to leave.
    inside_.fetch_add(1);
    if (open_.load()) {
      JobFn fn = fn_.load(std::memory_order_acquire);
      void* ctx = ctx_.load(std::memory_order_acquire);
      int w = nextWorker_.fetch_add(1);
      if (fn && w < kMaxThreads) fn(ctx, w);
    }
    inside_.fetch_sub(1);
  }
}

void WorkerPool::run(JobFn fn, void* ctx, int workers) {
  const int n = workers < 0 ? 0 : workers > threads() ? threads() : workers;
  fn_.store(fn, std::memory_order_release);
  ctx_.store(ctx, std::memory_order_release);
  nextWorker_.store(1);
  open_.store(true);
  for (int i = 0; i < n; ++i) sem_.post();
  fn(ctx, 0);
  open_.store(false);
  while (inside_.load() != 0) std::this_thread::yield();
}

}  // namespace gl
