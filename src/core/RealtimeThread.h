// Gridline - K-473 S3: real-time scheduling for the calling thread, one policy for every thread that
// has to keep up with the sound card: the engine's worker pool (engine/WorkerPool.cpp), a sandboxed
// plugin's audio thread in its own process (host/sandbox/Sandbox.cpp) and K-474's threads.
#pragma once

namespace gl::threads {

// False with GRIDLINE_NO_REALTIME=1. The environment is read by the first call only (NetBSD takes a lock for
// that), so whoever starts a real-time thread asks here first, on its own thread.
bool realtimeAllowed() noexcept;

// Gives the calling thread real-time scheduling, best effort: false when the system refuses (Linux
// without rtprio, for example) or GRIDLINE_NO_REALTIME=1 asks for normal priority. `index` is the
// thread's place among its siblings (0 = the first): on the BSDs and Windows, which keep no CPU back
// from real-time threads, one CPU stays free of them.
// `periodSec`: the audio buffer's length the thread works to (K-474 I-3; macOS uses it for the
// time-constraint policy: period and constraint the buffer, half of it computation; 0: about a 256-frame
// buffer at 48 kHz, as before). Windows (I-4): the multimedia class scheduler's "Pro Audio" task, or the
// time-critical priority where that is refused.
// Windows registers the thread with MMCSS once (a second call on the same thread changes nothing).
bool makeRealtime(int index, double periodSec = 0) noexcept;

// K-474: the platforms whose real-time policy is built from the buffer's period. Only there does a new
// period call makeRealtime again (macOS: the time-constraint policy). Windows' MMCSS task and Linux's
// and the BSDs' SCHED_FIFO have no period: applied once per thread, never again.
enum class Platform { MacOS, Windows, Linux, Bsd };
constexpr bool policyUsesPeriod(Platform p) { return p == Platform::MacOS; }
constexpr Platform thisPlatform() {
#if defined(__APPLE__)
  return Platform::MacOS;
#elif defined(_WIN32)
  return Platform::Windows;
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
  return Platform::Bsd;
#else
  return Platform::Linux;
#endif
}
constexpr bool policyUsesPeriod() { return policyUsesPeriod(thisPlatform()); }

}  // namespace gl::threads
