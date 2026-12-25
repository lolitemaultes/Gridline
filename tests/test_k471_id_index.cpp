// Gridline - K-471 P4 (0.8.0): the song's id look-ups (Song::channel, pattern, clip, mixerTrack,
// automation and their *Index forms) on the interface thread. Counts, never times:
//   visits  on project L, looking up every object in its list (three rounds, shuffled) on the thread
//           marked as the interface thread compares or hashes at most 2 list entries per look-up on
//           average (a list search compared hundreds); other threads search as before and agree.
//   macros  the assigned macros are the same as before and finding them looks nothing up.
//   fuzz    a seeded run of list changes (add, remove, swap, reverse, sort, an id changed in place, the
//           list replaced, cleared, reallocated, the whole song assigned and copied) with look-ups between:
//           every look-up of every id there, and of ids not there, equals a plain search of the list.
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "core/Macros.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/SongLookup.h"
#include "engine/BenchSongs.h"

using namespace gl;

namespace {

struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed ? seed : 1) {}
  uint64_t next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
  }
  size_t below(size_t n) { return n ? static_cast<size_t>(next() % n) : 0; }
};

template <typename V>
int plain(const V& v, ObjectId id) {
  for (size_t i = 0; i < v.size(); ++i)
    if (v[i].id == id) return static_cast<int>(i);
  return -1;
}

template <typename V>
void idsOf(const V& v, std::vector<ObjectId>& out) {
  for (const auto& x : v) out.push_back(x.id);
}

// Every id in the song's lists, in one shuffled order.
std::vector<ObjectId> allIds(const Song& s, Rng& r) {
  std::vector<ObjectId> ids;
  idsOf(s.channels, ids);
  idsOf(s.patterns, ids);
  idsOf(s.playlist, ids);
  idsOf(s.mixer, ids);
  idsOf(s.automations, ids);
  for (size_t i = ids.size(); i > 1; --i) std::swap(ids[i - 1], ids[r.below(i)]);
  return ids;
}

// Looks `id` up in every list (const and not), returns how many look-ups disagreed with a plain search.
int disagreements(Song& s, ObjectId id) {
  const Song& c = s;
  int bad = 0;
  auto check = [&](int got, int want, const void* p, const void* wantP) {
    if (got != want || p != wantP) ++bad;
  };
  int w = plain(s.channels, id);
  check(c.channelIndex(id), w, c.channel(id), w < 0 ? nullptr : &s.channels[static_cast<size_t>(w)]);
  if (s.channel(id) != (w < 0 ? nullptr : &s.channels[static_cast<size_t>(w)])) ++bad;
  w = plain(s.patterns, id);
  check(c.patternIndex(id), w, c.pattern(id), w < 0 ? nullptr : &s.patterns[static_cast<size_t>(w)]);
  if (s.pattern(id) != (w < 0 ? nullptr : &s.patterns[static_cast<size_t>(w)])) ++bad;
  w = plain(s.playlist, id);
  check(c.clipIndex(id), w, c.clip(id), w < 0 ? nullptr : &s.playlist[static_cast<size_t>(w)]);
  if (s.clip(id) != (w < 0 ? nullptr : &s.playlist[static_cast<size_t>(w)])) ++bad;
  w = plain(s.mixer, id);
  check(c.mixerIndex(id), w, c.mixerTrack(id), w < 0 ? nullptr : &s.mixer[static_cast<size_t>(w)]);
  if (s.mixerTrack(id) != (w < 0 ? nullptr : &s.mixer[static_cast<size_t>(w)])) ++bad;
  w = plain(s.automations, id);
  if (c.automation(id) != (w < 0 ? nullptr : &s.automations[static_cast<size_t>(w)])) ++bad;
  if (s.automation(id) != (w < 0 ? nullptr : &s.automations[static_cast<size_t>(w)])) ++bad;
  return bad;
}

void visits() {
  Song s;
  std::string err;
  expect(benchsongs::make("L", s, &err), ("project L made " + err).c_str());
  markInterfaceThread();
  Rng r(7);
  const std::vector<ObjectId> ids = allIds(s, r);
  expect(ids.size() > 2000, "L has thousands of objects");
  // Another thread first: it searches the lists (nothing shared with the interface thread), with the same answers.
  bool otherAgrees = true;
  SongLookupStats other;
  std::thread t([&] {
    resetSongLookupStats();
    for (ObjectId id : ids)
      if (disagreements(s, id) != 0) otherAgrees = false;
    other = songLookupStats();
  });
  t.join();
  expect(otherAgrees, "another thread's look-ups equal a plain search");
  expect(other.lookups > 0 && other.rebuilds == 0, "another thread builds no index");
  std::printf("# other thread: %llu look-ups, %.1f entries each\n", static_cast<unsigned long long>(other.lookups),
              static_cast<double>(other.visits) / static_cast<double>(other.lookups));
  // The interface thread: three rounds over every object, each looked up in its own list. (An id looked up
  // in a list that does not hold it is searched as before: the index cannot tell "not there" from "changed
  // under it" without a search, see IdIndex; the fuzz below checks those answers.)
  struct Obj {
    int list;
    ObjectId id;
  };
  std::vector<Obj> objs;
  for (const auto& x : s.channels) objs.push_back({0, x.id});
  for (const auto& x : s.patterns) objs.push_back({1, x.id});
  for (const auto& x : s.playlist) objs.push_back({2, x.id});
  for (const auto& x : s.mixer) objs.push_back({3, x.id});
  for (const auto& x : s.automations) objs.push_back({4, x.id});
  for (size_t i = objs.size(); i > 1; --i) std::swap(objs[i - 1], objs[r.below(i)]);
  resetSongLookupStats();
  const Song& c = s;
  size_t found = 0;
  for (int round = 0; round < 3; ++round)
    for (const Obj& o : objs) switch (o.list) {
        case 0: found += c.channel(o.id) != nullptr; break;
        case 1: found += c.pattern(o.id) != nullptr; break;
        case 2: found += c.clip(o.id) != nullptr; break;
        case 3: found += c.mixerTrack(o.id) != nullptr; break;
        default: found += c.automation(o.id) != nullptr; break;
      }
  const SongLookupStats st = songLookupStats();
  const double per = st.lookups ? static_cast<double>(st.visits) / static_cast<double>(st.lookups) : 0;
  std::printf("# interface thread: %llu look-ups, %llu entries visited (%.2f each), %llu index builds\n",
              static_cast<unsigned long long>(st.lookups), static_cast<unsigned long long>(st.visits), per,
              static_cast<unsigned long long>(st.rebuilds));
  expect(found == 3 * objs.size(), "every object is found once per round");
  expect(st.lookups == 3 * objs.size(), "every look-up is counted");
  char name[160];
  std::snprintf(name, sizeof name, "interface thread: at most 2 list entries per look-up on L (%.2f)", per);
  expect(per <= 2.0, name);
}

void fuzz() {
  Song s;
  std::string err;
  expect(benchsongs::make("M", s, &err), ("project M made " + err).c_str());
  markInterfaceThread();
  Rng r(12345);
  ObjectId fresh = 0x40000000u;  // ids nothing in M uses
  int bad = 0, steps = 0;
  auto lookAll = [&] {
    std::vector<ObjectId> ids = allIds(s, r);
    for (size_t i = 0; i < ids.size(); i += 1 + r.below(3)) bad += disagreements(s, ids[i]);
    for (int k = 0; k < 4; ++k) bad += disagreements(s, fresh + 1000000u + static_cast<ObjectId>(r.below(1000)));  // not there
    bad += disagreements(s, kNoId);
  };
  auto mutate = [&](auto& v) {
    using T = typename std::decay_t<decltype(v)>::value_type;
    switch (r.below(10)) {
      case 0: {
        T x = v.empty() ? T{} : v[r.below(v.size())];
        x.id = fresh++;
        v.push_back(x);
        break;
      }
      case 1:
        if (!v.empty()) v.erase(v.begin() + static_cast<std::ptrdiff_t>(r.below(v.size())));
        break;
      case 2:
        if (v.size() > 1) std::swap(v[r.below(v.size())], v[r.below(v.size())]);
        break;
      case 3: std::reverse(v.begin(), v.end()); break;
      case 4: std::sort(v.begin(), v.end(), [](const T& a, const T& b) { return a.id > b.id; }); break;
      case 5:
        if (!v.empty()) v[r.below(v.size())].id = fresh++;  // an id changed in place (same list, same size)
        break;
      case 6: {
        auto copy = v;
        v = copy;  // replaced by an equal list (new storage)
        break;
      }
      case 7: {  // reallocated: the same entries in new storage
        std::decay_t<decltype(v)> n;
        n.reserve(v.size() + 1 + r.below(8));
        n.assign(v.begin(), v.end());
        v.swap(n);
        break;
      }
      case 8:
        if (r.below(8) == 0) v.clear();
        break;
      default: {
        T x{};
        x.id = fresh++;
        v.insert(v.begin() + static_cast<std::ptrdiff_t>(r.below(v.size() + 1)), x);
        break;
      }
    }
  };
  for (; steps < 3000; ++steps) {
    switch (r.below(7)) {
      case 0: mutate(s.channels); break;
      case 1: mutate(s.patterns); break;
      case 2: mutate(s.playlist); break;
      case 3: mutate(s.mixer); break;
      case 4: mutate(s.automations); break;
      case 5: {
        Song copy = s;  // assigned whole, both ways
        s = copy;
        break;
      }
      default: {
        Song moved = std::move(s);
        s = std::move(moved);
        break;
      }
    }
    lookAll();
    if (bad) break;
  }
  char name[160];
  std::snprintf(name, sizeof name, "fuzz: %d steps of list changes, every look-up equals a plain search (%d differ)", steps, bad);
  expect(bad == 0, name);
}

// The assigned macros as the first macro code found them (K-245/K-246): each owner looked up.
bool oldAssigned(const Song& s, ObjectId owner, int k) {
  const LayerMacro* m = macro::find(s, owner, k);
  if (!m) return false;
  if (!m->name.empty()) return true;
  for (const auto& l : s.modLinks)
    if (l.sourceOwner == owner && l.sourceSlot == kLayerMacroSlot && l.sourceOutput == k) return true;
  return false;
}
std::vector<ParamId> oldAssignedMacros(const Song& s) {
  std::vector<ParamId> out;
  for (int k = 0; k < kPerfMacros; ++k)
    if (oldAssigned(s, kSongId, k)) out.push_back(layerMacroParam(kSongId, k));
  for (const auto& c : s.channels)
    for (int k = 0; k < kLayerMacros; ++k)
      if (oldAssigned(s, c.id, k)) out.push_back(layerMacroParam(c.id, k));
  for (const auto& m : s.mixer)
    for (int k = 0; k < kLayerMacros; ++k)
      if (oldAssigned(s, m.id, k)) out.push_back(layerMacroParam(m.id, k));
  return out;
}

// macros: the assigned macros (read every frame by the browser and the pattern automation menu) are the
// same as before, and finding them looks nothing up in the song's lists (it walked every mixer track's
// id through the channel list: ~90 % of the look-up misses in Studio on L).
void macros() {
  Song s;
  std::string err;
  expect(benchsongs::make("L", s, &err), ("project L made " + err).c_str());
  Rng r(99);
  for (auto& c : s.channels)
    if (r.below(5) == 0) c.macros[r.below(kLayerMacros)].name = "Cutoff";
  for (auto& m : s.mixer)
    if (r.below(4) == 0) m.macros[r.below(kLayerMacros)].name = "Wet";
  s.perform.macros[2].name = "Rise";
  for (int i = 0; i < 60; ++i) {
    ModLink l;
    const bool ch = r.below(2) == 0;
    l.sourceOwner = ch ? s.channels[r.below(s.channels.size())].id : s.mixer[r.below(s.mixer.size())].id;
    l.sourceSlot = kLayerMacroSlot;
    l.sourceOutput = static_cast<int>(r.below(kLayerMacros));
    l.owner = s.mixer[r.below(s.mixer.size())].id;
    l.index = 1;
    s.modLinks.push_back(l);
  }
  ModLink perf;
  perf.sourceOwner = kSongId;
  perf.sourceSlot = kLayerMacroSlot;
  perf.sourceOutput = 5;
  s.modLinks.push_back(perf);
  ModLink other;  // not a macro: no assignment
  other.sourceOwner = s.channels[0].id;
  other.sourceSlot = -1;
  other.sourceOutput = 7;
  s.modLinks.push_back(other);
  const std::vector<ParamId> want = oldAssignedMacros(s);
  markInterfaceThread();
  resetSongLookupStats();
  const std::vector<ParamId> got = macro::assignedMacros(s);
  const SongLookupStats st = songLookupStats();
  char name[200];
  std::snprintf(name, sizeof name, "macros: the same %zu assigned macros, in the same order (got %zu)", want.size(), got.size());
  expect(got == want && want.size() > 20, name);
  std::snprintf(name, sizeof name, "macros: finding them looks nothing up in the song's lists (%llu look-ups, %llu misses)",
                static_cast<unsigned long long>(st.lookups), static_cast<unsigned long long>(st.misses));
  expect(st.lookups == 0, name);
}

}  // namespace

int main(int argc, char** argv) {
  const std::string what = argc > 1 ? argv[1] : "all";
  if (what == "visits" || what == "all") visits();
  if (what == "fuzz" || what == "all") fuzz();
  if (what == "macros" || what == "all") macros();
  return finish();
}
