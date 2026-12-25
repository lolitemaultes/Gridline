// MANUAL (not built by CMake; K-321o handoff): the Heard 3x budget. It misses at x3.02 (target unchanged,
// with the user). To run it, on an idle machine, from gridline/:
//   c++ -std=c++17 -O2 -Isrc tests/manual/k321_heard_budget.cpp -o build/k321_heard_budget \
//       <link like gridline_test_track_receipt_heard_windows: see build/CMakeFiles/gridline_test_track_receipt_heard_windows.dir/link.txt>
// or simplest: copy it to tests/packs/test_track_receipt_heard_budget.cpp, `cmake -S . -B build`, build
// gridline_test_track_receipt_heard_budget and run the binary directly (about 10 min); delete the copy afterwards.
// Prints "# time reference pass R s, heard H s, xN". The coordinator wants 3 runs: min / median / max of xN, R and H.
// Gridline - K-321o acceptance (plan 4.9): "Measure what is heard" on the demo song with licensed
// sample parts takes at most 3x the reference pass (the full mix, one thread: K-319's yardstick).
// Heard renders the mix with and without each song's files, in parallel (up to half the cores).
// A timed check: labelled perf (out of the non-GUI gate), and it skips (exit 77) on a loaded machine,
// as the perf tests do. Prints "# time ..." with both times.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include "../../src/core/Demo.h"
#include "../../src/core/ReceiptHeard.h"
#include "../../src/engine/TrackReceiptHeard.h"
#include "../packs/track_receipt_projects.h"

namespace {

using namespace prj;

double seconds(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

std::string storeName(int song, int stem) {
  return "Budget Test-Song " + std::to_string(song) + "-Stem" + std::to_string(stem) + "--120.00bpm-Am-[Clearance Required].wav";
}

// A new insert track (sending to the master) with an EQ and a reverb, its index.
size_t newInsert(Song& s) {
  MixerTrack t;
  t.id = s.allocateId();
  t.sends.push_back({s.masterId(), 1.0f, false});
  t.slots[0].plugin = defaultPluginState("gl.eq");
  t.slots[1].plugin = defaultPluginState("gl.hall");
  s.mixer.push_back(t);
  return s.mixer.size() - 1;
}

// The demo song with 3 licensed songs (2 stems each) on audio clips over its length, through inserts
// with an EQ and a reverb.
Song demoWithSamples(const std::string& dir) {
  Song s = makeDemoTrack();
  const double songSec = static_cast<double>(s.lengthTicks()) / static_cast<double>(ticksPerSecond(s));
  const int track = static_cast<int>(s.tracks.size());
  const size_t inserts[3] = {newInsert(s), newInsert(s), newInsert(s)};
  for (int i = 0; i < 6; ++i) {
    const std::string f = writeFile(dir, storeName(i / 2, i % 2), 12.0);
    const ObjectId c = audioChannel(s, f, "part " + std::to_string(i));
    chan(s, c).mixerTrack = s.mixer[inserts[i % 3]].id;
    for (double t = 1.5 * i; t < songSec - 4; t += 12.0) addClip(s, c, std::fmod(t, 8.0), std::fmod(t, 8.0) + 2.0, t, track + i);
  }
  return s;
}

bool loaded() {
  double load[1] = {0};
  const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
  return getloadavg(load, 1) == 1 && load[0] > 0.5 * cores;
}

}  // namespace

int main() {
  if (loaded()) {
    std::printf("SKIP: the machine is loaded (load average over half the cores): no timing\n");
    return 77;
  }
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_heard_budget";
  fs::remove_all(dir);
  const Song s = demoWithSamples(dir.string());
  PassOptions fast, ref;
  fast.sampleRate = ref.sampleRate = kRate;
  ref.reference = true;
  std::printf("# the song: %.1f s, %zu channels, %zu clips\n", static_cast<double>(s.lengthTicks()) / static_cast<double>(ticksPerSecond(s)),
              s.channels.size(), s.playlist.size());
  auto t0 = std::chrono::steady_clock::now();
  Measurement m = measure(s, fast);  // (also the warm-up: the files are read and decoded once)
  std::printf("# time fast pass %.3f s\n", seconds(t0));
  t0 = std::chrono::steady_clock::now();
  measure(s, ref);
  const double tRef = seconds(t0);
  std::printf("# time reference pass %.3f s\n", tRef);
  const Report r = build(m, {}, "budget");
  const size_t songs = r.songs.size();
  HeardOptions ho;
  ho.sampleRate = kRate;
  t0 = std::chrono::steady_clock::now();
  const bool ran = measureHeard(s, m, r, ho) && m.heard.ran;
  const double tHeard = seconds(t0);
  std::printf("# time reference pass %.3f s, heard %.3f s, x%.2f (%zu songs, %u cores)\n", tRef, tHeard, tHeard / tRef, songs,
              std::thread::hardware_concurrency());
  expect(songs == 3 && ran, "the demo song with 3 licensed songs: what is heard is measured");
  expect(tHeard <= 3.0 * tRef, "Measure what is heard takes at most 3x the reference pass");
  fs::remove_all(dir);
  return finish();
}
