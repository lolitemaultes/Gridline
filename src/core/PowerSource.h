// Gridline — K-478 B5: whether this computer runs on its battery right now, so that work nobody waits for can wait for
// the plug. A computer without a battery, and one that does not say, counts as plugged in.
#pragma once
#include <string>

namespace gl::platform {

bool onBattery();

// Linux: the same from a folder laid out as /sys/class/power_supply (tests).
bool onBatteryFrom(const std::string& dir);

}  // namespace gl::platform
