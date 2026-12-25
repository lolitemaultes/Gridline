// Gridline — K-477 H4: note effects that follow the song's chord lane.
//  1. gl.arp "Notes from: Chord lane": with C then F on the lane and one held C4, the steps play C E G from
//     C4, then F A C inside the same octave; a chord that changes between two steps takes effect at the
//     next step (the step playing keeps its note and its length);
//  2. the loop wrap across a chord change goes back to the first chord at the loop start;
//  3. "Chord lane in held range" plays the chord tones between the lowest and the highest held key;
//     "Chord lane" covers whole octaves from the lowest key; Range still adds octaves on top;
//  4. with no chord here (a gap, no lane, outside song mode) the arp plays the held keys as before;
//  5. the same input renders the same notes at blocks of 64, 256 and 1024 samples;
//  6. gl.chord "Lane chord": a held key becomes the lane's chord voiced from it, the bass (or the slash
//     bass) at or below the key; Bass note adds that bass an octave lower; with no chord the key passes;
//  7. gl.keymap "Key from": Song key snaps to the song's key, Chord tones to the current chord, live per
//     note; Own key (and no harmony) is today's behaviour bit for bit;
//  8. old states (arp, chord, keymap) are padded with Held keys / Own key and play exactly as before;
// 10. the Strum knob's round-millisecond ticks are spread evenly (no cluster at the start);
//  9. a song in song mode with an arp on the chord lane plays it in the engine, allocates nothing on the
//     audio thread, renders the same at 64, 256 and 1024 frames, and in pattern mode plays the held keys.
// (The allocation counter is J-109's, tests/test_j109.cpp.)
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/HarmonySpan.h"
#include "core/PluginParams.h"
#include "core/SongTools.h"
#include "core/TimeKnob.h"
#include "engine/AudioEngine.h"
#include "engine/NoteFx.h"
#include "engine/Program.h"
#include "packs/modulation/modulation.h"

// ---- allocation counter (realtime-safety checks) ----
#if defined(GL_HAVE_BACKTRACE) && !defined(_WIN32)
#include <execinfo.h>
#define GL_J109_BACKTRACE 1
#endif
namespace {
thread_local bool gCount = false;
std::atomic<long> gAllocs{0};
#ifdef GL_J109_BACKTRACE
void* gFrames[48];
int gFrameCount = -1;
#endif
void counted(std::size_t n) {
  gAllocs.fetch_add(1, std::memory_order_relaxed);
#ifdef GL_J109_BACKTRACE
  if (gFrameCount < 0) {
    gCount = false;
    gFrameCount = backtrace(gFrames, 48);
    gCount = true;
  }
#endif
  (void)n;
}
void armTrace() {
#ifdef GL_J109_BACKTRACE
  gFrameCount = -1;
#endif
}
void printTrace() {
#ifdef GL_J109_BACKTRACE
  if (gFrameCount <= 0) return;
  std::fprintf(stderr, "# first allocation on the audio thread:\n");
  std::fflush(stderr);
  backtrace_symbols_fd(gFrames, gFrameCount, 2);
#endif
}
}  // namespace
void* operator new(std::size_t n) {
  if (gCount) counted(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount) counted(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
// The nothrow forms too (std::stable_sort's temporary buffer uses them, freed through the plain delete below):
// counted like the others, and malloc'd so the pairs match under ASan.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount) counted(n);
  return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount) counted(n);
  return std::malloc(n ? n : 1);
}
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {

// 120 BPM, 96 PPQ, 48 kHz: 250 samples a tick, a 1/16 step = 24 ticks = 6000 samples, a bar = 384 ticks.
constexpr double kSr = 48000, kTempo = 120;
constexpr int kPpq = 96;
constexpr int64_t kSpt = 250;
constexpr int kStep = 24, kBar = 384;

uint16_t pcs(std::initializer_list<int> v) {
  uint16_t m = 0;
  for (int p : v) m = static_cast<uint16_t>(m | (1u << (p % 12)));
  return m;
}
HarmonySpan chordSpan(Tick a, Tick b, int root, std::initializer_list<int> tones, int bass = -1) {
  HarmonySpan s;
  s.start = a, s.end = b;
  s.root = static_cast<int8_t>(root);
  s.bass = static_cast<int8_t>(bass >= 0 ? bass : root);
  s.pcMask = pcs(tones);
  return s;
}
HarmonySpan keySpan(Tick a, Tick b, int keyRoot, uint16_t mask) {
  HarmonySpan s;
  s.start = a, s.end = b;
  s.keyRoot = static_cast<int8_t>(keyRoot);
  s.keyScale = 1;
  s.keyMask = mask;
  return s;
}
constexpr uint16_t kCMajor = 0xAB5;  // C D E F G A B
uint16_t rotate(uint16_t m, int r) { return static_cast<uint16_t>(((m << r) | (m >> (12 - r))) & 0xFFF); }

struct Ev {
  int64_t at;
  NoteMsg m;
};
Ev on(int64_t at, uint32_t id, float pitch, float vel = 0.8f) {
  NoteMsg m;
  m.kind = NoteMsg::On, m.id = id, m.pitch = pitch, m.velocity = vel;
  return {at, m};
}
Ev off(int64_t at, uint32_t id) {
  NoteMsg m;
  m.kind = NoteMsg::Off, m.id = id;
  return {at, m};
}

// Runs one note effect over `total` samples of song time in blocks of `block`, the song looping over
// [0, loopTicks) when loopTicks > 0 (a block splits at the wrap, as the engine's segments do).
std::vector<Ev> run(const PluginState& st, const std::vector<HarmonySpan>& h, const std::vector<Ev>& inputs, int64_t total, int block,
                    int64_t loopTicks = 0, bool playing = true) {
  auto fx = createNoteFx(st.type);
  std::vector<Ev> out;
  if (!fx) return out;
  uint32_t ids = 1;
  NoteBuffer in, res;
  NoteFxAux aux;
  const int64_t loopLen = loopTicks > 0 ? loopTicks * kSpt : INT64_MAX;
  for (int64_t pos = 0; pos < total; pos += block) {
    const int n = static_cast<int>(std::min<int64_t>(block, total - pos));
    in.clear();
    res.clear();
    for (const Ev& e : inputs)
      if (e.at >= pos && e.at < pos + n) {
        NoteMsg m = e.m;
        m.offset = static_cast<int>(e.at - pos);
        in.push(m);
      }
    in.sort();
    int from = 0;
    while (from < n) {
      const int64_t songPos = (pos + from) % loopLen;
      const int len = static_cast<int>(std::min<int64_t>(n - from, loopLen - songPos));
      NoteBuffer segIn;
      for (int i = 0; i < in.count; ++i)
        if (in.ev[i].offset >= from && in.ev[i].offset < from + len) segIn.push(in.ev[i]);
      NoteFxContext ctx;
      ctx.sampleRate = kSr, ctx.tempo = kTempo, ctx.ppq = kPpq;
      ctx.from = from, ctx.len = len;
      ctx.anchorTick = 0, ctx.clock = songPos;
      ctx.spt = static_cast<double>(kSpt);
      ctx.playing = playing;
      ctx.idCounter = &ids;
      ctx.harmony = h.empty() ? nullptr : h.data();
      ctx.harmonyCount = static_cast<int>(h.size());
      fx->process(st, aux, ctx, segIn, res);
      from += len;
    }
    for (int i = 0; i < res.count; ++i) out.push_back({pos + res.ev[i].offset, res.ev[i]});
  }
  return out;
}
std::vector<Ev> onsOf(const std::vector<Ev>& v) {
  std::vector<Ev> r;
  for (const Ev& e : v)
    if (e.m.kind == NoteMsg::On) r.push_back(e);
  return r;
}
std::string pitchList(const std::vector<Ev>& v, size_t n = 99) {
  std::string s;
  for (size_t i = 0; i < v.size() && i < n; ++i) s += (i ? " " : "") + std::to_string(static_cast<int>(std::lround(v[i].m.pitch)));
  return s;
}
bool same(const std::vector<Ev>& a, const std::vector<Ev>& b) {
  if (a.size() != b.size() || a.empty()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i].at != b[i].at || a[i].m.kind != b[i].m.kind || a[i].m.pitch != b[i].m.pitch || a[i].m.velocity != b[i].m.velocity)
      return false;
  return true;
}
PluginState arpState(int notesFrom, int range = 0) {
  PluginState s = defaultPluginState("gl.arp");
  if (s.params.size() > static_cast<size_t>(mod::ArNotesFrom)) s.params[mod::ArNotesFrom] = static_cast<float>(notesFrom);
  s.params[mod::ArRange] = static_cast<float>(range);
  return s;
}

void testArpLane() {
  const PluginState st = arpState(mod::AnLane);
  expect(st.params.size() == static_cast<size_t>(mod::ArCount) && defaultPluginState("gl.arp").params[mod::ArNotesFrom] == 0.0f,
         "0: gl.arp has \"Notes from\", Held keys by default");
  // 1. C for a bar, F from the bar line; one held C4 for two bars.
  const std::vector<HarmonySpan> h = {chordSpan(0, kBar, 0, {0, 4, 7}), chordSpan(kBar, 2 * kBar, 5, {5, 9, 0})};
  const int64_t total = 2LL * kBar * kSpt;
  const std::vector<Ev> in = {on(0, 1, 60), off(total - 1, 1)};
  const std::vector<Ev> got = onsOf(run(st, h, in, total, 256));
  std::string want;
  for (int k = 0; k < 32; ++k) {
    static const int c[3] = {60, 64, 67}, f[3] = {60, 65, 69};
    want += (k ? " " : "") + std::to_string(k * kStep < kBar ? c[k % 3] : f[k % 3]);
  }
  std::printf("# lane arp: %s\n", pitchList(got).c_str());
  expect(pitchList(got) == want, "1: one held C4 plays C E G, then F A C from the bar line (as listed)");
  bool onGrid = got.size() == 32;
  for (size_t k = 0; k < got.size(); ++k) onGrid = onGrid && got[k].at == static_cast<int64_t>(k) * kStep * kSpt;
  expect(onGrid, "1: rhythm unchanged: one note every 1/16 on the grid");

  // A change between steps (tick 390, step 16 sits at 384): step 16 still plays C's tone, step 17 F's.
  const std::vector<HarmonySpan> late = {chordSpan(0, 390, 0, {0, 4, 7}), chordSpan(390, 2 * kBar, 5, {5, 9, 0})};
  const std::vector<Ev> all = run(st, late, in, total, 256);
  const std::vector<Ev> lo = onsOf(all);
  expect(lo.size() == 32 && std::lround(lo[16].m.pitch) == 64 && std::lround(lo[17].m.pitch) == 69,
         "1: a chord change between steps takes effect at the next step (16: E of C, 17: A of F)");
  int64_t endOf16 = -1;
  for (const Ev& e : all)
    if (e.m.kind == NoteMsg::Off && lo.size() > 16 && e.m.id == lo[16].m.id) endOf16 = e.at;
  expect(endOf16 == lo[16].at + kStep * kSpt / 2, "1: the step playing at the change keeps its full gate (no cut mid-note)");

  // 2. loop wrap: two bars looped, played for three; bar 3 is bar 1 again (C), step numbering carries on.
  const int64_t three = 3LL * kBar * kSpt;
  const std::vector<Ev> wrap = onsOf(run(st, h, {on(0, 1, 60), off(three - 1, 1)}, three, 256, 2 * kBar));
  bool wrapOk = wrap.size() == 48;
  for (size_t k = 32; k < wrap.size() && wrapOk; ++k) {
    static const int c[3] = {60, 64, 67};
    wrapOk = std::lround(wrap[k].m.pitch) == c[k % 3];
  }
  expect(wrapOk, "2: after the loop wrap the arp is back on C's tones (the chord at the loop start)");
  expect(wrap.size() > 32 && std::lround(wrap[31].m.pitch) == 65 && wrap[32].at == 2LL * kBar * kSpt,
         "2: the last step before the wrap plays F's tone, the first after it lands on the loop start");

  // 3. held range: C4 and D5 held.
  const std::vector<HarmonySpan> c1 = {chordSpan(0, 4 * kBar, 0, {0, 4, 7})};
  const int64_t bar = static_cast<int64_t>(kBar) * kSpt;
  const std::vector<Ev> two = {on(0, 1, 60), on(0, 2, 74), off(bar - 1, 1), off(bar - 1, 2)};
  const std::vector<Ev> rng = onsOf(run(arpState(mod::AnLaneRange), c1, two, bar, 256));
  std::printf("# held range: %s\n", pitchList(rng, 7).c_str());
  expect(pitchList(rng, 5) == "60 64 67 72 60", "3: held range C4..D5: C E G C, then round again");
  const std::vector<Ev> oct = onsOf(run(arpState(mod::AnLane), c1, two, bar, 256));
  expect(pitchList(oct, 7) == "60 64 67 72 76 79 60", "3: Chord lane covers the whole octaves the keys span (C4..B5)");
  const std::vector<Ev> one = onsOf(run(arpState(mod::AnLaneRange, 1), c1, {on(0, 1, 62), off(bar - 1, 1)}, bar, 256));
  expect(pitchList(one, 7) == "64 67 72 76 79 84 64", "3: one held D4, Range 2 octaves: the chord tones from D4 up an octave, twice");

  // 4. no chord: a gap, no lane, stopped transport outside song mode (no harmony) -> the held keys.
  const std::vector<Ev> chordIn = {on(0, 1, 60), on(0, 2, 63), on(0, 3, 70), off(bar - 1, 1), off(bar - 1, 2), off(bar - 1, 3)};
  const std::vector<Ev> held = run(arpState(mod::AnHeld), {}, chordIn, bar, 256);
  const std::vector<HarmonySpan> keyOnly = {keySpan(0, 4 * kBar, 0, kCMajor)};
  expect(same(run(arpState(mod::AnLane), {}, chordIn, bar, 256), held), "4: no lane: Chord lane plays the held keys");
  expect(same(run(arpState(mod::AnLane), keyOnly, chordIn, bar, 256), held), "4: a key and no chord: the held keys");
  expect(same(run(arpState(mod::AnHeld), h, chordIn, bar, 256), held), "4: Held keys ignores the lane");

  // 5. block-size invariance on the chord lane.
  const std::vector<Ev> b64 = run(st, h, in, total, 64), b256 = run(st, h, in, total, 256), b1024 = run(st, h, in, total, 1024);
  expect(same(b64, b256) && same(b256, b1024), "5: Chord lane renders the same notes at blocks of 64, 256 and 1024");
  const std::vector<Ev> w64 = run(st, h, in, three, 64, 2 * kBar), w1024 = run(st, h, in, three, 1024, 2 * kBar);
  expect(same(w64, w1024), "5: ... and across the loop wrap");
}

void testLaneChord() {
  PluginState st = defaultPluginState("gl.chord");
  st.params[mod::ChType] = static_cast<float>(mod::kChLaneChord);
  const PluginInfo* info = findPlugin("gl.chord");
  expect(info && info->params[mod::ChType].choices.size() == static_cast<size_t>(mod::kChLaneChord) + 1 &&
             info->params[mod::ChType].choices.back() == "Lane chord",
         "6: gl.chord's Chord list ends with \"Lane chord\"");
  const std::vector<HarmonySpan> h = {chordSpan(0, kBar, 0, {0, 4, 7}), chordSpan(kBar, 2 * kBar, 0, {0, 4, 7}, 4),
                                      chordSpan(2 * kBar, 3 * kBar, 9, {9, 0, 4, 7})};
  const int64_t bar = static_cast<int64_t>(kBar) * kSpt;
  auto play = [&](const PluginState& s, int64_t at, float key) {
    return pitchList(onsOf(run(s, h, {on(at, 1, key), off(at + 100, 1)}, at + 200, 256)));
  };
  expect(play(st, 0, 62) == "60 64 67", "6: D4 under C: C4 E4 G4 (the root at or below the key)");
  expect(play(st, bar, 62) == "52 55 60", "6: D4 under C/E: E3 G3 C4 (the slash bass at or below)");
  expect(play(st, 2 * bar, 72) == "69 72 76 79", "6: C5 under Am7: A4 C5 E5 G5");
  PluginState bass = st;
  bass.params[mod::ChBass] = 1;
  expect(play(bass, bar, 62) == "40 52 55 60", "6: Bass note adds the slash bass an octave lower");
  PluginState tr = st;
  tr.params[mod::ChTranspose] = 12;
  expect(play(tr, 0, 62) == "72 76 79", "6: Transpose moves the voiced chord");
  expect(play(st, 3 * bar, 62) == "62", "6: no chord here: the key passes through");
  expect(pitchList(onsOf(run(st, {}, {on(0, 1, 62), off(100, 1)}, 200, 256))) == "62", "6: no lane: the key passes through");
}

void testKeymap() {
  const PluginState own = defaultPluginState("gl.keymap");
  expect(own.params.size() == static_cast<size_t>(mod::KmCount) && own.params[mod::KmSource] == 0.0f,
         "7: gl.keymap has \"Key from\", Own key by default");
  // G major for a bar, then an F chord with no key.
  std::vector<HarmonySpan> h = {keySpan(0, kBar, 7, rotate(kCMajor, 7)), chordSpan(kBar, 2 * kBar, 5, {5, 9, 0})};
  const int64_t bar = static_cast<int64_t>(kBar) * kSpt;
  auto play = [&](const PluginState& s, const std::vector<HarmonySpan>& hh, int64_t at, float key) {
    return pitchList(onsOf(run(s, hh, {on(at, 1, key), off(at + 100, 1)}, at + 200, 256)));
  };
  PluginState song = own;
  song.params[mod::KmSource] = mod::KsSongKey;
  PluginState tones = own;
  tones.params[mod::KmSource] = mod::KsChordTones;
  expect(play(song, h, 0, 65) == "66", "7: Song key (G major), F4 -> F#4 (Snap Off snaps to the nearest, up first)");
  expect(play(song, h, 0, 67) == "67", "7: Song key, G4 stays");
  expect(play(tones, h, bar, 62) == "60", "7: Chord tones (F), D4 -> C4");
  expect(play(tones, h, bar, 64) == "65", "7: Chord tones (F), E4 -> F4");
  PluginState down = tones;
  down.params[mod::KmSnap] = 3;
  expect(play(down, h, bar, 64) == "60", "7: Chord tones with Snap Down, E4 -> C4");
  expect(play(tones, h, 0, 65) == "66", "7: Chord tones where the song has a key and no chord: the song's key");
  PluginState ownC = own;
  ownC.params[mod::KmScale] = 1, ownC.params[mod::KmSnap] = 1;  // C major snap
  PluginState songNoKey = ownC;
  songNoKey.params[mod::KmSource] = mod::KsSongKey;
  expect(play(songNoKey, h, bar, 66) == play(ownC, h, bar, 66) && play(ownC, h, bar, 66) == "67",
         "7: Song key where the song has no key: its own key (C major: F#4 -> G4)");
  expect(play(songNoKey, {}, 0, 66) == "67", "7: no lane: its own key");
  expect(play(own, h, 0, 65) == "65", "7: Own key with Snap Off: unchanged under any song key");
}

void testOldStates() {
  PluginState arp;
  arp.type = "gl.arp";
  arp.params = std::vector<float>(static_cast<size_t>(mod::ArTranspose) + 1, 0.0f);
  arp.params[mod::ArRate] = 4, arp.params[mod::ArGate] = 0.5f, arp.params[mod::ArRepeat] = 1, arp.params[mod::ArVelocity] = 0.8f;
  normalizePluginState(arp);
  expect(arp.params.size() == static_cast<size_t>(mod::ArCount) && arp.params[mod::ArNotesFrom] == 0.0f, "8: an old arp state reads Held keys");
  PluginState km;
  km.type = "gl.keymap";
  km.params = std::vector<float>(static_cast<size_t>(mod::KmMulti) + 1, 0.0f);
  km.params[mod::KmScale] = 1, km.params[mod::KmSnap] = 1;
  normalizePluginState(km);
  expect(km.params.size() == static_cast<size_t>(mod::KmCount) && km.params[mod::KmSource] == 0.0f, "8: an old keymap state reads Own key");
  const std::vector<HarmonySpan> h = {chordSpan(0, 4 * kBar, 5, {5, 9, 0})};
  const int64_t bar = static_cast<int64_t>(kBar) * kSpt;
  const std::vector<Ev> in = {on(0, 1, 60), on(0, 2, 63), off(bar - 1, 1), off(bar - 1, 2)};
  expect(same(run(arp, h, in, bar, 256), run(arp, {}, in, bar, 256)), "8: an old arp state plays the same with a chord lane");
  std::vector<Ev> kin;
  for (int p = 48; p < 72; ++p) kin.push_back(on(p * 300, static_cast<uint32_t>(p), static_cast<float>(p))), kin.push_back(off(p * 300 + 100, static_cast<uint32_t>(p)));
  expect(same(run(km, h, kin, 80 * 300, 256), run(km, {}, kin, 80 * 300, 256)), "8: an old keymap state plays the same with a chord lane");
  PluginState ch = defaultPluginState("gl.chord");
  ch.params[mod::ChType] = 4;
  expect(same(run(ch, h, in, bar, 256), run(ch, {}, in, bar, 256)), "8: a chord shape plays the same with a chord lane");
}

// 10. the Strum knob's magnets (round milliseconds) sit evenly on its ring: none crowded at the start.
void testStrumTicks() {
  const PluginInfo* info = findPlugin("gl.chord");
  const auto spec = timeknob::forParam("gl.chord", mod::ChStrum);
  bool even = info && spec && spec->magnets.size() >= 4;
  double prev = 0, minGap = 1;
  if (even)
    for (double m : spec->magnets) {
      const double pos = timeknob::toPos(*spec, info->params[mod::ChStrum], m);
      minGap = std::min(minGap, pos - prev);
      prev = pos;
    }
  std::printf("# strum ticks: %zu, smallest gap %.3f of the ring\n", spec ? spec->magnets.size() : 0, minGap);
  expect(even && minGap >= 0.08, "10: the Strum knob's ticks are at least 8% of the ring apart, the first 8% clear of the start");
}

// ---- 9. in the engine ----
Song makeSong(int notesFrom) {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId ch = d.addChannel("synth", "gl.synth");
  d.addNoteFx(ch, "gl.arp");
  const ObjectId pat = d.song().patterns[0].id;
  d.addNote(pat, ch, Note(0, 4 * bar, 60, 100));
  d.addClip(pat, 0, 0, 4 * bar);
  d.editHarmony("chords", [&](Harmony& h, Song& ids) {
    harmony::typeChords(h, ids, 0, bar, "C Am F G");
    harmony::setKey(h, ids, 0, 0, 1);
  });
  Song s = d.song();
  auto& fx = s.channels[0].noteFx[0];
  if (fx.params.size() > static_cast<size_t>(mod::ArNotesFrom)) fx.params[mod::ArNotesFrom] = static_cast<float>(notesFrom);
  return s;
}
std::vector<float> render(const Song& s, int block, int frames, PlayMode mode, long* allocs) {
  ProgramBuilder b;
  b.setSampleRate(kSr);
  AudioEngine e(kSr);
  e.setProgram(b.build(s));
  e.setLooping(false);
  e.setMode(mode);
  e.play();
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block)), out;
  out.reserve(static_cast<size_t>(frames) * 2);
  if (allocs) *allocs = 0;
  armTrace();
  for (int at = 0; at < frames; at += block) {
    gAllocs = 0;
    gCount = true;
    e.process(L.data(), R.data(), block);
    gCount = false;
    if (allocs) *allocs += gAllocs.load();
    for (int i = 0; i < block; ++i) out.push_back(L[static_cast<size_t>(i)]), out.push_back(R[static_cast<size_t>(i)]);
  }
  return out;
}
bool sameAudio(const std::vector<float>& x, const std::vector<float>& y) {
  const size_t n = std::min(x.size(), y.size());
  for (size_t i = 0; i < n; ++i)
    if (x[i] != y[i]) return false;
  return n > 0;
}

void testEngine() {
  const Song lane = makeSong(mod::AnLane), held = makeSong(mod::AnHeld);
  const double secs = 4.0 * static_cast<double>(lane.barTicks()) / lane.ppq * 60.0 / lane.tempo;
  const int frames = static_cast<int>(secs * kSr) + 4096;
  render(lane, 256, 1024, PlayMode::Song, nullptr);  // (first-use setup outside the count)
  long allocs = -1;
  const std::vector<float> a = render(lane, 256, frames, PlayMode::Song, &allocs);
  if (allocs != 0) printTrace();
  expect(allocs == 0, "9: an arp on the chord lane allocates nothing on the audio thread");
  const std::vector<float> hs = render(held, 256, frames, PlayMode::Song, nullptr);
  expect(!sameAudio(a, hs), "9: in song mode the arp follows the lane (the sound differs from Held keys over C Am F G)");
  expect(sameAudio(render(lane, 64, frames, PlayMode::Song, nullptr), a) && sameAudio(render(lane, 1024, frames, PlayMode::Song, nullptr), a),
         "9: the same samples at blocks of 64, 256 and 1024");
  expect(sameAudio(render(lane, 256, frames, PlayMode::Pattern, nullptr), render(held, 256, frames, PlayMode::Pattern, nullptr)),
         "9: in pattern mode (no harmony) Chord lane plays the held keys");
}

}  // namespace

int main() {
  testArpLane();
  testLaneChord();
  testKeymap();
  testOldStates();
  testStrumTicks();
  testEngine();
  return finish();
}
