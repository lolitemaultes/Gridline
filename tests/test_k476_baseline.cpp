// Gridline - K-476 M0: the baseline every later drag-to-modulate slice is measured against.
//
// tests/fixtures/k476_mod_baseline.gridline.json is a project written with the modulation code as it was
// before K-476 (0.8.0 integration branch, LFO board of K-247 with 0.7.8 Chaos/Random and 0.7.9 curves): every
// board source kind and shape, every restart, both link modes and all directions, inverted and curved
// links, link smoothing, an LFO moving another LFO's depth, an LFO moving a macro that moves a knob (a
// late link), a controller plugin's link, a macro link with a formula, and an automation clip with an LFO
// moving around it. Targets: instrument knobs, channel volume and pan, mixer volume, pan and EQ, an effect
// slot's knob and mix.
//
// What it proves, and what every K-476 slice must keep:
//  1. the file opens and writes back every key it was saved with exactly (old projects unchanged);
//  2. its export and control trace (every link and automation target's value, block by block), and those
//     of the demo song, the engine tests' song and two older project fixtures, are bit-identical to the exports made before K-476 (tests/fixtures/k476_mod_golden.tsv,
//     one line per machine kind and project: the C library's maths differ in their last bit, so hashes made with one
//     library are never compared with another's); same export for 1 and 4 mixer threads;
//  3. playing it allocates nothing on the audio thread;
//  4. board sources with their own clock keep moving while the transport is stopped (Q5's behaviour today).
//
//   gridline_tests_k476_baseline --write-fixture <out.json>   writes the fixture (how it was made)
//   gridline_tests_k476_baseline --write-m6-fixture <out.json>  writes k476_mod_m6.gridline.json (the same project
//                                                              as M6 saves it once its links are keyed)
//   GL_K476_GOLDEN_WRITE=<tsv> gridline_tests_k476_baseline     appends this machine's hashes to <tsv>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <new>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Lfo.h"
#include "core/Macros.h"
#include "core/Params.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "core/Demo.h"
#include "fixtures/TestSong.h"

// Allocation counter (the audio thread must not allocate).
static std::atomic<long> gAllocs{0};
static std::atomic<bool> gCounting{false};
void* operator new(std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

constexpr double kSr = 48000;

// ---------------------------------------------------------------- the fixture (how it was made)

Song makeOldProject() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 128.0, false);
  const ObjectId pat = d.song().patterns[0].id;
  const ObjectId lead = d.addChannel("Lead", "gl.synth");
  const ObjectId pad = d.addChannel("Pad", "gl.synth");
  const ObjectId t1 = d.song().mixer[1].id, t2 = d.song().mixer[2].id;
  d.routeChannel(lead, t1);
  d.routeChannel(pad, t2);
  d.editSong("fx", [&](Song& s) {
    s.mixer[1].slots[0].plugin = defaultPluginState("gl.filter");
    s.mixer[2].slots[0].plugin = defaultPluginState("gl.peakctl");
  });
  // Two bars of notes, the pattern placed twice (four bars).
  for (int k = 0; k < 8; ++k) d.addNote(pat, lead, {static_cast<Tick>(k * 48), 40, 60 + (k % 4) * 3, 100});
  d.addNote(pat, pad, {0, 360, 48, 90});
  d.addNote(pat, pad, {0, 360, 55, 90});
  d.addClip(pat, 0, 0);
  d.addClip(pat, 0, 384);

  auto add = [&](SongLfo l) { return d.addLfo(l); };
  auto edit = [&](ObjectId lf, ParamId p, auto fn) { d.editLfoLink(lf, p, "edit", fn); };

  // 1. Sine, on play: the lead's cutoff around the knob; mixer 1 pan between two values.
  SongLfo a = lfo::makeDefault(d.song());
  const ObjectId l1 = add(a);
  lfo::link(d, l1, channelPluginParam(lead, pp::SynCutoff), 0.3f);
  lfo::link(d, l1, mixerParam(t1, MixerParam::Pan), 0.2f);
  edit(l1, mixerParam(t1, MixerParam::Pan), [](ModLink& x) { x.mode = kModAbsolute, x.min = 0.2f, x.max = 0.8f; });
  // 2. Triangle, free, 2 Hz: mixer 2's pan, up only, smoothed.
  SongLfo b = lfo::makeDefault(d.song());
  b.shape = LfoShape::Triangle, b.restart = LfoRestart::Free, b.tempoSync = false, b.rateHz = 2.0f;
  const ObjectId l2 = add(b);
  lfo::link(d, l2, mixerParam(t2, MixerParam::Pan), 0.2f);
  edit(l2, mixerParam(t2, MixerParam::Pan), [](ModLink& x) { x.direction = kModUpOnly, x.smoothMs = 25; });
  // 3. Square, each note of the lead: the lead's volume, inverted, pulse width 0.3.
  SongLfo c = lfo::makeDefault(d.song());
  c.shape = LfoShape::Square, c.pulseWidth = 0.3f, c.restart = LfoRestart::EachNote, c.noteChannel = lead, c.rateNote = 7;
  const ObjectId l3 = add(c);
  lfo::link(d, l3, channelParam(lead, ChannelParam::Volume), 0.25f);
  edit(l3, channelParam(lead, ChannelParam::Volume), [](ModLink& x) { x.invert = true, x.direction = kModDownOnly; });
  // 4. Random glide, dotted 1/8: the filter's mix.
  SongLfo e = lfo::makeDefault(d.song());
  e.shape = LfoShape::RandomGlide, e.seed = 77, e.randomSteps = 8, e.rateNote = 6, e.rateKind = 1;
  const ObjectId l4 = add(e);
  lfo::link(d, l4, slotMixParam(t1, 0), 0.3f);
  // 5. Drawn, triplet 1/2, unipolar: mixer 2's mid EQ gain through an Exp curve.
  SongLfo f = lfo::makeDefault(d.song());
  f.shape = LfoShape::Drawn, f.rateNote = 4, f.rateKind = 2, f.unipolar = true;
  f.points = {{0.0f, -1.0f, 0.4f, kLfoPointCurve}, {0.3f, 0.8f, 0.0f, kLfoPointSmooth}, {0.6f, 0.1f, 0.0f, kLfoPointStep}, {0.85f, -0.4f, -0.3f, kLfoPointCurve}};
  const ObjectId l5 = add(f);
  lfo::link(d, l5, mixerParam(t2, MixerParam::EqMidGain), 0.4f);
  edit(l5, mixerParam(t2, MixerParam::EqMidGain), [](ModLink& x) { x.curve = ModCurve::Exp, x.curveShape.bend = 0.7f; });
  // 6. Chaos, each bar: the pad's pan.
  SongLfo g = lfo::makeDefault(d.song(), LfoKind::Chaos);
  g.restart = LfoRestart::EachBar, g.character = 0.8f, g.seed = 5;
  const ObjectId l6 = add(g);
  lfo::link(d, l6, channelParam(pad, ChannelParam::Pan), 0.6f);
  // 7. Random, tempo, centred, 4 levels, glide: the pad's resonance.
  SongLfo h = lfo::makeDefault(d.song(), LfoKind::Random);
  h.centred = true, h.quantise = 4, h.smoothMs = 12, h.seed = 9;
  const ObjectId l7 = add(h);
  lfo::link(d, l7, channelPluginParam(pad, pp::SynResonance), 0.35f);
  lfo::link(d, l7, slotParam(t1, 0, 0), -0.2f);
  // 8. Sine, up only, fade-in over a bar: the first LFO's depth (an LFO moving an LFO).
  SongLfo k = lfo::makeDefault(d.song());
  k.unipolar = true, k.fadeIn = 1, k.rateNote = 3;
  const ObjectId l8 = add(k);
  lfo::link(d, l8, lfo::lfoParam(l1, lfo::LfoParam::Depth), -0.5f);
  // 9. Saw down: the pad's macro 0, which moves the pad's cutoff (a late link).
  SongLfo m = lfo::makeDefault(d.song());
  m.shape = LfoShape::SawDown, m.rateNote = 4;
  const ObjectId l9 = add(m);
  macro::link(d, channelPluginParam(pad, pp::SynCutoff), pad, 0);
  lfo::link(d, l9, layerMacroParam(pad, 0), 0.4f);
  // A controller plugin (peak follower on mixer 2) moves mixer 1's volume.
  {
    ModLink x;
    x.sourceOwner = t2, x.sourceSlot = 0, x.sourceOutput = 0;
    const ParamId p = mixerParam(t1, MixerParam::Volume);
    x.owner = p.owner, x.index = p.index, x.min = 0.4f, x.max = 0.9f, x.smoothMs = 30;
    d.setModLink(x);
  }
  // A macro link with a formula: the lead's macro 1 moves its first oscillator level.
  macro::link(d, channelPluginParam(lead, pp::SynOsc1Level), lead, 1);
  d.editModLink(channelPluginParam(lead, pp::SynOsc1Level), "f", [](ModLink& x) { x.curve = ModCurve::Formula, x.formula = "input^2"; });
  d.setParam(layerMacroParam(lead, 1), 0.7, false);
  // An automation clip on the lead's cutoff (LFO 1 swings around it).
  d.editSong("auto", [&](Song& s) {
    AutomationClip ac;
    ac.id = s.allocateId();
    ac.name = "Cutoff";
    const ParamId p = channelPluginParam(lead, pp::SynCutoff);
    ac.owner = p.owner, ac.index = p.index;
    ac.points = {{0, 0.2f}, {384, 0.8f}, {768, 0.4f}};
    s.automations.push_back(ac);
    Clip cl;
    cl.id = s.allocateId();
    cl.kind = ClipKind::Automation;
    cl.source = ac.id;
    cl.track = 1;
    cl.start = 0;
    cl.length = 768;
    s.playlist.push_back(cl);
    if (s.tracks.size() < 2) s.tracks.resize(2);
  });
  return d.song();
}

// ---------------------------------------------------------------- helpers

std::string fixturePath(const char* name) {
  for (const std::string pre : {"tests/fixtures/", "../tests/fixtures/", "../../tests/fixtures/"})
    if (std::ifstream(pre + name)) return pre + name;
  return std::string(GL_SOURCE_DIR) + "/tests/fixtures/" + name;
}

std::string readAll(const std::string& path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// FNV-1a 64 over the float bits.
uint64_t hashOf(const AudioBuffer& b) {
  uint64_t h = 1469598103934665603ull;
  for (float v : b.data) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    for (int k = 0; k < 4; ++k) {
      h ^= (u >> (8 * k)) & 0xFF;
      h *= 1099511628211ull;
    }
  }
  return h;
}

// The C library decides the last bit of sin/exp/pow (see test_plasma_cpu.cpp).
std::string machine() {
#if defined(__APPLE__)
  std::string os = "mac";
#elif defined(_WIN32)
  std::string os = "win";
#elif defined(__linux__) && defined(__GLIBC__)
  std::string os = "linux";
#elif defined(__linux__)
  std::string os = "linux-musl";
#else
  std::string os = "other";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
  return os + "-arm64";
#else
  return os + "-x64";
#endif
}

AudioBuffer exportOf(const Song& s, int threads) {
  RenderOptions o;
  o.sampleRate = 48000;
  o.blockSize = 512;
  o.tail = 96;
  o.threads = threads;
  return renderSong(s, o);
}

bool loadFixture(Song& s, Json* raw = nullptr) {
  const std::string text = readAll(fixturePath("k476_mod_baseline.gridline.json"));
  Json j;
  if (text.empty() || !jsonParse(text, j) || !songFromJson(j, s)) return false;
  if (raw) *raw = j;
  return true;
}

// ---------------------------------------------------------------- 1. the file

void testFile() {
  Json j;
  Song s;
  expect(loadFixture(s, &j), "the pre-K-476 project opens (tests/fixtures/k476_mod_baseline.gridline.json)");
  expect(s.lfos.size() == 9, "with its nine board sources");
  const size_t lfoLinks = static_cast<size_t>(std::count_if(s.modLinks.begin(), s.modLinks.end(), [](const ModLink& l) { return l.isLfo(); }));
  expect(lfoLinks == 11 && s.modLinks.size() == 14, "its eleven LFO links, the controller link and two macro links");
  expect(s.automations.size() == 1, "and its automation clip");
  const Json back = songToJson(s);
  bool same = back.is(Json::Type::Object) && j.is(Json::Type::Object);
  for (const auto& [key, v] : j.object) {
    const Json* b = back.find(key);
    if (!b || jsonStringify(*b) != jsonStringify(v)) {
      same = false;
      std::printf("# key %s differs\n", key.c_str());
    }
  }
  for (const auto& [key, v] : back.object)
    if (!j.find(key)) std::printf("# a newer always-written key: %s\n", key.c_str());
  expect(same, "every key it was saved with is written back exactly (links and sources included)");
  // Opening it (as the app does: a loaded song into the document) is not an edit.
  Document d;
  d.reset(s);
  expect(!d.modified() && d.history().position() == 0 && d.history().labels().empty(), "opening it neither marks the song modified nor adds an undo step");
  // A file saved with ids (as M6 saves it) is written back byte for byte, links and nextId included.
  {
    Json m6;
    Song s6;
    const std::string text = readAll(fixturePath("k476_mod_m6.gridline.json"));
    const bool ok6 = !text.empty() && jsonParse(text, m6) && songFromJson(m6, s6);
    const Json back6 = songToJson(s6);
    bool exact = ok6 && m6.find("modLinks") && !m6.find("modLinks")->array.empty() && m6.find("modLinks")->array[0].find("id");
    for (const auto& [key, v] : m6.object) {
      const Json* b = back6.find(key);
      if (!b || jsonStringify(*b) != jsonStringify(v)) {
        exact = false;
        std::printf("# M6 file: key %s differs\n", key.c_str());
      }
    }
    expect(exact, "a project saved with link ids (tests/fixtures/k476_mod_m6.gridline.json) is written back exactly, links and nextId included");
  }
}

// ---------------------------------------------------------------- 2. the exports (plan R1)

// The golden corpus: this fixture, the demo song (automation), the engine tests' song, the K-255 lanes
// project and the 0.7.8 links project of K-460 (macro, LFO and MIDI links with every old curve).
struct Item {
  std::string name;
  Song song;
};
std::vector<Item> corpus() {
  std::vector<Item> v;
  auto file = [&](const std::string& name, const char* fixture) {
    Song s;
    Json j;
    const std::string text = readAll(fixturePath(fixture));
    const bool ok = !text.empty() && jsonParse(text, j) && songFromJson(j, s);
    expect(ok, ("the corpus project opens: " + name).c_str());
    if (ok) v.push_back({name, s});
  };
  file("k476 baseline", "k476_mod_baseline.gridline.json");
  {
    Song s;
    std::string err;
    const bool ok = loadDemoTrack(s, &err);
    expect(ok, "the demo song opens");
    if (ok) v.push_back({"demo Gridline", s});
  }
  v.push_back({"test song", makeTestSong()});
  file("k255 lanes", "k255_lanes.gridline.json");
  file("k460 old links", "k460_old_links.gridline.json");  // (no notes: its trace is what counts)
  return v;
}

// The export of a corpus item: the whole song, or 16 bars of a long one (the demo: bars 65..80).
AudioBuffer corpusExport(const Item& it) {
  Tick start = 0, end = 0;
  for (const Clip& c : it.song.playlist) end = std::max(end, c.start + c.length);
  if (end <= 16 * 4 * static_cast<Tick>(it.song.ppq)) return exportOf(it.song, 1);
  RenderJob j;
  j.sampleRate = 48000;
  j.scope = RenderScope::Range;
  start = 64 * 4 * static_cast<Tick>(it.song.ppq);
  j.start = start;
  j.end = start + 16 * 4 * static_cast<Tick>(it.song.ppq);
  j.blockSize = 512;
  return renderAudio(it.song, j).audio;
}

// The control trace: every link and automation target's applied value (and its LFO-moved value) after
// each of 300 blocks of 256 frames, played from the start (song mode; pattern mode without a playlist),
// folded into one hash. Projects without notes still prove their links set the same values.
uint64_t traceOf(const Song& s) {
  std::vector<ParamId> pids;
  for (const ModLink& l : s.modLinks) pids.push_back({l.owner, l.index});
  for (const AutomationClip& a : s.automations) pids.push_back({a.owner, a.index});
  ProgramBuilder pb;
  pb.setSampleRate(kSr);
  AudioEngine eng(kSr);
  eng.setProgram(pb.build(s));
  if (s.playlist.empty() && !s.patterns.empty()) {
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(s.patterns[0].id);
  } else {
    eng.setMode(PlayMode::Song);
  }
  eng.play();
  std::vector<float> l(256), r(256);
  uint64_t h = 1469598103934665603ull;
  auto fold = [&](double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    for (int k = 0; k < 8; ++k) {
      h ^= (u >> (8 * k)) & 0xFF;
      h *= 1099511628211ull;
    }
  };
  for (int b = 0; b < 300; ++b) {
    eng.process(l.data(), r.data(), 256);
    for (const ParamId& p : pids) {
      double v = -1, w = -1;
      if (!pb.modulatedValue(p, v)) v = -2;
      if (!pb.lfoValue(p, w)) w = -2;
      fold(v), fold(w);
    }
  }
  eng.stop();
  return h;
}

void testExport() {
  Song s;
  if (!loadFixture(s)) {
    expect(false, "the fixture opens");
    return;
  }
  {
    const AudioBuffer a = exportOf(s, 1), b = exportOf(s, 4);
    float peak = 0;
    bool finite = true;
    for (float v : a.data) finite = finite && std::isfinite(v), peak = std::max(peak, std::fabs(v));
    expect(a.frames > 48000 && finite && peak > 0.01f, "the baseline project exports sound, finite");
    expect(a.frames == b.frames && a.data == b.data, "the same export with 1 and 4 mixer threads");
  }
  const std::string mk = machine();
  const char* w = std::getenv("GL_K476_GOLDEN_WRITE");
  std::map<std::string, std::string> have;
  {
    std::ifstream in(fixturePath("k476_mod_golden.tsv"));
    std::string line;
    while (std::getline(in, line)) {
      const size_t a = line.find('\t'), b = line.rfind('\t');
      if (a != std::string::npos && b != a) have[line.substr(0, b)] = line.substr(b + 1);
    }
  }
  std::ofstream out;
  if (w) out.open(w, std::ios::app);
  int checked = 0, differ = 0;
  const std::vector<Item> items = corpus();
  for (const Item& it : items) {
    for (int kind = 0; kind < 2; ++kind) {
      if (kind == 0 && it.song.playlist.empty()) continue;  // nothing to export (silence proves nothing)
      if (kind == 1 && it.song.modLinks.empty() && it.song.automations.empty()) continue;  // nothing to trace
      char h[24];
      std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(kind == 0 ? hashOf(corpusExport(it)) : traceOf(it.song)));
      const std::string name = it.name + (kind == 0 ? " export" : " trace");
      const std::string key = mk + "\t" + name;
      if (w) {
        out << key << "\t" << h << "\n";
        std::printf("# wrote %s %s\n", name.c_str(), h);
        continue;
      }
      const auto f = have.find(key);
      if (f == have.end()) {
        std::printf("# no golden hash for %s on %s (this run: %s)\n", name.c_str(), mk.c_str(), h);
        continue;
      }
      ++checked;
      if (f->second != h) {
        ++differ;
        std::printf("# differs: %s (%s, golden %s)\n", name.c_str(), h, f->second.c_str());
      }
    }
  }
  if (w) return;
  std::printf("# golden corpus: %d projects, %d hashes checked on %s, %d differ\n", static_cast<int>(items.size()), checked, mk.c_str(), differ);
  expect(differ == 0, "every corpus export and control trace is bit-identical to the one made before K-476");
  expect(checked > 0 || mk != "linux-x64", "the linux-x64 golden hashes are there");
}

// ---------------------------------------------------------------- 3. no allocation

void testNoAllocation() {
  Song s;
  if (!loadFixture(s)) return;
  ProgramBuilder pb;
  AudioEngine eng(kSr);
  eng.setMode(PlayMode::Song);
  eng.setProgram(pb.build(s));
  eng.play();
  std::vector<float> l(256), r(256);
  for (int k = 0; k < 16; ++k) eng.process(l.data(), r.data(), 256);
  gAllocs = 0;
  gCounting = true;
  for (int k = 0; k < 256; ++k) eng.process(l.data(), r.data(), 256);
  gCounting = false;
  if (gAllocs.load() != 0) std::printf("# %ld allocations while playing\n", gAllocs.load());
  expect(gAllocs.load() == 0, "playing the baseline project allocates nothing");
  eng.stop();
}

// ---------------------------------------------------------------- 4. stopped

void testStoppedMoves() {
  Song s;
  if (!loadFixture(s)) return;
  ProgramBuilder pb;
  AudioEngine eng(kSr);
  eng.setMode(PlayMode::Song);
  eng.setProgram(pb.build(s));
  std::vector<float> l(256), r(256);
  // LFO 2 is free running (2 Hz) on mixer 2's pan: it moves while stopped.
  const ParamId free = mixerParam(s.mixer[2].id, MixerParam::Pan);
  std::vector<double> seen;
  for (int k = 0; k < 40; ++k) {
    eng.process(l.data(), r.data(), 256);
    double v = 0;
    if (pb.lfoValue(free, v)) seen.push_back(v);
  }
  const auto mm = std::minmax_element(seen.begin(), seen.end());
  if (!seen.empty()) std::printf("# stopped: %zu values, %.4f..%.4f\n", seen.size(), *mm.first, *mm.second);
  else std::printf("# stopped: no live value\n");
  expect(seen.size() == 40 && *mm.second - *mm.first > 0.02, "a free board LFO moves its knob while the transport is stopped");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 2 && std::string(argv[1]) == "--write-m6-fixture") {  // the baseline project as M6 saves it
    Song s;
    if (!loadFixture(s)) return 1;
    keyModLinks(s);  // (as the first link edit, or sharing it, keys them)
    std::ofstream(argv[2]) << jsonStringify(songToJson(s));
    return 0;
  }
  if (argc > 2 && std::string(argv[1]) == "--write-fixture") {
    std::ofstream(argv[2]) << jsonStringify(songToJson(makeOldProject()));
    return 0;
  }
  testFile();
  testExport();
  testNoAllocation();
  testStoppedMoves();
  return finish();
}
