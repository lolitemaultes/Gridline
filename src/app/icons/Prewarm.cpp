// Gridline - K-471 P6: interface icons rasterised ahead (see Prewarm.h).
#include "Prewarm.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include "IconAtlas.h"

namespace fs = std::filesystem;

namespace gl::icons::prewarm {

namespace {

constexpr const char* kMagic = "gridline-icon-prewarm 1";
constexpr size_t kMaxKeys = 4096;

uint64_t packKey(int svg, int px, float stroke) {
  uint32_t bits = 0;
  std::memcpy(&bits, &stroke, sizeof bits);
  return (static_cast<uint64_t>(static_cast<uint32_t>(svg) & 0xFFFFu) << 48) ^ (static_cast<uint64_t>(static_cast<uint32_t>(px) & 0xFFFFu) << 32) ^ bits;
}

// A job's state: waiting -> working -> done (a worker), or waiting -> dropped (the interface thread
// asked first and rasterised it itself; the worker skips it). A done job's bitmap is only read afterwards
// (copied out by take(), as often as asked) until stop() frees them all.
enum : int { kWaiting = 0, kWorking = 1, kDone = 2, kGone = 3 };

struct Job {
  Key key;
  std::vector<uint8_t> alpha;
  bool ok = false;
  std::atomic<int> state{kWaiting};
};

struct Run {
  std::unique_ptr<Job[]> jobs;
  size_t count = 0;
  std::unordered_map<uint64_t, size_t> index;  // built before the workers start; read only afterwards
  std::atomic<size_t> next{0};
  std::atomic<bool> stopping{false};
  std::atomic<int> finished{0};
  std::vector<std::thread> threads;
  int taken = 0;
  bool started = false;
  bool wait = false;
  void join() {
    stopping.store(true, std::memory_order_release);
    for (std::thread& t : threads)
      if (t.joinable()) t.join();
    threads.clear();
  }
  ~Run() { join(); }  // (an exit that skipped stop(): a joinable std::thread must not be destroyed)
};

Run& run() {
  static Run r;
  return r;
}

struct Notes {
  std::vector<Key> keys;
  std::unordered_set<uint64_t> seen;
  bool recording = false;
};

Notes& notes() {
  static Notes n;
  return n;
}

void work(Run* r) {
  int n = 0;
  const SvgSource* src = embeddedSvgs(&n);
  for (;;) {
    if (r->stopping.load(std::memory_order_acquire)) return;
    const size_t i = r->next.fetch_add(1, std::memory_order_relaxed);
    if (i >= r->count) return;
    Job& j = r->jobs[i];
    int expected = kWaiting;
    if (!j.state.compare_exchange_strong(expected, kWorking, std::memory_order_acq_rel)) continue;  // taken over by the interface
    std::vector<uint8_t> a;
    const bool ok = j.key.svg >= 0 && j.key.svg < n && rasterize(src[j.key.svg].svg, j.key.px, j.key.stroke, a);
    j.alpha = std::move(a);
    j.ok = ok;
    j.state.store(kDone, std::memory_order_release);
    r->finished.fetch_add(1, std::memory_order_relaxed);
  }
}

}  // namespace

std::vector<Key> readList(const std::string& path, const std::string& build) {
  std::vector<Key> out;
  std::ifstream in(fs::u8path(path), std::ios::binary);
  if (!in) return out;
  std::string line;
  if (!std::getline(in, line) || line != kMagic) return out;
  if (!std::getline(in, line) || line != "build " + build) return out;
  if (!std::getline(in, line)) return out;
  {
    std::istringstream ds(line);
    std::string word;
    float d = 0;
    if (!(ds >> word >> d) || word != "density" || !std::isfinite(d) || d <= 0) return out;  // (informational: a key of another density never matches)
  }
  int n = 0;
  embeddedSvgs(&n);
  std::unordered_set<uint64_t> seen;
  while (std::getline(in, line) && out.size() < kMaxKeys) {
    std::istringstream ls(line);
    Key k;
    std::string rest;
    if (!(ls >> k.svg >> k.px >> k.stroke) || (ls >> rest)) return {};  // anything unexpected: the whole list is ignored
    if (k.svg < 0 || k.svg >= n || k.px < 1 || k.px > Atlas::kPage || !std::isfinite(k.stroke) || k.stroke < 0 || k.stroke > 256) return {};
    if (seen.insert(packKey(k.svg, k.px, k.stroke)).second) out.push_back(k);
  }
  return out;
}

bool writeList(const std::string& path, const std::string& build, float density, const std::vector<Key>& keys) {
  std::ostringstream os;
  os << kMagic << "\nbuild " << build << "\ndensity " << density << "\n";
  os.precision(9);
  size_t written = 0;
  for (const Key& k : keys) {
    if (written++ >= kMaxKeys) break;
    os << k.svg << ' ' << k.px << ' ' << k.stroke << '\n';
  }
  const fs::path tmp = fs::u8path(path + ".tmp");  // (UTF-8 names on Windows too)
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << os.str();
    if (!f.good()) return false;
  }
  std::error_code ec;
  fs::rename(tmp, fs::u8path(path), ec);  // (replaces an earlier list on every system; std::rename does not on Windows)
  return !ec;
}

void start(const std::vector<Key>& keys, int threads) {
  Run& r = run();
  if (r.started) return;
  r.started = true;
  if (threads <= 0 || keys.empty()) return;
  r.count = std::min(keys.size(), kMaxKeys);
  r.jobs = std::make_unique<Job[]>(r.count);
  for (size_t i = 0; i < r.count; ++i) {
    r.jobs[i].key = keys[i];
    r.index.emplace(packKey(keys[i].svg, keys[i].px, keys[i].stroke), i);
  }
  for (int t = 0; t < threads; ++t) r.threads.emplace_back(work, &r);
}

bool take(int svg, int px, float stroke, std::vector<uint8_t>& alpha) {
  Run& r = run();
  if (!r.jobs) return false;
  const auto it = r.index.find(packKey(svg, px, stroke));
  if (it == r.index.end()) return false;
  Job& j = r.jobs[it->second];
  if (!(j.key == Key{svg, px, stroke})) return false;
  int s = j.state.load(std::memory_order_acquire);
  if (r.wait && !r.threads.empty())  // (tests: the workers run every job of the list until stop())
    while (s == kWaiting || s == kWorking) {
      std::this_thread::yield();
      s = j.state.load(std::memory_order_acquire);
    }
  if (s == kWaiting && j.state.compare_exchange_strong(s, kGone, std::memory_order_acq_rel)) return false;  // not started: done here
  if (s != kDone) return false;  // working (the interface does not wait) or dropped
  if (!j.ok) return false;
  alpha = j.alpha;  // (copied: the atlas and drawFit's reference ink can ask for the same raster)
  ++r.taken;
  return true;
}

void note(int svg, int px, float stroke) {
  Notes& n = notes();
  if (!n.recording || n.keys.size() >= kMaxKeys) return;
  if (n.seen.insert(packKey(svg, px, stroke)).second) n.keys.push_back({svg, px, stroke});
}

const std::vector<Key>& noted() { return notes().keys; }
void setRecording(bool on) { notes().recording = on; }
bool recording() { return notes().recording; }

void stop() {
  Run& r = run();
  r.join();
  r.jobs.reset();
  r.index.clear();
  r.count = 0;
}

void setWait(bool on) { run().wait = on; }

std::string buildTag(const char* version) {
  int n = 0;
  const SvgSource* src = embeddedSvgs(&n);
  uint64_t h = 1469598103934665603ull;  // FNV-1a over the names and texts
  auto mix = [&h](const char* s) {
    for (; s && *s; ++s) h = (h ^ static_cast<unsigned char>(*s)) * 1099511628211ull;
    h = (h ^ 0xFFu) * 1099511628211ull;
  };
  for (int i = 0; i < n; ++i) mix(src[i].name), mix(src[i].svg);
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s-%d-%016llx", version ? version : "?", n, static_cast<unsigned long long>(h));
  return buf;
}

int gInterfaceRasters = 0;
void countInterfaceRaster() { ++gInterfaceRasters; }
int interfaceRasters() { return gInterfaceRasters; }
int taken() { return run().taken; }
int finished() { return run().finished.load(std::memory_order_relaxed); }
int jobs() { return static_cast<int>(run().count); }

}  // namespace gl::icons::prewarm
