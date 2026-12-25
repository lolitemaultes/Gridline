// Gridline - K-321o acceptance (plan 4.3): the Track Receipt of a big project is built quickly. A
// generated measurement shaped like a long, sample-heavy song: 400 files (300 Tracklib stems of 50
// songs, some in two parts, and 100 plainly named files), 1200 uses with 8 reads each over a 3-hour
// song, 12 marker areas, typed fields for every song. build() (what runs after every change on the
// results page) takes under 200 ms (median of 5).
// A timed check: labelled perf (out of the non-GUI gate), and it skips (exit 77) on a loaded machine.
// Prints "# time ...".
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#include "../../src/core/TrackReceipt.h"
#include "../Check.h"

using namespace gl;
using namespace gl::receipt;

namespace {

Measurement bigMeasurement() {
  Measurement m;
  m.mode = "song";
  constexpr double kSong = 3 * 3600.0;
  for (int f = 0; f < 400; ++f) {
    FileIn in;
    if (f < 300) {
      const int song = f / 6, stem = f % 6;
      in.path = "/library/Big Artist " + std::to_string(song) + "-Song Title " + std::to_string(song) + "-Stem" + std::to_string(stem) +
                "--120.00bpm-Am-[Clearance Required]" + (song % 5 == 0 && stem >= 3 ? " - Part_2" : "") + ".wav";
    } else {
      in.path = "/project/audio/recording " + std::to_string(f) + ".wav";
    }
    in.seconds = 180;
    in.hash = std::string(56, 'b') + std::to_string(10000000 + f);
    m.files.push_back(in);
    for (int u = 0; u < 3; ++u) {
      Use use;
      use.file = in.path;
      use.owner = static_cast<ObjectId>(1000 + f * 3 + u);
      use.where = "Playlist track " + std::to_string(u + 1) + ", audio clip";
      use.plays = 20 + u;
      use.measured = true;
      for (int r = 0; r < 8; ++r) {
        const double a = std::fmod(f * 7.3 + u * 31.0 + r * 19.0, 170.0);
        use.ranges.push_back({a, a + 2.5});
        const double at = std::fmod(f * 26.9 + u * 401.0 + r * 1307.0, kSong - 10);
        use.timed.push_back({at, at + 2.5, a, a + 2.5});
      }
      use.ranges = unite(use.ranges);
      use.playSeconds = 8 * 2.5;
      use.bar0 = 1, use.bar1 = 2700;
      m.uses.push_back(use);
    }
  }
  for (int a = 0; a < 12; ++a) {
    Area ar;
    ar.name = "Section " + std::to_string(a + 1);
    ar.a = a * kSong / 12, ar.b = (a + 1) * kSong / 12;
    ar.bar0 = a * 225 + 1, ar.bar1 = (a + 1) * 225;
    m.areas.push_back(ar);
  }
  return m;
}

bool loaded() {
#ifdef _WIN32
  return true;  // Windows has no load average: no timing
#else
  double load[1] = {0};
  const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
  return getloadavg(load, 1) == 1 && load[0] > 0.5 * cores;
#endif
}

}  // namespace

int main() {
  if (loaded()) {
    std::printf("SKIP: the machine is loaded (load average over half the cores, or none to read): no timing\n");
    return 77;
  }
  const Measurement m = bigMeasurement();
  Saved sv;
  for (int s = 0; s < 50; ++s) {
    SongFields& f = sv.songs["Big Artist " + std::to_string(s) + "-Song Title " + std::to_string(s)];
    f.category = s % 3 == 0 ? "A" : "B", f.share = "5", f.fee = "100";
  }
  std::vector<double> times;
  Report r;
  for (int i = 0; i < 5; ++i) {
    const auto t0 = std::chrono::steady_clock::now();
    r = build(m, sv, "big");
    times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  std::sort(times.begin(), times.end());
  const double median = times[2];
  std::printf("# time build() %.1f ms (median of 5; %.1f to %.1f): %zu files, %zu uses, %zu songs, %zu areas\n", median, times.front(),
              times.back(), m.files.size(), m.uses.size(), r.songs.size(), r.areas.size());
  expect(r.files.size() == 400 && r.songs.size() >= 50 && r.areas.size() == 12, "the big project: 400 files, its songs and 12 areas");
  expect(median < 200.0, "build() of the big project takes under 200 ms");
  return finish();
}
