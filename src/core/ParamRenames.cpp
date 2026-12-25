// Gridline - K-583: plugin parameters that changed their name (see ParamRenames.h).
#include "ParamRenames.h"
#include <cctype>

namespace gl {
namespace {
struct Renamed {
  const char* type;
  const char* old;  // small letters, no spaces
  const char* now;
};
constexpr Renamed kRenamed[] = {
    {"gl.plasma", "filter1pan", "Filter 1 Stereo"},
    {"gl.plasma", "filter2pan", "Filter 2 Stereo"},
    {"gl.plasma", "filter1filterbalance", "Filter 1 Balance"},
    {"gl.plasma", "filter2filterbalance", "Filter 2 Balance"},
};
std::string key(const std::string& name) {
  std::string k;
  for (char c : name)
    if (c != '_' && c != ' ' && c != '-') k += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return k;
}
}  // namespace

const char* renamedParam(const std::string& type, const std::string& old) {
  const std::string k = key(old);
  for (const Renamed& r : kRenamed)
    if (type == r.type && k == r.old) return r.now;
  return nullptr;
}

int paramNamed(const std::string& type, const std::vector<std::string>& names, const std::string& want) {
  const auto find = [&](const std::string& k) {
    for (size_t i = 0; i < names.size(); ++i)
      if (key(names[i]) == k) return static_cast<int>(i);
    return -1;
  };
  if (const int i = find(key(want)); i >= 0) return i;
  const char* now = renamedParam(type, want);
  return now ? find(key(now)) : -1;
}

}  // namespace gl
