// Gridline - K-471 (0.8.0): the speed reports of a run (PerfReport.h).
#include "PerfReport.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>
#include "App.h"
#include "../core/Platform.h"
#include "../engine/Sample.h"
#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace gl::perfreport {

namespace {

struct Mark {
  std::string name;
  double t = 0, cpu = 0, mem = 0;
};
struct Snap {
  std::string label;
  double t = 0, mem = 0, peak = 0, heap = 0, samplesMb = 0, undoMb = 0;
  size_t samples = 0, undoSteps = 0, channels = 0, clips = 0;
};
struct Open {
  std::string name;
  double t = 0, loaderMs = 0, swapMs = 0;
};

bool gOn = false;
std::string gStartupPath, gMemPath;
bool gStartupWritten = false;
std::vector<Mark> gMarks;
std::vector<std::pair<std::string, double>> gNotes;
std::vector<Snap> gSnaps;
std::vector<Open> gOpens;
double gAgeAtConfigure = 0;
std::chrono::steady_clock::time_point gT0;

// How long the process had been running when this is called (seconds; 0 where the system does not say).
double processAge() {
#if defined(__APPLE__)
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(getpid())};
  kinfo_proc info{};
  size_t size = sizeof info;
  if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return 0;
  timeval now{};
  gettimeofday(&now, nullptr);
  const timeval st = info.kp_proc.p_starttime;
  return static_cast<double>(now.tv_sec - st.tv_sec) + 1e-6 * static_cast<double>(now.tv_usec - st.tv_usec);
#elif defined(_WIN32)
  FILETIME c, e, k, u, now;
  if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
  GetSystemTimeAsFileTime(&now);
  auto v = [](const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
  return static_cast<double>(v(now) - v(c)) * 1e-7;
#elif defined(__linux__)
  std::ifstream st("/proc/self/stat"), up("/proc/uptime");
  std::string line;
  double uptime = 0;
  if (!std::getline(st, line) || !(up >> uptime)) return 0;
  const size_t close = line.rfind(')');  // the command name may hold spaces
  if (close == std::string::npos) return 0;
  // Fields after the name: state is field 3; starttime is field 22.
  size_t pos = close + 2;
  for (int field = 3; field < 22 && pos != std::string::npos; ++field) pos = line.find(' ', pos) + 1;
  const double ticks = std::strtod(line.c_str() + pos, nullptr);
  const long hz = sysconf(_SC_CLK_TCK);
  return hz > 0 ? uptime - ticks / static_cast<double>(hz) : 0;
#else
  return 0;
#endif
}

std::string esc(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) o += c;
  }
  return o;
}

void writeFile(const std::string& path, const std::string& text) {
  std::ofstream os(path, std::ios::binary | std::ios::trunc);
  os << text;
}

std::string opensJson() {
  std::string o = "\"opens\": [";
  char b[300];
  for (size_t i = 0; i < gOpens.size(); ++i) {
    std::snprintf(b, sizeof b, "%s{\"name\": \"%s\", \"t_ms\": %.2f, \"loader_ms\": %.2f, \"swap_ms\": %.2f}", i ? ", " : "",
                  esc(gOpens[i].name).c_str(), gOpens[i].t * 1e3, gOpens[i].loaderMs, gOpens[i].swapMs);
    o += b;
  }
  return o + "]";
}

void writeStartup() {
  if (gStartupPath.empty()) return;
  std::string o = "{\"process_age_at_configure_ms\": ";
  char b[400];
  std::snprintf(b, sizeof b, "%.2f, \"marks\": [", gAgeAtConfigure * 1e3);
  o += b;
  for (size_t i = 0; i < gMarks.size(); ++i) {
    std::snprintf(b, sizeof b, "%s{\"name\": \"%s\", \"t_ms\": %.2f, \"cpu_ms\": %.2f, \"mem_mb\": %.1f}", i ? ", " : "",
                  esc(gMarks[i].name).c_str(), gMarks[i].t * 1e3, gMarks[i].cpu * 1e3, gMarks[i].mem);
    o += b;
  }
  o += "], \"notes\": {";
  for (size_t i = 0; i < gNotes.size(); ++i) {
    std::snprintf(b, sizeof b, "%s\"%s\": %.3f", i ? ", " : "", esc(gNotes[i].first).c_str(), gNotes[i].second);
    o += b;
  }
  o += "}, " + opensJson() + "}\n";
  writeFile(gStartupPath, o);
}

void writeMemory() {
  if (gMemPath.empty()) return;
  std::string o = "{\"snapshots\": [";
  char b[600];
  for (size_t i = 0; i < gSnaps.size(); ++i) {
    const Snap& s = gSnaps[i];
    std::snprintf(b, sizeof b,
                  "%s{\"label\": \"%s\", \"t_ms\": %.1f, \"mem_mb\": %.1f, \"peak_rss_mb\": %.1f, \"heap_mb\": %.1f, \"samples_mb\": %.1f, "
                  "\"samples\": %zu, \"undo_mb\": %.2f, \"undo_steps\": %zu, \"channels\": %zu, \"clips\": %zu}",
                  i ? ", " : "", esc(s.label).c_str(), s.t * 1e3, s.mem, s.peak, s.heap, s.samplesMb, s.samples, s.undoMb, s.undoSteps,
                  s.channels, s.clips);
    o += b;
  }
  o += "], " + opensJson() + "}\n";
  writeFile(gMemPath, o);
}

}  // namespace

void configure(int argc, char** argv) {
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--startup-report")) gStartupPath = argv[i + 1];
    else if (!std::strcmp(argv[i], "--mem-report")) gMemPath = argv[i + 1];
  }
  gOn = !gStartupPath.empty() || !gMemPath.empty();
  if (!gOn) return;
  gT0 = std::chrono::steady_clock::now();
  gAgeAtConfigure = processAge();
  mark("main");
}

bool on() { return gOn; }

double sinceProcessStart() {
  return gAgeAtConfigure + std::chrono::duration<double>(std::chrono::steady_clock::now() - gT0).count();
}

void mark(const char* step) {
  if (!gOn || gStartupWritten) return;
  gMarks.push_back({step ? step : "?", sinceProcessStart(), platform::cpuSeconds(), platform::currentMemoryMb()});
}

void note(const char* name, double value) {
  if (!gOn) return;
  gNotes.emplace_back(name ? name : "?", value);
}

void frameDone(const App& a) {
  if (!gOn || gStartupWritten) return;
  mark("first_frame");
  gStartupWritten = true;
  writeStartup();
  memory(a, "first_frame");
}

void memory(const App& a, const std::string& label) {
  if (!gOn) return;
  Snap s;
  s.label = label;
  s.t = sinceProcessStart();
  s.mem = platform::currentMemoryMb();
  s.peak = platform::peakRssMb();
  s.heap = platform::heapInUseMb();
  s.samplesMb = static_cast<double>(sampleCache().bytes(&s.samples)) / (1024.0 * 1024.0);
  s.undoMb = static_cast<double>(a.doc.history().bytes()) / (1024.0 * 1024.0);
  s.undoSteps = a.doc.history().size();
  s.channels = a.doc.song().channels.size();
  s.clips = a.doc.song().playlist.size();
  gSnaps.push_back(s);
  writeMemory();
  std::printf("mem %s: %.1f MB (heap %.1f, samples %.1f, undo %.2f in %zu steps)\n", label.c_str(), s.mem, s.heap, s.samplesMb, s.undoMb,
              s.undoSteps);
  std::fflush(stdout);
}

void projectOpened(const std::string& name, double loaderMs, double swapMs) {
  if (!gOn) return;
  gOpens.push_back({name, sinceProcessStart(), loaderMs, swapMs});
  std::printf("perf open %s: loader %.1f ms, swap %.1f ms\n", name.c_str(), loaderMs, swapMs);
  std::fflush(stdout);
  if (gStartupWritten) writeStartup();
  writeMemory();
}

}  // namespace gl::perfreport
