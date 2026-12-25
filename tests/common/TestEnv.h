// Gridline - tests: how a test plugin reads the variables a test sets for it.
//
// On Windows the test plugins and the test programs each have their own C runtime (it is linked statically), and each
// runtime takes its own copy of the environment when its module is loaded. A variable the test sets after the plugin was
// loaded (scanned) is in the process's environment but never in the plugin's copy, so std::getenv there does not see it.
// testEnv asks the process. On the other systems it is std::getenv.
#pragma once
#include <cstdlib>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// The value, or null when it is not set. Windows: valid until this thread has asked eight more times. Allocates nothing.
inline const char* testEnv(const char* name) {
#if defined(_WIN32)
  static thread_local char values[8][512];
  static thread_local unsigned at = 0;
  char* v = values[at++ % 8];
  v[0] = '\0';
  SetLastError(ERROR_SUCCESS);
  const DWORD n = GetEnvironmentVariableA(name, v, static_cast<DWORD>(sizeof values[0]));
  if (n >= sizeof values[0]) return nullptr;  // (longer than any value a test sets)
  return n > 0 || GetLastError() == ERROR_SUCCESS ? v : nullptr;  // (set, but empty: an empty text, as getenv says)
#else
  return std::getenv(name);
#endif
}
