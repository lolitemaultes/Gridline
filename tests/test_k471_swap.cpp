// Gridline - K-471 P7 step 3: less work in the frame that swaps an opened project in.
// - stableOrder (StableOrder.h) gives exactly the order of std::stable_sort, equal keys included, but moves
//   each element at most once, and none of a list that is in order.
// - The built-in drum sounds a project plays are rendered by the loader's reading thread: once the load is
//   Ready they are all in the cache, and the build that follows renders none.
// - A program whose clips lie out of order plays the same events in the same order as before.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <vector>
#include "../src/core/PluginInfo.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"
#include "../src/engine/Program.h"
#include "../src/engine/ProjectLoad.h"
#include "../src/engine/Sample.h"
#include "../src/engine/Slicing.h"
#include "../src/engine/StableOrder.h"
#include "Check.h"

// Allocations of this thread of at least gBigFrom bytes (0: not counted).
static thread_local size_t gBigAllocs = 0, gBigFrom = 0;
void* operator new(std::size_t n) {
  if (gBigFrom && n >= gBigFrom) ++gBigAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11  // (GCC 11 added this warning)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace fs = std::filesystem;

namespace {

size_t gMoves = 0;
struct Big {
  int key = 0, serial = 0;
  Big(int k, int s) : key(k), serial(s) {}
  Big(const Big& o) : key(o.key), serial(o.serial) { ++gMoves; }
  Big(Big&& o) noexcept : key(o.key), serial(o.serial) { ++gMoves; }
  Big& operator=(const Big& o) { return key = o.key, serial = o.serial, ++gMoves, *this; }
  Big& operator=(Big&& o) noexcept { return key = o.key, serial = o.serial, ++gMoves, *this; }
  ~Big() = default;
};

size_t cached() {
  size_t n = 0;
  sampleCache().bytes(&n);
  return n;
}

}  // namespace

int main() {
  // ---- the order of std::stable_sort, with one move per element ----
  {
    std::mt19937 rng(471);
    bool same = true;
    size_t worst = 0;
    for (const size_t n : {size_t(0), size_t(1), size_t(2), size_t(15), size_t(17), size_t(1000), size_t(5000)})
      for (const int keys : {1, 3, 200, 100000}) {
        std::vector<Big> a;
        a.reserve(n);
        for (size_t i = 0; i < n; ++i) a.emplace_back(static_cast<int>(rng() % static_cast<unsigned>(keys)), static_cast<int>(i));
        std::vector<Big> want = a;
        std::stable_sort(want.begin(), want.end(), [](const Big& x, const Big& y) { return x.key < y.key; });
        gMoves = 0;
        stableOrder(a, [](const Big& x) { return x.key; });
        if (n) worst = std::max(worst, (gMoves + n - 1) / n);
        same = same && a.size() == want.size();
        for (size_t i = 0; same && i < n; ++i) same = a[i].key == want[i].key && a[i].serial == want[i].serial;
      }
    std::printf("# at most %zu moves per element\n", worst);
    expect(same, "the same order as std::stable_sort, equal keys as they were");
    expect(worst <= 1, "every element moves once at most");
    std::vector<Big> sorted;
    sorted.reserve(1000);
    for (int i = 0; i < 1000; ++i) sorted.emplace_back(i / 3, i);
    gMoves = 0;
    stableOrder(sorted, [](const Big& x) { return x.key; });
    expect(gMoves == 0, "a list in order is left alone");
  }

  // ---- the built-in drum kit is ready before the swap ----
  const fs::path dir = fs::temp_directory_path() / ("gridline_k471_swap_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  const std::string path = (dir / "kit.gridline.json").string();
  Song s = makeEmptySong();
  s.channels.clear();
  Channel kit;
  kit.id = s.allocateId();
  kit.name = "Kit";
  kit.plugin = defaultPluginState("gl.pads");
  kit.mixerTrack = s.mixer.front().id;
  s.channels.push_back(kit);
  expect(saveProject(path, s), "fixture project saved");
  {
    sampleCache().trim();
    const size_t before = cached();
    projload::Loader L;
    projload::Request r;
    r.path = path;
    r.sampleRate = 48000.0;
    L.start(r);
    L.finish();
    const size_t ready = cached();
    ProgramBuilder b;
    b.setSampleRate(48000.0);
    b.adoptPreloaded(std::move(L.prepared()));
    auto prog = b.build(L.result().song);
    std::printf("# sounds in the cache: %zu before, %zu when the load is ready, %zu after the build\n", before, ready, cached());
    expect(before == 0 && ready == builtinKit().size(), "the whole kit is rendered when the load is ready");
    expect(prog != nullptr && cached() == builtinKit().size(), "the build renders none");
  }
  {  // a kit whose pads all have files or are off renders no built-in sound it does not play
    PluginState st = kit.plugin;
    std::vector<std::string> all = builtinSamplesOf(st);
    expect(all.size() == builtinKit().size(), "an untouched kit plays the eight built-in sounds");
    for (int k = 0; k < 8; ++k) st.data = setPadSamplePath(st.data, k, 0, k == 2 ? "builtin:rim" : "none");
    all = builtinSamplesOf(st);
    expect(all.size() == 1 && all[0] == "builtin:rim", "pads that are off or have another sound: only what is played");
    expect(builtinSamplesOf(defaultPluginState("gl.synth")).empty(), "an instrument without the kit: none");
  }

  // ---- clips out of order ----
  {
    Song w = makeEmptySong();
    w.channels.assign(1, kit);
    const ObjectId ch = kit.id, pat = w.allocateId() + 1000;
    w.patterns.assign(1, Pattern{});
    w.patterns.front().id = pat;
    w.playlist.clear();
    for (int i = 0; i < 8; ++i) {
      Note n;
      n.start = i * w.ppq / 2;
      n.length = w.ppq / 4;
      n.pitch = 60 + i;
      w.patterns.front().notes[ch].push_back(n);
    }
    const Tick len = w.patternContentLength(w.patterns.front());
    for (const int at : {5, 0, 3, 3, 1}) {  // (two on top of each other: equal starts keep the clip order)
      Clip c;
      c.id = w.allocateId();
      c.kind = ClipKind::Pattern;
      c.pattern = pat;
      c.track = static_cast<int>(w.playlist.size());
      c.start = at * len;
      c.length = len;
      w.playlist.push_back(c);
    }
    ProgramBuilder b;
    b.setSampleRate(48000.0);
    auto prog = b.build(w);
    const std::vector<NoteEv>& ev = prog->channels.front().song;
    bool ordered = true;
    for (size_t i = 1; i < ev.size(); ++i)
      ordered = ordered && std::make_tuple(noteOnTick(ev[i - 1]), ev[i - 1].track) < std::make_tuple(noteOnTick(ev[i]), ev[i].track);
    std::printf("# %zu events of 5 clips\n", ev.size());
    expect(ev.size() == 40 && ordered, "all events in time order, equal starts in clip order");
  }

  // ---- the event list of a long song is not grown step by step (each step copies all of it) ----
  {
    Song w = makeEmptySong();
    w.channels.assign(1, kit);
    Pattern p;
    p.id = w.allocateId() + 1000;
    for (int i = 0; i < 64; ++i) {
      Note n;
      n.start = i * w.ppq / 16;
      n.length = w.ppq / 32;
      p.notes[kit.id].push_back(n);
    }
    w.patterns.assign(1, p);
    w.playlist.clear();
    const Tick len = w.patternContentLength(w.patterns.front());
    for (int i = 0; i < 100; ++i) {
      Clip c;
      c.id = w.allocateId();
      c.kind = ClipKind::Pattern;
      c.pattern = p.id;
      c.start = (99 - i) * len;
      c.length = len;
      w.playlist.push_back(c);
    }
    ProgramBuilder b;
    b.setSampleRate(48000.0);
    Song bare = w;
    bare.playlist.clear();
    b.build(bare);  // (the instrument is made)
    gBigFrom = 200 * sizeof(NoteEv);
    gBigAllocs = 0;
    b.build(bare);
    const size_t without = gBigAllocs;
    gBigAllocs = 0;
    auto prog = b.build(w);
    gBigFrom = 0;
    const std::vector<NoteEv>& ev = prog->channels.front().song;
    std::printf("# %zu events, capacity %zu, %zu large allocations in the build (%zu without the clips)\n", ev.size(), ev.capacity(), gBigAllocs, without);
    expect(ev.size() == 6400 && ev.capacity() == ev.size(), "all events, and no spare memory kept");
    expect(gBigAllocs <= without + 3, "one list, its order and the sorted list: nothing grown");
    // Clips cut to a hundredth of a large pattern: the room set aside is about what they play.
    for (Clip& c : w.playlist) c.length = std::max<Tick>(1, len / 100);
    prog = b.build(w);
    const std::vector<NoteEv>& cut = prog->channels.front().song;
    std::printf("# cut clips: %zu events, capacity %zu\n", cut.size(), cut.capacity());
    expect(cut.capacity() <= 4 * std::max<size_t>(cut.size(), 100), "cut clips set no room aside for what they leave out");
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
