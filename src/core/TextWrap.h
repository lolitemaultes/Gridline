// Gridline - text laid out in a fixed-width (monospace) box: every line longer than `cols` characters is broken
// (at the last space in its second half when there is one, else hard), continuation lines indented by `indent`
// spaces, so no drawn line is wider than the box. The text copied stays the original (crash pop-up, K-538).
#pragma once
#include <string>

namespace gl::textwrap {

// UTF-8 aware enough for this use: counts code points (continuation bytes 0x80..0xBF are not counted).
inline size_t columns(const std::string& s) {
  size_t n = 0;
  for (unsigned char c : s) n += (c & 0xC0) != 0x80 ? 1 : 0;
  return n;
}

inline std::string wrapMono(const std::string& text, size_t cols, size_t indent = 2) {
  if (cols < indent + 8) cols = indent + 8;  // (a box too narrow still gets lines of some use)
  std::string out;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    bool first = true;
    while (true) {
      const size_t room = first ? cols : cols - indent;
      if (columns(line) <= room) {
        out += (first ? "" : std::string(indent, ' ')) + line;
        break;
      }
      // the byte offset of `room` code points
      size_t cut = 0, cp = 0;
      while (cut < line.size() && cp < room) {
        ++cut;
        while (cut < line.size() && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) ++cut;
        ++cp;
      }
      size_t sp = line.rfind(' ', cut);
      const bool atSpace = sp != std::string::npos && sp > cut / 2 && sp < cut;
      const size_t take = atSpace ? sp : cut;
      out += (first ? "" : std::string(indent, ' ')) + line.substr(0, take) + "\n";
      line = line.substr(atSpace ? take + 1 : take);
      first = false;
    }
    if (end >= text.size()) break;
    out += "\n";
    start = end + 1;
  }
  return out;
}

}  // namespace gl::textwrap
