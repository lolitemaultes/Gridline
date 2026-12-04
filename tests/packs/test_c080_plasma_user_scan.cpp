// Gridline tests: Plasma's user preset folder is watched without blocking the interface. The Library
// asks for a refresh every frame; on a large folder (thousands of presets in many banks) each call
// returns at once and the walk of the folder happens on a worker, whose result shows up later.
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
}  // namespace

int main() {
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
  double worst = 0;
  const auto t0 = std::chrono::steady_clock::now();
  std::shared_ptr<const pl::UserPresetSnapshot> snap;
  while (msOf(t0) < 20000) {
    const auto c0 = std::chrono::steady_clock::now();
    pl::userPresetsRefresh(cfg.u8string());
    worst = std::max(worst, msOf(c0));
    snap = pl::userPresetsSnapshot();
    if (snap && static_cast<int>(snap->presets.size()) == files) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  expect(snap && static_cast<int>(snap->presets.size()) == files, "the worker lists every preset of the large folder");
  std::printf("  slowest refresh call: %.2f ms (%d files)\n", worst, files);
  expect(worst < 8.0, "a refresh call never walks the folder on the caller's thread (each returns in under 8 ms)");

  // a change on disk is picked up later, again without a slow call
  std::ofstream(fs::u8path(dir) / "Bank 0" / "New one.json") << "{}";
  worst = 0;
  const auto t1 = std::chrono::steady_clock::now();
  while (msOf(t1) < 20000) {
    const auto c0 = std::chrono::steady_clock::now();
    pl::userPresetsRefresh(cfg.u8string());
    worst = std::max(worst, msOf(c0));
    snap = pl::userPresetsSnapshot();
    if (snap && static_cast<int>(snap->presets.size()) == files + 1) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  expect(snap && static_cast<int>(snap->presets.size()) == files + 1, "a preset added on disk shows after the next look");
  expect(worst < 8.0, "watching for changes never walks the folder on the caller's thread");

  std::error_code ec;
  fs::remove_all(root, ec);
  return finish();
}
