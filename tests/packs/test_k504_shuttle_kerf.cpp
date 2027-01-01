// Gridline — K-504 (GitHub #49): Shuttle follows Kerf.
//   1. The pattern: Shuttle's follow slot (volume slot 36) opens on the exact tick of every Kerf
//      region start (the tick Kerf's "Write the regions to the piano roll" gives it) and is as long
//      as Kerf's loop in bars; manual markers, even slices, Fit tempo on and off.
//   2. Render: a constant input through Shuttle (both engines, started at bar 1 and mid-song, two
//      block sizes): the gate opens on the region onsets, within 2 ms (its attack smoothing).
//   3. The project: Send to Shuttle is one undo step (a new Shuttle on Kerf's mixer track, or one
//      that is there); undo restores the song exactly; following folds into the step that changed
//      Kerf; a tempo change keeps the gates on the onsets; off keeps the last pattern.
//   4. Old projects: states without the link load with it off and play bit-identical to the engine
//      before K-504 (output hashes recorded from that build); load-save-load is stable; short and
//      old parameter vectors normalize.
//   5. Silence in gives silence out; extreme parameters give finite output; the audio thread does
//      not allocate while the pattern changes under it.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../../src/core/AudioBuffer.h"
#include "../../src/core/Document.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/KerfMarks.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/ShuttleKerf.h"
#include "../../src/engine/TimeGateSlots.h"
#include "../Check.h"

// ---- allocations made on the audio thread (counted while tAudio is set on that thread) ----
namespace {
thread_local bool tAudio = false;
std::atomic<long> gAudioAllocs{0};
}  // namespace
void* operator new(size_t n) {
  if (tAudio) gAudioAllocs.fetch_add(1);
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void* operator new[](size_t n) {
  if (tAudio) gAudioAllocs.fetch_add(1);
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace sk = gl::shuttlekerf;
namespace fs = std::filesystem;

namespace {

void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

constexpr double kOutSr = 48000;
constexpr double kLoopRate = 44100;
constexpr int64_t kLoopFrames = 176400;  // 4 s: 2 bars at 120 BPM
std::string gLoop;

// A 4 s loop (a click every 1/8 beat at 120 BPM over a quiet tone), written once.
void writeLoop() {
  const fs::path dir = fs::temp_directory_path() / ("gl_k504_" + std::to_string(static_cast<long long>(std::rand())));
  fs::create_directories(dir);
  gLoop = (dir / "Break 120.wav").string();
  AudioBuffer b(2, static_cast<size_t>(kLoopFrames));
  for (size_t i = 0; i < b.frames; ++i) {
    const double t = static_cast<double>(i) / kLoopRate;
    const double ph = std::fmod(t, 0.0625);
    const float v = static_cast<float>(0.05 * std::sin(2 * 3.14159265358979 * 220 * t) + (ph < 0.004 ? 0.6 * (1 - ph / 0.004) : 0.0));
    b.data[i] = v, b.data[b.frames + i] = v;
  }
  writeWavFile(gLoop, b, static_cast<int>(kLoopRate), 24);
}

PluginState kerfState(const std::vector<float>& markers, bool fit, float loopBeats = 8) {
  PluginState st = defaultPluginState("gl.slicer");
  st.data = gLoop;
  st.params[pp::SlMode] = static_cast<float>(pp::SlModeManual);
  for (int k = 0; k < pp::kMaxSlices; ++k) st.params[static_cast<size_t>(pp::slMarker(k))] = k < static_cast<int>(markers.size()) ? markers[static_cast<size_t>(k)] : -1.f;
  st.params[pp::SlFitTempo] = fit ? 1.f : 0.f;
  st.params[pp::SlLoopBeats] = loopBeats;
  return st;
}

// The tick Kerf's "Write the regions to the piano roll" gives a region start (its editor's law).
Tick lawTick(double marker, bool fit, double loopBeats, double tempo, int ppq) {
  const double f = static_cast<double>(std::llround(marker * static_cast<double>(kLoopFrames)));
  const double bpf = fit ? loopBeats / static_cast<double>(kLoopFrames) : tempo / 60.0 / kLoopRate;
  return static_cast<Tick>(std::llround(f * bpf * ppq));
}

// Shuttle's output for a constant input of 1 (left channel), `frames` long from song tick `startTick`.
std::vector<float> render(const PluginState& st, double tempo, int ppq, double startTick, int frames, int block, float in = 1.f,
                          bool countAllocs = false, const PluginState* swapTo = nullptr) {
  auto fx = createEffect("gl.timegate");
  std::vector<float> out;
  out.reserve(static_cast<size_t>(frames));
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  ProcessContext ctx;
  ctx.sampleRate = kOutSr, ctx.tempo = tempo, ctx.ppq = ppq, ctx.playing = true, ctx.offline = true;
  const double tpf = tempo / 60.0 * ppq / kOutSr;
  int done = 0;
  while (done < frames) {
    const int n = std::min(block, frames - done);
    std::fill(L.begin(), L.end(), in), std::fill(R.begin(), R.end(), in);
    ctx.tick = startTick + done * tpf;
    ctx.jumped = done == 0;
    const PluginState& use = swapTo && done >= frames / 2 ? *swapTo : st;
    tAudio = countAllocs && done > 0;  // the first block sizes the history (sample-rate change)
    fx->process(use, ctx, L.data(), R.data(), n);
    tAudio = false;
    out.insert(out.end(), L.begin(), L.begin() + n);
    done += n;
  }
  return out;
}

// Rising crossings of 0.5 after the gain was below 0.1 (frames).
std::vector<int> onsets(const std::vector<float>& g) {
  std::vector<int> o;
  bool closed = false;
  for (size_t i = 0; i < g.size(); ++i) {
    if (g[i] < 0.1f) closed = true;
    if (closed && g[i] >= 0.5f) o.push_back(static_cast<int>(i)), closed = false;
  }
  return o;
}

// Expected onsets (frames from the render start) of a pattern over `frames`.
std::vector<double> expectedOnsets(const sk::KerfLoop& k, double tempo, double startTick, int frames) {
  std::vector<double> e;
  const double tpf = tempo / 60.0 * k.ppq / kOutSr;
  for (Tick rep = 0; rep * k.lengthTicks < startTick + frames * tpf + k.lengthTicks; ++rep)
    for (Tick t : k.starts) {
      const double f = (static_cast<double>(rep * k.lengthTicks + t) - startTick) / tpf;
      if (f >= 16 && f < frames - 64) e.push_back(f);
    }
  return e;
}

bool onsetsMatch(const std::vector<int>& got, const std::vector<double>& want, double tolFrames, double* worst) {
  *worst = 0;
  std::vector<int> g;
  for (int x : got)
    if (x >= 16) g.push_back(x);
  if (g.size() != want.size()) return false;
  for (size_t i = 0; i < g.size(); ++i) *worst = std::max(*worst, std::fabs(g[i] - want[i]));
  return *worst <= tolFrames;
}

uint64_t hashOf(const std::vector<float>& v) {
  uint64_t h = 1469598103934665603ull;
  for (float f : v) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    for (int b = 0; b < 4; ++b) h = (h ^ ((u >> (8 * b)) & 0xFF)) * 1099511628211ull;
  }
  return h;
}

const PluginState* shuttleAt(const Song& s, ObjectId track, int slot) {
  const MixerTrack* m = s.mixerTrack(track);
  if (!m || slot < 0 || static_cast<size_t>(slot) >= m->slots.size()) return nullptr;
  return &m->slots[static_cast<size_t>(slot)].plugin;
}

// ---------------------------------------------------------------- 1. the pattern
void testPattern() {
  const std::vector<float> marks = {0.f, 0.1f, 0.27f, 0.5f, 0.66f, 0.9f};
  for (int fit = 1; fit >= 0; --fit) {
    const PluginState ks = kerfState(marks, fit != 0);
    const int ppq = 96;
    const double tempo = 120;
    const sk::KerfLoop k = sk::kerfLoop(ks, tempo, ppq, true);
    char nm[64];
    std::snprintf(nm, sizeof nm, "pattern (fit %s)", fit ? "on" : "off");
    const std::string N = nm;
    expect(k.ok && !k.pending, N + ": Kerf's loop is read");
    expect(k.bars == 2 && k.lengthTicks == 2 * 4 * ppq, N + ": the pattern is the loop's 2 bars");
    bool exact = k.starts.size() == marks.size();
    for (size_t i = 0; exact && i < marks.size(); ++i) exact = k.starts[i] == lawTick(marks[i], fit != 0, 8, tempo, ppq);
    expect(exact, N + ": every region start on the tick Kerf writes it at");
    const tg::Slot s = sk::followPattern(k, 0.5, "Kerf: Break");
    expect(std::fabs(static_cast<double>(s.len) * ppq - static_cast<double>(k.lengthTicks)) < 1e-6, N + ": the slot is the pattern's length");
    expect(s.pos == tg::PosSlot, N + ": locked to its own length");
    bool opens = true, points = true;
    for (size_t i = 0; i < k.starts.size(); ++i) {
      const double b = static_cast<double>(k.starts[i]) / ppq;
      opens = opens && s.eval(b + 0.25 / ppq) > 0.999 && (k.starts[i] == 0 || s.eval(b - 0.25 / ppq) < 1e-6);
      bool hit = false;
      for (int p = 0; p < s.env.n; ++p) hit = hit || (std::fabs(s.env.x[p] * ppq - static_cast<double>(k.starts[i])) < 1e-6 && s.env.y[p] == 1.f);
      points = points && hit;
    }
    expect(points, N + ": a point opens the gate on each region's exact tick");
    expect(opens, N + ": closed just before each region, open just after");
    // through the slot text (what the audio thread reads)
    PluginState sh = defaultPluginState("gl.timegate"), out;
    sk::applyFollow(sh, k, "Break", out, true);
    auto bank = std::make_unique<tg::Bank>();
    tg::factory(*bank);
    tg::parse(out.data.c_str(), *bank);
    const tg::Slot& r = bank->vol[sk::kFollowSlot - 1];
    bool same = r.env.n == s.env.n && std::fabs(r.len - s.len) < 1e-6 && r.pos == tg::PosSlot;
    for (int p = 0; same && p < r.env.n; ++p) same = std::llround(r.env.x[p] * ppq) == std::llround(s.env.x[p] * ppq) && std::fabs(r.env.x[p] * ppq - std::round(r.env.x[p] * ppq)) < 1e-4;
    expect(same, N + ": the slot text keeps the ticks exactly");
    expect(static_cast<int>(out.params[pp::TgVolSlot]) == sk::kFollowSlot, N + ": switching on selects slot 36");
  }
  {  // even slices (computed slicing): 8 regions on the eighths of the bar
    PluginState ks = kerfState({}, true, 8);
    ks.params[pp::SlMode] = 2;  // 8 even slices
    const sk::KerfLoop k = sk::kerfLoop(ks, 120, 96, true);
    bool even = k.ok && k.starts.size() == 8;
    for (size_t i = 0; even && i < 8; ++i) even = k.starts[i] == static_cast<Tick>(i) * 96;
    expect(even, "pattern: 8 even slices open on every beat of the 2 bars");
  }
  {  // a 1-bar loop at Fit tempo
    const sk::KerfLoop k = sk::kerfLoop(kerfState({0.f, 0.5f}, true, 4), 120, 96, true);
    expect(k.ok && k.bars == 1 && k.lengthTicks == 384 && k.starts.size() == 2 && k.starts[1] == 192, "pattern: a 1-bar loop gives a 1-bar pattern");
  }
  {  // nothing to follow
    PluginState none = defaultPluginState("gl.slicer");
    expect(!sk::kerfLoop(none, 120, 96, true).ok, "pattern: a Kerf without a loop gives none");
  }
}

// ---------------------------------------------------------------- 2. render
void testRender() {
  const std::vector<float> marks = {0.f, 0.1f, 0.27f, 0.5f, 0.66f, 0.9f};
  const sk::KerfLoop k = sk::kerfLoop(kerfState(marks, true), 120, 96, true);
  PluginState sh = defaultPluginState("gl.timegate"), st;
  sh.params[pp::TgFollowKerf] = 1;
  sk::applyFollow(sh, k, "Break", st, true);
  const double tol = 0.002 * kOutSr;  // 2 ms: the gate's attack smoothing
  for (int model = 0; model <= 1; ++model)
    for (double start : {0.0, 3.0 * 384})  // bar 1, and bar 4 (the pattern's second bar)
      for (int block : {256, 61}) {
        PluginState s = st;
        s.params[pp::TgModel] = static_cast<float>(model);
        // The legacy engine's volume follower: its shortest attack (the 2 ms default alone puts the
        // 0.5 crossing 2.4 ms late); the reference engine's attack is 0 by default.
        if (model == 0) s.params[pp::TgVolAttack] = 0.0001f;
        const int frames = static_cast<int>(kOutSr * 9);
        const std::vector<float> g = render(s, 120, 96, start, frames, block);
        double worst = 0;
        const auto want = expectedOnsets(k, 120, start, frames);
        char nm[128];
        std::snprintf(nm, sizeof nm, "render (%s engine, from tick %.0f, blocks of %d): %zu gates open on the region onsets", model ? "reference" : "legacy",
                      start, block, want.size());
        const bool ok = onsetsMatch(onsets(g), want, tol, &worst);
        expect(ok && want.size() >= 12, nm);
        if (!ok) std::printf("#   got %zu onsets, want %zu, worst %.1f frames\n", onsets(g).size(), want.size(), worst);
      }
}

// ---------------------------------------------------------------- 3. the project
void testProject() {
  Document d;
  d.reset(makeEmptySong());
  d.addChannel("Keys", "gl.synth");
  const ObjectId kerf = d.addChannel("Break", "gl.slicer");
  const ObjectId track = d.song().mixer.size() > 3 ? d.song().mixer[3].id : kNoId;
  d.editChannel(kerf, "set", [&](Channel& c) {
    c.plugin = kerfState({0.f, 0.25f, 0.5f, 0.75f}, true);
    c.mixerTrack = track;
  });
  const Song before = d.song();
  const size_t h0 = d.history().size();
  std::string why;
  const int slot = sk::sendToShuttle(d, kerf, kNoId, -1, true, &why);
  expect(slot == 0, "send: a new Shuttle in the first free slot of Kerf's mixer track");
  expect(d.history().size() == h0 + 1, "send: one undo step");
  const PluginState* sh = shuttleAt(d.song(), track, slot);
  expect(sh && sh->type == "gl.timegate" && sh->params[pp::TgFollowKerf] >= 0.5f && sk::kerfOf(*sh) == kerf &&
             static_cast<int>(sh->params[pp::TgVolSlot]) == sk::kFollowSlot,
         "send: it follows that Kerf, volume slot 36 playing");
  const Song after = d.song();
  expect(d.song().channel(kerf)->plugin == before.channel(kerf)->plugin, "send: Kerf is untouched");
  d.undo();
  expect(d.song() == before, "send: one undo restores the song exactly");
  d.redo();
  expect(d.song() == after, "send: redo brings it back");

  // following: a moved Kerf marker moves the gate, in the same step
  auto refresh = [&] {
    sk::RefreshResult r;
    d.amendStep(d.history().stateSerial(), [&] { r = sk::refreshAll(d, true); });
    return r;
  };
  expect(refresh().changed == 0, "follow: nothing to do while Kerf is as it was");
  const size_t h1 = d.history().size();
  const Song s1 = d.song();
  d.setParam(channelPluginParam(kerf, pp::slMarker(2)), 0.625, false);
  expect(refresh().changed == 1, "follow: a moved region moves the pattern");
  expect(d.history().size() == h1 + 1, "follow: the Kerf edit and the pattern are one undo step");
  {
    const sk::KerfLoop k = sk::kerfLoop(d.song().channel(kerf)->plugin, 120, 96, true);
    expect(k.starts.size() == 4 && k.starts[2] == lawTick(0.625, true, 8, 120, 96), "follow: the region's new tick");
    auto bank = std::make_unique<tg::Bank>();
    tg::factory(*bank);
    tg::parse(shuttleAt(d.song(), track, slot)->data.c_str(), *bank);
    const double b = static_cast<double>(k.starts[2]) / 96;
    expect(bank->vol[35].eval(b + 0.25 / 96) > 0.999 && bank->vol[35].eval(b - 0.25 / 96) < 1e-6, "follow: the gate opens there now");
  }
  d.undo();
  expect(d.song() == s1, "follow: one undo takes Kerf and the pattern back together");
  d.redo();

  // Fit tempo off: a tempo change moves the ticks (the loop plays at its own speed) and keeps the onsets
  d.setParam(channelPluginParam(kerf, pp::SlFitTempo), 0, false);
  refresh();
  d.setParam(songParam(SongParam::Tempo), 100, false);
  expect(refresh().changed == 1, "tempo: a tempo change rewrites the pattern");
  {
    const PluginState kp = d.song().channel(kerf)->plugin;
    const sk::KerfLoop k = sk::kerfLoop(kp, 100, 96, true);
    bool law = k.ok && k.starts.size() == 4;
    const float m[4] = {0.f, 0.25f, 0.625f, 0.75f};
    for (size_t i = 0; law && i < 4; ++i) law = k.starts[i] == lawTick(m[i], false, 8, 100, 96);
    expect(law, "tempo: the regions on Kerf's ticks at the new tempo");
    // in a render at 100 BPM the gates open where Kerf's regions sound (their seconds in the loop)
    const PluginState shs = *shuttleAt(d.song(), track, slot);
    const int frames = static_cast<int>(kOutSr * 4);
    const std::vector<int> got = onsets(render(shs, 100, 96, 0, frames, 128));
    const double halfTick = 0.5 / (100.0 / 60.0 * 96) * kOutSr;
    bool aligned = true;
    int n = 0;
    for (float mk : m) {
      const double want = std::llround(mk * kLoopFrames) / kLoopRate * kOutSr;  // seconds in the loop
      if (want < 16) continue;
      bool hit = false;
      for (int x : got) hit = hit || std::fabs(x - want) <= halfTick + 0.002 * kOutSr;
      aligned = aligned && hit;
      ++n;
    }
    expect(aligned && n == 3, "tempo: gates open on the regions' onsets (within half a tick + 2 ms)");
  }

  // off: the link stops, the last points stay
  const ObjectId tr = track;
  d.setParam(slotParam(tr, slot, pp::TgFollowKerf), 0, false);
  refresh();
  const std::string kept = shuttleAt(d.song(), track, slot)->data;
  d.setParam(channelPluginParam(kerf, pp::slMarker(1)), 0.4, false);
  expect(refresh().changed == 0 && shuttleAt(d.song(), track, slot)->data == kept, "off: Kerf changes, the last pattern stays");

  // fill a Shuttle that is there (another track): one step, it follows, its other settings stay
  const ObjectId t2 = d.song().mixer[5].id;
  PluginState other = defaultPluginState("gl.timegate");
  other.params[pp::TgTimeSlot] = 3;
  other.params[pp::TgMix] = 0.7f;
  d.editMixerTrack(t2, "add", [&](MixerTrack& m) { m.slots[2].plugin = other; });
  const Song s2 = d.song();
  const size_t h2 = d.history().position();
  expect(sk::sendToShuttle(d, kerf, t2, 2, true, &why) == 2 && d.history().position() == h2 + 1, "fill: the Shuttle that is there, one step");
  const PluginState* f = shuttleAt(d.song(), t2, 2);
  expect(f && f->params[pp::TgFollowKerf] >= 0.5f && sk::kerfOf(*f) == kerf && f->params[pp::TgTimeSlot] == 3.f && f->params[pp::TgMix] == 0.7f,
         "fill: it follows, its own settings stay");
  d.undo();
  expect(d.song() == s2, "fill: undo restores it exactly");
  const size_t at = d.history().position();
  const Song s3 = d.song();
  expect(sk::sendToShuttle(d, kerf, t2, 3, true, &why) < 0 && d.history().position() == at && d.song() == s3,
         "fill: an empty slot is refused, nothing changes");
  expect(sk::sendToShuttle(d, d.song().channels[0].id, kNoId, -1, true, &why) < 0, "send: only from a Kerf channel");

  // K-525: a track whose ten slots are full grows (up to 50): the new Shuttle goes in slot 11
  d.editChannel(kerf, "route", [&](Channel& c) { c.mixerTrack = t2; });
  d.editMixerTrack(t2, "fill", [&](MixerTrack& m) {
    for (auto& es : m.slots)
      if (es.plugin.empty()) es.plugin = other;
  });
  const size_t n0 = d.song().mixerTrack(t2)->slots.size();
  const Song s4 = d.song();
  const int grown = sk::sendToShuttle(d, kerf, kNoId, -1, true, &why);
  expect(grown == static_cast<int>(n0) && d.song().mixerTrack(t2)->slots.size() == n0 + 1,
         "send: a full track of ten grows, the Shuttle in slot 11");
  const PluginState* g = grown >= 0 ? shuttleAt(d.song(), t2, grown) : nullptr;
  expect(g && sk::kerfOf(*g) == kerf, "send: the grown slot's Shuttle follows that Kerf");
  d.undo();
  expect(d.song() == s4, "send: undo takes the grown slot away again");
}

// ---------------------------------------------------------------- 4. old projects
// A Shuttle state from before K-504 (TgCount was TgSmooth + 23), with an edited 16-beat volume slot
// whose last point lies past its end (FL imports keep such points) and an edited time slot.
PluginState oldShuttle(int model) {
  PluginState s = defaultPluginState("gl.timegate");
  s.params.resize(static_cast<size_t>(pp::TgFollowKerf));
  s.params[pp::TgModel] = static_cast<float>(model);
  s.params[pp::TgVolSlot] = 5, s.params[pp::TgTimeSlot] = 18;
  s.data =
      "GB2\nV5 16 Old swell|0,0,0,0 3.5,1,0.3,0 8,0.2,0,2 12,1,-0.4,10 20,0,0,0|@-1,5,0,0,0,0\n"
      "T18 8 Old stutter|0,1,0,0 2,0.75,0,2 4,1,0,2 6,0.5,0.4,0 8,1,0,0|@-1,4,0,0,0,0\n";
  return s;
}
// What the engine before K-504 gave for these renders (gridline_test_k504_shuttle_kerf --print-old,
// built at the base commit 711de92 with the same render code).
constexpr uint64_t kOldHash[2] = {0x2aa75cd85418fe9eull, 0x04ad5a76175062f9ull};

std::vector<float> oldRender(const PluginState& s) {
  std::vector<float> g = render(s, 133, 96, 77, static_cast<int>(kOutSr * 12), 200, 0.5f);
  std::vector<float> h = render(s, 133, 96, 1000, static_cast<int>(kOutSr * 3), 64, 0.5f);
  g.insert(g.end(), h.begin(), h.end());
  return g;
}

void testOld(bool print) {
  for (int model = 0; model <= 1; ++model) {
    const PluginState old = oldShuttle(model);
    PluginState n = old;
    normalizePluginState(n);
    const std::string N = model ? "old (reference engine)" : "old (legacy engine)";
    expect(n.params.size() == static_cast<size_t>(pp::TgCount) && n.params[pp::TgFollowKerf] == 0.f && n.params[pp::TgKerfChannel] == 0.f &&
               std::fabs(n.params[pp::TgKerfOpen] - 0.5f) < 1e-6f,
           N + ": loads with the link off, no Kerf");
    expect(std::equal(old.params.begin(), old.params.end(), n.params.begin()) && n.data == old.data, N + ": its own settings and slots untouched");
    const uint64_t h = hashOf(oldRender(n));
    if (print) std::printf("old hash %d: 0x%016llxull\n", model, static_cast<unsigned long long>(h));
    expect(h == kOldHash[model], N + ": plays bit-identical to the engine before K-504");
  }
  // load, save, load: the same song and the same file
  Document d;
  d.reset(makeEmptySong());
  d.editMixerTrack(d.song().mixer[2].id, "old", [&](MixerTrack& m) { m.slots[1].plugin = oldShuttle(1); });
  const std::string t0 = projectToText(d.song());  // the file as the version before K-504 wrote it
  Song a, b;
  expect(loadProjectText(t0, "old.gridline", a), "old project: loads");
  const std::string t1 = projectToText(a);
  expect(loadProjectText(t1, "old.gridline", b), "old project: loads again");
  const std::string t2 = projectToText(b);
  expect(a == b && t1 == t2, "old project: load, save and load again give the same song and the same file");
  {  // byte for byte the old file, but for the three parameters appended at their defaults
    Song c = a;
    c.mixer[2].slots[1].plugin.params.resize(static_cast<size_t>(pp::TgFollowKerf));
    expect(projectToText(c) == t0, "old project: saved again, the same bytes apart from the appended link parameters");
  }
  const PluginState& la = a.mixer[2].slots[1].plugin;
  expect(la.data == oldShuttle(1).data && la.params[pp::TgFollowKerf] == 0.f, "old project: its slots as saved, the link off");
  // short and old parameter vectors normalize
  for (size_t len : {size_t(0), size_t(3), size_t(pp::TgLatencyLaw), size_t(pp::TgFollowKerf), size_t(pp::TgKerfOpen)}) {
    PluginState s = defaultPluginState("gl.timegate");
    s.params.resize(len);
    normalizePluginState(s);
    expect(s.params.size() == static_cast<size_t>(pp::TgCount) && s.params[pp::TgFollowKerf] == 0.f && s.params[pp::TgKerfOpen] == 0.5f,
           "normalize: " + std::to_string(len) + " params grow to the full set, the link off");
  }
}

// ---------------------------------------------------------------- 5. silence, extremes, no allocation
void testSafety() {
  const sk::KerfLoop k = sk::kerfLoop(kerfState({0.f, 0.1f, 0.27f, 0.5f, 0.66f, 0.9f}, true), 120, 96, true);
  PluginState sh = defaultPluginState("gl.timegate"), st;
  sh.params[pp::TgFollowKerf] = 1;
  sk::applyFollow(sh, k, "Break", st, true);
  for (int model = 0; model <= 1; ++model) {
    PluginState s = st;
    s.params[pp::TgModel] = static_cast<float>(model);
    const std::vector<float> o = render(s, 120, 96, 0, static_cast<int>(kOutSr * 3), 256, 0.f);
    bool silent = true;
    for (float v : o) silent = silent && v == 0.f;
    expect(silent, std::string("silence: in gives out (") + (model ? "reference" : "legacy") + " engine)");
  }
  // extremes: every parameter at its minimum, then its maximum, at slow and fast tempos; patterns
  // of the shortest and the longest gate
  const PluginInfo* pi = findPlugin("gl.timegate");
  bool finite = pi != nullptr;
  for (int ext = 0; finite && ext < 2; ++ext)
    for (double open : {0.05, 1.0})
      for (double tempo : {20.0, 400.0}) {
        PluginState s = st;
        for (size_t i = 0; i < pi->params.size(); ++i) s.params[i] = static_cast<float>(ext ? pi->params[i].max : pi->params[i].min);
        s.params[pp::TgVolSlot] = sk::kFollowSlot;
        PluginState o;
        s.params[pp::TgKerfOpen] = static_cast<float>(open);
        sk::applyFollow(s, k, "Break", o, false);
        for (float v : render(o, tempo, 96, 0, static_cast<int>(kOutSr * 2), 512, 0.8f)) finite = finite && std::isfinite(v) && std::fabs(v) < 8.f;
      }
  expect(finite, "extremes: every parameter at its ends, Open 5 %..100 %, 20..400 BPM: finite output");
  {  // a 16-bar pattern (the longest) and the most regions a slot holds
    sk::KerfLoop big = k;
    big.bars = 16, big.lengthTicks = 16 * 384;
    big.starts.clear();
    for (Tick t = 0; t < big.lengthTicks; t += 37) big.starts.push_back(t);
    big.starts.resize(std::min<size_t>(big.starts.size(), (tg::kMaxPts - 2) / 4));
    const tg::Slot s = sk::followPattern(big, 0.5, "Kerf: Big");
    expect(s.env.n <= tg::kMaxPts && std::fabs(s.len - 64.f) < 1e-6f, "extremes: 16 bars and 159 regions fit one slot");
    PluginState o;
    sk::applyFollow(st, big, "Big", o, false);
    auto bank = std::make_unique<tg::Bank>();
    tg::factory(*bank);
    tg::parse(o.data.c_str(), *bank);
    expect(std::fabs(bank->vol[35].len - 64.f) < 1e-6f && bank->vol[35].env.n == s.env.n, "extremes: the 64-beat slot survives its text");
  }
  // no allocation on the audio thread, the pattern changing under it (a Kerf edit mid-render)
  sk::KerfLoop k2 = k;
  k2.starts[3] += 40;
  PluginState st2;
  sk::applyFollow(st, k2, "Break", st2, false);
  for (int model = 0; model <= 1; ++model) {
    PluginState a = st, b = st2;
    a.params[pp::TgModel] = b.params[pp::TgModel] = static_cast<float>(model);
    gAudioAllocs = 0;
    render(a, 120, 96, 0, static_cast<int>(kOutSr * 4), 256, 0.5f, true, &b);
    expect(gAudioAllocs.load() == 0, std::string("audio thread: no allocation while the pattern changes (") + (model ? "reference" : "legacy") + " engine)");
  }
}

// k504_kerf_shuttle_app: the project saved after Kerf > Tools > Send to Shuttle. `starts`: Kerf's
// region starts (frames of the loop it shows) from its trace. 0: the saved Shuttle follows that
// Kerf and opens on every one of them; with `none`: no Shuttle on Kerf's mixer track (after undo).
int checkSaved(const std::string& file, const std::string& starts, bool none) {
  Song s;
  std::string err;
  if (!loadProject(file, s, &err)) return std::printf("not loaded: %s\n", err.c_str()), 2;
  const Channel* kc = nullptr;
  for (const Channel& c : s.channels)
    if (c.plugin.type == "gl.slicer") kc = &c;
  if (!kc) return std::printf("no Kerf channel\n"), 3;
  const MixerTrack* m = kc->mixerTrack == kNoId ? &s.mixer.front() : s.mixerTrack(kc->mixerTrack);
  const PluginState* sh = nullptr;
  for (const EffectSlot& e : m->slots)
    if (e.plugin.type == "gl.timegate") sh = &e.plugin;
  if (none) return sh ? (std::printf("a Shuttle is still there\n"), 4) : (std::printf("no Shuttle on Kerf's track\n"), 0);
  if (!sh) return std::printf("no Shuttle on Kerf's mixer track\n"), 5;
  if (sh->params[pp::TgFollowKerf] < 0.5f || sk::kerfOf(*sh) != kc->id || static_cast<int>(sh->params[pp::TgVolSlot]) != sk::kFollowSlot)
    return std::printf("the Shuttle does not follow this Kerf on slot 36\n"), 6;
  auto bank = std::make_unique<tg::Bank>();
  tg::factory(*bank);
  tg::parse(sh->data.c_str(), *bank);
  const tg::Slot& v = bank->vol[sk::kFollowSlot - 1];
  const sk::KerfLoop k = sk::kerfLoop(kc->plugin, s.tempo, s.ppq, true);
  if (!k.ok || std::llround(v.len * s.ppq) != k.lengthTicks) return std::printf("the pattern is not the loop's length\n"), 7;
  const SamplePtr smp = sampleCache().get(kerfmarks::pathOf(kc->plugin.data));
  if (!smp) return std::printf("the loop is not there\n"), 8;
  const bool fit = kc->plugin.params[pp::SlFitTempo] >= 0.5f;
  const double bpf = fit ? kc->plugin.params[pp::SlLoopBeats] / static_cast<double>(smp->frames()) : s.tempo / 60.0 / smp->sampleRate;
  int n = 0, bad = 0;
  size_t p = 0;
  while (p < starts.size()) {
    size_t e = starts.find(',', p);
    const double f = std::atof(starts.substr(p, e == std::string::npos ? std::string::npos : e - p).c_str());
    const Tick t = static_cast<Tick>(std::llround(f * bpf * s.ppq));
    if (t < k.lengthTicks) {
      const double b = static_cast<double>(t) / s.ppq;
      const bool opens = v.eval(b + 0.25 / s.ppq) > 0.999 && (t == 0 || v.eval(b - 0.25 / s.ppq) < 1e-6);
      bad += opens ? 0 : 1;
      ++n;
    }
    if (e == std::string::npos) break;
    p = e + 1;
  }
  std::printf("%d of Kerf's region starts checked, %d not opening, %d bars\n", n, bad, k.bars);
  return n > 2 && bad == 0 ? 0 : 9;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 3 && std::string(argv[1]) == "sent") return checkSaved(argv[2], argv[3], false);
  if (argc > 2 && std::string(argv[1]) == "none") return checkSaved(argv[2], "", true);
  const bool printOld = argc > 1 && std::string(argv[1]) == "--print-old";
  writeLoop();
  testPattern();
  testRender();
  testProject();
  testOld(printOld);
  testSafety();
  std::error_code ec;
  fs::remove_all(fs::path(gLoop).parent_path(), ec);
  return finish();
}
