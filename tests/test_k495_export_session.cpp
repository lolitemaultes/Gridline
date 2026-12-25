// Gridline: K-495 (GitHub #96). A session like the reporter's action log, measured: a project with
// instruments on their own mixer tracks and effects, factory presets applied, solo and mute toggled
// many times, clips edited, undo x5, then range exports with soloed tracks (20 of them, as the
// log's 20 render calls), and a long session of the same churn before one more export.
// Every allocation of this program is counted (live and peak heap), so:
//  * a solo or mute toggle costs a small, fixed amount of undo memory, never a copy of the project;
//  * the undo history stays inside its budget whatever the churn;
//  * an export's peak heap is a small multiple of the audio it writes, and the live heap after an
//    export is where it was before (20 exports leave nothing behind);
//  * the soloed range export holds the soloed tracks only.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <new>
#include <random>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/MixerOps.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "core/Undo.h"
#include "engine/ExportJob.h"
#include "engine/Sample.h"

// ---- live and peak heap bytes: every allocation of this program counted ----
namespace {
std::atomic<std::size_t> gLive{0}, gPeak{0};
constexpr std::size_t kHead = 16;  // keeps the default new alignment
}  // namespace
void* operator new(std::size_t n) {
  unsigned char* p = static_cast<unsigned char*>(std::malloc(n + kHead));
  if (!p) throw std::bad_alloc();
  *reinterpret_cast<std::size_t*>(p) = n;
  const std::size_t now = gLive += n;
  std::size_t pk = gPeak.load(std::memory_order_relaxed);
  while (now > pk && !gPeak.compare_exchange_weak(pk, now, std::memory_order_relaxed)) {
  }
  return p + kHead;
}
void operator delete(void* q) noexcept {
  if (!q) return;
  unsigned char* p = static_cast<unsigned char*>(q) - kHead;
  gLive -= *reinterpret_cast<std::size_t*>(p);
  std::free(p);
}
void operator delete(void* q, std::size_t) noexcept { operator delete(q); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)
// The nothrow forms too: a sanitizer's own nothrow new (std::get_temporary_buffer) must not reach the
// counting delete above (it would read a header that is not there).

using namespace gl;
namespace fs = std::filesystem;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }
double mb(std::size_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }

struct Project {
  Song song;
  std::vector<ObjectId> channels, tracks;
};

// 8 instruments, each on its own mixer track with two effects, a 4-bar pattern each, 16 bars of clips.
Project makeProject() {
  Project p;
  Song& s = p.song;
  s = makeEmptySong();
  s.tempo = 128.0;
  const char* gens[] = {"gl.synth", "gl.synth", "gl.synth", "gl.synth", "gl.synth", "gl.synth", "gl.synth", "gl.synth"};
  const char* fx[] = {"gl.reverb", "gl.delay", "gl.eq", "gl.comp"};
  for (int i = 0; i < 8; ++i) {
    MixerTrack& m = s.mixer[static_cast<size_t>(i) + 1];  // the inserts the empty song has, routed to the master
    for (int k = 0; k < 2; ++k)
      if (findPlugin(fx[(i + k) % 4])) m.slots[static_cast<size_t>(k)].plugin = defaultPluginState(fx[(i + k) % 4]);
    p.tracks.push_back(m.id);
    Channel c;
    c.id = s.allocateId();
    c.name = "Synth " + std::to_string(i + 1);
    c.plugin = defaultPluginState(gens[i]);
    c.mixerTrack = m.id;
    s.channels.push_back(c);
    p.channels.push_back(c.id);
  }
  Pattern& pat = s.patterns[0];
  pat.bars = 4;
  for (size_t i = 0; i < p.channels.size(); ++i)
    for (int b = 0; b < 16; ++b) pat.notes[p.channels[i]].push_back(Note(static_cast<Tick>(b) * s.ppq, s.ppq / 2, 48 + static_cast<int>(i) * 3 + b % 5, 100));
  for (int bar = 0; bar < 16; bar += 4) {
    Clip c;
    c.id = s.allocateId();
    c.pattern = pat.id;
    c.track = 0;
    c.start = static_cast<Tick>(bar) * 4 * s.ppq;
    s.playlist.push_back(c);
  }
  return p;
}

// One round of the action log: presets, solo / mute churn, clip edits, undo x5.
void churn(Document& d, const Project& p, std::mt19937& rng, int toggles) {
  auto pick = [&](size_t n) { return static_cast<size_t>(rng() % static_cast<unsigned>(n)); };
  for (size_t i = 0; i < p.channels.size(); ++i) {
    const Channel* c = d.song().channel(p.channels[i]);
    const PluginInfo* info = c ? findPlugin(c->plugin.type) : nullptr;
    if (!info || info->presets.empty()) continue;
    const auto& pr = info->presets[pick(info->presets.size())];
    d.editChannel(p.channels[i], "load preset", [&](Channel& ch) {
      ch.plugin = defaultPluginState(ch.plugin.type);
      for (const auto& v : pr.values)
        if (v.first >= 0 && static_cast<size_t>(v.first) < ch.plugin.params.size()) ch.plugin.params[static_cast<size_t>(v.first)] = v.second;
    });
  }
  for (int t = 0; t < toggles; ++t) {
    const ObjectId tr = p.tracks[pick(p.tracks.size())];
    if (t % 2) mixops::toggleSolo(d, tr);
    else mixops::toggleMute(d, tr);
  }
  const auto& pl = d.song().playlist;
  if (!pl.empty()) {
    const Clip& k = pl[pick(pl.size())];
    d.moveClip(k.id, k.track, k.start + d.song().ppq);
    d.moveClip(k.id, k.track, k.start);
  }
  for (int u = 0; u < 5; ++u) d.undo();
}

// Solos tracks 1 and 3 (exactly those), nothing muted.
void soloTwo(Document& d, const Project& p) {
  for (size_t i = 0; i < p.tracks.size(); ++i) {
    const MixerTrack* m = d.song().mixerTrack(p.tracks[i]);
    const bool want = i == 1 || i == 3;
    if (m && m->solo != want) mixops::toggleSolo(d, p.tracks[i]);
    if (m && m->muted) mixops::toggleMute(d, p.tracks[i]);
  }
}

ExportSettings rangeExport(const Song& s, const std::string& folder, const std::string& name) {
  ExportSettings e;
  e.render.sampleRate = 44100;
  e.render.scope = RenderScope::Range;
  // ~15 s at 128 BPM: 8 bars of 4 beats (8 * 4 * 60 / 128 = 15 s)
  e.render.start = 0;
  e.render.end = static_cast<Tick>(8 * 4) * s.ppq;
  e.render.tail = TailMode::Cut;
  e.formats = {ExportFormat::Wav};
  e.wavBits = 24;
  e.folder = folder;
  e.baseName = name;
  return e;
}

void testSessionAndExports(const std::string& dir) {
  Project p = makeProject();
  Document d(p.song);
  std::mt19937 rng(96u);
  const UndoStack& h = d.history();

  // The undo cost of a solo / mute toggle: a few hundred bytes, not a copy of the song.
  {
    Document probe(p.song);
    probe.setMaxUndoLevels(UndoStack::kMaxLevels);
    probe.setMaxUndoBytes(size_t{1} << 40);
    const std::size_t before = gLive.load();
    const int kToggles = 400;
    for (int t = 0; t < kToggles; ++t) {
      const ObjectId tr = p.tracks[static_cast<size_t>(t) % p.tracks.size()];
      if (t % 2) mixops::toggleSolo(probe, tr);
      else mixops::toggleMute(probe, tr);
    }
    const std::size_t now = gLive.load();
    const double per = static_cast<double>(now > before ? now - before : 0) / kToggles;
    std::printf("# undo memory per solo / mute toggle: %.0f bytes (%zu steps kept, history says %.2f MB)\n", per, probe.history().size(),
                mb(probe.history().bytes()));
    check(per < 64.0 * 1024.0, "a solo or mute toggle costs under 64 KB of undo memory");
  }

  // The action log, a few rounds, then 20 range exports with two tracks soloed.
  for (int round = 0; round < 4; ++round) churn(d, p, rng, 60);
  soloTwo(d, p);
  std::printf("# after the action log: %zu undo steps, history %.2f MB, live heap %.2f MB\n", h.size(), mb(h.bytes()), mb(gLive.load()));
  check(h.bytes() <= UndoStack::kDefaultMaxBytes, "the history stays inside its budget");

  const double audioMb = 15.0 * 44100 * 2 * 4 / (1024.0 * 1024.0);  // the rendered float stereo buffer
  std::size_t firstLive = 0;
  double worstPeak = 0, worstGrowth = 0;
  Sample soloed;
  for (int i = 0; i < 20; ++i) {
    const Song snap = d.song();  // the export works on a copy, as the dialog's worker does
    const std::size_t live0 = gLive.load();
    gPeak.store(live0);
    const ExportOutcome o = runExport(snap, rangeExport(snap, dir, "solo " + std::to_string(i)));
    const std::size_t peak = gPeak.load(), live1 = gLive.load();
    worstPeak = std::max(worstPeak, mb(peak - live0));
    if (i == 1) firstLive = live0;  // (after the first export the test keeps its decoded copy)
    if (i >= 1) worstGrowth = std::max(worstGrowth, mb(live1 > firstLive ? live1 - firstLive : 0));
    check(o.errors.empty() && o.files.size() == 1, "the soloed range export writes its file");
    if (i == 0) {
      std::printf("# first export: %lld frames (%.2f s), peak %.2f MB over the %.2f MB before it\n", static_cast<long long>(o.frames),
                  static_cast<double>(o.frames) / 44100.0, mb(peak - live0), mb(live0));
      check(std::fabs(static_cast<double>(o.frames) / 44100.0 - 15.0) < 0.05, "the range is 15 s long");
      if (!o.files.empty())
        if (SamplePtr sp = loadSample(o.files[0])) soloed = *sp;
    }
    if (i == 0) std::printf("# export WAV size: %.2f MB\n", o.files.empty() ? 0.0 : mb(static_cast<std::size_t>(fs::file_size(o.files[0]))));
  }
  std::printf("# 20 exports: worst peak over the start %.2f MB (audio %.2f MB), live heap grew %.3f MB over exports 2-20\n", worstPeak, audioMb,
              worstGrowth);
  check(worstPeak < audioMb * 8 + 96, "an export's peak heap is its audio times a few plus the engine's fixed buffers");
  check(worstGrowth < 1.0, "20 exports leave nothing behind");

  // The soloed export holds the soloed tracks only: the same range with only those two channels.
  {
    Song only = d.song();
    for (auto& m : only.mixer) m.solo = false;
    for (size_t i = 0; i < p.tracks.size(); ++i)
      if (i != 1 && i != 3)
        if (MixerTrack* m = only.mixerTrack(p.tracks[i])) m->muted = true;
    const ExportOutcome o = runExport(only, rangeExport(only, dir, "muted others"));
    const SamplePtr sp = o.files.empty() ? nullptr : loadSample(o.files[0]);
    const bool ok = sp && sp->frames() == soloed.frames();
    float diff = 0, peak = 0;
    if (ok)
      for (size_t k = 0; k < soloed.frames(); ++k) {
        diff = std::max({diff, std::fabs(sp->left[k] - soloed.left[k]), std::fabs(sp->right[k] - soloed.right[k])});
        peak = std::max(peak, std::fabs(soloed.left[k]));
      }
    std::printf("# soloed vs others muted: max diff %.6f, peak %.4f\n", static_cast<double>(diff), static_cast<double>(peak));
    check(ok && peak > 0.01f && diff < 2e-4f, "the soloed export is the soloed tracks");
  }

  // The long session: many more rounds of the same churn, then one more export.
  const std::size_t liveBefore = gLive.load();
  for (int round = 0; round < 60; ++round) churn(d, p, rng, 60);
  soloTwo(d, p);
  const std::size_t liveAfter = gLive.load();
  std::printf("# long session: %zu undo steps kept (limit %zu), history %.2f MB, live heap %.2f MB -> %.2f MB\n", h.size(), h.maxLevels(), mb(h.bytes()),
              mb(liveBefore), mb(liveAfter));
  check(h.size() <= h.maxLevels(), "the history keeps its level limit");
  check(mb(liveAfter > liveBefore ? liveAfter - liveBefore : 0) < 16.0, "a long session of churn does not grow the heap");
  {
    const Song snap = d.song();
    const std::size_t live0 = gLive.load();
    gPeak.store(live0);
    const ExportOutcome o = runExport(snap, rangeExport(snap, dir, "long session"));
    std::printf("# export after the long session: peak %.2f MB over the start\n", mb(gPeak.load() - live0));
    check(o.errors.empty() && o.files.size() == 1, "the export after a long session writes its file");
    check(mb(gPeak.load() - live0) < audioMb * 8 + 96, "and its peak heap is the same");
  }
  std::printf("# process peak resident memory: %.1f MB\n", platform::peakRssMb());
}

}  // namespace

int main() {
  const fs::path dir = fs::path(test::hermeticTestEnv("k495")) / "export";
  std::error_code ec;
  fs::create_directories(dir, ec);
  testSessionAndExports(dir.string());
  return finish();
}
