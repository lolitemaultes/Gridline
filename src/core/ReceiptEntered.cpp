// Gridline - K-321f: entries for uses the Track Receipt cannot measure (see ReceiptEntered.h).
#include "ReceiptEntered.h"
#include <cstdlib>

namespace gl::receipt {

namespace {
std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  const size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}
// "4.5", "4.5 s", "4.5s", "0:04.5": seconds >= 0.
bool parseLength(std::string t, double& out) {
  if (!t.empty() && (t.back() == 's' || t.back() == 'S')) t = trimmed(t.substr(0, t.size() - 1));
  if (t.empty()) return false;
  double mins = 0;
  std::string secs = t;
  if (const size_t colon = t.find(':'); colon != std::string::npos) {
    const std::string m = t.substr(0, colon);
    char* end = nullptr;
    mins = std::strtod(m.c_str(), &end);
    if (m.empty() || !end || *end || !(mins >= 0)) return false;
    secs = t.substr(colon + 1);
  }
  char* end = nullptr;
  const double s = std::strtod(secs.c_str(), &end);
  if (secs.empty() || !end || *end || !(s >= 0)) return false;
  out = mins * 60 + s;
  return out >= 0 && out < 1e7;
}
}  // namespace

Entry parseEntry(const std::string& text) {
  Entry e;
  const std::string t = trimmed(text);
  if (t.empty()) return e;
  if (t.find('-', 1) != std::string::npos || t.find(',') != std::string::npos) {
    if (parseRanges(t, e.ranges) && !e.ranges.empty()) {
      e.kind = Entry::Kind::Ranges;
      return e;
    }
    e.ranges.clear();
    e.kind = Entry::Kind::Invalid;
    return e;
  }
  if (t.front() != '-' && parseLength(t, e.seconds)) {
    e.kind = Entry::Kind::Seconds;
    return e;
  }
  e.kind = Entry::Kind::Invalid;
  return e;
}

std::string useKey(ObjectId owner, int slot) { return std::to_string(owner) + ":" + std::to_string(slot); }

}  // namespace gl::receipt
