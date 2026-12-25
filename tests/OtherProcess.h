// Gridline - tests: a second process that runs for as long as the test needs it (K-772). Linux and macOS: process 1,
// which always runs. Windows has no process 1 (its numbers are multiples of 4): the test program starts itself again
// and that copy waits until it is ended. Call waitIfOther() first thing in main().
#pragma once
#include <string>
#if defined(_WIN32)
#include <windows.h>
#endif

namespace testproc {

#if defined(_WIN32)
constexpr const wchar_t* kWaitArg = L"--other-process-waits";

// True in the copy, after its wait: main() returns.
inline bool waitIfOther() {
  if (std::wstring(GetCommandLineW()).find(kWaitArg) == std::wstring::npos) return false;
  Sleep(600'000);  // (ended by the test; this is the end of it when the test itself was ended)
  return true;
}

class Other {
 public:
  Other() {
    wchar_t self[2048];
    const DWORD n = GetModuleFileNameW(nullptr, self, 2048);
    if (n == 0 || n >= 2048) return;
    std::wstring line = L"\"" + std::wstring(self, n) + L"\" " + kWaitArg;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi_)) pi_ = {};
  }
  ~Other() { end(); }
  Other(const Other&) = delete;
  Other& operator=(const Other&) = delete;
  std::string pid() const { return std::to_string(pi_.dwProcessId); }  // "0": it did not start
  // Ends it and waits until it is gone. False: it cannot be ended (process 1).
  bool end() {
    if (!pi_.hProcess) return false;
    TerminateProcess(pi_.hProcess, 0);
    WaitForSingleObject(pi_.hProcess, 30'000);
    CloseHandle(pi_.hThread);
    CloseHandle(pi_.hProcess);
    pi_.hProcess = nullptr;
    return true;
  }

 private:
  PROCESS_INFORMATION pi_{};
};
#else
inline bool waitIfOther() { return false; }

class Other {
 public:
  std::string pid() const { return "1"; }
  bool end() { return false; }
};
#endif

}  // namespace testproc
