// Gridline - K-474 (0.8.0): the paced engine driver (PacedDriver.h).
#include "PacedDriver.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include "AudioEngine.h"
#include "Denormals.h"
#include "../core/Platform.h"
#include "../core/ThreadName.h"
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <time.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#include <time.h>
#endif

namespace gl {

long long threadCpuNs() noexcept {
#if defined(_WIN32)
  FILETIME c, e, k, u;
  if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0;
  auto ns = [](const FILETIME& f) { return ((static_cast<long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime) * 100; };
  return ns(k) + ns(u);
#elif defined(CLOCK_THREAD_CPUTIME_ID)
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
  return static_cast<long long>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
#else
  return 0;
#endif
}

namespace {

// The real-time policy a device's audio thread runs with, tied to this buffer's period (the pool's
// workers keep their own policy: that is what is measured). Best effort.
bool makeDriverRealtime(double periodSec) {
#if defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  const double ticksPerSec = 1e9 * static_cast<double>(tb.denom) / static_cast<double>(tb.numer);
  thread_time_constraint_policy_data_t pol;
  pol.period = static_cast<uint32_t>(periodSec * ticksPerSec);
  pol.computation = static_cast<uint32_t>(0.5 * periodSec * ticksPerSec);
  pol.constraint = static_cast<uint32_t>(periodSec * ticksPerSec);
  pol.preemptible = 1;
  return thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                           reinterpret_cast<thread_policy_t>(&pol), THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
#elif defined(_WIN32)
  (void)periodSec;
  return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) != 0;
#else
  (void)periodSec;
  sched_param sp{};
  sp.sched_priority = sched_get_priority_min(SCHED_FIFO) + 20;  // above the pool's workers (+10), as a device thread
  return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
#endif
}

double quantile(std::vector<float>& v, double q) {
  if (v.empty()) return 0;
  const size_t k = std::min(v.size() - 1, static_cast<size_t>(std::floor(q * static_cast<double>(v.size() - 1) + 0.5)));
  std::nth_element(v.begin(), v.begin() + static_cast<long>(k), v.end());
  return static_cast<double>(v[k]);
}

}  // namespace

PacedResult runPaced(AudioEngine& eng, const PacedOptions& o) {
  PacedResult r;
  r.frames = std::clamp(o.frames, 1, AudioEngine::kMaxBlock * 8);
  r.sampleRate = o.sampleRate > 0 ? o.sampleRate : 48000;
  const double period = r.frames / r.sampleRate;
  r.periodMs = period * 1000.0;
  const auto warmCalls = static_cast<uint64_t>(std::ceil(std::max(0.0, o.warmup) / period));
  const auto measCalls = static_cast<uint64_t>(std::max(1.0, std::ceil(std::max(0.0, o.seconds) / period)));
  std::vector<float> share(static_cast<size_t>(measCalls)), wake(static_cast<size_t>(measCalls));
  std::vector<float> out(static_cast<size_t>(r.frames) * 2);
  uint64_t serial0 = 0, parallel0 = 0, wake0 = 0, blocks0 = 0, blocks1 = 0;
  long long driverCpu = 0, audioCpu = 0;
  double procCpu0 = 0, procCpu1 = 0, wall = 0;
  uint64_t hash = 1469598103934665603ull;

  std::thread t([&] {
    threads::setName("gl-bench-driver");
    flushDenormals();
    r.driverRealtime = o.realtimePolicy && !o.fastForward && makeDriverRealtime(period);
    using clk = std::chrono::steady_clock;
    const auto per = std::chrono::duration_cast<clk::duration>(std::chrono::duration<double>(period));
    auto next = clk::now();
    long long cpu0 = 0;
    clk::time_point w0{};
    for (uint64_t k = 0; k < warmCalls + measCalls; ++k) {
      if (k == warmCalls) {  // the measured part starts
        serial0 = eng.serialBlocks();
        parallel0 = eng.parallelBlocks();
        wake0 = eng.workerWakeups();
        blocks0 = eng.engineBlocks();
        cpu0 = threadCpuNs();
        procCpu0 = platform::cpuSeconds();
        w0 = clk::now();
      }
      double late = 0;
      if (!o.fastForward) {
        // Sleep to shortly before the deadline, then spin (sleep_until alone can wake late; the spin is
        // the device's interrupt arriving on time).
        const auto early = next - std::chrono::microseconds(300);
        if (clk::now() < early) std::this_thread::sleep_until(early);
        while (clk::now() < next) {
        }
        late = std::chrono::duration<double>(clk::now() - next).count();
      }
      const bool measured = k >= warmCalls;
      const long long c0 = measured ? threadCpuNs() : 0;
      const auto t0 = clk::now();
      eng.processInterleaved(out.data(), r.frames);
      const double busy = std::chrono::duration<double>(clk::now() - t0).count();
      if (measured) audioCpu += threadCpuNs() - c0;
      for (float v : out) {  // outside the timed part
        uint32_t u;
        std::memcpy(&u, &v, 4);
        hash = (hash ^ u) * 1099511628211ull;
      }
      if (k >= warmCalls) {
        share[static_cast<size_t>(k - warmCalls)] = static_cast<float>(busy / period);
        wake[static_cast<size_t>(k - warmCalls)] = static_cast<float>(late * 1e6);
      }
      next += per;
      // A device that fell more than a buffer behind does not catch up by running back to back.
      if (!o.fastForward && clk::now() > next + per) next = clk::now();
    }
    driverCpu = threadCpuNs() - cpu0;
    procCpu1 = platform::cpuSeconds();
    blocks1 = eng.engineBlocks();
    wall = std::chrono::duration<double>(clk::now() - w0).count();
  });
  t.join();

  r.callbacks = measCalls;
  r.histogram.assign(41, 0);
  double sum = 0;
  for (float s : share) {
    if (s > 1.0f) ++r.misses;
    else if (s > 0.8f) ++r.nearMisses;
    sum += static_cast<double>(s);
    r.histogram[std::min<size_t>(40, static_cast<size_t>(s / 0.05f))]++;
  }
  r.mean = sum / static_cast<double>(share.size());
  r.p50 = quantile(share, 0.5);
  r.p99 = quantile(share, 0.99);
  r.p999 = quantile(share, 0.999);
  r.max = static_cast<double>(*std::max_element(share.begin(), share.end()));
  r.wakeP50Us = quantile(wake, 0.5);
  r.wakeP99Us = quantile(wake, 0.99);
  r.wakeMaxUs = static_cast<double>(*std::max_element(wake.begin(), wake.end()));
  r.serialBlocks = eng.serialBlocks() - serial0;
  r.parallelBlocks = eng.parallelBlocks() - parallel0;
  r.workerWakeups = eng.workerWakeups() - wake0;
  r.blocksPerCallback = static_cast<double>(blocks1 - blocks0) / static_cast<double>(measCalls);
  r.threads = eng.threads();
  r.workers = eng.workerThreads();
  r.realtimeWorkers = eng.realtimeWorkers();
  r.audioCpuMs = static_cast<double>(audioCpu) / 1e6;
  r.driverCpuMs = static_cast<double>(driverCpu) / 1e6;
  r.processCpuMs = (procCpu1 - procCpu0) * 1000.0;
  r.otherCpuMs = r.processCpuMs - r.driverCpuMs;
  r.wallSec = wall;
  r.hash = hash;
  return r;
}

}  // namespace gl
