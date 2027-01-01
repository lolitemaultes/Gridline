// Gridline - K-473 S3: real-time scheduling for the calling thread (moved here from engine/WorkerPool.cpp).
#include "RealtimeThread.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <thread>
#if defined(__APPLE__)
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
#endif

namespace gl::threads {

bool realtimeAllowed() noexcept {
  static const bool allowed = [] {
    const char* off = std::getenv("GRIDLINE_NO_REALTIME");
    return !(off && *off && *off != '0');
  }();
  return allowed;
}

// Workers do part of every audio block, and the audio thread waits for the
// tasks they claimed: a worker the OS preempts for a scheduler quantum (10 ms)
// stalls the whole block. Run them with real-time scheduling like the audio
// thread itself (best effort: falls back to the default policy when refused).
// GRIDLINE_NO_REALTIME=1 keeps every worker at normal priority.
bool makeRealtime(int index, double periodSec) noexcept {
  if (!realtimeAllowed()) return false;
#if defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(_WIN32)
  // No real-time throttling on the BSDs and Windows (Linux keeps 5% of the CPU for everything else):
  // one CPU stays free of real-time workers, or an overloaded project could starve the rest of the system.
  const unsigned cpus = std::thread::hardware_concurrency();
  if (cpus == 0 || static_cast<unsigned>(index) >= cpus - 1) return false;
#else
  (void)index;
#endif
#if defined(__APPLE__)
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  const double ticksPerMs = 1e6 * static_cast<double>(tb.denom) / static_cast<double>(tb.numer);
  thread_time_constraint_policy_data_t pol;
  // K-474 I-3: the real buffer's period (default ~ a 256-frame buffer), half of it computation.
  const double periodMs = periodSec > 0 ? std::min(100.0, std::max(0.5, periodSec * 1000.0)) : 5.0;
  pol.period = static_cast<uint32_t>(periodMs * ticksPerMs);
  pol.computation = static_cast<uint32_t>(0.5 * periodMs * ticksPerMs);  // share of it a worker may use
  pol.constraint = static_cast<uint32_t>(periodMs * ticksPerMs);
  pol.preemptible = 1;
  return thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                           reinterpret_cast<thread_policy_t>(&pol), THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
#elif defined(_WIN32)
  (void)periodSec;
  // K-474 I-4: the multimedia class scheduler's "Pro Audio" task (avrt.dll, loaded when first needed so
  // Gridline starts without it); where it is missing or refused, the time-critical priority as before.
  using AvSetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
  static const AvSetFn avSet = [] {
    HMODULE m = LoadLibraryW(L"avrt.dll");
    return m ? reinterpret_cast<AvSetFn>(reinterpret_cast<void*>(GetProcAddress(m, "AvSetMmThreadCharacteristicsW"))) : nullptr;
  }();
  // Once per thread: each AvSetMmThreadCharacteristicsW registers another MMCSS task (a handle kept
  // until the thread reverts it), so a thread that already has one keeps it.
  thread_local bool registered = false;
  if (registered) return true;
  DWORD task = 0;
  if (avSet && avSet(L"Pro Audio", &task)) return registered = true;
  return registered = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) != 0;
#else
  (void)periodSec;  // (SCHED_FIFO has no period)
  sched_param sp{};
  sp.sched_priority = sched_get_priority_min(SCHED_FIFO) + 10;
  return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;  // needs rtprio (e.g. audio group)
#endif
}

}  // namespace gl::threads
