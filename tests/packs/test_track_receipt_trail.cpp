// Gridline - K-321 c: rendered files keep their trail (engine/ProvenanceRender.h).
// "Derive, then measure = measure the original": a project is rendered with a provenance recorder,
// the render is played by a second project, and the receipt of the second traces back to exactly
// the seconds of the original that the first one uses (clips, loops, reverse, a sampler note at
// another pitch, a latency effect on the route, two sources). Also: no sidecar for a render
// that reads no sample (and a stale one goes), the recorder's pass is sized to the song (the
// receipt pass keeps its 8,192 pairs), loops stay small in the sidecar, an over-full map keeps
// its ranges and never counts less, the project table keeps the trail when the sidecar is lost.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/engine/Chop.h"
#include "../../src/engine/ClipOps.h"
#include "../../src/engine/ClipRender.h"
#include "../../src/engine/ExportJob.h"
#include "../../src/engine/Freeze.h"
#include "../../src/engine/ProvenanceRender.h"
#include "../../src/engine/SampledInstrument.h"
#include "../../src/engine/SourceRender.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/SampleTap.h"
#include "track_receipt_projects.h"

// Allocation counter (the recorder's memory).
static std::atomic<size_t> g_allocBytes{0};
static std::atomic<bool> g_counting{false};
void* operator new(std::size_t n) {
  if (g_counting.load(std::memory_order_relaxed)) g_allocBytes.fetch_add(n, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (g_counting.load(std::memory_order_relaxed)) g_allocBytes.fetch_add(n, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

using namespace prj;

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

HashCache& hashes() {
  static HashCache h("");
  return h;
}

// The original's seconds the project uses (the receipt's own figure and ranges).
struct Fig {
  double seconds = -1;
  Ranges used;
};
Fig figure(const Song& s) {
  PassOptions o;
  o.sampleRate = kRate;
  o.hashes = &hashes();
  const Report r = build(measure(s, o), savedFromJson(s.trackReceipt), "test");
  Fig f;
  if (const SongRow* row = songOf(r, kSongA)) {
    f.seconds = row->seconds;
    for (const Timeline& t : row->timelines)
      for (const Range& x : t.used) f.used.push_back(x);
    f.used = unite(f.used, 0.002);
  }
  return f;
}
bool sameRanges(const Ranges& a, const Ranges& b, double tol) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::fabs(a[i].a - b[i].a) > tol || std::fabs(a[i].b - b[i].b) > tol) return false;
  return true;
}
std::string show(const Ranges& r) { return rangesText(r); }

// Renders the whole song with a recorder into `path` (32-bit WAV) and writes its sidecar.
OriginV2 renderTo(const Song& s, const std::string& path, RenderJob j = {}) {
  prov::Options po;
  po.hashes = &hashes();
  prov::Recorder rec(s, po);
  j.sampleRate = kRate;
  j.tapPass = rec.pass();
  const RenderResult r = renderAudio(s, j);
  writeWav(path, r.audio, kRate, 24);
  const OriginV2 o = rec.origin(static_cast<double>(r.audio.frames) / kRate);
  prov::write(path, o, &hashes());
  return o;
}
// A project that plays the whole of `file` once from the song start.
Song player(const std::string& file, double seconds) {
  Song s = base();
  const ObjectId c = audioChannel(s, file, "render");
  addClip(s, c, 0.0, seconds, 0.0);
  return s;
}
double lengthOf(const std::string& file) {
  SamplePtr sp = sampleCache().get(file);
  return sp ? sp->seconds() : 0.0;
}

// The figure of a file the writer made, played whole by a project of its own.
Fig figureOfFile(const std::string& file) { return figure(player(file, lengthOf(file))); }
bool sameFig(const Fig& got, const Fig& want, const std::string& what) {
  const bool ok = want.seconds > 0 && std::fabs(got.seconds - want.seconds) <= 0.05 && sameRanges(got.used, want.used, 0.012);
  if (!ok) std::printf("  %s: original %.3f s [%s], derived %.3f s [%s]\n", what.c_str(), want.seconds, show(want.used).c_str(), got.seconds, show(got.used).c_str());
  return ok;
}
void expectSame(const Song& original, const std::string& dir, const std::string& what, RenderJob j = {}) {
  const Fig want = figure(original);
  std::string name = what;
  std::replace(name.begin(), name.end(), ' ', '_');
  const std::string out = dir + "/" + name + ".wav";
  const OriginV2 o = renderTo(original, out, j);
  check(!o.maps.empty() && o.version == 2, "trail: " + what + ": the render has a version 2 origin");
  const Fig got = figure(player(out, lengthOf(out)));
  const bool ok = want.seconds > 0 && std::fabs(got.seconds - want.seconds) <= 0.05 && sameRanges(got.used, want.used, 0.012);
  if (!ok) std::printf("  %s: original %.3f s [%s], render traced %.3f s [%s]\n", what.c_str(), want.seconds, show(want.used).c_str(), got.seconds, show(got.used).c_str());
  if (!ok && std::getenv("K321_DEBUG")) {
    PassOptions po;
    po.sampleRate = kRate;
    po.hashes = &hashes();
    const Measurement m = measure(player(out, lengthOf(out)), po);
    for (const FileIn& f : m.files) std::printf("    file %s derived=%d chain=%zu trail=%zu seconds=%.3f\n", f.path.c_str(), f.derived, f.chain.size(), f.trail.size(), f.seconds);
    for (const Use& u : m.uses) std::printf("    use %s ranges=%s\n", u.file.c_str(), rangesText(u.ranges).c_str());
    const Report r = build(m, {}, "t");
    for (const FileRow& f : r.files) std::printf("    row %s derived=%d ticked=%d used=%.3f note=%s\n", f.name.c_str(), f.derived, f.ticked, f.usedSeconds, f.originNote.c_str());
  }
  check(ok, "trail: " + what + ": derive, then measure = measure the original");
}

void testDeriveThenMeasure(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master")), drums = writeFile(dir, nameA("Drums"));
  {  // clips of two parts
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    addClip(s, c, 1.0, 3.0, 0.0);
    addClip(s, c, 6.0, 7.5, 2.5);
    expectSame(s, dir, "two clips");
  }
  {  // a 2 s loop played 8 times
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    for (int i = 0; i < 8; ++i) addClip(s, c, 4.0, 6.0, 2.0 * i);
    expectSame(s, dir, "loop");
  }
  {  // a reversed clip
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    const ObjectId k = addClip(s, c, 2.0, 5.0, 0.5);
    s.clip(k)->reverse = true;
    expectSame(s, dir, "reversed clip");
  }
  {  // a sampler note an octave down (reads half as fast)
    Song s = base();
    const ObjectId c = addChannel(s, "gl.sampler", master, "smp");
    addNotes(s, c, {{0.0, 1.5}, {2.0, 1.0}}, 48, 2);
    RenderJob j;  // the sample plays on after the pattern: the render keeps its tail, as the receipt does
    j.tail = TailMode::Leave;
    j.maxTailSeconds = 10;
    expectSame(s, dir, "sampler an octave down", j);
  }
  {  // two stems of one song, one through a latency effect (plugin delay compensation)
    Song s = base();
    const ObjectId m = audioChannel(s, master, "m"), d = audioChannel(s, drums, "d");
    chan(s, d).mixerTrack = s.mixer[1].id;
    s.mixer[1].slots[0].plugin = defaultPluginState("gl.vphaser");
    addClip(s, m, 1.0, 2.0, 0.0, 0);
    addClip(s, d, 5.0, 7.0, 1.5, 1);
    expectSame(s, dir, "two stems, latency on one");
  }
  {  // what cannot be heard is not named: a muted channel, and a track left out by a solo
    for (int k = 0; k < 2; ++k) {
      Song s = base();
      const ObjectId m = audioChannel(s, master, "m"), d = audioChannel(s, drums, "d");
      chan(s, m).mixerTrack = s.mixer[1].id;
      chan(s, d).mixerTrack = s.mixer[2].id;
      addClip(s, m, 1.0, 2.0, 0.0, 0);
      addClip(s, d, 5.0, 7.0, 1.5, 1);
      if (k == 0) chan(s, d).muted = true;
      else s.mixer[1].solo = true;
      const std::string what = k == 0 ? "muted channel" : "solo";
      const std::string out = dir + "/silent_" + std::to_string(k) + ".wav";
      const OriginV2 o = renderTo(s, out);
      check(o.maps.size() == 1 && o.maps[0].sourceName == nameA("Master"), "trail: " + what + ": only what is heard is named");
      // The receipt measures a project without its solo (a listening state): a render made while
      // soloed holds only what was heard, as the project with the others muted.
      Song heard = s;
      chan(heard, d).muted = true;
      check(sameFig(figureOfFile(out), figure(heard), what), "trail: " + what + ": the render traces to what was heard");
    }
  }
  {  // a range render (the clip render's scope) starting later in the song
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    addClip(s, c, 1.0, 4.0, 2.0);
    RenderJob j;
    j.scope = RenderScope::Range;
    j.start = 2 * ticksPerSecond(s);
    j.end = 5 * ticksPerSecond(s);
    expectSame(s, dir, "range render", j);
  }
}

void testNoReads(const std::string& dir) {
  Song s = base();
  const ObjectId c = addChannel(s, "gl.synth", "", "synth");
  addNotes(s, c, {{0.0, 1.0}}, 60, 1);
  const std::string out = dir + "/synth.wav";
  writeFile(dir, "synth.wav", 1.0);
  receipt::Origin stale;
  stale.source = "/somewhere/else.wav", stale.kind = "render", stale.rangeKnown = false;
  writeOrigin(out, stale);
  prov::Recorder rec(s);
  expect(rec.pass() == nullptr, "trail: a song that plays no file binds no pass");
  const OriginV2 o = rec.origin(1.0);
  expect(o.maps.empty(), "trail: a synth-only render has no origin maps");
  expect(!prov::write(out, o, &hashes()) && !fs::exists(originPath(out)), "trail: no sidecar for a synth-only render, the stale one is gone");
}

// Every field of a pass's uses, exactly (hex floats), in the pass's own order or sorted.
std::string dumpUses(const tap::Pass& p, bool sorted) {
  std::vector<std::string> rows;
  for (const tap::Use& u : p.uses()) {
    char b[160];
    std::string r;
    std::snprintf(b, sizeof b, "f%d o%llu p%lld t%a-%a ov%d out%a j%lld pi%lld s%a,%a r%a,%a |", u.file, static_cast<unsigned long long>(u.owner),
                  static_cast<long long>(u.plays), u.tick0, u.tick1, u.overflow ? 1 : 0, u.outSeconds, static_cast<long long>(u.jumps),
                  static_cast<long long>(u.pitched), u.semisMin, u.semisMax, u.ratioMin, u.ratioMax);
    r += b;
    for (const auto& x : u.ranges) std::snprintf(b, sizeof b, " %a-%a", x.a, x.b), r += b;
    r += " |";
    for (const auto& g : u.segments) std::snprintf(b, sizeof b, " %a,%a:%a,%a", g.outA, g.outB, g.srcA, g.srcB), r += b;
    rows.push_back(r);
  }
  if (sorted) std::sort(rows.begin(), rows.end());
  std::string out;
  for (const auto& r : rows) out += r + "\n";
  return out;
}

// K-321 c (coordinator 12-18): sizing the pairs is additive. The default pass (the receipt's, 8,192
// pairs) gives the same bytes as one asked for 8,192, and a small pass (100, rounded to 128) the same
// uses in another slot order.
void testPairsIdentical(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master")), drums = writeFile(dir, nameA("Drums"));
  Song s = base();
  const ObjectId m = audioChannel(s, master, "m"), d = audioChannel(s, drums, "d");
  addClip(s, m, 1.0, 3.0, 0.0, 0);
  addClip(s, m, 4.0, 6.0, 2.5, 0);
  addClip(s, d, 0.5, 2.0, 1.0, 1);
  const ObjectId smp = addChannel(s, "gl.sampler", master, "smp");
  addNotes(s, smp, {{0.0, 1.5}, {2.0, 1.0}}, 48, 2);
  std::vector<tap::WatchFile> watch(2);
  watch[0].path = master, watch[0].seconds = lengthOf(master);
  watch[1].path = drums, watch[1].seconds = lengthOf(drums);
  std::string dumps[3];
  const int sizes[3] = {0, 8192, 100};
  for (int k = 0; k < 3; ++k) {
    tap::Pass::Options po;
    po.segments = true;
    if (sizes[k]) po.maxPairs = sizes[k];
    tap::Pass pass(watch, po);
    RenderJob j;
    j.sampleRate = kRate;
    j.tapPass = &pass;
    (void)renderAudio(s, j);
    dumps[k] = dumpUses(pass, k == 2);
    check(!pass.pairsFull(), "trail: pass " + std::to_string(sizes[k]) + " keeps every pair");
  }
  check(!dumps[0].empty() && dumps[0] == dumps[1], "trail: the default pass and an 8,192-pair pass give the same bytes");
  std::vector<std::string> a;
  {
    std::string x = dumps[0];
    size_t p = 0, q;
    while ((q = x.find('\n', p)) != std::string::npos) a.push_back(x.substr(p, q - p + 1)), p = q + 1;
    std::sort(a.begin(), a.end());
  }
  std::string sortedDefault;
  for (const auto& r : a) sortedDefault += r;
  check(sortedDefault == dumps[2], "trail: a 128-pair pass gives the same uses (another slot order)");
  if (std::getenv("K321_DUMP")) std::fputs(dumps[0].c_str(), stdout);
}

void testSizes(const std::string& dir) {
  expect(tap::Pass::Options{}.maxPairs == tap::Pass::kMaxPairs && tap::Pass::kMaxPairs == 8192, "trail: the receipt pass keeps 8,192 pairs");
  const std::string master = writeFile(dir, nameA("Master"));
  Song s = base();
  for (int i = 0; i < 200; ++i) {
    const ObjectId c = audioChannel(s, master, "c" + std::to_string(i));
    addClip(s, c, 1.0, 2.0, 0.25 * i, i % 8);
  }
  (void)sampleCache().get(master);
  g_allocBytes = 0;
  g_counting = true;
  {
    prov::Recorder rec(s);
    g_counting = false;
    check(rec.watched() == 1 && rec.pairs() <= 1024, "trail: a recorder sizes its pairs to the song (" + std::to_string(rec.pairs()) + ")");
  }
  g_counting = false;
  const double mb = static_cast<double>(g_allocBytes.load()) / (1024.0 * 1024.0);
  std::printf("  recorder on 200 channels: %.2f MB\n", mb);
  expect(mb <= 8.0, "trail: a recorder on a 200-channel song allocates at most 8 MB");
}

void testLoopsAndCap(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  {  // 2 s looped for 4 minutes: a small sidecar, still exact
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    for (int i = 0; i < 120; ++i) addClip(s, c, 1.0, 3.0, 2.0 * i);
    const std::string out = dir + "/long_loop.wav";
    const OriginV2 o = renderTo(s, out);
    const auto bytes = fs::file_size(originPath(out));
    check(o.complete && bytes <= 16 * 1024, "trail: a 4-minute loop's sidecar stays small (" + std::to_string(bytes) + " bytes)");
    const Fig got = figure(player(out, lengthOf(out)));
    expect(within(got.seconds, 2.0, 0.05), "trail: the looped render traces to 2.0 s");
  }
  {  // more segments than the cap: ranges only, never less than the exact figure
    Song s = base();
    const ObjectId c = audioChannel(s, master);
    for (int i = 0; i < 12; ++i) addClip(s, c, 0.5 * i, 0.5 * i + 0.25, 0.3 * i);
    const Fig exact = figure(s);
    prov::Options po;
    po.segmentsPerSource = 4;
    po.hashes = &hashes();
    prov::Recorder rec(s, po);
    RenderJob j;
    j.sampleRate = kRate;
    j.tapPass = rec.pass();
    const RenderResult r = renderAudio(s, j);
    const std::string out = dir + "/capped.wav";
    writeWav(out, r.audio, kRate, 24);
    const OriginV2 o = rec.origin(static_cast<double>(r.audio.frames) / kRate);
    prov::write(out, o, &hashes());
    expect(!o.complete && o.maps.size() == 1 && o.maps[0].segs.empty() && !o.maps[0].ranges.empty(), "trail: an over-full map keeps its ranges");
    const Fig got = figure(player(out, lengthOf(out)));
    expect(got.seconds >= exact.seconds - 1e-9, "trail: an incomplete map never counts less than the exact one");
  }
}

void testTable(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master"));
  Song s = base();
  const ObjectId c = audioChannel(s, master);
  addClip(s, c, 2.0, 4.0, 0.0);
  const std::string out = dir + "/tabled.wav";
  const OriginV2 o = renderTo(s, out);
  Song p = player(out, lengthOf(out));
  const std::string before = p.trackReceipt;
  prov::remember(p, out, o, &hashes());
  expect(p.trackReceipt != before && !savedFromJson(p.trackReceipt).origins.empty(), "trail: remember keeps the origin in the project's table");
  fs::remove(originPath(out));
  const Fig got = figure(p);
  if (std::getenv("K321_DEBUG")) {
    std::printf("    table: %s\n    got %.3f\n", p.trackReceipt.c_str(), got.seconds);
    PassOptions po;
    po.sampleRate = kRate;
    po.hashes = &hashes();
    const Measurement m = measure(p, po);
    for (const FileIn& f : m.files) std::printf("    file %s hash=%s derived=%d chain=%zu trail=%zu\n", f.path.c_str(), f.hash.c_str(), f.derived, f.chain.size(), f.trail.size());
    const Report r = build(m, savedFromJson(p.trackReceipt), "t");
    for (const FileRow& f : r.files) std::printf("    row %s ticked=%d used=%.3f note=%s song=%s\n", f.name.c_str(), f.ticked, f.usedSeconds, f.originNote.c_str(), f.song.c_str());
  }
  expect(within(got.seconds, 2.0, 0.05), "trail: without its sidecar, the render traces through the project's table");
  Song q = p;
  prov::remember(q, out, o, &hashes());
  expect(q.trackReceipt == p.trackReceipt, "trail: remembering the same origin again changes nothing");
}

void testSimplify() {
  std::vector<Seg> segs{{0, 1, 0, 1}, {1, 2, 1, 2}, {2.0005, 3, 2.0005, 3}, {3, 4, 8, 9}, {0.5, 1.5, 5, 4}};
  const std::vector<Seg> out = prov::simplify(segs);
  expect(out.size() == 3 && out[0][1] == 3 && out[2][2] == 8, "trail: simplify joins runs that continue each other, and nothing else");
}

// ---- the writers (C2a): each derived file traces back to what the original plays

bool v2(const std::string& file) {
  OriginV2 o;
  return readOriginV2(file, o) && o.version == 2 && !o.maps.empty();
}

void testWriters(const std::string& dir) {
  const std::string master = writeFile(dir, nameA("Master")), drums = writeFile(dir, nameA("Drums"));
  // Two audio clips (one reversed) on two tracks: what most writers render.
  const auto twoClips = [&](Song& s, ObjectId& k1, ObjectId& k2) {
    const ObjectId m = audioChannel(s, master, "m"), d = audioChannel(s, drums, "d");
    k1 = addClip(s, m, 1.0, 3.0, 0.0, 0);
    k2 = addClip(s, d, 5.0, 6.5, 1.0, 1);
    s.clip(k2)->reverse = true;
  };
  {  // render in place (K-250): the song after = the song before
    Song s = base();
    ObjectId k1, k2;
    twoClips(s, k1, k2);
    const Fig want = figure(s);
    const ObjectId nc = renderClipInPlace(s, k1, dir + "/inplace", kRate);
    const ObjectId nc2 = renderClipInPlace(s, k2, dir + "/inplace", kRate);
    expect(nc != kNoId && nc2 != kNoId, "writers: render in place made two clips");
    const Channel* ch = s.channel(s.clip(nc)->source);
    expect(ch && v2(ch->plugin.data), "writers: render in place writes a version 2 sidecar");
    check(sameFig(figure(s), want, "render in place"), "writers: render in place keeps the receipt's figure");
    expect(!savedFromJson(s.trackReceipt).origins.empty(), "writers: render in place keeps the trail in the project");
  }
  {  // consolidate (replace): the song after = the song before
    Song s = base();
    ObjectId k1, k2;
    twoClips(s, k1, k2);
    const Fig want = figure(s);
    const ObjectId nc = consolidateClips(s, {k1, k2}, dir + "/consolidate", kRate, true);
    expect(nc != kNoId && v2(s.channel(s.clip(nc)->source)->plugin.data), "writers: consolidate writes a version 2 sidecar");
    check(sameFig(figure(s), want, "consolidate"), "writers: consolidate keeps the receipt's figure");
  }
  {  // clips to files (K-251)
    Song s = base();
    ObjectId k1, k2;
    twoClips(s, k1, k2);
    std::string err;
    const std::vector<ClipFile> files = renderClipsToFiles(s, {k1}, dir + "/tofiles", kRate, 24, &err);
    Song only = s;
    only.playlist.erase(std::remove_if(only.playlist.begin(), only.playlist.end(), [&](const Clip& c) { return c.id != k1; }), only.playlist.end());
    expect(files.size() == 1 && v2(files[0].path), "writers: clips to files write a version 2 sidecar");
    check(!files.empty() && sameFig(figureOfFile(files[0].path), figure(only), "clips to files"), "writers: a clip's file traces to what the clip plays");
  }
  {  // consolidate a range (Chop): the range's reads
    Song s = base();
    ObjectId k1, k2;
    twoClips(s, k1, k2);
    const Tick tps = ticksPerSecond(s);
    const ObjectId nc = chop::consolidateRange(s, 0, 3 * tps, {0, 1}, dir + "/range", kRate, 5);
    expect(nc != kNoId && v2(s.channel(s.clip(nc)->source)->plugin.data), "writers: consolidate range writes a version 2 sidecar");
    Song cut = base();
    ObjectId c1, c2;
    twoClips(cut, c1, c2);
    cut.clip(c2)->length = 2 * tps;  // what of the drums clip lies inside the range: its first 2 s (reversed)
    if (nc != kNoId) check(sameFig(figureOfFile(s.channel(s.clip(nc)->source)->plugin.data), figure(cut), "consolidate range"), "writers: a consolidated range traces to the range's reads");
  }
  {  // offline stretch: an exact map of the window
    Song s = base();
    const ObjectId m = audioChannel(s, master, "m");
    const ObjectId k = addClip(s, m, 2.0, 4.0, 0.0);
    const std::string path = renderClipStretch(s, k, 1.5, 0.0, 0, dir + "/stretch");
    OriginV2 o;
    expect(!path.empty() && readOriginV2(path, o) && o.version == 2 && o.maps.size() == 1 && o.complete, "writers: an offline stretch writes an exact version 2 map");
    expect(!path.empty() && within(figureOfFile(path).seconds, 2.0, 0.05), "writers: the stretched file traces to the 2 s window");
  }
  {  // export (ExportJob): the mix and the split mixer tracks
    Song s = base();
    const ObjectId m = audioChannel(s, master, "m"), d = audioChannel(s, drums, "d");
    chan(s, m).mixerTrack = s.mixer[1].id;
    chan(s, d).mixerTrack = s.mixer[2].id;
    addClip(s, m, 1.0, 3.0, 0.0, 0);
    addClip(s, d, 5.0, 6.0, 2.5, 1);
    ExportSettings es;
    es.render.sampleRate = kRate;
    es.folder = dir + "/export";
    es.baseName = "mix";
    es.splitMixer = true;
    es.stemsIncludeMaster = true;
    const ExportOutcome out = runExport(s, es);
    std::string mix, stemM, stemD;
    for (const std::string& f : out.files) {
      const std::string n = fs::path(f).filename().string();
      if (n == "mix.wav") mix = f;
      else if (n.find("Insert 1") != std::string::npos || n.find(" 01 ") != std::string::npos) stemM = f;
      else if (n.find("Insert 2") != std::string::npos || n.find(" 02 ") != std::string::npos) stemD = f;
    }
    expect(!mix.empty() && v2(mix), "writers: the export's mix writes a version 2 sidecar");
    if (!mix.empty()) check(sameFig(figureOfFile(mix), figure(s), "export mix"), "writers: the exported mix traces to what the song plays");
    expect(!stemM.empty() && v2(stemM) && !stemD.empty() && v2(stemD), "writers: each split mixer track writes its own sidecar");
    if (!stemM.empty()) {
      OriginV2 o;
      readOriginV2(stemM, o);
      if (std::getenv("K321_DEBUG")) {
        std::printf("    stem %s:", stemM.c_str());
        for (const auto& mp : o.maps) std::printf(" [%s segs=%zu ranges=%s]", mp.sourceName.c_str(), mp.segs.size(), rangesText(mp.ranges).c_str());
        std::printf("\n");
        for (const auto& f : out.files) std::printf("    out %s\n", f.c_str());
      }
      expect(o.maps.size() == 1 && o.maps[0].sourceName == nameA("Master"), "writers: a mixer track's file names only what plays through it");
    }
  }
  {  // freeze: the frozen render traces like the channel it replaces
    Song s = base();
    const ObjectId m = audioChannel(s, master, "m");
    addClip(s, m, 1.0, 3.0, 0.5, 0);
    FreezeRecord rec;
    std::string err;
    const bool ok = freeze::render(s, freeze::channelUnit(m), kRate, dir + "/freeze", rec, &err);
    expect(ok && v2(rec.render.data), "writers: a freeze writes a version 2 sidecar");
    if (ok) check(sameFig(figureOfFile(rec.render.data), figure(s), "freeze"), "writers: the frozen file traces to what the channel plays");
  }
  {  // render to audio (K-254): a sampler's notes
    Song s = base();
    const ObjectId c = addChannel(s, "gl.sampler", master, "smp");
    const ObjectId pat = addNotes(s, c, {{0.0, 0.5}, {1.0, 0.5}}, 60, 1);
    srcrender::Options o = srcrender::defaultOptions(srcrender::channelSource(pat, c));
    o.sampleRate = kRate;
    o.tail = TailMode::Cut;
    o.oneShotTrim = false;
    const srcrender::Output out = srcrender::render(s, srcrender::channelSource(pat, c), o);
    std::string err;
    const std::string path = srcrender::writeRender(out, dir + "/source", &err);
    expect(!path.empty() && v2(path), "writers: render to audio writes a version 2 sidecar");
    expect(!out.origin.maps.empty() && out.origin.maps[0].sourceName == nameA("Master"), "writers: render to audio names the sample it plays");
  }
  {  // render to a sampled instrument: each take names the sample it plays
    Song s = base();
    const ObjectId c = addChannel(s, "gl.sampler", master, "smp");
    addNotes(s, c, {{0.0, 0.5}}, 60, 1);
    sampled::Options o;
    o.notes = {60, 72};
    o.sampleRate = kRate;
    const sampled::Result r = sampled::renderToSampler(s, c, o, dir + "/sampled");
    bool all = !r.takes.empty();
    for (const sampled::Take& t : r.takes) all = all && v2(t.file);
    expect(r.error.empty() && all, "writers: every sampled take writes a version 2 sidecar");
  }
}

}  // namespace

int main() {
  const std::string dir = (fs::temp_directory_path() / "gl_track_receipt_trail").generic_string();
  fs::remove_all(dir);
  fs::create_directories(dir);
  testSimplify();
  if (findPlugin("gl.sampler")) {
    testDeriveThenMeasure(dir + "/derive");
    testNoReads(dir + "/none");
    testSizes(dir + "/sizes");
    testPairsIdentical(dir + "/pairs");
    testLoopsAndCap(dir + "/loops");
    testTable(dir + "/table");
    testWriters(dir + "/writers");
  }
  fs::remove_all(dir);
  return finish();
}
