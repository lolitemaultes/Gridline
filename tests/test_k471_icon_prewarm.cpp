// Gridline - K-471 P6: interface icons rasterised ahead on worker threads (src/app/icons/Prewarm.h).
// - The list file round-trips exactly (the stroke widths are floats compared bit for bit).
// - A list that is not exactly right is ignored whole: another build, a wrong first line, a bad density,
//   keys out of range, extra words; random bytes and mutated good lists (fuzz) never give a key outside
//   the embedded icons and never crash.
// - The workers' rasters are byte for byte what rasterize() makes on the interface thread.
// - The interface never waits: a job not started when it is asked for is taken over (take() returns false,
//   the interface rasterises it) and the worker skips it; one in progress is not waited for.
// - stop() joins the workers mid-list; take() then returns false. (Run under TSan for the hand-over.)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include "../src/app/icons/IconAtlas.h"
#include "../src/app/icons/Prewarm.h"
#include "Check.h"

using namespace gl::icons;
namespace pw = gl::icons::prewarm;
namespace fs = std::filesystem;

namespace {

void writeBytes(const std::string& path, const std::string& data) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << data;
}

std::string readBytes(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

}  // namespace

int main() {
  int n = 0;
  const SvgSource* src = embeddedSvgs(&n);
  expect(n > 50, "the icons are embedded");
  const fs::path dir = fs::temp_directory_path() / ("gridline_k471_prewarm_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  const std::string path = (dir / "icon-prewarm.txt").string();
  const std::string build = pw::buildTag("test");
  expect(build == pw::buildTag("test") && build != pw::buildTag("other"), "the build tag is stable and names the version");

  // ---- the list file ----
  std::vector<pw::Key> keys;
  for (int i = 0; i < std::min(n, 60); ++i) keys.push_back({i, 12 + (i % 5) * 7, strokePx(12.0f + static_cast<float>(i % 5) * 7.0f, i % 2 ? 2.0f : 1.0f)});
  keys.push_back({3, 48, 4.0f});
  keys.push_back({4, 19, 1.0f / 3.0f});  // (a stroke that needs every digit)
  expect(pw::writeList(path, build, 2.0f, keys), "the list is written");
  expect(pw::readList(path, build) == keys, "the list reads back exactly (strokes bit for bit)");
  expect(pw::readList(path, "another-build").empty(), "another build's list is not used");
  expect(pw::readList((dir / "missing.txt").string(), build).empty(), "a missing list is empty");
  const std::string good = readBytes(path);
  {
    std::vector<pw::Key> twice = keys;
    twice.insert(twice.end(), keys.begin(), keys.end());
    pw::writeList(path, build, 1.0f, twice);
    expect(pw::readList(path, build) == keys, "a key listed twice is read once");
  }
  {
    // A second list replaces the first (std::rename refuses that on Windows), under a name that is not
    // plain ASCII; nothing is left beside it.
    const std::string named = (dir / fs::u8path("ic\xC3\xB4nes \xE8\xA1\xA8.txt")).u8string();
    const std::vector<pw::Key> other(keys.begin(), keys.begin() + 5);
    expect(pw::writeList(named, build, 1.0f, keys) && pw::readList(named, build) == keys, "a list under a non-ASCII name reads back");
    expect(pw::writeList(named, build, 1.0f, other) && pw::readList(named, build) == other, "writing it again replaces the list");
    expect(!fs::exists(fs::u8path(named + ".tmp")), "no temporary file is left");
  }
  const std::string head = "gridline-icon-prewarm 1\nbuild " + build + "\ndensity 1\n";
  const std::vector<std::pair<std::string, std::string>> bad = {
      {"an empty file", ""},
      {"another format", "gridline-icon-prewarm 2\nbuild " + build + "\ndensity 1\n1 24 2\n"},
      {"no density", "gridline-icon-prewarm 1\nbuild " + build + "\n1 24 2\n"},
      {"a zero density", "gridline-icon-prewarm 1\nbuild " + build + "\ndensity 0\n1 24 2\n"},
      {"an icon past the last", head + "1 24 2\n" + std::to_string(n) + " 24 2\n"},
      {"a negative icon", head + "-1 24 2\n"},
      {"a zero size", head + "1 0 2\n"},
      {"a size past the page", head + "1 99999 2\n"},
      {"a negative stroke", head + "1 24 -2\n"},
      {"a stroke that is not a number", head + "1 24 nan\n"},
      {"an extra word", head + "1 24 2 x\n"},
      {"a missing stroke", head + "1 24\n"},
      {"a half line", head + "1 24 2\n12 x"},
  };
  for (const auto& [name, data] : bad) {
    writeBytes(path, data);
    expect(pw::readList(path, build).empty(), (name + ": the whole list is ignored").c_str());
  }
  // Fuzz: random bytes, and good lists with bytes changed, cut or added. Whatever is read is in range.
  std::mt19937 rng(471);
  int fuzzRead = 0, fuzzBad = 0;
  for (int round = 0; round < 3000; ++round) {
    std::string data;
    if (round % 3 == 0) {
      data.resize(rng() % 600);
      for (char& c : data) c = static_cast<char>(rng() & 0xFF);
    } else {
      data = good;
      const int edits = 1 + static_cast<int>(rng() % 4);
      for (int e = 0; e < edits && !data.empty(); ++e) {
        const size_t at = rng() % data.size();
        switch (rng() % 4) {
          case 0: data[at] = static_cast<char>(rng() & 0xFF); break;
          case 1: data.erase(at, 1 + rng() % 8); break;
          case 2: data.insert(at, 1, "0123456789 .-\n\0e"[rng() % 16]); break;
          default: data.resize(at); break;
        }
      }
    }
    writeBytes(path, data);
    const std::vector<pw::Key> got = pw::readList(path, build);
    fuzzRead += !got.empty();
    for (const pw::Key& k : got)
      if (k.svg < 0 || k.svg >= n || k.px < 1 || k.px > Atlas::kPage || !(k.stroke >= 0) || k.stroke > 256) ++fuzzBad;
  }
  std::printf("# fuzz: 3000 lists, %d read (the others ignored), %d keys out of range\n", fuzzRead, fuzzBad);
  expect(fuzzBad == 0, "fuzz: no list ever gives a key outside the embedded icons");

  // ---- the workers ----
  std::vector<uint8_t> a;
  expect(!pw::take(1, 24, 2.0f, a), "nothing to take before the workers start");
  // Many jobs, one worker: the last ones are still waiting when the interface asks for them.
  std::vector<pw::Key> jobs;
  for (int rep = 0; rep < 4; ++rep)
    for (int i = 0; i < n; ++i) jobs.push_back({i, 40 + rep * 8, strokePx(static_cast<float>(40 + rep * 8), 1.0f)});
  pw::start(jobs, 1);
  pw::start(jobs, 3);  // (a second start is ignored)
  expect(pw::jobs() == static_cast<int>(jobs.size()), "the list is the workers' jobs");
  const pw::Key last = jobs.back();
  expect(!pw::take(last.svg, last.px, last.stroke, a), "a job not started yet: the interface takes it over (no wait)");
  expect(!pw::take(1, 23, 2.0f, a), "a raster not in the list is not there");
  // Wait mode (tests): every other job comes from the worker, byte for byte rasterize()'s.
  pw::setWait(true);
  int same = 0, checked = 0;
  for (size_t i = 0; i < jobs.size(); i += 7) {
    if (jobs[i] == last) continue;
    std::vector<uint8_t> mine, theirs;
    const bool made = rasterize(src[jobs[i].svg].svg, jobs[i].px, jobs[i].stroke, mine);
    const bool took = pw::take(jobs[i].svg, jobs[i].px, jobs[i].stroke, theirs);
    ++checked;
    same += made == took && mine == theirs;
  }
  std::printf("# %d of %d rasters taken from the worker equal the interface's\n", same, checked);
  expect(checked > 50 && same == checked, "the workers' rasters are byte for byte the interface's");
  std::vector<uint8_t> again;
  const bool twice = pw::take(jobs[7].svg, jobs[7].px, jobs[7].stroke, again);
  expect(twice && !again.empty(), "a raster can be taken again (the atlas and the reference ink share keys)");
  expect(!pw::take(last.svg, last.px, last.stroke, a), "the job taken over stays the interface's (the worker skipped it)");
  expect(pw::taken() == checked + 1, "the taken count");
  pw::stop();
  expect(!pw::take(jobs[0].svg, jobs[0].px, jobs[0].stroke, a), "after stop() nothing is taken");
  expect(pw::finished() <= static_cast<int>(jobs.size()) - 1, "the worker never ran the job taken over");
  pw::stop();  // (twice: harmless)

  // ---- recording ----
  expect(!pw::recording() && pw::noted().empty(), "nothing is noted while not recording");
  pw::note(1, 24, 2.0f);
  expect(pw::noted().empty(), "a note while not recording is dropped");
  pw::setRecording(true);
  pw::note(1, 24, 2.0f);
  pw::note(2, 24, 2.0f);
  pw::note(1, 24, 2.0f);
  expect((pw::noted() == std::vector<pw::Key>{{1, 24, 2.0f}, {2, 24, 2.0f}}), "notes keep their order, each once");
  pw::setRecording(false);

  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
