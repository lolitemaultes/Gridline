// Gridline - K-472 V8 bench (perf label): store size and version write time, before (every version written whole, as
// up to V7: Limits::blobMinBytes = 0) and after (shared blobs), for
//   - a normal project with one third-party synth holding a 5 MB state: 100 versions, one small edit between them;
//   - the XL bench song (about 300 MB of samples; its versions hold the project text only): 20 versions.
// The write time is Store::write's (on the versions worker; the project's text is made before it, the same both ways).
// Checks: the 5 MB state's 100 versions take under a tenth of the space, and the XL song's versions are written no
// slower than before (within 25 % and 20 ms, the disk's noise).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include "Check.h"
#include "core/Platform.h"
#include "core/Project.h"
#include "core/Versions.h"
#include "engine/BenchSongs.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

int64_t folderBytes(const fs::path& d) {
  int64_t n = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file()) n += static_cast<int64_t>(it->file_size());
  return n;
}

struct Result {
  int64_t bytes = 0;
  double msTypical = 0, msMax = 0;  // (the median: one slow write of a busy disk decides nothing)
  bool ok = true;
  std::string error;  // what the store said about the first version it could not write
};

// `count` versions of `texts` (cycled) into two fresh stores, an hour apart, kept by hand (none thinned): whole versions
// into one, shared blobs into the other, by turns, so that whatever the disk and the computer do besides meets both.
void bench(const fs::path& whole, const fs::path& shared, const std::vector<std::string>& texts, int count, Result& before, Result& after) {
  std::error_code ec;
  const fs::path dirs[2] = {whole, shared};
  Result* const results[2] = {&before, &after};
  std::vector<double> ms[2];
  for (const fs::path& d : dirs) fs::remove_all(d, ec);
  int64_t taken = 0;  // bytes of the whole versions written and taken away again
  const versions::Store stores[2] = {versions::Store(whole.u8string()), versions::Store(shared.u8string())};
  for (int i = 0; i < count; ++i)
    for (int turn = 0; turn < 2; ++turn) {
      const int k = (i + turn) % 2;
      versions::Limits l;
      l.freeFloorBytes = 0;
      l.perProjectBytes = 100 * versions::kGB;
      l.totalBytes = 100 * versions::kGB;
      l.blobMinBytes = k ? versions::Limits{}.blobMinBytes : 0;
      versions::WriteRequest q;
      q.text = texts[static_cast<size_t>(i) % texts.size()];
      q.reason = versions::kManual;
      q.pin = true;
      const auto t0 = std::chrono::steady_clock::now();
      const versions::WriteResult w = stores[k].write(q, 1'800'000'000 + i * 3600, l);
      ms[k].push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      if (!w.ok && results[k]->ok) results[k]->ok = false, results[k]->error = "version " + std::to_string(i + 1) + ": " + w.error;
      if (k == 0) {  // (K-830: the whole versions are counted and all but the newest taken away: 1.5 GB of them fill a small disk)
        const fs::path now = w.ok ? fs::u8path(w.path) : fs::path();
        for (fs::directory_iterator it(whole / "v", ec), end; !ec && it != end; it.increment(ec))
          if (w.ok && it->path().extension() == ".gridline" && it->path().filename() != now.filename()) {
            taken += static_cast<int64_t>(it->file_size());
            std::error_code gone;
            fs::remove(it->path(), gone);
          }
      }
    }
  for (int k = 0; k < 2; ++k) {
    std::sort(ms[k].begin(), ms[k].end());
    results[k]->msTypical = ms[k][ms[k].size() / 2];
    results[k]->msMax = ms[k].back();
    results[k]->bytes = folderBytes(dirs[k]) + (k == 0 ? taken : 0);
    int blobs = 0;
    for (fs::directory_iterator it(dirs[k] / "blobs", ec), end; !ec && it != end; it.increment(ec)) ++blobs;
    std::printf("#   %s: version files %.1f MB, %d blobs %.1f MB\n", dirs[k].filename().u8string().c_str(),
                static_cast<double>(folderBytes(dirs[k] / "v") + (k == 0 ? taken : 0)) / 1e6, blobs, static_cast<double>(folderBytes(dirs[k] / "blobs")) / 1e6);
    if (!results[k]->ok) std::printf("#   %s: %s\n", dirs[k].filename().u8string().c_str(), results[k]->error.c_str());
  }
  for (const fs::path& d : dirs) fs::remove_all(d, ec);  // (measured: the next part gets the room)
}

void print(const char* what, const Result& before, const Result& after) {
  std::printf("# %s: before %.1f MB, %.1f ms a version (max %.1f) | after %.1f MB, %.1f ms a version (max %.1f)\n", what,
              static_cast<double>(before.bytes) / 1e6, before.msTypical, before.msMax, static_cast<double>(after.bytes) / 1e6, after.msTypical,
              after.msMax);
}

}  // namespace

int main() {
  const fs::path base = fs::temp_directory_path() / ("k538_version_blobs_bench_" + std::to_string(static_cast<long>(platform::processId())));
  std::error_code ec;
  fs::remove_all(base, ec);

  // ---- a normal project with a 5 MB third-party state ----
  {
    Song song = makeEmptySong();
    Channel c;
    c.id = song.allocateId();
    c.name = "Big synth";
    c.plugin.type = "clap:com.example.bigstate";
    static const char kAlpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::mt19937 rng(3);
    c.plugin.data.assign(5 * 1024 * 1024, 'A');
    for (char& ch : c.plugin.data) ch = kAlpha[rng() & 63];
    c.mixerTrack = song.masterId();
    song.channels.push_back(c);
    std::vector<std::string> texts;
    for (int i = 0; i < 10; ++i) {
      song.tempo = 120 + i;
      texts.push_back(projectToText(song));
    }
    Result before, after;
    bench(base / "state_before", base / "state_after", texts, 100, before, after);
    print("100 versions, 5 MB plugin state", before, after);
    expect(before.ok && after.ok, "every version was written");
    expect(after.bytes * 10 < before.bytes, "the 5 MB state's versions take under a tenth of the space");
    expect(after.bytes < 10 * 1000 * 1000, "100 versions take about 5 MB");
  }

  // ---- the XL bench song ----
  {
    const fs::path samples = base / "samples";
    fs::create_directories(samples, ec);
    Song song;
    std::string err;
    const bool made = benchsongs::make("XL", song, &err, samples.u8string());
    expect(made, "the XL bench song was made");
    if (made) {
      std::vector<std::string> texts;
      for (int i = 0; i < 4; ++i) {
        song.tempo = 120 + i;
        texts.push_back(projectToText(song));
      }
      std::printf("# XL project text: %.1f MB\n", static_cast<double>(texts[0].size()) / 1e6);
      Result before, after;
      bench(base / "xl_before", base / "xl_after", texts, 20, before, after);
      print("20 versions, XL bench song", before, after);
      expect(before.ok && after.ok, "every XL version was written");
      expect(after.bytes <= before.bytes, "the XL song's versions take no more space");
      expect(after.msTypical <= before.msTypical * 1.25 + 20, "the XL song's versions are written no slower");
    }
  }
  fs::remove_all(base, ec);
  return finish();
}
