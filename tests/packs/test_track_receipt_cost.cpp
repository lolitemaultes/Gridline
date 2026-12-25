// Gridline - K-321 (0.8.0): what the Track Receipt's recorder costs an export, and the work it
// saves to stay under the 3 % limit (the speed itself: tests/test_perf_receipt_recorder.cpp).
//  - an audio clip finds its slot once (tap::SlotCache), not once per block;
//  - the slot cache is per pass and per owner: a new pass or another owner asks again;
//  - the sources are hashed while the render runs (a file's first export reads it whole);
//  - the mark count stays exact when several threads mark at once.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/WavWriter.h"
#include "../../src/engine/ProvenanceRender.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/SampleTap.h"
#include "../Check.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100.0;

Sample fakeSample(const std::string& path, double seconds) {
  Sample s;
  s.path = path;
  s.sampleRate = kSr;
  s.left.assign(static_cast<size_t>(seconds * kSr), 0.f);
  s.setMono();
  return s;
}

void testSlotCache() {
  const Sample a = fakeSample("/k321/cost-a.wav", 10.0), other = fakeSample("/k321/cost-other.wav", 10.0);
  tap::Pass p1({tap::WatchFile{a.path, a.seconds()}}), p2({tap::WatchFile{a.path, a.seconds()}});
  tap::SlotCache cache, cacheOther;
  tap::Slot *s1 = nullptr, *s1again = nullptr, *s1owner2 = nullptr, *s2 = nullptr;
  {
    const tap::Bind bind(&p1);
    {
      const tap::OwnerScope own(7, 0.0);
      s1 = tap::slotFor(&a, cache);
      expect(s1 != nullptr && s1 == tap::slotFor(&a), "slot cache: the clip's slot is the pass's slot for (file, clip)");
      expect(cache.slot == s1 && cache.pass != 0 && cache.owner == 7 && cache.sample == &a, "slot cache: the clip keeps its slot (found once, not per block)");
      s1again = tap::slotFor(&a, cache);
      expect(tap::slotFor(&other, cacheOther) == nullptr && cacheOther.pass == cache.pass, "slot cache: a file the pass doesn't watch is remembered as none");
    }
    {
      const tap::OwnerScope own(8, 0.0);
      s1owner2 = tap::slotFor(&a, cache);
    }
  }
  expect(s1again == s1, "slot cache: the next block gets the same slot");
  expect(s1owner2 != nullptr && s1owner2 != s1 && cache.owner == 8, "slot cache: another owner asks again (its own slot)");
  {
    const tap::Bind bind(&p2);
    const tap::OwnerScope own(8, 0.0);
    s2 = tap::slotFor(&a, cache);
  }
  expect(s2 != nullptr && s2 != s1owner2, "slot cache: a new pass asks again (never a slot of the old pass)");
  expect(tap::slotFor(&a, cache) == nullptr, "slot cache: no pass bound: no slot");
  // The cached slot marks like the looked-up one.
  {
    const tap::Bind bind(&p1);
    const tap::OwnerScope own(7, 0.0);
    tap::mark(tap::slotFor(&a, cache), 1.0, 2.0);
  }
  bool marked = false;
  for (const tap::Use& u : p1.uses())
    if (u.owner == 7 && u.ranges.size() == 1 && std::fabs(u.ranges[0].a - 1.0) < 1e-9 && std::fabs(u.ranges[0].b - 2.0) < 1e-9) marked = true;
  expect(marked, "slot cache: marks through the cached slot land in the pass");
}

void testMarksAcrossThreads() {
  const Sample a = fakeSample("/k321/cost-threads.wav", 30.0);
  tap::Pass pass({tap::WatchFile{a.path, a.seconds()}});
  constexpr int kThreads = 6, kMarks = 5000;
  std::vector<std::thread> ts;
  for (int t = 0; t < kThreads; ++t)
    ts.emplace_back([&, t] {
      const tap::Bind bind(&pass);
      const tap::OwnerScope own(static_cast<ObjectId>(100 + t), 0.0);
      tap::Slot* slot = tap::slotFor(&a);
      for (int i = 0; i < kMarks; ++i) tap::mark(slot, 0.001 * i, 0.001 * i + 0.0005);
    });
  for (std::thread& t : ts) t.join();
  expect(pass.marks() == static_cast<uint64_t>(kThreads) * kMarks, "marks: exact when several threads mark at once");
  size_t owners = 0;
  for (const tap::Use& u : pass.uses()) owners += u.owner >= 100 && u.owner < 100 + kThreads && !u.ranges.empty();
  expect(owners == kThreads, "marks: every thread's ranges are kept");
}

void testHashWhileRendering(const std::string& dir) {
  std::vector<std::string> files;
  for (int i = 0; i < 3; ++i) {
    AudioBuffer b(2, static_cast<size_t>(kSr) * 2);
    for (size_t k = 0; k < b.frames; ++k) b.at(0, k) = b.at(1, k) = static_cast<float>(std::sin(0.01 * static_cast<double>(k) * (i + 1)));
    files.push_back((fs::path(dir) / ("Cost source " + std::to_string(i) + ".wav")).string());
    writeWav(files.back(), b, static_cast<int>(kSr), 16);
  }
  receipt::HashCache hc("");
  prov::Options o;
  o.hashes = &hc;
  prov::Recorder rec(files, o);
  // The render would run now: the hashes come meanwhile, without waiting for origin().
  const auto t0 = std::chrono::steady_clock::now();
  while (hc.hashed() < files.size() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10))
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  expect(hc.hashed() == files.size(), "hashes: the sources are hashed while the render runs (before origin())");
  {
    const tap::Bind bind(rec.pass());
    const tap::OwnerScope own(1, 0.0, 0, kSr);
    for (const std::string& f : files) {
      const Sample s = fakeSample(f, 2.0);
      tap::mark(tap::slotFor(&s), 0.0, 1.0, 0, 44100);
    }
  }
  const receipt::OriginV2 og = rec.origin(1.0);
  bool hashed = og.maps.size() == files.size();
  for (const receipt::SourceMap& m : og.maps) hashed = hashed && m.sourceHash == hc.get(m.source) && m.sourceHash.size() == 64;
  expect(hashed, "hashes: the origin names each source by its hash");
  expect(hc.hashed() == files.size(), "hashes: each source is read once");
  // A live recording's recorder reads no file while takes are written: it hashes at origin().
  receipt::HashCache later("");
  prov::Options live = prov::liveRecordingOptions();  // what AudioRecordUi and test_track_receipt_record use
  expect(!live.hashWhileRendering && live.hashSources, "hashes: a live recording hashes its sources, but not while takes are written");
  live.hashes = &later;
  {
    prov::Recorder lrec(files, live);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    expect(later.hashed() == 0, "hashes: hashWhileRendering off reads no source while the take records");
    {
      const tap::Bind bind(lrec.pass());
      const tap::OwnerScope own(1, 0.0, 0, kSr);
      const Sample s0 = fakeSample(files[0], 2.0);
      tap::mark(tap::slotFor(&s0), 0.0, 1.0, 0, 44100);
    }
    const receipt::OriginV2 lo = lrec.origin(1.0);
    expect(lo.maps.size() == 1 && lo.maps[0].sourceHash.size() == 64 && later.hashed() == 1, "hashes: ... and hashes what the take used when it is committed");
  }
  // A recorder that hashes nothing starts no hashing.
  receipt::HashCache none("");
  prov::Options off;
  off.hashes = &none, off.hashSources = false;
  { prov::Recorder quiet(files, off); }
  expect(none.hashed() == 0, "hashes: hashSources off reads no source");
}

}  // namespace

int main() {
  const std::string dir = (fs::temp_directory_path() / "gridline_test_track_receipt_cost").string();
  fs::remove_all(dir);
  fs::create_directories(dir);
  testSlotCache();
  testMarksAcrossThreads();
  testHashWhileRendering(dir);
  fs::remove_all(dir);
  return finish();
}
