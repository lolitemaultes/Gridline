// Gridline tests: Plasma's user preset folder is watched without blocking the interface. The Library
// asks for a refresh every frame; on a large folder (thousands of presets in many banks) each call
// returns at once and the walk of the folder happens on a worker, whose result shows up later.
// A call's cost is the calling thread's own processor time (as in test_k538_record_spill): the clock on the wall also
// counts the time the system gave the processor to another program, and on Windows that is up to 15.6 ms (12-26, a call
// of 15.22 ms with nothing beside it). A call that WAITED for the walk would cost no processor time; so there is a
// check of its own for that: the call returns before the worker's new list is there.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <time.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include "../Check.h"
#include "core/Presets.h"
#include "packs/plasma/plasma.h"

namespace fs = std::filesystem;
namespace pl = gl::packs::plasma;

namespace {
double msOf(const std::chrono::steady_clock::time_point& t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// The calling thread's own processor time, in milliseconds.
double ownMs() {
#if defined(_WIN32)
  // GetThreadTimes moves in the scheduler's ticks of 15.6 ms, too coarse for a bound of 8 ms. The thread's cycle counter
  // is exact; its rate is measured once: the most cycles a busy 5 ms had (one that was interrupted has fewer).
  const auto cycles = [] {
    ULONG64 n = 0;
    QueryThreadCycleTime(GetCurrentThread(), &n);
    return static_cast<double>(n);
  };
  static const double perMs = [&] {
    double most = 1;
    for (int i = 0; i < 20; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      const double c0 = cycles();
      double wall = 0;
      while (wall < 5) wall = msOf(t0);
      most = std::max(most, (cycles() - c0) / wall);
    }
    return most;
  }();
  return cycles() / perMs;
#else
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
#endif
}

struct Worst {
  double own = 0, wall = 0;
  template <class F>
  void time(F&& call) {
    const auto w0 = std::chrono::steady_clock::now();
    const double c0 = ownMs();
    call();
    own = std::max(own, ownMs() - c0);
    wall = std::max(wall, msOf(w0));
  }
};
}  // namespace

int main() {
  ownMs();  // (measures the rate on Windows)
  const fs::path root = fs::temp_directory_path() / ("gl-c080-userscan-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  const fs::path cfg = root / "cfg";
  const std::string dir = pl::userPresetDir(cfg.u8string());
  // 40 banks x 3 sub-banks x 50 files: 6000 preset files (plus a non-preset file in each bank)
  int files = 0;
  for (int b = 0; b < 40; ++b)
    for (int s = 0; s < 3; ++s) {
      const fs::path d = fs::u8path(dir) / ("Bank " + std::to_string(b)) / ("Sub " + std::to_string(s));
      fs::create_directories(d);
      for (int i = 0; i < 50; ++i, ++files) std::ofstream(d / ("Sound " + std::to_string(i) + ".json")) << "{}";
      std::ofstream(d / "notes.txt") << "x";
    }

  // every call the Library makes per frame returns at once (a frame at 60 Hz is 16 ms)
  Worst worst;
  const auto t0 = std::chrono::steady_clock::now();
  std::shared_ptr<const pl::UserPresetSnapshot> snap;
  while (msOf(t0) < 20000) {
    worst.time([&] { pl::userPresetsRefresh(cfg.u8string()); });
    snap = pl::userPresetsSnapshot();
    if (snap && static_cast<int>(snap->presets.size()) == files) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  expect(snap && static_cast<int>(snap->presets.size()) == files, "the worker lists every preset of the large folder");
  std::printf("  slowest refresh call: %.2f ms of its own, %.2f ms on the clock (%d files)\n", worst.own, worst.wall, files);
  expect(worst.own < 8.0, "a refresh call never walks the folder on the caller's thread (each returns in under 8 ms)");

  // a change on disk is picked up later, again without a slow call
  std::ofstream(fs::u8path(dir) / "Bank 0" / "New one.json") << "{}";
  worst = {};
  const auto t1 = std::chrono::steady_clock::now();
  while (msOf(t1) < 20000) {
    worst.time([&] { pl::userPresetsRefresh(cfg.u8string()); });
    snap = pl::userPresetsSnapshot();
    if (snap && static_cast<int>(snap->presets.size()) == files + 1) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  expect(snap && static_cast<int>(snap->presets.size()) == files + 1, "a preset added on disk shows after the next look");
  expect(worst.own < 8.0, "watching for changes never walks the folder on the caller's thread");

  // Nor does a call wait for the walk: asked for a new list, it returns while the old one still shows. (A call that waits
  // comes back with the new list every time; one that doesn't can only look so when the system held it up that long.)
  int early = 0;
  for (int round = 0; round < 5; ++round) {
    const uint64_t before = pl::userPresetsSnapshot()->generation;
    const auto t2 = std::chrono::steady_clock::now();
    pl::userPresetsRefresh(cfg.u8string(), true);
    early += pl::userPresetsSnapshot()->generation == before;
    while (pl::userPresetsSnapshot()->generation == before && msOf(t2) < 20000) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // (the worker has put its job away)
  }
  std::printf("  returned before the new list: %d of 5\n", early);
  expect(early > 0, "a call asking for a new list doesn't wait for the walk");

  std::error_code ec;
  fs::remove_all(root, ec);
  return finish();
}
