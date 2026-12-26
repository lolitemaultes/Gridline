// The counters of the heavy CLAP test plugin inside this process (tests/clap/HeavyProbe.h), read from the copy the host
// loaded. On macOS a plugin is a folder (a bundle): the binary inside it is what can be opened, not the folder.
// nullptr when it is not found; what was found is printed, so that a red run on another system names the cause.
#pragma once
#include <cstdio>
#include <filesystem>
#include <string>
#include "clap/HeavyProbe.h"
#include "host/Dylib.h"

namespace gl::test {

inline std::string heavyBinary(const std::string& bundle) {
#if defined(__APPLE__)
  return bundle + "/Contents/MacOS/GridlineHeavy";
#else
  return bundle;
#endif
}

inline GridlineHeavyProbe* heavyProbeOf(const std::string& bundle) {
  const std::string binary = heavyBinary(bundle);
  std::string why;
  void* h = host::dl::loaded(binary);
  const bool there = h != nullptr;  // (the host's own copy)
  if (!h) h = host::dl::open(binary, &why, true);
  void* f = h ? host::dl::sym(h, "gridline_heavy_probe") : nullptr;
  GridlineHeavyProbe* pr = f ? host::toFunction<GridlineHeavyProbe* (*)()>(f)() : nullptr;
  std::error_code ec;
  const auto kind = std::filesystem::status(binary, ec).type();
  std::printf("# heavy probe: %s (%s), %s, probe %p%s%s\n", binary.c_str(),
              kind == std::filesystem::file_type::regular     ? "a file"
              : kind == std::filesystem::file_type::directory ? "a folder"
                                                              : "not there",
              there ? "loaded by the host" : h ? "opened by the test: the host has not loaded this file" : "cannot be opened",
              static_cast<void*>(pr), why.empty() ? "" : ": ", why.c_str());
  return pr;
}

}  // namespace gl::test
