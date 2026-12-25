// Gridline — K-477 H5: plugins that take their key from the song.
//  1. Autox "Key from": a synthetic sung tone 60 cents above E4 (own key C major tunes it to F4);
//     Song key (G major) tunes a tone 40 cents above F4 to F#4; Song chords prefers the chord's tone
//     (Am: E4 for the E4 + 60 ct tone, where the key alone gives F4); with Own the output matches a
//     run without any song harmony (and an old state) sample for sample;
//  2. a chord change while a note is held moves the target within 50 ms plus a block, not at once;
//  3. old Autox states are padded with Own;
//  4. Plasma "Key from: Song key": its arp holding F4 plays F under C major and leaves F from the very sample
//     of a change to G major (bar 2 at 130 BPM: inside a 32-sample block and a 16-sample control period);
//     Own (Key Off) plays F throughout.
//  (H7) collaboration: Autox's and Plasma's "Key from" and the arpeggiator's "Notes from", set on one replica,
//     arrive on the other as ordinary parameters.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "packs/autox/autox.h"
#include "packs/modulation/modulation.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/HarmonySpan.h"
#include "core/Params.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "packs/plasma/plasma.h"
#include "engine/pitch/CurveRender.h"
#include "engine/pitch/ScribeModel.h"
#include "core/PluginParams.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "packs/autox/autox.h"
#include "packs/autox/autox_core.h"

using namespace gl;
namespace ax = gl::packs::autox;
namespace core = gl::packs::autox::core;

namespace {

constexpr double kSr = 48000, kPi = 3.141592653589793;
constexpr double kSpt = 250;  // samples a tick (120 BPM, 96 PPQ at 48 kHz)

struct Buf {
  std::vector<float> L, R;
};
double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

// A harmonic voice at a steady pitch with an open-vowel envelope (as tests/packs/test_autox.cpp).
Buf voice(double m, double sec) {
  const size_t n = static_cast<size_t>(sec * kSr);
  Buf b{std::vector<float>(n), std::vector<float>(n)};
  const double f0 = midiHz(m);
  const int K = std::min(60, static_cast<int>(5200.0 / f0));
  double ph = 0;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kSr;
    ph += 2 * kPi * f0 / kSr;
    if (ph > 2 * kPi) ph -= 2 * kPi;
    double s = 0;
    for (int k = 1; k <= K; ++k) s += std::pow(k, -0.8) * std::sin(k * ph);
    const double g = std::min({1.0, t / 0.02, (sec - t) / 0.02});
    b.L[i] = b.R[i] = static_cast<float>(0.12 * s * std::max(0.0, g));
  }
  return b;
}
Buf run(const PluginState& st, Buf in, const std::vector<HarmonySpan>& h, int block = 256) {
  auto fx = createEffect(st.type);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.playing = true;
  ctx.harmony = h.empty() ? nullptr : h.data();
  ctx.harmonyCount = static_cast<int>(h.size());
  fx->prepareHost(st, kSr);
  const int n = static_cast<int>(in.L.size());
  for (int i = 0; i < n; i += block) {
    ctx.tick = static_cast<double>(i) / kSpt;
    fx->process(st, ctx, in.L.data() + i, in.R.data() + i, std::min(block, n - i));
  }
  return in;
}
double medianPitch(const std::vector<float>& x, double t0, double t1) {
  core::Detector d;
  d.configure(kSr, 60, 1200);
  d.setTracking(0.5);
  std::vector<double> v;
  for (size_t i = 0; i < x.size(); ++i)
    if (d.push(x[i]) && d.voiced()) {
      const double t = static_cast<double>(i) / kSr;
      if (t >= t0 && t <= t1) v.push_back(hzMidi(d.hz()));
    }
  if (v.empty()) return -1;
  std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 2), v.end());
  return v[v.size() / 2];
}
PluginState autox(int keyFrom, int key = 0, int scale = 1) {
  PluginState s = defaultPluginState(ax::kType);
  s.params[ax::AxSpeed] = 1;
  s.params[ax::AxKey] = static_cast<float>(key);
  s.params[ax::AxScale] = static_cast<float>(scale);
  if (s.params.size() > static_cast<size_t>(ax::AxKeyFrom)) s.params[ax::AxKeyFrom] = static_cast<float>(keyFrom);
  return s;
}
uint16_t pcs(std::initializer_list<int> v) {
  uint16_t m = 0;
  for (int p : v) m = static_cast<uint16_t>(m | (1u << (p % 12)));
  return m;
}
HarmonySpan span(Tick a, Tick b, int keyRoot, uint16_t keyMask, int root = -1, uint16_t chord = 0) {
  HarmonySpan s;
  s.start = a, s.end = b;
  s.keyRoot = static_cast<int8_t>(keyRoot);
  s.keyScale = 1;
  s.keyMask = keyMask;
  s.root = static_cast<int8_t>(root);
  s.bass = static_cast<int8_t>(root);
  s.pcMask = chord;
  return s;
}
const uint16_t kCMaj = pcs({0, 2, 4, 5, 7, 9, 11}), kGMaj = pcs({7, 9, 11, 0, 2, 4, 6});

bool same(const Buf& a, const Buf& b) {
  if (a.L.size() != b.L.size()) return false;
  for (size_t i = 0; i < a.L.size(); ++i)
    if (a.L[i] != b.L[i] || a.R[i] != b.R[i]) return false;
  return true;
}

void testAutox() {
  const PluginInfo* info = findPlugin(ax::kType);
  expect(info && info->params.size() == static_cast<size_t>(ax::AxCount) && info->params[ax::AxKeyFrom].name == "Key from" &&
             defaultPluginState(ax::kType).params[ax::AxKeyFrom] == 0.0f,
         "1: Autox has \"Key from\" (Own by default)");
  const std::vector<HarmonySpan> gKey = {span(0, 100000, 7, kGMaj)};
  // Own C major: F4 + 40 ct -> F4. Song key G major -> F#4.
  const Buf f40 = voice(65.4, 1.4);
  const double own = medianPitch(run(autox(ax::KfOwn), f40, gKey).L, 0.4, 1.3);
  const double song = medianPitch(run(autox(ax::KfSongKey), f40, gKey).L, 0.4, 1.3);
  std::printf("# F4+40ct: own %.2f, song key %.2f\n", own, song);
  expect(std::fabs(own - 65) < 0.08, "1: Own (C major) tunes F4 + 40 ct to F4");
  expect(std::fabs(song - 66) < 0.08, "1: Song key (G major) tunes it to F#4");
  expect(std::fabs(medianPitch(run(autox(ax::KfSongKey), f40, {}).L, 0.4, 1.3) - 65) < 0.08, "1: Song key with no song key: its own (F4)");
  // Song chords: C major key, Am chord. E4 + 60 ct: the key alone gives F4 (0.4 away), the chord's E4 (0.6) is preferred.
  const std::vector<HarmonySpan> am = {span(0, 100000, 0, kCMaj, 9, pcs({9, 0, 4}))};
  const Buf e60 = voice(64.6, 1.4);
  const double keyOnly = medianPitch(run(autox(ax::KfSongKey), e60, am).L, 0.4, 1.3);
  const double chords = medianPitch(run(autox(ax::KfSongChords), e60, am).L, 0.4, 1.3);
  std::printf("# E4+60ct under Am in C: song key %.2f, song chords %.2f\n", keyOnly, chords);
  expect(std::fabs(keyOnly - 65) < 0.08 && std::fabs(chords - 64) < 0.08, "1: Song chords prefers the chord's E4 where the key alone gives F4");
  // Own matches a run without song harmony, and an old state, sample for sample.
  PluginState old = autox(ax::KfOwn);
  old.params.resize(static_cast<size_t>(ax::AxKeyFrom));
  expect(same(run(autox(ax::KfOwn), f40, gKey), run(autox(ax::KfOwn), f40, {})) && same(run(autox(ax::KfOwn), f40, gKey), run(old, f40, {})),
         "1: Own: the same samples with and without a song key, and as an old state");

  // 2. a chord change during a held note: C (E4 + 60 ct -> E4) then F at 0.8 s (-> F4), within 50 ms + a block.
  const double change = 0.8;
  const Tick at = static_cast<Tick>(change * kSr / kSpt);
  const std::vector<HarmonySpan> cf = {span(0, at, 0, kCMaj, 0, pcs({0, 4, 7})), span(at, 100000, 0, kCMaj, 5, pcs({5, 9, 0}))};
  const Buf held = run(autox(ax::KfSongChords), voice(64.6, 1.8), cf);
  const double before = medianPitch(held.L, 0.4, change - 0.02), after = medianPitch(held.L, change + 0.2, 1.7);
  std::printf("# held note across C -> F: %.2f then %.2f\n", before, after);
  expect(std::fabs(before - 64) < 0.08 && std::fabs(after - 65) < 0.08, "2: a held note follows the new chord (E4 under C, F4 under F)");
  // the change reaches the sound within 50 ms plus a block, and not at once: up to there the output is the run that stays on C
  const std::vector<HarmonySpan> cOnly = {span(0, 100000, 0, kCMaj, 0, pcs({0, 4, 7}))};
  for (int block : {64, 256}) {
    const Buf moved = run(autox(ax::KfSongChords), voice(64.6, 1.8), cf, block), stays = run(autox(ax::KfSongChords), voice(64.6, 1.8), cOnly, block);
    size_t first = 0;
    while (first < moved.L.size() && moved.L[first] == stays.L[first]) ++first;
    const double ms = (static_cast<double>(first) / kSr - change) * 1000.0, blockMs = 1000.0 * block / kSr;
    std::printf("# the new chord is heard %.1f ms after the change (blocks of %d)\n", ms, block);
    expect(ms > 30.0 && ms <= 50.0 + 2 * blockMs + 1.0, "2: the held note's target moves within 50 ms and a block of the change, not at once");
  }
}

void testOldStates() {
  PluginState s;
  s.type = ax::kType;
  s.params = std::vector<float>(static_cast<size_t>(ax::AxKeyFrom), 0.0f);
  normalizePluginState(s);
  expect(s.params.size() == static_cast<size_t>(ax::AxCount) && s.params[ax::AxKeyFrom] == 0.0f, "3: an old Autox state reads Own");
}

namespace pl = gl::packs::plasma;
struct Heard {
  int64_t at;
  int key;
};
std::vector<Heard> plasmaArp(int keyFrom, int64_t* barSamples) {
  Document d(makeEmptySong());
  const Tick bar = d.song().barTicks();
  const ObjectId ch = d.addChannel("plasma", pl::kType);
  d.setParam(channelPluginParam(ch, pl::G_ArpOn), 1, false);
  d.setParam(channelPluginParam(ch, pl::G_MidiOut), 3, false);  // the arp's notes on the MIDI output
  d.setParam(channelPluginParam(ch, pl::tailP(pl::T_KeyFrom)), keyFrom, false);
  d.editChannel(ch, "port", [](Channel& x) { x.midiOutPort = 7; });
  const ObjectId l = d.addChannel("listener", "gl.midiout");
  d.editChannel(l, "port", [](Channel& x) { x.midiInPort = 7; });
  d.setParam(channelPluginParam(l, pp::MoPort), 5, false);
  const ObjectId pat = d.song().patterns[0].id;
  d.addNote(pat, ch, Note(0, 2 * bar, 65, 100));
  d.addClip(pat, 0, 0, 2 * bar);
  d.editHarmony("keys", [&](Harmony& h, Song& ids) {
    harmony::setKey(h, ids, 0, 0, 1);
    harmony::setKey(h, ids, bar, 7, 1);
  });
  const double sr = 44100;
  Song song = d.song();
  song.tempo = 130;  // a bar of 81415.4 samples: the bar line falls inside Plasma's 16-sample control period
  const double barExact = static_cast<double>(bar) / song.ppq * 60.0 / song.tempo * sr;
  const int64_t barS = static_cast<int64_t>(std::ceil(barExact));
  if (barSamples) *barSamples = barS;
  ProgramBuilder b;
  b.setSampleRate(sr);
  AudioEngine e(sr);
  e.setProgram(b.build(song));
  e.setLooping(false);
  e.setMode(PlayMode::Song);
  e.play();
  auto rt = b.channelRuntime(l);
  std::vector<float> L(32), R(32);
  std::vector<Heard> out;
  for (int64_t at = 0; at < 2 * barS - 64; at += 32) {
    e.process(L.data(), R.data(), 32);
    MidiOutRing::Msg m;
    while (rt && rt->midiOut.pop(m))
      if ((m.s & 0xF0) == 0x90 && m.b > 0) out.push_back({at - 32, m.a});  // (heard one block after the step's block)
  }
  return out;
}

void testPlasma() {
  const PluginInfo* info = findPlugin(pl::kType);
  expect(info && info->params[static_cast<size_t>(pl::tailP(pl::T_KeyFrom))].name == "Key from" &&
             defaultPluginState(pl::kType).params[static_cast<size_t>(pl::tailP(pl::T_KeyFrom))] == 0.0f,
         "4: Plasma has \"Key from\" (Own by default), appended after every parameter");
  int64_t bar = 0;
  const std::vector<Heard> own = plasmaArp(0, &bar), song = plasmaArp(1, nullptr);
  bool ownF = !own.empty(), beforeF = false, afterNoF = false, edge = false;
  for (const Heard& h : own) ownF = ownF && h.key % 12 == 5;
  int nb = 0, na = 0;
  for (const Heard& h : song) {
    if (h.at + 32 <= bar) beforeF = (nb++ == 0 || beforeF) && h.key % 12 == 5;
    else afterNoF = (na++ == 0 || afterNoF) && h.key % 12 != 5;
    if (h.at < bar && h.at + 32 > bar) edge = h.key % 12 != 5;
  }
  std::printf("# plasma arp: own %zu notes, song %zu (%d before bar 2, %d from it), bar at sample %lld\n", own.size(), song.size(), nb, na,
              static_cast<long long>(bar));
  expect(ownF, "4: Own (Key Off): the arp plays F throughout");
  expect(nb > 0 && na > 0 && beforeF && afterNoF, "4: Song key: F under C major, never F under G major");
  for (const Heard& h : song)
    if (h.at > bar - 6000 && h.at < bar + 6000) std::printf("#   note %d in the block from %lld\n", h.key, static_cast<long long>(h.at));
  bool sawEdge = false;
  for (const Heard& h : song) sawEdge = sawEdge || (h.at < bar && h.at + 32 > bar);
  std::printf("# step on the bar line inside a block: %d\n", sawEdge ? 1 : 0);
  expect(sawEdge && edge, "4: a step on the bar line (inside a block) already uses G major");
}

// 5. a new Autox or Plasma made in a song with a key starts on "Song key"; in a song without one, Own.
void testNewInstances() {
  Document none(makeEmptySong()), keyed(makeEmptySong());
  keyed.editHarmony("key", [](Harmony& h, Song& ids) { harmony::setKey(h, ids, 0, 7, 1); });
  const int pk = pl::tailP(pl::T_KeyFrom);
  const ObjectId p0 = none.addChannel("p", pl::kType), p1 = keyed.addChannel("p", pl::kType);
  expect(none.song().channel(p0)->plugin.params[static_cast<size_t>(pk)] == 0.0f &&
             keyed.song().channel(p1)->plugin.params[static_cast<size_t>(pk)] == 1.0f,
         "5: a new Plasma: Own in a song without a key, Song key in a song with one");
  const ObjectId t = keyed.song().masterId();
  keyed.setSlotPlugin(t, 0, ax::kType);
  const MixerTrack* mt = keyed.song().mixerTrack(t);
  expect(mt && !mt->slots.empty() && mt->slots[0].plugin.params[ax::AxKeyFrom] == 1.0f, "5: a new Autox in a song with a key: Song key");
  none.setSlotPlugin(none.song().masterId(), 0, ax::kType);
  expect(none.song().mixerTrack(none.song().masterId())->slots[0].plugin.params[ax::AxKeyFrom] == 0.0f, "5: a new Autox without a song key: Own");
}

// 6. existing projects and presets load as Own, even in a song with a key: a saved song whose Autox and
//    Plasma states predate Key from, and every factory preset of both.
void testExistingLoadOwn() {
  Document d(makeEmptySong());
  d.editHarmony("key", [](Harmony& h, Song& ids) { harmony::setKey(h, ids, 0, 7, 1); });
  const ObjectId ch = d.addChannel("p", pl::kType);
  d.setSlotPlugin(d.song().masterId(), 0, ax::kType);
  Song old = d.song();
  old.channel(ch)->plugin.params.resize(static_cast<size_t>(pl::tailP(pl::T_KeyFrom)));  // saved before Key from
  old.mixerTrack(old.masterId())->slots[0].plugin.params.resize(static_cast<size_t>(ax::AxKeyFrom));
  Song back;
  std::string err;
  const bool loaded = songFromJson(songToJson(old), back, &err);
  expect(loaded && back.channel(ch) && back.channel(ch)->plugin.params[static_cast<size_t>(pl::tailP(pl::T_KeyFrom))] == 0.0f &&
             back.mixerTrack(back.masterId())->slots[0].plugin.params[ax::AxKeyFrom] == 0.0f,
         "6: a saved song (states from before Key from) loads as Own, though the song has a key");
  bool presetsOwn = true;
  size_t n = 0;
  for (const char* type : {ax::kType, pl::kType}) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    const int k = info->keyFromParam;
    for (size_t i = 0; i < info->presets.size(); ++i, ++n) {
      const PluginState st = presetState(*info, i);
      presetsOwn = presetsOwn && k >= 0 && static_cast<size_t>(k) < st.params.size() && st.params[static_cast<size_t>(k)] == 0.0f;
    }
  }
  expect(presetsOwn && n > 0, "6: every factory preset of Autox and Plasma loads as Own");
}

// 7. Scribe "Key from the song" (one key per take): the model's fromSong (saved; absent: own key) takes the
//    song's key where the take starts, at run time only (its own key stays saved); a key change later in the
//    take is not followed.
void testScribe() {
  namespace sc = gl::pitch::scribe;
  sc::Model m;
  m.g.key = 0, m.g.mask = 0xAB5;  // its own C major
  expect(!m.g.fromSong && sc::toJson(m).find("g") && !sc::toJson(m).find("g")->find("fromSong"), "7: own key by default, nothing saved for it");
  sc::Model old;
  Json j = sc::toJson(m);
  expect(sc::fromJson(j, old) && !old.g.fromSong, "7: a model saved before Key from loads with its own key");
  const std::vector<HarmonySpan> keys = {span(0, 384, 7, kGMaj), span(384, 100000, 0, kCMaj)};
  sc::Model own = m;
  sc::applySongKey(own, keys.data(), static_cast<int>(keys.size()), 0);
  expect(std::fabs(sc::nearestScalePitch(own.g, 65.4) - 65) < 1e-9, "7: own key: F4 + 40 ct -> F4 (song key ignored)");
  sc::Model song = m;
  song.g.fromSong = true;
  sc::applySongKey(song, keys.data(), static_cast<int>(keys.size()), 0);
  expect(std::fabs(sc::nearestScalePitch(song.g, 65.4) - 66) < 1e-9, "7: from the song (G major at the take's start): F4 + 40 ct -> F#4");
  sc::Model saved;
  expect(sc::fromJson(sc::toJson(song), saved) && saved.g.fromSong && saved.g.key == 0 && saved.g.mask == 0xAB5,
         "7: saved: fromSong and its own key (the song's key is not written into it)");
  sc::Model later = m;
  later.g.fromSong = true;
  sc::applySongKey(later, keys.data(), static_cast<int>(keys.size()), 400);
  expect(std::fabs(sc::nearestScalePitch(later.g, 65.4) - 65) < 1e-9, "7: a take starting under C major: F4 stays (one key per take)");
  sc::Model none = m;
  none.g.fromSong = true;
  sc::applySongKey(none, nullptr, 0, 0);
  expect(std::fabs(sc::nearestScalePitch(none.g, 65.4) - 65) < 1e-9, "7: no song key: its own key");
  // the rendered take is cached apart: a take on the song's key has its own key; every other is as before
  sc::Model flag = m;
  flag.g.fromSong = true;
  expect(gl::pitch::takeKey(song, 48000) != gl::pitch::takeKey(flag, 48000) && gl::pitch::takeKey(none, 48000) == gl::pitch::takeKey(flag, 48000),
         "7: the take on the song's key is cached apart (no song key: the same take)");
  sc::Model plain = m;
  plain.g.songKey = -1;
  expect(gl::pitch::takeKey(plain, 48000) == gl::pitch::takeKey(m, 48000), "7: an own-key take keeps its cache key");
}

}  // namespace

void testCollab() {
  sim::Clock clock;
  sim::Net net(4775);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  a.folder = sim::tmpDir("k477_keys_a");
  b.folder = sim::tmpDir("k477_keys_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);
  const ObjectId ch = a.doc.addChannel("lead", "gl.plasma");
  a.doc.addNoteFx(ch, "gl.arp");
  const ObjectId track = a.doc.song().mixer[1].id;
  a.doc.setSlotPlugin(track, 0, "gl.autox");
  sim::settle(net, {&a, &b}, clock);
  a.doc.setParam(slotParam(track, 0, packs::autox::AxKeyFrom), 2, false);
  a.doc.setParam(channelPluginParam(ch, packs::plasma::tailP(packs::plasma::T_KeyFrom)), 1, false);
  a.doc.setParam(noteFxParam(ch, 0, packs::modulation::ArNotesFrom), 1, false);
  sim::settle(net, {&a, &b}, clock);
  const Song& sb = b.doc.song();
  const Channel* cb = sb.channel(ch);
  const MixerTrack* tb = sb.mixer.size() > 1 ? &sb.mixer[1] : nullptr;
  auto at = [](const PluginState& p, int i) { return static_cast<size_t>(i) < p.params.size() ? p.params[static_cast<size_t>(i)] : -1.0f; };
  expect(tb && tb->slots[0].plugin.type == "gl.autox" && at(tb->slots[0].plugin, packs::autox::AxKeyFrom) == 2, "H7: Autox Key from (Song chords) reaches the collaborator");
  expect(cb && at(cb->plugin, packs::plasma::tailP(packs::plasma::T_KeyFrom)) == 1, "H7: Plasma Key from reaches the collaborator");
  expect(cb && !cb->noteFx.empty() && at(cb->noteFx[0], packs::modulation::ArNotesFrom) == 1, "H7: the arp's Notes from reaches the collaborator");
  expect(sim::songText(a) == sim::songText(b), "H7: both replicas hold the same song");
}

int main() {
  testAutox();
  testOldStates();
  testPlasma();
  testNewInstances();
  testExistingLoadOwn();
  testScribe();
  testCollab();
  return finish();
}
