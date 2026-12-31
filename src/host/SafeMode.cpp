// Gridline - safe mode (K-473 S5). See SafeMode.h.
#include "SafeMode.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include "../core/Crash.h"

namespace gl::host::safemode {

namespace fs = std::filesystem;

namespace {
std::atomic<bool> gOn{false};
constexpr size_t kKeep = 8;  // session starts kept

fs::path startsFile(const std::string& configDir) { return fs::u8path(configDir) / "session-starts.txt"; }

std::vector<int64_t> readStarts(const std::string& configDir) {
  std::vector<int64_t> v;
  std::ifstream f(startsFile(configDir));
  long long pid = 0;
  while (f >> pid) v.push_back(pid);
  return v;
}
}  // namespace

bool on() { return gOn.load(std::memory_order_relaxed); }
void set(bool v) { gOn.store(v, std::memory_order_relaxed); }

bool shiftHeld(uint16_t mod) { return (mod & 0x0003u) != 0; }  // KMOD_LSHIFT | KMOD_RSHIFT

bool crashLoop(const std::vector<Session>& s, int64_t within) {
  if (s.size() < 2) return false;
  for (size_t i = 0; i < 2; ++i)
    if (!s[i].died || s[i].uptime < 0 || s[i].uptime > within) return false;
  return true;
}

std::vector<Session> recentSessions(const std::string& configDir) {
  const std::vector<int64_t> starts = readStarts(configDir);
  // The crash and freeze reports by the process id at the end of their names (crash-<date>-<time>-<pid>.txt).
  std::map<int64_t, int64_t> died;  // pid -> uptime
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(fs::u8path(crash::reportsDir(configDir)), ec)) {
    const std::string n = e.path().filename().u8string();
    if (e.path().extension() != ".txt" || (n.rfind("crash-", 0) != 0 && n.rfind("freeze-", 0) != 0)) continue;
    const size_t dash = n.rfind('-');
    if (dash == std::string::npos) continue;
    const int64_t pid = std::atoll(n.c_str() + dash + 1);
    if (pid <= 0) continue;
    std::ifstream f(e.path(), std::ios::binary);
    std::string line;
    int64_t up = -1;
    while (std::getline(f, line)) {
      if (line.rfind("uptime: ", 0) == 0) {
        up = std::atoll(line.c_str() + 8);
        break;
      }
      if (line == "stack:") break;
    }
    auto it = died.find(pid);
    if (it == died.end() || (up >= 0 && (it->second < 0 || up < it->second))) died[pid] = up;
  }
  std::vector<Session> out;
  for (auto it = starts.rbegin(); it != starts.rend(); ++it) {
    Session s;
    s.pid = *it;
    if (auto d = died.find(*it); d != died.end()) s.died = true, s.uptime = d->second;
    out.push_back(s);
  }
  return out;
}

void noteStart(const std::string& configDir, int64_t pid) {
  std::vector<int64_t> v = readStarts(configDir);
  v.push_back(pid);
  if (v.size() > kKeep) v.erase(v.begin(), v.end() - static_cast<std::ptrdiff_t>(kKeep));
  std::error_code ec;
  fs::create_directories(fs::u8path(configDir), ec);
  std::ofstream f(startsFile(configDir), std::ios::trunc);
  for (int64_t p : v) f << p << "\n";
}

}  // namespace gl::host::safemode
