// Gridline — K-478 B5: the computer's power source (PowerSource.h).
#include "PowerSource.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#if defined(__APPLE__)
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gl::platform {

bool onBatteryFrom(const std::string& dir) {
  namespace fs = std::filesystem;
  const auto word = [](const fs::path& file) {
    std::ifstream in(file);
    std::string s;
    std::getline(in, s);
    return s;
  };
  bool draining = false;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path p = it->path();
    const std::string type = word(p / "type");
    if (type == "Battery") {  // (scope Device: a mouse's or a headset's own battery)
      if (word(p / "scope") != "Device" && word(p / "status") == "Discharging") draining = true;
    } else if ((type == "Mains" || type.rfind("USB", 0) == 0) && word(p / "online") == "1") {
      return false;
    }
  }
  return draining;
}

bool onBattery() {
#if defined(__APPLE__)
  CFTypeRef info = IOPSCopyPowerSourcesInfo();
  if (!info) return false;
  CFStringRef kind = IOPSGetProvidingPowerSourceType(info);  // (not ours to release)
  const bool battery = kind && CFStringCompare(kind, CFSTR(kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo;
  CFRelease(info);
  return battery;
#elif defined(_WIN32)
  SYSTEM_POWER_STATUS s{};
  return GetSystemPowerStatus(&s) && s.ACLineStatus == 0 && !(s.BatteryFlag & 128);  // 128: no battery
#elif defined(__linux__)
  const char* dir = std::getenv("GRIDLINE_POWER_SUPPLY");  // (tests: a folder laid out alike)
  return onBatteryFrom(dir && *dir ? dir : "/sys/class/power_supply");
#else
  return false;
#endif
}

}  // namespace gl::platform
