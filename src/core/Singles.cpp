// Gridline — K-484: the single-plugin manifest (see Singles.h).
#include "Singles.h"
#include <cctype>
#include <sstream>

namespace gl::singles {

std::vector<Line> parseManifest(const std::string& text, std::string* err) {
  std::vector<Line> out;
  if (err) err->clear();
  std::istringstream in(text);
  std::string raw;
  int n = 0;
  while (std::getline(in, raw)) {
    ++n;
    if (const size_t h = raw.find('#'); h != std::string::npos) raw.erase(h);
    std::istringstream ls(raw);
    std::vector<std::string> f;
    for (std::string w; ls >> w;) f.push_back(w);
    if (f.empty()) continue;
    if (f.size() != 5) {
      if (err && err->empty()) *err = "line " + std::to_string(n) + ": expected 5 fields";
      continue;
    }
    Line l{f[0], f[1], f[2], f[3], {}};
    if (f[4] != "-") {
      std::istringstream us(f[4]);
      for (std::string u; std::getline(us, u, ',');)
        if (!u.empty()) l.uses.push_back(u);
    }
    out.push_back(std::move(l));
  }
  return out;
}

std::string fileName(const std::string& pluginName) {
  std::string out;
  bool start = true;
  for (char c : pluginName) {
    const auto u = static_cast<unsigned char>(c);
    if (std::isalnum(u) && u < 128) {
      out += start ? static_cast<char>(std::toupper(u)) : c;
      start = false;
    } else {
      start = true;
    }
  }
  return out;
}

}  // namespace gl::singles
