// Gridline - K-474 M9: time a thread spends waiting, not working. A plugin in its own process (the
// sandbox) makes the thread that calls it wait for the answer; that thread adds the wait here, and the
// engine's graph takes it out of the task's time (ParallelGate: waiting is not working). Per thread,
// no atomics or locks: only the thread itself reads and writes its count.
#pragma once
#include <cstdint>

namespace gl::waits {

inline uint64_t& counter() noexcept {
  static thread_local uint64_t ns = 0;
  return ns;
}
// Adds `ns` of waiting to the calling thread's count.
inline void add(uint64_t ns) noexcept { counter() += ns; }
// The calling thread's count so far (take two readings: their difference is the wait between them).
inline uint64_t now() noexcept { return counter(); }

}  // namespace gl::waits
