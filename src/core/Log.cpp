// Gridline — debug log (see Log.h).
#include "Log.h"
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <deque>
#include <fstream>
#include <mutex>

namespace gl::logging {

namespace {
struct State {
  std::mutex mu;
  std::deque<Entry> entries;
  uint64_t serial = 0;
  Level max = Level::Info;
  std::string file;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};
State& st() {
  static State s;
  return s;
}
}  // namespace

const char* levelName(Level l) {
  switch (l) {
    case Level::Error: return "error";
    case Level::Warning: return "warning";
    case Level::Info: return "info";
    default: return "verbose";
  }
}

std::string format(const Entry& e) {
  char head[64];
  std::snprintf(head, sizeof head, "%9.3f  %-7s  ", e.time, levelName(e.level));
  return head + e.source + "  " + e.text;
}

void add(Level level, const std::string& source, const std::string& text) {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  if (static_cast<int>(level) > static_cast<int>(s.max)) return;
  Entry e;
  // (K-534 dev: GRIDLINE_DEV_STILL keeps the times at 0, so test pictures of the log repeat byte for byte)
  static const bool still = std::getenv("GRIDLINE_DEV_STILL") != nullptr;
  e.time = still ? 0.0 : std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
  e.level = level;
  e.source = source;
  e.text = text.size() > 4000 ? text.substr(0, 4000) : text;
  if (still) {  // (K-534 dev: measured durations, "Opened x in 9 ms", read "0 ms" in test pictures)
    std::string t;
    t.reserve(e.text.size());
    for (size_t i = 0; i < e.text.size();) {
      size_t j = i;
      while (j < e.text.size() && (std::isdigit(static_cast<unsigned char>(e.text[j])) || (j > i && e.text[j] == '.'))) ++j;
      if (j > i && e.text.compare(j, 3, " ms") == 0) {
        t += "0";
        i = j;
      } else {
        t += e.text[i];
        ++i;
      }
    }
    e.text = std::move(t);
  }
  if (!s.file.empty()) {
    std::ofstream os(s.file, std::ios::app);
    os << format(e) << "\n";
  }
  s.entries.push_back(std::move(e));
  while (s.entries.size() > kMaxEntries) s.entries.pop_front();
  ++s.serial;
}

std::vector<Entry> entries() {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  return std::vector<Entry>(s.entries.begin(), s.entries.end());
}
uint64_t serial() {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  return s.serial;
}
void clear() {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  s.entries.clear();
  ++s.serial;
}
void setMaxLevel(Level l) {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  s.max = l;
}
Level maxLevel() {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  return s.max;
}
void setFile(const std::string& path) {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  s.file = path;
}
std::string file() {
  State& s = st();
  std::lock_guard<std::mutex> lk(s.mu);
  return s.file;
}

}  // namespace gl::logging
