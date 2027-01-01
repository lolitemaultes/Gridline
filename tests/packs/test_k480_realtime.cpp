// K-480 S2c: the surround engine on the audio thread, and what surround off costs.
//  1. A 7.1 song whose placement (azimuth) and spread move under automation renders with no
//     allocation and no lock inside AudioEngine::process (one thread, two threads, and the 8-channel
//     device path). The placement moves (the bed's channels trade places).
//  2. The fold-down: a 5.1 song that only uses the front left and right speakers gives the same
//     stereo output as that song with surround off, bit for bit (the panner's gains there are exactly
//     1 and 0, the fold-down passes L and R at 1, and the other channels add exact zeros).
// Silent; no audio device.
#ifdef _WIN32
#include <cstdio>
int main() {
  std::printf("SKIP: it counts locks by standing in for pthread_mutex_lock, which Windows does not have\n");
  return 0;
}
#else
#include <dlfcn.h>
#include <pthread.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Spatial.h"
#include "engine/WorkerPool.h"

// ---- counting: every allocation and every mutex / rwlock taken while `gCount` is on (any thread)
namespace {
std::atomic<bool> gCount{false};
std::atomic<long> gAllocs{0}, gLocks{0};
std::atomic<void*> gWhere[8];  // where the first locks were taken (printed when a check fails)
std::atomic<long> gSeen{0};
void countLock(void* from) {
  gLocks.fetch_add(1, std::memory_order_relaxed);
  if (const long k = gSeen.fetch_add(1, std::memory_order_relaxed); k < 8) gWhere[k].store(from, std::memory_order_relaxed);
}
void printLocks() {
  for (long k = 0; k < std::min(gSeen.load(), 8L); ++k) {
    Dl_info d{};
    void* p = gWhere[k].load();
    if (dladdr(p, &d) && d.dli_fname)
      std::printf("#   lock from %s + 0x%lx (%s)\n", d.dli_fname, static_cast<unsigned long>(static_cast<char*>(p) - static_cast<char*>(d.dli_fbase)), d.dli_sname ? d.dli_sname : "?");
  }
  gSeen = 0;
}
template <class F>
F realFn(const char* name) {
  void* p = dlsym(RTLD_NEXT, name);
  F f;
  std::memcpy(&f, &p, sizeof f);
  return f;
}
using MutexFn = int (*)(pthread_mutex_t*);
using RwFn = int (*)(pthread_rwlock_t*);
MutexFn gLock = nullptr, gTry = nullptr;
RwFn gRd = nullptr, gWr = nullptr;
void bindReal() {
  gLock = realFn<MutexFn>("pthread_mutex_lock");
  gTry = realFn<MutexFn>("pthread_mutex_trylock");
  gRd = realFn<RwFn>("pthread_rwlock_rdlock");
  gWr = realFn<RwFn>("pthread_rwlock_wrlock");
}
}  // namespace

extern "C" {
int pthread_mutex_lock(pthread_mutex_t* m) {
  if (gCount.load(std::memory_order_relaxed)) countLock(__builtin_return_address(0));
  if (!gLock) bindReal();
  return gLock(m);
}
int pthread_mutex_trylock(pthread_mutex_t* m) {
  if (gCount.load(std::memory_order_relaxed)) countLock(__builtin_return_address(0));
  if (!gTry) bindReal();
  return gTry(m);
}
int pthread_rwlock_rdlock(pthread_rwlock_t* l) {
  if (gCount.load(std::memory_order_relaxed)) countLock(__builtin_return_address(0));
  if (!gRd) bindReal();
  return gRd(l);
}
int pthread_rwlock_wrlock(pthread_rwlock_t* l) {
  if (gCount.load(std::memory_order_relaxed)) countLock(__builtin_return_address(0));
  if (!gWr) bindReal();
  return gWr(l);
}
}

#ifdef __GLIBC__
// A look at the environment takes a lock on NetBSD (__readlockenv), not here: so it is counted by itself
// (with glibc; musl declares getenv another way).
namespace {
std::atomic<long> gEnvElsewhere{0};
std::atomic<bool> gWatchEnv{false};
thread_local bool tMain = false;
}  // namespace
extern "C" char* getenv(const char* name) noexcept {
  using EnvFn = char* (*)(const char*);
  static EnvFn real = realFn<EnvFn>("getenv");
  if (gWatchEnv.load(std::memory_order_relaxed) && !tMain) gEnvElsewhere.fetch_add(1, std::memory_order_relaxed);
  return real(name);
}
#endif

void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
// The nothrow forms too (std::stable_sort's buffer): counted, and from the same heap that delete gives back to.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }

using namespace gl;

namespace {

constexpr int kRate = 48000;

// The test effect: a steady sine at param 0 Hz (0.25 peak); param 1 = 1: the right side inverted.
class TestSine final : public Effect {
 public:
  void process(const PluginState& s, const ProcessContext&, float* L, float* R, int n) override {
    const double f = s.params.empty() ? 100.0 : s.params[0];
    const bool inv = s.params.size() > 1 && s.params[1] > 0.5f;
    for (int i = 0; i < n; ++i, ++t_) {
      const float v = static_cast<float>(0.25 * std::sin(6.283185307179586 * f * static_cast<double>(t_) / kRate));
      L[i] = v;
      R[i] = inv ? -v : v;
    }
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
// A stereo-only "installed plugin" reporting 300 samples of latency (bypassed on a bed: the bed's delay runs).
class TestLatency final : public Effect {
 public:
  void process(const PluginState&, const ProcessContext&, float*, float*, int) override {}
  int latencySamples() const override { return 300; }
  void reset() override {}
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.sine") return std::make_unique<TestSine>();
  if (type == "vst3:test.latency") return std::make_unique<TestLatency>();
  return nullptr;
}

// An automation lane on insert 1's mixer parameter `p` from `a` to `b` (0..1 of its range) over two bars.
void lane(Song& s, MixerParam p, float a, float b) {
  AutomationClip ac;
  ac.id = s.allocateId(), ac.owner = s.mixer[1].id, ac.index = static_cast<uint32_t>(p);
  ac.points = {{0, a, 0.0f, AutoShape::Curve}, {s.barTicks() * 2, b, 0.0f, AutoShape::Curve}};
  s.automations.push_back(ac);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = ac.id, c.track = static_cast<int>(s.automations.size()), c.start = 0,
  c.length = s.barTicks() * 2;
  s.playlist.push_back(c);
}

// 7.1, insert 1 placed; its azimuth moves from front (0) to the right side (90), its spread from 0 to 1.
Song movingSong() {
  Song s = makeEmptySong();
  s.mixer[1].slots[0].plugin.type = "test.sine";
  s.mixer[1].slots[0].plugin.params = {300.0f, 0.0f};
  s.surround.layout = SurroundLayout::S71;
  s.mixer[1].placed = true;
  s.mixer[1].spread = 0.0f;
  lane(s, MixerParam::Azimuth, 0.5f, 0.75f);
  lane(s, MixerParam::Spread, 0.0f, 1.0f);
  return s;
}

double energy(const std::vector<float>& x, size_t from, size_t to) {
  double e = 0;
  for (size_t i = from; i < to && i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
  return e;
}

struct Counted {
  long allocs = 0, locks = 0;
  std::vector<std::vector<float>> bed;
};

Counted run(const Song& s, int threads, int frames, int block = 256) {
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(threads);
  e.setProgram(b.build(s));
  e.setLooping(false);
  e.setMode(PlayMode::Song);
  e.play();
  Counted c;
  c.bed.assign(spatial::kMaxBed, std::vector<float>(static_cast<size_t>(frames)));
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(static_cast<size_t>(block)));
  float* bed[spatial::kMaxBed];
  for (int k = 0; k < spatial::kMaxBed; ++k) bed[k] = bp[static_cast<size_t>(k)].data();
  for (int at = 0; at + block <= frames; at += block) {
    gAllocs = 0, gLocks = 0;
    gCount = true;
    e.process(L.data(), R.data(), block, nullptr, bed);
    gCount = false;
    c.allocs += gAllocs.load(), c.locks += gLocks.load();
    for (int k = 0; k < spatial::kMaxBed; ++k)
      std::memcpy(c.bed[static_cast<size_t>(k)].data() + at, bed[k], sizeof(float) * static_cast<size_t>(block));
  }
  return c;
}

// K-480 S6a: the Master's effects over the 7.1 bed: a linked limiter, a per-pair EQ and a compressor mixed
// in part (the dry bed), with a stereo part (insert 2, not placed) joining the bed.
void testBedEffects() {
  Song s = movingSong();
  s.mixer[2].slots[0].plugin.type = "test.sine";
  s.mixer[2].slots[0].plugin.params = {440.0f, 1.0f};
  s.mixer[0].slots[0].plugin = defaultPluginState("gl.limiter");
  s.mixer[0].slots[1].plugin = defaultPluginState("gl.eq");
  s.mixer[0].slots[2].plugin = defaultPluginState("gl.comp");
  s.mixer[0].slots[2].mix = 0.5f;
  s.mixer[0].slots[3].plugin.type = "vst3:test.latency";  // bypassed on the bed, its latency delayed
  for (int threads : {1, 2}) {
    const Counted c = run(s, threads, kRate);
    expect(c.allocs == 0 && c.locks == 0, (std::to_string(threads) + " thread(s): bed effects (linked, per pair, mixed in part, a bypassed plugin's delay): no allocation, no lock").c_str());
    if (c.allocs || c.locks) std::printf("# bed effects, %d thread(s): %ld allocations, %ld locks\n", threads, c.allocs, c.locks), printLocks();
  }
}

void testCounters() {
  // The counters see what they should (else a 0 below proves nothing).
  std::mutex m;
  gAllocs = 0, gLocks = 0;
  gCount = true;
  m.lock();
  m.unlock();
  int* volatile p = new int(1);  // (volatile: clang leaves out an allocation nobody looks at)
  gCount = false;
  delete p;
  gSeen = 0;
  expect(gAllocs.load() == 1, "the counter counts an allocation");
#ifdef __APPLE__
  // Every library on a Mac is bound to the system's own pthread_mutex_lock, so a stand-in in this program is not asked.
  std::printf("# locks are not counted on macOS (the same code is counted on Linux and the BSDs); allocations are\n");
#else
  expect(gLocks.load() >= 1, "the counter counts a lock");
#endif
}

// A worker thread may start late, while the audio thread already works on a block: it asks the environment
// nothing then (GRIDLINE_NO_REALTIME is read before it starts).
void testWorkerStart() {
#ifdef __GLIBC__
  tMain = true;
  gEnvElsewhere = 0, gWatchEnv = true;
  WorkerPool pool;
  pool.ensureThreads(1);
  std::atomic<bool> ran{false};
  while (!ran.load())
    pool.run([](void* c, int w) {
      if (w > 0) static_cast<std::atomic<bool>*>(c)->store(true);
      else std::this_thread::yield();
    }, &ran, 1);
  gWatchEnv = false;
  expect(gEnvElsewhere.load() == 0, "a starting worker thread does not read the environment");
#endif
}

void testAudioThread() {
  const Song s = movingSong();
  const int frames = kRate * 4;  // two bars at 120 BPM
  for (int threads : {1, 2}) {
    const Counted c = run(s, threads, frames);
    expect(c.allocs == 0, (std::to_string(threads) + " thread(s): no allocation in process (7.1, placement and spread moving)").c_str());
    expect(c.locks == 0, (std::to_string(threads) + " thread(s): no lock in process").c_str());
    if (c.allocs || c.locks) std::printf("# %d thread(s): %ld allocations, %ld locks\n", threads, c.allocs, c.locks), printLocks();
    if (threads == 1) {
      const size_t q = static_cast<size_t>(frames) / 4;
      const double cEarly = energy(c.bed[spatial::kC], 0, q), cLate = energy(c.bed[spatial::kC], 3 * q, 4 * q);
      const double sEarly = energy(c.bed[spatial::kSideR], 0, q), sLate = energy(c.bed[spatial::kSideR], 3 * q, 4 * q);
      expect(cEarly > 10 * cLate && sLate > 10 * sEarly, "the automation moves it: the centre hands over to the right side");
    }
  }
  // The device path (8 channels interleaved: the bed, then a direct pair).
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Song);
  e.play();
  std::vector<float> out(256 * 8);
  long allocs = 0, locks = 0;
  for (int k = 0; k < kRate * 2 / 256; ++k) {
    gAllocs = 0, gLocks = 0;
    gCount = true;
    e.processInterleaved(out.data(), 256, 8);
    gCount = false;
    allocs += gAllocs.load(), locks += gLocks.load();
  }
  expect(allocs == 0 && locks == 0, "device path: no allocation and no lock");
}

// A 5.1 song using only the front pair: a stereo track (its sides unlike) placed front centre with
// the spread that puts its left side at L (-30) and its right side at R (+30).
void testFrontPairFold() {
  Song off = makeEmptySong();
  off.mixer[1].slots[0].plugin.type = "test.sine";
  off.mixer[1].slots[0].plugin.params = {300.0f, 1.0f};
  Song on = off;
  on.surround.layout = SurroundLayout::S51;
  on.mixer[1].placed = true;
  on.mixer[1].az = 0;
  on.mixer[1].spread = 30.0f / 45.0f;
  auto stereo = [](const Song& s, std::vector<float>& L, std::vector<float>& R) {
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setThreads(1);
    e.setProgram(b.build(s));
    e.setMode(PlayMode::Pattern);
    e.setPattern(s.patterns[0].id);
    e.play();
    std::vector<float> l(256), r(256);
    for (int k = 0; k < kRate / 256; ++k) {
      e.process(l.data(), r.data(), 256);
      L.insert(L.end(), l.begin(), l.end());
      R.insert(R.end(), r.begin(), r.end());
    }
  };
  std::vector<float> aL, aR, bL, bR;
  stereo(off, aL, aR);
  stereo(on, bL, bR);
  double worst = 0, peak = 0;
  bool exact = aL == bL && aR == bR;
  for (size_t i = 0; i < aL.size(); ++i) {
    worst = std::max({worst, std::fabs(static_cast<double>(aL[i]) - bL[i]), std::fabs(static_cast<double>(aR[i]) - bR[i])});
    peak = std::max(peak, std::fabs(static_cast<double>(aL[i])));
  }
  std::printf("# front pair: peak %.6f, largest difference %.3g%s\n", peak, worst, exact ? " (bit-exact)" : "");
  expect(peak > 0.1 && exact, "5.1 using only L and R: its stereo out is surround off's, bit for bit");
}

}  // namespace

int main() {
  bindReal();
  setTestEffectFactory(&testFactory);
  testCounters();
  testWorkerStart();
  testAudioThread();
  testBedEffects();
  testFrontPairFold();
  return finish();
}
#endif  // _WIN32
