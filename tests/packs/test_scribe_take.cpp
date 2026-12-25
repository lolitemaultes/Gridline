// Gridline - Scribe's take and its ways in and out on the document (0.8.0, Scribe phases C-E; scribe_take.h):
//   C  a clip sent into Scribe keeps its trims, fades, gain and place (it plays the same sound where the clip
//      played it); a stretched clip is made into a file first; one undo step; old states load unchanged.
//   D  Record arms the mixer track Scribe plays on (a free one off the master); a recorded take loads in; the
//      takes of a loop recording are listed and swapped.
//   E  the take as a file (the same samples the engine plays), render in place and place on the playlist (each
//      nulls against the live Scribe), notes to a pattern (count, pitches, places), and the MCP / Lua runner.
// Silent: offline renders only.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "../../src/core/Automation.h"
#include "../../src/core/Document.h"
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Platform.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/Render.h"
#include "../../src/engine/Sample.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/packs/scribe/scribe.h"
#include "../../src/packs/scribe/scribe_song.h"
#include "../../src/packs/scribe/scribe_take.h"
#include "../Check.h"

namespace fs = std::filesystem;
namespace lk = gl::pitch::link;
namespace sc = gl::pitch::scribe;
namespace ps = gl::packs::scribe;
namespace tk = gl::packs::scribe::take;
using namespace gl;

namespace {

std::string gDir;
constexpr double kSr = 48000;

std::string writeNoise(const std::string& path, double seconds, uint64_t seed = 0x9E3779B97F4A7C15ull) {
  const size_t n = static_cast<size_t>(seconds * kSr);
  AudioBuffer b(2, n);
  uint64_t s = seed;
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

// Three held voices per chord (harmonic tones with a soft attack and release), for the editor's chords and parts
// look: C4 E4 G4, then F4 A4 C5, then G4 B4 D5, each `chord` seconds long.
std::string writeChords(const std::string& path, double chord) {
  const double chords[3][3] = {{60, 64, 67}, {65, 69, 72}, {67, 71, 74}};
  const size_t per = static_cast<size_t>(chord * kSr), n = per * 3;
  AudioBuffer b(2, n);
  for (size_t i = 0; i < n; ++i) {
    const size_t c = i / per, k = i % per;
    const double t = static_cast<double>(k) / kSr, env = std::min({1.0, t / 0.03, (chord - t) / 0.05});
    double v = 0;
    for (double m : chords[c]) {
      const double f = 440.0 * std::pow(2.0, (m - 69) / 12.0);
      for (int h = 1; h <= 4; ++h) v += std::sin(2 * M_PI * f * h * static_cast<double>(i) / kSr) / (h * 1.5);
    }
    b.data[i] = b.data[n + i] = static_cast<float>(v * env * 0.12);
  }
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, static_cast<int>(kSr), 32);
  return path;
}

Song baseSong(double beats) {
  Song s = makeEmptySong();
  s.ppq = 96;
  s.tempo = 120;
  Clip c;  // the song runs `beats` long
  c.id = s.allocateId();
  c.kind = ClipKind::Pattern;
  c.source = s.patterns.front().id;
  c.length = static_cast<Tick>(beats * s.ppq);
  c.track = 20;
  if (s.tracks.size() < 21) s.tracks.resize(21);
  s.playlist.push_back(c);
  return s;
}

ObjectId addScribe(Song& s, const std::string& wav, double startBeat, double offset, double end = 0) {
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "Lead";
  ch.plugin = defaultPluginState(ps::kType);
  ch.plugin.data = wav;
  ch.plugin.params[ps::PStartBeat] = static_cast<float>(startBeat);
  ch.plugin.params[ps::POffset] = static_cast<float>(offset);
  ch.plugin.params[ps::PEnd] = static_cast<float>(end);
  ch.mixerTrack = s.masterId();
  s.channels.push_back(ch);
  return ch.id;
}

// An audio clip on its own sampler channel playing `wav`.
ObjectId addClip(Song& s, const std::string& wav, Tick start, Tick length, int track, double audioStart = 0, double audioEnd = 0) {
  Channel ch;
  ch.id = s.allocateId();
  ch.name = fs::path(wav).stem().string();
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = wav;
  ch.audioClip = true;
  ch.mixerTrack = s.masterId();
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.start = start;
  c.length = length;
  c.track = track;
  c.audioStart = audioStart;
  c.audioEnd = audioEnd;
  if (static_cast<int>(s.tracks.size()) <= track) s.tracks.resize(static_cast<size_t>(track) + 1);
  s.playlist.push_back(c);
  return c.id;
}

AudioBuffer render(const Song& s) {
  RenderOptions ro;
  ro.sampleRate = static_cast<int>(kSr);
  return renderSong(s, ro);
}

// The largest difference of two renders over song seconds [t0, t1) in dBFS (-200: equal).
double diffDb(const AudioBuffer& a, const AudioBuffer& b, double t0, double t1) {
  double m = 0;
  const size_t i0 = static_cast<size_t>(t0 * kSr), i1 = std::min({a.frames, b.frames, static_cast<size_t>(t1 * kSr)});
  for (size_t c = 0; c < std::min(a.channels, b.channels); ++c)
    for (size_t i = i0; i < i1; ++i) m = std::max(m, static_cast<double>(std::fabs(a.data[c * a.frames + i] - b.data[c * b.frames + i])));
  return m > 0 ? 20.0 * std::log10(m) : -200.0;
}

double peakDb(const AudioBuffer& b, double t0, double t1) {
  double p = 0;
  const size_t i0 = static_cast<size_t>(std::max(0.0, t0) * kSr), i1 = std::min(b.frames, static_cast<size_t>(t1 * kSr));
  for (size_t c = 0; c < b.channels; ++c)
    for (size_t i = i0; i < i1; ++i) p = std::max(p, static_cast<double>(std::fabs(b.data[c * b.frames + i])));
  return p > 0 ? 20.0 * std::log10(p) : -200.0;
}

const Channel* chan(const Song& s, ObjectId id) { return s.channel(id); }
float par(const Song& s, ObjectId id, int k) {
  const Channel* c = s.channel(id);
  return c && k < static_cast<int>(c->plugin.params.size()) ? c->plugin.params[static_cast<size_t>(k)] : -1.f;
}

// ---------------------------------------------------------------- the parameters ----
void testParams() {
  const PluginInfo* pi = findPlugin(ps::kType);
  expect(pi && pi->params.size() == static_cast<size_t>(ps::PCount) && ps::PCount == 8, "params: Scribe has 8 parameters (Fade in, Fade out added)");
  if (!pi) return;
  expect(pi->params[ps::PFadeIn].def == 0 && pi->params[ps::PFadeOut].def == 0, "params: the fades default to 0 (nothing changes)");
  // a 0.7.x / phase A state (5 or 6 parameters) loads as it was: padded with the new defaults
  PluginState old = defaultPluginState(ps::kType);
  old.params.resize(6);
  old.params[ps::PLevel] = -3.f;
  normalizePluginState(old);
  expect(old.params.size() == static_cast<size_t>(ps::PCount) && old.params[ps::PFadeIn] == 0 && old.params[ps::PFadeOut] == 0 && old.params[ps::PLevel] == -3.f,
         "params: an old 6-parameter state is padded with zero fades, its values kept");
  // and it sounds the same as before: an old state and a new one with zero fades render bit-equal
  const std::string wav = writeNoise(gDir + "/params/noise.wav", 4.0);
  Song a = baseSong(8), b = baseSong(8);
  const ObjectId ia = addScribe(a, wav, 1, 0.25, 3.0);
  const ObjectId ib = addScribe(b, wav, 1, 0.25, 3.0);
  a.channel(ia)->plugin.params.resize(6);  // (the engine reads a short state with the defaults)
  (void)ib;
  expect(diffDb(render(a), render(b), 0, 4.0) < -200 + 1, "params: an old short state renders bit-equal to the new defaults");
  // the fades: silent at the offset, full after the fade in, silent again at the end
  Song f = baseSong(8);
  const ObjectId id = addScribe(f, wav, 1, 0.25, 3.0);
  f.channel(id)->plugin.params[ps::PFadeIn] = 200.f;
  f.channel(id)->plugin.params[ps::PFadeOut] = 300.f;
  const AudioBuffer out = render(f), ref = render(b);
  // song second 0.5 = beat 1 = audio 0.25 s; the end (3.0 s) at song 3.25 s
  expect(peakDb(out, 0.5, 0.502) < peakDb(ref, 0.5, 0.502) - 20, "fades: the fade in starts from silence");
  expect(diffDb(out, ref, 0.75, 2.9) < -120, "fades: after the fade in and before the fade out the sound is untouched");
  expect(peakDb(out, 3.245, 3.25) < peakDb(ref, 3.245, 3.25) - 20, "fades: the fade out reaches silence at the end");
}

// ---------------------------------------------------------------- C: a clip into Scribe ----
void testSendClip() {
  const std::string wav = writeNoise(gDir + "/send/take.wav", 6.0, 7);
  Song s = baseSong(16);
  // the clip: bar 2 (beat 4), plays 1.0 .. 3.5 s of the file, gain 0.5, no fades
  const ObjectId clip = addClip(s, wav, 4 * 96, static_cast<Tick>(2.5 * 2 * 96), 2, 1.0, 3.5);
  s.clip(clip)->gain = 0.5f;
  const AudioBuffer before = render(s);
  Document d(s);
  std::string why;
  const ObjectId scribe = tk::sendClip(d, clip, kNoId, -1, gDir + "/send/Rendered", kSr, &why);
  expect(scribe != kNoId, ("send: a new Scribe from the clip (" + why + ")").c_str());
  if (scribe == kNoId) return;
  const Song& t = d.song();
  expect(std::fabs(par(t, scribe, ps::PStartBeat) - 4.f) < 1e-6 && std::fabs(par(t, scribe, ps::POffset) - 1.f) < 1e-6 &&
             std::fabs(par(t, scribe, ps::PEnd) - 3.5f) < 1e-4,
         "send: start beat 4, offset 1.0 s, end 3.5 s (the clip's trims)");
  expect(std::fabs(par(t, scribe, ps::PLevel) - static_cast<float>(20.0 * std::log10(0.5))) < 1e-4, "send: the clip's gain as Scribe's level");
  expect(t.clip(clip) && t.clip(clip)->muted, "send: the clip is muted");
  const AudioBuffer after = render(t);
  // (the clip: 2.0 s to 4.5 s of the song, 1.0 s to 3.5 s of the file). Scribe declicks the end it was given over
  // 2 ms where the clip, whose window simply ends there, cuts hard: compared outside that declick.
  const double nul = diffDb(before, after, 0, 4.498);
  std::printf("  # send: Scribe vs the clip %.1f dB (to 2 ms before the end)\n", nul);
  expect(nul < -90, "send: Scribe plays exactly the clip's span where the clip played it (null under -90 dBFS)");
  expect(peakDb(after, 4.4995, 4.5) < peakDb(before, 4.4995, 4.5) - 6, "send: Scribe declicks its end (the last 2 ms fade out)");
  expect(peakDb(after, 0, 1.999) < -200 + 1 && peakDb(after, 4.501, 8.0) < -200 + 1, "send: nothing before the clip's start or after its end");
  d.undo();
  expect(d.song().channels.size() == s.channels.size() && d.song().clip(clip) && !d.song().clip(clip)->muted, "send: one undo step brings the clip back, unmuted");
  // into an existing Scribe, with the clip's fades
  Song s2 = baseSong(16);
  const ObjectId c2 = addClip(s2, wav, 2 * 96, 4 * 96, 2, 0.5, 0);
  s2.clip(c2)->fadeIn = 0.1, s2.clip(c2)->fadeOut = 0.25;
  const ObjectId sc2 = addScribe(s2, gDir + "/none.wav", 0, 0);
  Document d2(s2);
  expect(tk::sendClip(d2, c2, sc2, -1, gDir + "/send/Rendered", kSr, &why) == sc2, "send: into an existing Scribe");
  expect(chan(d2.song(), sc2)->plugin.data == wav && std::fabs(par(d2.song(), sc2, ps::PFadeIn) - 100.f) < 1e-3 &&
             std::fabs(par(d2.song(), sc2, ps::PFadeOut) - 250.f) < 1e-3,
         "send: the clip's file and fades (ms) go into the Scribe");
  // a clip longer than its audio window (it stops at the window's end): Scribe ends there too
  Song s4 = baseSong(16);
  const ObjectId c4 = addClip(s4, wav, 0, 8 * 96, 2, 0.25, 1.25);
  Document d4(s4);
  const ObjectId sc4 = tk::sendClip(d4, c4, kNoId, -1, gDir + "/send/Rendered", kSr, &why);
  expect(sc4 != kNoId && std::fabs(par(d4.song(), sc4, ps::PEnd) - 1.25f) < 1e-4,
         ("send: a clip longer than its audio window ends where the window ends (end " + std::to_string(par(d4.song(), sc4, ps::PEnd)) + ")").c_str());
  // a stretched clip: consolidated to a file first (Scribe plays files at their own rate)
  Song s3 = baseSong(16);
  const ObjectId c3 = addClip(s3, wav, 0, 8 * 96, 2, 0, 2.0);
  s3.clip(c3)->stretch = 2.0;
  Document d3(s3);
  const size_t undo0 = d3.history().position();
  const ObjectId sc3 = tk::sendClip(d3, c3, kNoId, -1, gDir + "/send/Rendered", kSr, &why);
  expect(sc3 != kNoId, ("send: a stretched clip (" + why + ")").c_str());
  if (sc3 != kNoId) {
    const std::string f = chan(d3.song(), sc3)->plugin.data;
    expect(f != wav && f.find("Rendered") != std::string::npos && fs::exists(f), "send: a stretched clip is made into a file first, and Scribe plays that");
    expect(!d3.song().clip(c3), "send: ... which replaces the stretched clip (consolidated)");
    expect(d3.history().position() == undo0 + 1, "send: consolidate and send are one undo step");
    d3.undo();
    expect(d3.song().clip(c3) && !d3.song().clip(c3)->muted, "send: undo brings the stretched clip back");
  }
  expect(ps::plainRate(s, *s.clip(clip)) && !ps::plainRate(s3, *s3.clip(c3)), "send: a plain clip plays as it is, a stretched one does not");
}

// ---------------------------------------------------------------- E: the take out ----
void testTakeOut() {
  const std::string wav = writeNoise(gDir + "/out/voice.wav", 5.0, 11);
  Song s = baseSong(16);
  const ObjectId id = addScribe(s, wav, 2, 0.5, 3.5);
  s.channel(id)->plugin.params[ps::PLevel] = -6.f;
  s.channel(id)->plugin.params[ps::PFadeIn] = 50.f;
  s.channel(id)->plugin.params[ps::PFadeOut] = 80.f;
  // the span as a file: exactly the samples Scribe plays (no edits: the file itself)
  AudioBuffer span;
  double sr = 0;
  std::string why;
  expect(tk::renderSpan(s, id, span, sr, &why) && sr == kSr && span.frames == static_cast<size_t>(3.0 * kSr), "out: the span is 3.0 s at the file's rate");
  const SamplePtr src = sampleCache().get(wav);
  bool same = src && span.frames > 0;
  for (size_t i = 0; same && i < span.frames; ++i)
    same = span.data[i] == src->left[i + static_cast<size_t>(0.5 * kSr)] && span.data[span.frames + i] == src->right[i + static_cast<size_t>(0.5 * kSr)];
  expect(same, "out: the take's samples are the audio's from the offset to the end, bit-equal");
  const std::string file = gDir + "/out/take.wav";
  expect(tk::writeSpan(s, id, file, &why), "out: export writes the file");
  const SamplePtr back = sampleCache().get(file);
  bool eq = back && back->frames() == span.frames;
  for (size_t i = 0; eq && i < span.frames; ++i) eq = back->left[i] == span.data[i] && back->right[i] == span.data[span.frames + i];
  expect(eq, "out: the exported WAV holds exactly those samples (bit-equal)");
  // render in place: the clip nulls against the live Scribe, Scribe muted, one undo step
  const AudioBuffer live = render(s);
  {
    Document d(s);
    const size_t u = d.history().position();
    const ObjectId clip = tk::renderInPlace(d, id, gDir + "/out/Rendered", &why);
    expect(clip != kNoId, ("render in place: a clip (" + why + ")").c_str());
    if (clip != kNoId) {
      expect(d.song().channel(id)->muted, "render in place: Scribe is muted");
      expect(d.history().position() == u + 1, "render in place: one undo step");
      const Clip* c = d.song().clip(clip);
      expect(c && c->start == 2 * 96, "render in place: the clip starts at Scribe's start beat");
      const double nul = diffDb(live, render(d.song()), 0, 8.0);
      std::printf("  # render in place vs live %.1f dB\n", nul);
      expect(nul < -90, "render in place: the clip sounds as the live Scribe (its level and fades on the clip), null under -90 dBFS");
    }
  }
  // place on the playlist: a clip that plays the same audio with the notes kept as its link
  {
    Song s2 = s;
    sc::Model m;
    m.src = {"", kSr, static_cast<int64_t>(5 * kSr), 2};
    sc::NoteEdit e;
    e.id = "a.0";
    e.t0 = static_cast<int64_t>(kSr), e.t1 = static_cast<int64_t>(2 * kSr);
    m.notes.push_back(e);  // (an untouched note: it plays the file as it is)
    s2.channel(id)->plugin.model = jsonCompact(sc::toJson(m));
    s2.channel(id)->plugin.params[ps::PFadeIn] = s2.channel(id)->plugin.params[ps::PFadeOut] = 0.f;
    Document d(s2);
    const ObjectId clip = tk::placeOnPlaylist(d, id, &why);
    expect(clip != kNoId, ("place: a clip (" + why + ")").c_str());
    if (clip != kNoId) {
      const Clip* c = d.song().clip(clip);
      sc::Model got;
      expect(c && lk::clipModel(c->scribe, got) && got.notes.size() == 1 && got.notes[0].id == "a.0", "place: the clip keeps the notes (its link holds Scribe's model)");
      expect(c && std::fabs(c->audioStart - 0.5) < 1e-9 && std::fabs(c->audioEnd - 3.5) < 1e-6 && c->start == 2 * 96, "place: the clip's trims and place are Scribe's");
      expect(d.song().channel(id)->muted, "place: Scribe is muted");
      Song plain = s2;
      Song placed = d.song();
      for (Clip& k : placed.playlist) k.scribe.clear();  // (compare the audio path alone: the link's take renders on a worker)
      const double nul = diffDb(render(plain), render(placed), 0, 3.998);  // (to Scribe's 2 ms end declick, as above)
      std::printf("  # place vs live %.1f dB\n", nul);
      expect(nul < -90, "place: the clip plays the audio where Scribe played it, null under -90 dBFS");
      d.undo();
      expect(!d.song().clip(clip) && !d.song().channel(id)->muted, "place: one undo step");
    }
  }
}

// ---------------------------------------------------------------- E: notes to a pattern ----
void testNotesToPattern() {
  Song s = baseSong(16);
  const ObjectId id = addScribe(s, gDir + "/out/voice.wav", 4, 0.5);
  sc::Model m;
  m.src = {"", kSr, static_cast<int64_t>(5 * kSr), 1};
  const double secs[][2] = {{0.1, 0.4}, {1.0, 1.5}, {1.5, 2.25}, {3.0, 3.5}};  // (the first before the offset: left out)
  const float pitch[] = {57.f, 60.2f, 62.6f, 64.f};
  for (int k = 0; k < 4; ++k) {
    sc::NoteEdit e;
    e.id = "a." + std::to_string(k);
    e.t0 = static_cast<int64_t>(secs[k][0] * kSr), e.t1 = static_cast<int64_t>(secs[k][1] * kSr);
    e.orig = pitch[k];
    e.pitch = pitch[k];
    e.gainDb = k == 3 ? -6.f : 0.f;
    m.notes.push_back(e);
  }
  s.channel(id)->plugin.model = jsonCompact(sc::toJson(m));
  Document d(s);
  std::string why;
  const ObjectId ch = tk::notesToPattern(d, id, "gl.synth", &why);
  expect(ch != kNoId, ("pattern: a new channel (" + why + ")").c_str());
  if (ch == kNoId) return;
  const Song& t = d.song();
  expect(t.channel(ch)->plugin.type == "gl.synth", "pattern: the new channel plays the instrument asked for");
  const Pattern* pat = nullptr;
  for (const Pattern& p : t.patterns)
    if (p.notes.count(ch)) pat = &p;
  expect(pat && pat->notes.at(ch).size() == 3, "pattern: three notes (the one before the offset is not played, so not written)");
  if (!pat) return;
  const std::vector<Note>& n = pat->notes.at(ch);
  // 120 BPM, 96 ppq: one second is 192 ticks; audio 1.0 s plays 0.5 s after the start beat
  expect(n[0].pitch == 60 && n[1].pitch == 63 && n[2].pitch == 64, "pattern: the edited pitches rounded");
  expect(n[0].start == 96 && n[0].length == 96 && n[1].start == 192 && n[1].length == 144 && n[2].start == 480, "pattern: starts and lengths through the tempo map");
  expect(n[0].velocity == 100 && n[2].velocity == 50, "pattern: velocity from the note's level");
  const Clip* pc = nullptr;
  for (const Clip& c : t.playlist)
    if (c.kind == ClipKind::Pattern && c.pattern == pat->id) pc = &c;
  expect(pc && pc->start == 4 * 96, "pattern: its clip sits at Scribe's start beat");
  const size_t u = d.history().position();
  d.undo();
  expect(!d.song().channel(ch) && d.history().position() == u - 1, "pattern: one undo step");
}

// ---------------------------------------------------------------- D: recording ----
void testRecord() {
  const std::string a = writeNoise(gDir + "/rec/take 1.wav", 2.0, 21), b = writeNoise(gDir + "/rec/take 2.wav", 2.0, 22),
                    c = writeNoise(gDir + "/rec/take 3.wav", 2.0, 23);
  Song s = baseSong(16);
  const ObjectId id = addScribe(s, "", 0, 0);
  Document d(s);
  std::string why;
  expect(tk::armRecord(d, id, true, &why), ("record: arm (" + why + ")").c_str());
  const Channel* ch = d.song().channel(id);
  const MixerTrack* m = ch ? d.song().mixerTrack(ch->mixerTrack) : nullptr;
  expect(m && ch->mixerTrack != d.song().masterId() && m->armed && m->input == 0, "record: Scribe moves off the master onto a free track, armed, input 1");
  expect(tk::recordTargets().count(id) == 1, "record: Scribe waits for the take");
  d.undo();
  expect(d.song().channel(id)->mixerTrack == d.song().masterId(), "record: arming is one undo step");
  tk::recordTargets().clear();
  // a loop recording's three passes (one take group); the last one loads in
  Song r = baseSong(16);
  const ObjectId sid = addScribe(r, "", 0, 0);
  ObjectId clips[3];
  const std::string files[3] = {a, b, c};
  for (int k = 0; k < 3; ++k) {
    clips[k] = addClip(r, files[k], 4 * 96, 4 * 96, 3 + k, 0.01, 0);
    r.clip(clips[k])->takeGroup = 900;
    r.clip(clips[k])->take = k;
  }
  Document dr(r);
  expect(tk::takesOf(dr.song(), sid).empty(), "takes: none while Scribe holds no take");
  expect(tk::loadTake(dr, sid, clips[2]), "takes: the last pass loads");
  expect(chan(dr.song(), sid)->plugin.data == c && std::fabs(par(dr.song(), sid, ps::PStartBeat) - 4.f) < 1e-6 &&
             std::fabs(par(dr.song(), sid, ps::POffset) - 0.01f) < 1e-6,
         "takes: its file, its start beat and its latency-corrected start");
  expect(dr.song().clip(clips[2])->muted, "takes: the take clip stays on the playlist, muted");
  ObjectId cur = kNoId;
  const std::vector<ObjectId> v = tk::takesOf(dr.song(), sid, &cur);
  expect(v.size() == 3 && v[0] == clips[0] && v[2] == clips[2] && cur == clips[2], "takes: the three passes in order, the third current");
  expect(tk::loadTake(dr, sid, clips[0]) && chan(dr.song(), sid)->plugin.data == a, "takes: swap to the first pass");
  dr.undo();
  expect(chan(dr.song(), sid)->plugin.data == c, "takes: a swap is one undo step");
}

// ---------------------------------------------------------------- the MCP / Lua runner ----
void testRun() {
  const std::string wav = writeNoise(gDir + "/run/a.wav", 2.0, 31), wav2 = writeNoise(gDir + "/run/b.wav", 2.0, 32);
  Song s = baseSong(8);
  const ObjectId id = addScribe(s, wav, 0, 0.5, 1.5);
  Document d(s);
  const int number = d.song().channelIndex(id) + 1;
  tk::Context ctx;
  Json a = Json::makeObject();  // (built, not written as text: a Windows path is full of backslashes)
  a.object["channel"] = Json::makeNumber(number), a.object["path"] = Json::makeString(wav2);
  expect(!tk::run(d, "load_audio", a, ctx).ok, "run: no path check given, no file read");
  ctx.readPath = [](const std::string& r, std::string& out, std::string&) {
    out = r;
    return true;
  };
  const tk::Result r = tk::run(d, "load_audio", a, ctx);
  expect(r.ok && chan(d.song(), id)->plugin.data == wav2 && par(d.song(), id, ps::POffset) == 0.f && par(d.song(), id, ps::PEnd) == 0.f,
         "run: load_audio replaces the audio and plays the new file whole");
  Json n = Json::makeObject();
  n.object["channel"] = Json::makeNumber(number), n.object["path"] = Json::makeString(wav), n.object["mode"] = Json::makeString("new");
  const size_t chans = d.song().channels.size();
  const tk::Result rn = tk::run(d, "load_audio", n, ctx);
  expect(rn.ok && d.song().channels.size() == chans + 1 && d.song().channels[static_cast<size_t>(number)].plugin.type == ps::kType &&
             d.song().channels[static_cast<size_t>(number)].plugin.data == wav,
         "run: mode new makes a new Scribe right below");
  Json bad;
  jsonParse("{\"channel\": 1}", bad);
  expect(!tk::run(d, "takes", bad, ctx).ok || d.song().channels[0].plugin.type == ps::kType, "run: a channel that is no Scribe is refused");
  expect(!tk::run(d, "nothing", a, ctx).ok, "run: an unknown op is refused");
  Json rend;
  jsonParse("{\"channel\": " + std::to_string(number) + ", \"to\": \"clip\"}", rend);
  expect(!tk::run(d, "render", rend, ctx).ok, "run: render to a clip needs the project's folder");
  Json rendP;
  jsonParse("{\"channel\": " + std::to_string(number) + ", \"to\": \"playlist\"}", rendP);
  const tk::Result rp = tk::run(d, "render", rendP, ctx);
  expect(rp.ok && d.song().channel(id)->muted, ("run: render to the playlist (" + rp.error + ")").c_str());
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::string(argv[1]) == "--write-chords") {  // --write-chords <wav> [seconds a chord]: for the app tests
    writeChords(argv[2], argc >= 4 ? std::atof(argv[3]) : 1.5);
    return fs::exists(argv[2]) ? 0 : 1;
  }
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks it
  gDir = (fs::temp_directory_path() / ("gl_scribe_take_" + std::to_string(gl::platform::processId()))).string();
  fs::remove_all(gDir);
  fs::create_directories(gDir + "/proj/Audio");
  lk::Service::get().setFolders(gDir + "/proj", gDir + "/cache");
  testParams();
  testSendClip();
  testTakeOut();
  testNotesToPattern();
  testRecord();
  testRun();
  lk::Service::get().waitIdle(30000);
  fs::remove_all(gDir);
  return finish();
}
