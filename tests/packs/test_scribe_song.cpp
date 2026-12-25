// Gridline - Scribe in the song (0.8.0 phase A): the instrument plays where the song is through the
// whole tempo map (ramps and changes), stops at the audio end a sent clip carries, is silent in pattern
// mode when it follows the song, the clip window maps time as the engine plays a tempo-synced clip,
// two Scribes on one file keep their own takes, and audio dropped on a Scribe loads into it.
// Silent: offline renders only.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/Automation.h"
#include "../../src/core/BrowserIndex.h"
#include "../../src/core/ExternalDrop.h"
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/Params.h"
#include "../../src/core/Platform.h"
#include "../../src/core/Project.h"
#include "../../src/engine/ClipOps.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/scribe/scribe.h"
#include "../../src/packs/scribe/scribe_song.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace fs = std::filesystem;
namespace lk = gl::pitch::link;
namespace sc = gl::pitch::scribe;
namespace ps = gl::packs::scribe;
using namespace gl;

namespace {

std::string gDir;
constexpr double kSr = 48000;

// Stereo noise (deterministic): any misplacement in time shows as a mismatch.
std::string writeNoise(const std::string& path, double seconds) {
  const size_t n = static_cast<size_t>(seconds * kSr);
  AudioBuffer b(2, n);
  uint64_t s = 0x9E3779B97F4A7C15ull;
  for (size_t i = 0; i < n; ++i) {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    const float v = static_cast<float>(static_cast<double>(s >> 11) / 9007199254740992.0 * 2.0 - 1.0) * 0.5f;
    b.data[i] = v;
    b.data[n + i] = v * 0.8f;
  }
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, static_cast<int>(kSr), 32);
  return path;
}

std::string writeVoice(const std::string& path, double seconds, uint64_t seed) {
  scribe_synth::Opts o;
  o.seed = seed;
  o.seconds = seconds;
  o.sr = kSr;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  AudioBuffer b(1, v.x.size());
  for (size_t i = 0; i < v.x.size(); ++i) b.data[i] = v.x[i];
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, static_cast<int>(kSr), 32);
  return path;
}

ObjectId addScribe(Song& s, const std::string& wav, double startBeat, double offset, bool follow = true) {
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "Scribe";
  ch.plugin = defaultPluginState(ps::kType);
  ch.plugin.data = wav;
  ch.plugin.params[ps::PFollow] = follow ? 1.f : 0.f;
  ch.plugin.params[ps::PStartBeat] = static_cast<float>(startBeat);
  ch.plugin.params[ps::POffset] = static_cast<float>(offset);
  ch.mixerTrack = s.masterId();
  s.channels.push_back(ch);
  return ch.id;
}

// The song runs `beats` long (an empty pattern's clip).
void songLength(Song& s, double beats) {
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Pattern;
  c.source = s.patterns.front().id;
  c.start = 0;
  c.length = static_cast<Tick>(beats * s.ppq);
  c.track = 9;
  s.playlist.push_back(c);
}

// Tempo automation through (tick, bpm) points (straight lines between them).
void tempoAuto(Song& s, const std::vector<std::pair<Tick, double>>& pts, AutoShape shape) {
  const auto desc = describeParam(s, songParam(SongParam::Tempo));
  AutomationClip ac;
  ac.id = s.allocateId();
  ac.owner = kSongId;
  ac.index = static_cast<uint32_t>(SongParam::Tempo);
  for (const auto& [t, bpm] : pts) ac.points.push_back({t, static_cast<float>(desc->toNormalized(bpm)), 0, shape});
  s.automations.push_back(ac);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Automation;
  c.source = ac.id;
  c.start = 0;
  c.length = pts.back().first + s.ppq;
  c.track = 10;
  s.playlist.push_back(c);
}

AudioBuffer render(const Song& s, bool patternMode = false) {
  RenderOptions ro;
  ro.sampleRate = static_cast<int>(kSr);
  ro.patternMode = patternMode;
  if (patternMode) ro.pattern = s.patterns.front().id;
  return renderSong(s, ro);
}

// How far the left channel of `out` over song seconds [t0, t1) is from the file's left channel heard at
// `srcOf(song second)`: the residual after the best gain, relative (0 = the same sound in the same place).
struct Fit {
  double gain = 0, resid = 1;
};
template <class F>
Fit fitTo(const AudioBuffer& out, const std::vector<float>& file, double t0, double t1, F srcOf) {
  double xy = 0, yy = 0;
  std::vector<double> ref;
  const size_t i0 = static_cast<size_t>(t0 * kSr), i1 = std::min(out.frames, static_cast<size_t>(t1 * kSr));
  for (size_t i = i0; i < i1; ++i) {
    const double f = srcOf(static_cast<double>(i) / kSr) * kSr;
    double r = 0;
    if (f >= 0) {
      const size_t k = static_cast<size_t>(f);
      const double u = f - static_cast<double>(k);
      if (k + 1 < file.size()) r = file[k] + u * (file[k + 1] - file[k]);
    }
    ref.push_back(r);
    xy += out.data[i] * r;
    yy += r * r;
  }
  Fit fit;
  if (yy <= 0) return fit;
  fit.gain = xy / yy;
  double e = 0;
  for (size_t i = i0; i < i1; ++i) {
    const double d = out.data[i] - fit.gain * ref[i - i0];
    e += d * d;
  }
  fit.resid = std::sqrt(e / (fit.gain * fit.gain * yy));
  return fit;
}

double peakOf(const AudioBuffer& b, double t0, double t1) {
  double p = 0;
  const size_t i0 = static_cast<size_t>(std::max(0.0, t0) * kSr), i1 = std::min(b.frames, static_cast<size_t>(t1 * kSr));
  for (size_t c = 0; c < b.channels; ++c)
    for (size_t i = i0; i < i1; ++i) p = std::max(p, static_cast<double>(std::fabs(b.data[c * b.frames + i])));
  return p;
}

// ---------------------------------------------------------------- R3: the tempo map ----
void testTempoMap() {
  const std::string wav = writeNoise(gDir + "/tm/noise.wav", 12.0);
  const SamplePtr smp = sampleCache().get(wav);
  expect(smp && smp->frames() > 0 && smp->sampleRate == kSr, "tempo map: the test audio reads back");
  if (!smp) return;
  const std::vector<float>& file = smp->left;
  struct Case {
    const char* name;
    std::vector<std::pair<Tick, double>> pts;
    AutoShape shape;
  };
  const Tick beat = 96;
  const std::vector<Case> cases = {
      {"a ramp from 100 to 160 BPM", {{0, 100}, {beat, 100}, {9 * beat, 160}, {16 * beat, 160}}, AutoShape::Curve},
      {"three tempo changes", {{0, 90}, {3 * beat, 90}, {3 * beat + 1, 150}, {6 * beat, 150}, {6 * beat + 1, 110}, {9 * beat, 110}, {9 * beat + 1, 70}, {16 * beat, 70}},
       AutoShape::Curve},
  };
  for (const Case& k : cases) {
    Song s = makeEmptySong();
    s.ppq = 96;
    tempoAuto(s, k.pts, k.shape);
    songLength(s, 16);
    addScribe(s, wav, 2.0, 0.5);
    TempoMap map;
    map.build(s);
    expect(!map.constant(), (std::string("tempo map: the song's tempo changes (") + k.name + ")").c_str());
    const AudioBuffer out = render(s);
    const double start = map.secondsAt(2.0 * beat), end = map.secondsAt(15.0 * beat);
    expect(peakOf(out, 0, start - 0.002) < 1e-6, (std::string("tempo map: silent before the start beat (") + k.name + ")").c_str());
    const Fit f = fitTo(out, file, start + 0.02, end, [&](double t) { return t - start + 0.5; });
    std::printf("  # %s: gain %.4f, residual %.6f\n", k.name, f.gain, f.resid);
    expect(f.gain > 0.05 && f.resid < 1e-3,
           (std::string("tempo map: the audio plays where the song is, through the whole map, no jumps or fades (") + k.name + ")").c_str());
  }
}

// ---------------------------------------------------------------- R7: pattern mode ----
void testPatternMode() {
  const std::string wav = writeNoise(gDir + "/pm/noise.wav", 4.0);
  Song s = makeEmptySong();
  s.patterns.front().bars = 1;
  addScribe(s, wav, 0.0, 0.0);
  const AudioBuffer out = render(s, true);
  expect(out.frames > 0 && peakOf(out, 0, 10) == 0, "pattern mode: a Scribe that follows the song is silent (it plays in song mode only)");
  // played by notes: a note in the pattern plays it from its start
  Song n = makeEmptySong();
  n.patterns.front().bars = 1;
  const ObjectId ch = addScribe(n, wav, 0.0, 0.0, false);
  Note note;
  note.start = 0;
  note.length = 192;
  note.pitch = 60;
  n.patterns.front().notes[ch].push_back(note);
  const AudioBuffer on = render(n, true);
  expect(peakOf(on, 0.05, 1.5) > 0.01, "pattern mode: played by notes, a note plays the audio");
}

// ---------------------------------------------------------------- R4: the audio end ----
void testAudioEnd() {
  const std::string wav = writeNoise(gDir + "/ae/noise.wav", 8.0);
  // a clip trimmed at both ends, sent to Scribe: the instrument plays exactly the clip's span
  Song s = makeEmptySong();
  s.tempo = 120;
  songLength(s, 12);
  Channel smp;
  smp.id = s.allocateId();
  smp.name = "Noise";
  smp.plugin = defaultPluginState("gl.sampler");
  smp.plugin.data = wav;
  smp.mixerTrack = s.masterId();
  smp.audioClip = true;
  s.channels.push_back(smp);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = smp.id;
  c.start = 2 * s.ppq;       // beat 2 (1 s at 120 BPM)
  c.audioStart = 1.25;       // trimmed at its start
  c.length = 4 * s.ppq;      // trimmed at its end: 2 s of the file's 8
  c.track = 0;
  s.playlist.push_back(c);
  const AudioBuffer clipOut = render(s);
  Song t = s;
  t.clip(c.id)->muted = true;
  const ObjectId sch = addScribe(t, wav, 0, 0);
  ps::sendParams(s, c, t.channel(sch)->plugin.params);
  const AudioBuffer sent = render(t);
  const SamplePtr src = sampleCache().get(wav);
  if (!src) return;
  const std::vector<float>& file = src->left;
  const Fit fc = fitTo(clipOut, file, 1.02, 2.98, [](double sec) { return sec - 1.0 + 1.25; });
  const Fit fs2 = fitTo(sent, file, 1.02, 2.98, [](double sec) { return sec - 1.0 + 1.25; });
  std::printf("  # clip: gain %.4f resid %.6f; sent: gain %.4f resid %.6f\n", fc.gain, fc.resid, fs2.gain, fs2.resid);
  expect(fc.resid < 1e-3 && fs2.resid < 1e-3, "audio end: the sent Scribe plays the clip's audio in the clip's place");
  expect(peakOf(sent, 0, 0.998) < 1e-6, "audio end: silent before the clip's start");
  const double after = peakOf(sent, 3.0 + 0.012, 6.0);
  std::printf("  # after the clip's end: peak %.6f\n", after);
  expect(after < 1e-6, "audio end: silent after the clip's end (the trimmed end is carried)");
  // a short state (saved before the audio end) plays to the file's end, as before
  {
    PluginState old;
    old.type = ps::kType;
    old.params = {0.f, 1.f, 0.f, 0.f, 0.f};
    normalizePluginState(old);
    expect(old.params.size() == static_cast<size_t>(ps::PCount) && old.params.back() == 0.f, "audio end: an old state gets 0 (to the file's end)");
  }
}

// ---------------------------------------------------------------- R5: synced clip time map ----
void testClipTime() {
  const std::string wav = writeNoise(gDir + "/ct/noise.wav", 8.0);
  Song s = makeEmptySong();
  s.tempo = 140;
  Channel smp;
  smp.id = s.allocateId();
  smp.plugin = defaultPluginState("gl.sampler");
  smp.plugin.data = wav;
  smp.mixerTrack = s.masterId();
  smp.audioClip = true;
  s.channels.push_back(smp);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = smp.id;
  c.start = 192;
  c.audioStart = 0.5;
  c.length = 8 * 96;
  c.syncBpm = 100;  // made at 100 BPM, follows the song's 140
  s.playlist.push_back(c);
  TempoMap map;
  map.build(s);
  for (int pass = 0; pass < 2; ++pass) {
    const ps::SongTime t = ps::clipTime(s, c);
    double worst = 0, round = 0;
    for (double tick = 192; tick <= 192 + 8 * 96; tick += 17.5) {
      worst = std::max(worst, std::fabs(t.secOf(tick) - clipSourceAt(s, c, map, tick)));
      round = std::max(round, std::fabs(t.tickOf(t.secOf(tick)) - tick));
    }
    std::printf("  # %s: worst %.6f s, round trip %.6f ticks\n", pass ? "stretched" : "synced", worst, round);
    expect(worst < 1e-6 && round < 1e-6,
           pass ? "clip window: a stretched clip's time maps as the engine plays it" : "clip window: a tempo-synced clip's time maps as the engine plays it (not at the file's rate)");
    c.syncBpm = 0;  // second pass: an unsynced clip stretched to twice its length
    c.stretch = 2;
  }
}

// ---------------------------------------------------------------- R6: two Scribes, one file ----
// The service owner the app gives a Scribe instrument (its channel's own).
std::string ownerFor(const std::string& wav, ObjectId ch) { return lk::pluginOwner(wav, ch); }

bool seeded(const sc::Model& m) { return !m.notes.empty(); }

void testTwoOnOneFile() {
  lk::Service& svc = lk::Service::get();
  const std::string wav = writeVoice(gDir + "/two/voice.wav", 3.0, 17);
  const SamplePtr raw = sampleCache().get(wav);
  const ObjectId chA = 41, chB = 42;
  const std::string oA = ownerFor(wav, chA), oB = ownerFor(wav, chB);
  sc::Model a, b;
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(120);
  // the app's tick: each instrument in turn, every few ms
  auto tick = [&] {
    sc::Model wb;
    if (svc.update(oA, raw, a, &wb)) a = wb;
    if (svc.update(oB, raw, b, &wb)) b = wb;
  };
  while (std::chrono::steady_clock::now() < end && !(seeded(a) && seeded(b))) {
    tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  expect(seeded(a) && seeded(b), "two on one file: both are seeded");
  lk::ops::movePitch(a, {}, 2);
  lk::ops::movePitch(b, {}, -3);
  bool both = false;
  while (std::chrono::steady_clock::now() < end && !both) {
    tick();
    both = svc.status(oA).takeReady && svc.status(oB).takeReady;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  std::printf("  # A %s take %d, B %s take %d\n", lk::phaseName(svc.status(oA).phase), svc.status(oA).takeReady ? 1 : 0, lk::phaseName(svc.status(oB).phase),
              svc.status(oB).takeReady ? 1 : 0);
  expect(both, "two on one file: each renders its own take (they do not cancel each other)");
  PluginState sa = defaultPluginState(ps::kType), sb = sa;
  sa.data = sb.data = wav;
  sa.model = jsonCompact(sc::toJson(a));
  sb.model = jsonCompact(sc::toJson(b));
  ChannelAux xa, xb;
  packs::prepareAux(sa, xa);  // (an offline build: the takes are read in)
  packs::prepareAux(sb, xb);
  const SamplePtr takeA = xa.sample(0), takeB = xb.sample(0);
  expect(takeA && takeB && takeA != raw && takeB != raw && takeA->path != takeB->path, "two on one file: each plays its own take");
  // B edited again: until its new take is ready it keeps playing its own last take, never A's
  lk::ops::movePitch(b, {}, 1);
  sc::Model wb;
  svc.update(oB, raw, b, &wb);  // (the editor hands the new model over as it makes the edit)
  sb.model = jsonCompact(sc::toJson(b));
  ChannelAux xb2;
  {
    SampleCache::NonBlocking app;
    packs::prepareAux(sb, xb2);
  }
  const SamplePtr meanwhile = xb2.sample(0);
  std::printf("  # B meanwhile plays %s\n", meanwhile ? meanwhile->path.c_str() : "(none)");
  expect(meanwhile && takeA && meanwhile->path != takeA->path, "two on one file: while B's new take renders, B never plays A's take");
  expect(meanwhile && takeB && meanwhile->path == takeB->path, "two on one file: while B's new take renders, B plays its own last take");
  expect(svc.status(oA).takeReady && svc.status(oA).phase == lk::Phase::Ready, "two on one file: A's status is its own (ready while B renders)");
  svc.waitIdle(30000);
}

// ---------------------------------------------------------------- R1, R2: drops ----
void testDrops() {
  using browse::DropAction;
  using browse::DropTarget;
  browse::DropItem audio;
  audio.kind = browse::Kind::Audio;
  browse::DropItem midi;
  midi.kind = browse::Kind::Midi;
  const bool window = xdrop::sampleSlot(ps::kType) != xdrop::SampleSlot::None;
  const bool row = xdrop::rowTakesSample(ps::kType);
  expect(window && row, "drops: Scribe takes a dropped audio file (its window and its channel row)");
  expect(browse::dropAction(audio, DropTarget::PluginWindow, ps::kType, window) == DropAction::LoadSample, "drops: audio on Scribe's window loads into it");
  expect(browse::dropAction(audio, DropTarget::Rack, ps::kType, row) == DropAction::ReplaceSample,
         "drops: audio on a Scribe channel row loads into that Scribe (never a Sampler in its place, never a new channel)");
  expect(browse::dropAction(midi, DropTarget::PluginWindow, ps::kType, window) == DropAction::None, "drops: a MIDI file on Scribe's window is refused");
  expect(xdrop::withSample(ps::kType, "/old.wav", "/new.wav") == "/new.wav", "drops: the dropped file is Scribe's audio");
}

}  // namespace

int main(int argc, char** argv) {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its engine
  if (argc >= 3 && std::string(argv[1]) == "--write-edited-model") {
    // --write-edited-model <out.json>: a Scribe model with one note moved up a whole tone (the drop app test's
    // "Scribe with note edits")
    sc::Model m;
    m.src = {"", kSr, static_cast<int64_t>(2 * kSr), 1};
    sc::NoteEdit e;
    e.id = "a.0";
    e.t0 = 4800, e.t1 = 43200;
    e.orig = 60.f;
    e.pitch = 62.f;
    m.notes.push_back(e);
    const std::string text = jsonCompact(sc::toJson(m));
    std::FILE* f = std::fopen(argv[2], "wb");
    if (!f) return 1;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    return 0;
  }
  gDir = (fs::temp_directory_path() / ("gl_scribe_song_" + std::to_string(gl::platform::processId()))).string();
  fs::remove_all(gDir);
  fs::create_directories(gDir + "/proj/Audio");
  lk::Service::get().setFolders(gDir + "/proj", gDir + "/cache");
  testDrops();
  testClipTime();
  testTempoMap();
  testPatternMode();
  testAudioEnd();
  testTwoOnOneFile();
  lk::Service::get().waitIdle(30000);
  std::error_code ec;
  fs::remove_all(gDir, ec);
  return finish();
}
