// Gridline — K-478 L4: "more like this". Over the synthetic corpus and a slightly changed copy of every
// sound (3 dB quieter, 2 % higher, 20 ms shorter), a sound's nearest neighbour is its copy in 95 % of
// cases or more; sounds of its own type come first unless "any type" is asked for; "same pack" keeps to
// the file's pack; the index's like: search ranks the same way and keeps the other filters; ranking 80 000
// sounds takes 3 ms or less (an optimised build).
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/BrowserIndex.h"
#include "core/SoundAnalysis.h"
#include "core/SoundFacts.h"
#include "core/WavWriter.h"
#include "k478_corpus.h"

using namespace gl;
using browse::Index;
namespace fs = std::filesystem;

namespace {

Index::SnapshotEntry entryOf(const std::string& path, const k478::Item& it) {
  std::vector<float> mono = it.L;
  if (!it.R.empty())
    for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (it.L[i] + it.R[i]);
  sound::FactsInput in;
  in.left = it.L.data();
  in.right = it.R.empty() ? nullptr : it.R.data();
  in.frames = it.L.size();
  in.rate = k478::kSr;
  in.k218 = sound::analyse(mono, k478::kSr);
  in.bpm = it.tempoInName ? it.bpm : in.k218.bpm;
  in.nameSaysLoop = it.tempoInName && it.shot == 2;
  const sound::Facts f = sound::describe(in);
  Index::SnapshotEntry e;
  e.path = path, e.type = f.kind, e.typeConf = f.kindConf, e.shot = f.shot, e.root = f.root, e.pcMask = f.pcMask, e.tone = f.tone;
  e.seconds = static_cast<double>(it.L.size()) / k478::kSr, e.hasLike = f.hasLike, e.like = f.like;
  return e;
}

void sortSnap(Index::LibrarySnapshot& s) {
  std::sort(s.files.begin(), s.files.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
  s.prepare();
}

void testCorpusNeighbours() {
  Index::LibrarySnapshot snap;
  std::vector<std::pair<std::string, std::string>> pairs;  // original, its copy
  for (const auto& it : k478::clean()) {
    const std::string dir = "/lib/pack" + std::to_string(pairs.size() % 3) + "/" + it.kind + "/";
    const std::string a = dir + it.name + ".wav", b = dir + it.name + "_copy.wav";
    snap.files.push_back(entryOf(a, it));
    snap.files.push_back(entryOf(b, k478::changedCopy(it)));
    pairs.push_back({a, b});
  }
  sortSnap(snap);
  int ok = 0;
  std::map<std::string, std::pair<int, int>> perType;
  for (const auto& [a, b] : pairs) {
    const auto r = browse::similar(snap, a, {false, false, 1});
    const bool hit = !r.empty() && snap.files[r[0]].path == b;
    ok += hit;
    if (!hit && std::getenv("K478_DUMP") && !r.empty()) {
      auto find = [&](const std::string& p) { return *std::find_if(snap.files.begin(), snap.files.end(), [&](const auto& e) { return e.path == p; }); };
      const auto &ea = find(a), &eb = find(b), &en = snap.files[r[0]];
      const bool perc = sound::isPercussive(ea.type) || ea.type == "clap" || ea.type == "tom";
      std::printf("miss %s (%s): copy %.3f (%s) nearest %s %.3f\n", a.c_str(), ea.type.c_str(), sound::likeDistance(ea.like, eb.like, perc), eb.type.c_str(),
                  en.path.c_str(), sound::likeDistance(ea.like, en.like, perc));
      for (const auto* e : {&ea, &eb, &en}) {
        for (int8_t x : e->like) std::printf("%5d", x);
        std::printf("\n");
      }
    }
    const std::string k = fs::path(a).parent_path().filename().string();
    perType[k].first += hit, ++perType[k].second;
  }
  std::printf("like: nearest is the changed copy %d/%zu:", ok, pairs.size());
  for (const auto& [k, v] : perType) std::printf(" %s %d/%d", k.c_str(), v.first, v.second);
  std::printf("\n");
  expect(ok >= 0.95 * static_cast<double>(pairs.size()), "like: nearest neighbour is the changed copy in 95 % of cases");

  // Same type first.
  const std::string kick = pairs.front().first;  // the first kick
  const auto r = browse::similar(snap, kick, {false, false, 20});
  bool allKicks = r.size() == 20;
  for (size_t i : r) allKicks = allKicks && snap.files[i].type == "kick";
  expect(allKicks, "like: a kick's 20 nearest are kicks (23 others exist)");
  bool self = false;
  for (size_t i : browse::similar(snap, kick, {true, false, 400})) self = self || snap.files[i].path == kick;
  expect(!self, "like: never the file itself");
  // Any type: purely by distance (so it can mix types), never further than the same-type ranking's.
  const auto any = browse::similar(snap, kick, {true, false, 40});
  bool sorted = any.size() == 40;
  const auto& t = *std::find_if(snap.files.begin(), snap.files.end(), [&](const auto& e) { return e.path == kick; });
  for (size_t i = 1; i < any.size(); ++i)
    sorted = sorted && sound::likeDistance(t.like, snap.files[any[i - 1]].like, true) <= sound::likeDistance(t.like, snap.files[any[i]].like, true) + 0.51;
  expect(sorted, "like: any type ranks by distance");
  // Same pack.
  const std::string pack = browse::packOf(kick);
  const auto same = browse::similar(snap, kick, {true, true, 400});
  bool inPack = !same.empty();
  for (size_t i : same) inPack = inPack && browse::packOf(snap.files[i].path) == pack;
  expect(inPack && same.size() < any.size() * 10, "like: same pack keeps to the file's pack");
  expect(browse::packOf("/lib/packA/kicks/a.wav") == "/lib/packA", "packOf: the folder above the file's own");
  expect(browse::similar(snap, "/nowhere.wav").empty(), "like: unknown file, no ranking");
}

// The index's like: search ranks the same way and keeps the other filters.
void testIndexSearch() {
  const fs::path root = fs::temp_directory_path() / "k478_like" / "lib";
  fs::remove_all(root.parent_path());
  auto wav = [&](const std::string& rel, const k478::Item& it) {
    AudioBuffer b(1, it.L.size());
    for (size_t i = 0; i < it.L.size(); ++i) b.at(0, i) = it.L[i];
    fs::path p = root / rel;
    fs::create_directories(p.parent_path());
    writeWav(p.string(), b, static_cast<int>(k478::kSr), 16);
    return p.make_preferred().string();  // (the system's own spelling; Windows: with a backslash)
  };
  const std::string snare = wav("PackA/Snares/my snare 1.wav", k478::snare(4));
  const std::string copy = wav("PackB/Snares/snare copy.wav", k478::changedCopy(k478::snare(4)));
  wav("PackA/Snares/other.wav", k478::snare(8));
  wav("PackA/Hats/hat.wav", k478::hat(2));
  wav("PackA/Kicks/kick.wav", k478::kick(5));
  Index ix;
  ix.setRoots({{root.string(), true}});
  ix.start();
  ix.waitIdle();
  auto r = ix.search(browse::parseQuery("like:\"" + snare + "\""));
  expect(r.size() == 4 && r[0].path == fs::path(copy).generic_string(), "index like: the copy first, the file itself left out");
  expect(r.size() == 4 && r[1].type == "snare", "index like: then its own type");
  auto q = browse::parseQuery("like:\"" + snare + "\"");
  q.likeSamePack = true;
  r = ix.search(q);
  bool packA = !r.empty();
  for (const auto& m : r) packA = packA && m.path.find("/PackA/") != std::string::npos;
  expect(packA && r.size() == 3, "index like: same pack");
  r = ix.search(browse::parseQuery("like:\"" + snare + "\" sound:hat"));
  expect(r.size() == 1 && r[0].type == "hat", "index like: other filters still apply");
  expect(ix.search(browse::parseQuery("like:\"" + (root / "none.wav").string() + "\"")).empty(), "index like: unknown file, nothing");
  {  // by the file's name, with or without its ending
    const std::string name = fs::path(snare).filename().string(), stem = fs::path(snare).stem().string();
    const auto whole = ix.search(browse::parseQuery("like:\"" + snare + "\"")), byName = ix.search(browse::parseQuery("like:\"" + name + "\"")), byStem = ix.search(browse::parseQuery("like:\"" + stem + "\""));
    const auto same = [&](const std::vector<browse::FileMeta>& x) {
      return x.size() == whole.size() && std::equal(x.begin(), x.end(), whole.begin(), [](const auto& m, const auto& n) { return m.path == n.path; });
    };
    expect(whole.size() == 4 && same(byName) && same(byStem), "index like: a file's name finds what its path finds");
    expect(ix.search(browse::parseQuery("like:nosuchname")).empty(), "index like: an unknown name, nothing");
  }
  fs::remove_all(root.parent_path());
}

// Only the nearest are kept while going through the sounds. They are the ones that scoring every sound and sorting the whole
// list gives, in that order: equal distances by position, also where the limit falls between equal ones.
std::vector<size_t> sortedWhole(const Index::LibrarySnapshot& s, size_t self, const browse::LikeOptions& o) {
  const auto& t = s.files[self];
  std::vector<std::pair<float, size_t>> all;
  if (t.hasLike)
    for (size_t i = 0; i < s.files.size(); ++i) {
      const auto& c = s.files[i];
      if (i == self || !c.hasLike || (o.samePack && browse::packOf(c.path) != browse::packOf(t.path))) continue;
      float d = sound::likeDistanceSq(t.like, c.like, sound::likeWeights(t.type == "kick"));
      if (!o.anyType && c.type != t.type) d += 1000.0f;
      if (t.shot != sound::Shot::Unknown && c.shot != sound::Shot::Unknown && c.shot != t.shot) d += 0.25f;
      all.push_back({d, i});
    }
  std::sort(all.begin(), all.end());
  std::vector<size_t> out;
  for (size_t i = 0; i < all.size() && i < o.limit; ++i) out.push_back(all[i].second);
  return out;
}

void testSameAsSorting() {
  std::mt19937 rng(5);
  size_t searches = 0, differ = 0, tiedEdge = 0, fewer = 0;
  for (const int count : {1, 2, 30, 51, 400}) {
    for (const bool prepared : {true, false}) {
      Index::LibrarySnapshot snap;
      for (int i = 0; i < count; ++i) {
        Index::SnapshotEntry e;
        e.path = "/lib/pack" + std::to_string(rng() % 3) + "/a/" + std::to_string(1000 + i) + ".wav";
        e.type = rng() % 3 ? "kick" : "bass", e.shot = static_cast<sound::Shot>(rng() % 3);
        e.hasLike = i == 0 || rng() % 8 != 0;
        e.like[0] = static_cast<int8_t>(rng() % 4), e.like[5] = static_cast<int8_t>(rng() % 3);  // few places: many equal distances
        snap.files.push_back(e);
      }
      sortSnap(snap);
      if (!prepared) snap.likes.clear();
      for (size_t self = 0; self < snap.files.size(); self += 1 + snap.files.size() / 40)
        for (const bool any : {false, true})
          for (const bool pack : {false, true})
            for (const size_t limit : {size_t{0}, size_t{1}, size_t{7}, size_t{49}, size_t{50}, size_t{51}, size_t{100000}}) {
              const browse::LikeOptions o{any, pack, limit};
              const auto want = sortedWhole(snap, self, o);
              ++searches, differ += browse::similar(snap, snap.files[self].path, o) != want, fewer += limit > 0 && want.size() < limit;
              const auto more = sortedWhole(snap, self, {any, pack, limit + 1});
              if (limit == 0 || more.size() <= limit) continue;
              const auto &a = snap.files[more[limit - 1]], &b = snap.files[more[limit]];
              tiedEdge += a.like == b.like && a.type == b.type && a.shot == b.shot;
            }
    }
  }
  std::printf("like: %zu searches as sorted whole, %zu differ; the limit fell between equals %zu times, fewer sounds than asked for %zu times\n",
              searches, differ, tiedEdge, fewer);
  expect(searches > 2000 && differ == 0, "like: the nearest are those of sorting every sound, in that order");
  expect(tiedEdge > 100 && fewer > 100, "like: with equal distances across the limit, and with fewer sounds than asked for");
}

void testSpeed() {
  Index::LibrarySnapshot snap;
  std::mt19937 rng(11);
  std::uniform_int_distribution<int> v(-127, 127), ty(0, static_cast<int>(sound::knownKinds().size()) - 1), sh(1, 3);
  snap.files.resize(80000);
  for (size_t i = 0; i < snap.files.size(); ++i) {
    auto& e = snap.files[i];
    char buf[64];
    std::snprintf(buf, sizeof buf, "/lib/pack%03zu/folder/%06zu.wav", i % 400, i);
    e.path = buf;
    e.type = sound::knownKinds()[static_cast<size_t>(ty(rng))];
    e.shot = static_cast<sound::Shot>(sh(rng));
    e.hasLike = true;
    for (auto& x : e.like) x = static_cast<int8_t>(v(rng));
  }
  sortSnap(snap);
  std::vector<double> ms;
  for (int run = 0; run < 7; ++run) {
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = browse::similar(snap, snap.files[static_cast<size_t>(run) * 1000].path, {false, false, 50});
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (r.size() != 50) ms.back() = 1e9;
  }
  std::sort(ms.begin(), ms.end());
  std::printf("like: 80000 sounds ranked in %.2f ms (median of 7)\n", ms[3]);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
  const double budget = 3.0;
#else
  const double budget = 60.0;  // unoptimised or sanitizer builds: only that it finishes
#endif
  expect(ms[3] <= budget, "like: 80 000 sounds ranked within budget (3 ms optimised)");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k478_like");
  testCorpusNeighbours();
  testIndexSearch();
  testSameAsSorting();
  testSpeed();
  return finish();
}
