// Gridline: a plugin that switches the interface thread to another DPI awareness while it opens or
// closes its window, and leaves it so, has it put back (native::keepThreadDpiAwareness). Left changed,
// the pointer positions Gridline reads came back scaled on a scaled display: the pointer and what it
// pointed at no longer matched. Windows only; no window is made.
#include "Check.h"
#if defined(_WIN32)
#include <windows.h>
#include <cstdint>
#include "host/ui/NativeView.h"

namespace native = gl::host::native;

namespace {
using Get = HANDLE(WINAPI*)();
using Set = HANDLE(WINAPI*)(HANDLE);
using Same = BOOL(WINAPI*)(HANDLE, HANDLE);
template <class F> F user32(const char* name) {
  const HMODULE u = GetModuleHandleW(L"user32.dll");
  return u ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(u, name))) : nullptr;
}
}  // namespace

int main() {
  const Get get = user32<Get>("GetThreadDpiAwarenessContext");
  const Set set = user32<Set>("SetThreadDpiAwarenessContext");
  const Same same = user32<Same>("AreDpiAwarenessContextsEqual");
  if (!get || !set || !same) {
    std::printf("# SKIP: no per-thread DPI awareness on this Windows\n");
    return finish();
  }
  expect(!native::keepThreadDpiAwareness(), "the first call keeps the thread's awareness, nothing to put back");
  const HANDLE first = get();
  const HANDLE unaware = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1));  // DPI_AWARENESS_CONTEXT_UNAWARE
  const HANDLE pmv2 = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4));     // ..._PER_MONITOR_AWARE_V2
  const HANDLE other = same(first, pmv2) ? unaware : pmv2;
  expect(set(other) != nullptr, "a plugin switches the thread's awareness");
  expect(!same(get(), first), "it is changed");
  expect(native::keepThreadDpiAwareness(), "it is put back, and said so");
  expect(same(get(), first), "the thread has its own awareness again");
  expect(!native::keepThreadDpiAwareness(), "nothing more to put back");
  return finish();
}
#else
int main() { return finish(); }
#endif
