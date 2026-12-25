// Gridline - "how long before" in the crash pop-up's words ("1 second", "12 seconds", "1 minute", "5 minutes"),
// in the interface language with its plural forms (i18n::plural).
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include "I18n.h"

namespace gl {

inline std::string ageText(int64_t seconds) {
  seconds = std::max<int64_t>(seconds, 1);
  if (seconds < 90) return i18n::plural(static_cast<long>(seconds), "%d second", "%d seconds");
  return i18n::plural(static_cast<long>(seconds / 60), "%d minute", "%d minutes");
}

}  // namespace gl
