// Gridline — K-259 (GitHub #58): Sample-to-MIDI acoustic, functional, undo/redo,
// collaboration and edge-case verification.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/NoteTools.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "engine/AudioToMidi.h"
#include "engine/Dsp.h"
#include "engine/Export.h"
#include "engine/Sample.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100.0;
constexpr double kTwoPi = dsp::kTwoPi;

// Renders a sine or band-limited harmonic sawtooth tone into `buf` at [t0, t1).
void addTone(std::vector<float>& buf, double t0, double t1, double hz, double amp, bool saw) {
  const size_t i0 = static_cast<size_t>(std::llround(std::max(0.0, t0) * kSr));
  const size_t i1 = std::min(buf.size(), static_cast<size_t>(std::llround(std::max(t0, t1) * kSr)));
  if (i1 <= i0) return;
  const size_t len = i1 - i0;
  const size_t atk = std::min<size_t>(len / 6, static_cast<size_t>(std::llround(0.008 * kSr)));
  const size_t rel = std::min<size_t>(len / 6, static_cast<size_t>(std::llround(0.012 * kSr)));
  const int maxH = saw ? 10 : 1;
  for (size_t i = 0; i < len; ++i) {
    const double t = static_cast<double>(i) / kSr;
    double env = 1.0;
    if (atk > 0 && i < atk) env = static_cast<double>(i) / static_cast<double>(atk);
    else if (rel > 0 && i + rel > len) env = static_cast<double>(len - i) / static_cast<double>(rel);
    double s = 0.0;
    for (int h = 1; h <= maxH; ++h) {
      if (hz * static_cast<double>(h) >= kSr * 0.45) break;
      s += std::sin(kTwoPi * hz * static_cast<double>(h) * t) / static_cast<double>(h);
    }
    const double norm = saw ? 0.62 : 1.0;
    buf[i0 + i] += static_cast<float>(amp * norm * env * s);
  }
}

void addKick(std::vector<float>& buf, double t0, double amp) {
  const size_t i0 = static_cast<size_t>(std::llround(t0 * kSr));
  const size_t len = std::min(buf.size() > i0 ? buf.size() - i0 : 0, static_cast<size_t>(std::llround(0.20 * kSr)));
  double ph = 0.0;
  for (size_t i = 0; i < len; ++i) {
    const double t = static_cast<double>(i) / kSr;
    const double f = 52.0 + 95.0 * std::exp(-t * 38.0);
    ph += kTwoPi * f / kSr;
    buf[i0 + i] += static_cast<float>(amp * std::sin(ph) * std::exp(-t * 14.0));
  }
}

void addSnare(std::vector<float>& buf, double t0, double amp, uint32_t seed) {
  const size_t i0 = static_cast<size_t>(std::llround(t0 * kSr));
  const size_t len = std::min(buf.size() > i0 ? buf.size() - i0 : 0, static_cast<size_t>(std::llround(0.16 * kSr)));
  dsp::Noise rng;
  rng.seed(seed);
  dsp::Biquad bp;
  bp.set(dsp::Biquad::BandPass, kSr, 1200.0, 1.2, 0.0);
  double ph = 0.0;
  for (size_t i = 0; i < len; ++i) {
    const double t = static_cast<double>(i) / kSr;
    ph += kTwoPi * 320.0 / kSr;
    const double body = std::sin(ph) * std::exp(-t * 22.0) * 0.45;
    const double noise = bp.process(static_cast<double>(rng.next())) * std::exp(-t * 18.0) * 1.4;
    buf[i0 + i] += static_cast<float>(amp * (body + noise));
  }
}

void addHat(std::vector<float>& buf, double t0, double amp, uint32_t seed) {
  const size_t i0 = static_cast<size_t>(std::llround(t0 * kSr));
  const size_t len = std::min(buf.size() > i0 ? buf.size() - i0 : 0, static_cast<size_t>(std::llround(0.08 * kSr)));
  dsp::Noise rng;
  rng.seed(seed);
  dsp::Biquad hp;
  hp.set(dsp::Biquad::HighPass, kSr, 7000.0, 0.707, 0.0);
  for (size_t i = 0; i < len; ++i) {
    const double t = static_cast<double>(i) / kSr;
    const double h = hp.process(static_cast<double>(rng.next())) * std::exp(-t * 42.0);
    buf[i0 + i] += static_cast<float>(amp * h);
  }
}

void testMelody4NoteSine() {
  std::vector<float> buf(static_cast<size_t>(3.0 * kSr), 0.0f);
  // 120 BPM, 96 PPQ => 1 beat = 0.5 s = 96 ticks.
  addTone(buf, 0.00, 0.45, midiToFreq(60), 0.25, false);  // C4, beat 0 (tick 0)
  // Rest [0.45..0.75]
  addTone(buf, 0.75, 1.20, midiToFreq(64), 0.50, false);  // E4, beat 1.5 (tick 144)
  addTone(buf, 1.25, 1.70, midiToFreq(67), 0.75, false);  // G4, beat 2.5 (tick 240)
  // Rest [1.70..2.00]
  addTone(buf, 2.00, 2.50, midiToFreq(72), 1.00, false);  // C5, beat 4.0 (tick 384)

  a2m::Options o;
  o.mode = a2m::Mode::Melody;
  o.bpm = 120.0;
  o.ppq = 96;
  o.sensitivity = 0.65f;
  o.minNoteLen = a2m::MinNoteLen::Sixteenth;
  o.quantize = a2m::QuantizeGrid::Off;

  const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);
  expect(r.notes.size() == 4, "melody 4-note sine: exact 4 notes detected (no spurious notes on rests)");
  if (r.notes.size() == 4) {
    const int expectedP[4] = {60, 64, 67, 72};
    const Tick expectedT[4] = {0, 144, 240, 384};
    for (int i = 0; i < 4; ++i) {
      expect(r.notes[static_cast<size_t>(i)].pitch == expectedP[i], "melody 4-note sine: 0 semitone error");
      expect(std::llabs(r.notes[static_cast<size_t>(i)].start - expectedT[i]) <= 6, "melody 4-note sine: onset within tolerance");
    }
    expect(r.notes[0].velocity < r.notes[1].velocity && r.notes[1].velocity < r.notes[2].velocity &&
               r.notes[2].velocity < r.notes[3].velocity,
           "melody 4-note sine: velocity ordering matches loudness");
    expect(r.lowestPitch == 60 && r.highestPitch == 72, "melody 4-note sine: pitch range metadata exact");
  }
}

void testMelody8NoteSaw() {
  const int pitches[8] = {57, 60, 62, 64, 67, 64, 62, 57};  // A3 C4 D4 E4 G4 E4 D4 A3
  std::vector<float> buf(static_cast<size_t>(4.2 * kSr), 0.0f);
  for (int i = 0; i < 8; ++i) {
    const double t0 = static_cast<double>(i) * 0.5;
    addTone(buf, t0, t0 + 0.44, midiToFreq(pitches[i]), 0.75, true);
  }

  a2m::Options o;
  o.mode = a2m::Mode::Melody;
  o.bpm = 120.0;
  o.ppq = 96;
  o.sensitivity = 0.65f;
  o.minNoteLen = a2m::MinNoteLen::Sixteenth;

  const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);
  expect(r.notes.size() == 8, "melody 8-note saw: exact 8 notes detected");
  if (r.notes.size() == 8) {
    bool allExact = true;
    bool allTimed = true;
    for (int i = 0; i < 8; ++i) {
      if (r.notes[static_cast<size_t>(i)].pitch != pitches[i]) allExact = false;
      const Tick want = static_cast<Tick>(i) * 96;
      if (std::llabs(r.notes[static_cast<size_t>(i)].start - want) > 6) allTimed = false;
    }
    expect(allExact, "melody 8-note saw: all 8 pitches exact (0 semitone / 0 octave error)");
    expect(allTimed, "melody 8-note saw: all 8 onsets within tolerance");
  }
}

void testMelodyFinePitchAndVibrato() {
  // Detuned +26 cents A4.
  std::vector<float> detuned(static_cast<size_t>(0.8 * kSr), 0.0f);
  const double hz = 440.0 * std::pow(2.0, 26.0 / 1200.0);
  addTone(detuned, 0.05, 0.70, hz, 0.7, false);

  a2m::Options o;
  o.mode = a2m::Mode::Melody;
  o.captureFinePitch = true;
  const a2m::AnalysisResult r = a2m::analyze(detuned.data(), detuned.size(), kSr, o);
  expect(r.notes.size() == 1, "fine pitch: 1 note detected");
  if (r.notes.size() == 1) {
    expect(r.notes[0].pitch == 69, "fine pitch: integer pitch is A4 (69)");
    expect(std::abs(r.notes[0].fine - 26) <= 5, "fine pitch: cents deviation accurate within 5 cents");
  }

  // Vibrato ±45 cents at 5 Hz on A4.
  std::vector<float> vib(static_cast<size_t>(1.2 * kSr), 0.0f);
  double ph = 0.0;
  for (size_t i = static_cast<size_t>(0.05 * kSr); i < static_cast<size_t>(1.10 * kSr); ++i) {
    const double t = static_cast<double>(i) / kSr;
    const double cents = 45.0 * std::sin(kTwoPi * 5.0 * t);
    const double f = 440.0 * std::pow(2.0, cents / 1200.0);
    ph += kTwoPi * f / kSr;
    vib[i] = static_cast<float>(0.7 * std::sin(ph));
  }
  const a2m::AnalysisResult rv = a2m::analyze(vib.data(), vib.size(), kSr, o);
  expect(rv.notes.size() == 1, "vibrato: stays 1 cohesive note");
  if (rv.notes.size() == 1) {
    expect(rv.notes[0].pitch == 69, "vibrato: base pitch is A4");
    expect(!rv.notes[0].bend.empty(), "vibrato: pitch-bend contour captured");
  }
}

void testPolyphonicChords() {
  // 1. Sawtooth C major triad (C4=60, E4=64, G4=67) — tests harmonic overtone suppression!
  {
    std::vector<float> buf(static_cast<size_t>(1.2 * kSr), 0.0f);
    addTone(buf, 0.05, 1.05, midiToFreq(60), 0.45, true);
    addTone(buf, 0.05, 1.05, midiToFreq(64), 0.45, true);
    addTone(buf, 0.05, 1.05, midiToFreq(67), 0.45, true);

    a2m::Options o;
    o.mode = a2m::Mode::Chords;
    o.sensitivity = 0.65f;
    o.minNoteLen = a2m::MinNoteLen::Sixteenth;
    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);

    std::set<int> got;
    for (const Note& n : r.notes) got.insert(n.pitch);
    const std::set<int> want = {60, 64, 67};
    expect(got == want, "chords Cmaj saw: exact {C4, E4, G4} without octave/harmonic false positives");
    for (const Note& n : r.notes) {
      expect(n.length >= 140, "chords Cmaj saw: note durations reflect sustained chord");
    }
  }

  // 2. Sawtooth A minor triad (A3=57, C4=60, E4=64)
  {
    std::vector<float> buf(static_cast<size_t>(1.2 * kSr), 0.0f);
    addTone(buf, 0.05, 1.05, midiToFreq(57), 0.45, true);
    addTone(buf, 0.05, 1.05, midiToFreq(60), 0.45, true);
    addTone(buf, 0.05, 1.05, midiToFreq(64), 0.45, true);

    a2m::Options o;
    o.mode = a2m::Mode::Chords;
    o.sensitivity = 0.65f;
    o.minNoteLen = a2m::MinNoteLen::Sixteenth;
    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);

    std::set<int> got;
    for (const Note& n : r.notes) got.insert(n.pitch);
    const std::set<int> want = {57, 60, 64};
    expect(got == want, "chords Am saw: exact {A3, C4, E4} without harmonic false positives");
  }

  // 3. Am7 chord (A3=57, C4=60, E4=64, G4=67)
  {
    std::vector<float> buf(static_cast<size_t>(1.2 * kSr), 0.0f);
    for (int p : {57, 60, 64, 67}) addTone(buf, 0.05, 1.05, midiToFreq(p), 0.35, true);

    a2m::Options o;
    o.mode = a2m::Mode::Chords;
    o.sensitivity = 0.70f;
    o.minNoteLen = a2m::MinNoteLen::Sixteenth;
    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);

    std::set<int> got;
    for (const Note& n : r.notes) got.insert(n.pitch);
    const std::set<int> want = {57, 60, 64, 67};
    expect(got == want, "chords Am7 saw: exact 4-note {A3, C4, E4, G4} recovered");
  }
}

void testRhythmAndThreeBand() {
  // 1. Four-on-the-floor kick loop at 120 BPM (0.0, 0.5, 1.0, 1.5 s) with dynamic accents.
  {
    std::vector<float> buf(static_cast<size_t>(2.0 * kSr), 0.0f);
    addKick(buf, 0.00, 1.00);
    addKick(buf, 0.50, 0.45);
    addKick(buf, 1.00, 0.85);
    addKick(buf, 1.50, 0.35);

    a2m::Options o;
    o.mode = a2m::Mode::Rhythm;
    o.bpm = 120.0;
    o.ppq = 96;
    o.sensitivity = 0.65f;
    o.rhythmThreeBand = false;
    o.rhythmPitch = 60;

    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);
    expect(r.notes.size() == 4, "rhythm 4-on-the-floor: exact 4 hits");
    if (r.notes.size() == 4) {
      bool allBeatAligned = true;
      bool allPitch60 = true;
      for (int i = 0; i < 4; ++i) {
        if (r.notes[static_cast<size_t>(i)].pitch != 60) allPitch60 = false;
        if (std::llabs(r.notes[static_cast<size_t>(i)].start - static_cast<Tick>(i) * 96) > 5) allBeatAligned = false;
      }
      expect(allPitch60, "rhythm single-pitch: all hits mapped to C4 (60)");
      expect(allBeatAligned, "rhythm 4-on-the-floor: beat alignment within 5 ticks");
      expect(r.notes[0].velocity > r.notes[1].velocity && r.notes[2].velocity > r.notes[3].velocity,
             "rhythm 4-on-the-floor: hit velocities reflect accent dynamics");
    }
  }

  // 2. 3-Band Kick / Hat / Snare / Hat pattern (including bright hat vs tight mid-band snare).
  {
    std::vector<float> buf(static_cast<size_t>(2.0 * kSr), 0.0f);
    addKick(buf, 0.00, 0.90);
    addHat(buf, 0.50, 0.95, 101u);
    addSnare(buf, 1.00, 0.70, 202u);
    addHat(buf, 1.50, 0.95, 303u);

    a2m::Options o;
    o.mode = a2m::Mode::Rhythm;
    o.bpm = 120.0;
    o.ppq = 96;
    o.sensitivity = 0.65f;
    o.rhythmThreeBand = true;

    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o);
    expect(r.notes.size() == 4, "rhythm 3-band: exact 4 hits");
    expect(r.waveMin.size() == r.waveMax.size() && r.waveMin.size() == r.waveRms.size() && r.waveRms.size() >= 256,
           "rhythm 3-band: waveMin/waveMax/waveRms bins populated");
    bool rmsValid = true;
    float maxRms = 0.0f;
    for (size_t i = 0; i < r.waveRms.size(); ++i) {
      const float envPk = std::max(std::fabs(r.waveMin[i]), std::fabs(r.waveMax[i]));
      if (!std::isfinite(r.waveRms[i]) || r.waveRms[i] < 0.0f || r.waveRms[i] > envPk + 1e-5f) rmsValid = false;
      maxRms = std::max(maxRms, r.waveRms[i]);
    }
    expect(rmsValid && maxRms > 0.1f, "rhythm 3-band: waveRms finite, bounded by peak envelope, and non-zero");
    if (r.notes.size() == 4) {
      expect(r.notes[0].pitch == a2m::kRhythmKickPitch, "rhythm 3-band: beat 1 classified as Kick (36)");
      expect(r.notes[1].pitch == a2m::kRhythmHatPitch, "rhythm 3-band: beat 2 classified as Hi-Hat (42)");
      expect(r.notes[2].pitch == a2m::kRhythmSnarePitch, "rhythm 3-band: beat 3 classified as Snare (38)");
      expect(r.notes[3].pitch == a2m::kRhythmHatPitch, "rhythm 3-band: beat 4 classified as Hi-Hat (42)");
    }
  }
}

void testQuantizeMinLenAndScaleSnap() {
  // Off-grid notes + one short ghost note + one out-of-scale F#4 (66).
  std::vector<float> buf(static_cast<size_t>(2.0 * kSr), 0.0f);
  addTone(buf, 0.03, 0.09, midiToFreq(60), 0.6, false);   // ~60 ms ghost note (~11 ticks at 120 BPM/96 PPQ)
  addTone(buf, 0.52, 0.96, midiToFreq(66), 0.8, false);   // F#4 slightly off beat 2 (tick ~100)
  addTone(buf, 1.27, 1.72, midiToFreq(67), 0.8, false);   // G4 slightly off beat 3.5 (tick ~244)

  // Free min length keeps the ghost note; Eighth prunes it.
  a2m::Options oFree;
  oFree.mode = a2m::Mode::Melody;
  oFree.bpm = 120.0;
  oFree.ppq = 96;
  oFree.minNoteLen = a2m::MinNoteLen::Free;
  oFree.quantize = a2m::QuantizeGrid::Off;
  const a2m::AnalysisResult rFree = a2m::analyze(buf.data(), buf.size(), kSr, oFree);
  expect(rFree.notes.size() == 3, "min note length Free: retains short 60 ms note");

  a2m::Options oEighth = oFree;
  oEighth.minNoteLen = a2m::MinNoteLen::Eighth;
  const a2m::AnalysisResult rEighth = a2m::analyze(buf.data(), buf.size(), kSr, oEighth);
  expect(rEighth.notes.size() == 2, "min note length 1/8: prunes short ghost note");

  // Quantize 1/16 snaps all starts and lengths onto 24-tick grid.
  a2m::Options oQ16 = oEighth;
  oQ16.quantize = a2m::QuantizeGrid::Sixteenth;
  const a2m::AnalysisResult rQ16 = a2m::analyze(buf.data(), buf.size(), kSr, oQ16);
  expect(rQ16.notes.size() == 2, "quantize 1/16: keeps 2 notes");
  for (const Note& n : rQ16.notes) {
    expect(n.start % 24 == 0 && n.length % 24 == 0, "quantize 1/16: starts and lengths on 24-tick grid");
  }

  // Quantize 1/8 snaps onto 48-tick grid.
  a2m::Options oQ8 = oEighth;
  oQ8.quantize = a2m::QuantizeGrid::Eighth;
  const a2m::AnalysisResult rQ8 = a2m::analyze(buf.data(), buf.size(), kSr, oQ8);
  for (const Note& n : rQ8.notes) {
    expect(n.start % 48 == 0 && n.length % 48 == 0, "quantize 1/8: starts and lengths on 48-tick grid");
  }

  // Scale snap (C Major = root 0, scale 1) moves F#4 (66) into C Major.
  a2m::Options oScale = oEighth;
  oScale.scaleRoot = 0;
  oScale.scaleIndex = 1;  // Major
  const a2m::AnalysisResult rScale = a2m::analyze(buf.data(), buf.size(), kSr, oScale);
  expect(rScale.notes.size() == 2, "scale snap: 2 notes kept");
  for (const Note& n : rScale.notes) {
    expect(tools::inScale(n.pitch, 0, 1), "scale snap: all notes lie in C Major");
  }
}

void testUndoRedoJsonAndCollab() {
  const std::string dir = sim::tmpDir("k259_doc");
  const std::string wavPath = (fs::path(dir) / "melody.wav").string();

  // Write a real 2-note WAV file to disk and confirm it is never mutated.
  std::vector<float> buf(static_cast<size_t>(1.2 * kSr), 0.0f);
  addTone(buf, 0.00, 0.45, midiToFreq(60), 0.7, false);
  addTone(buf, 0.50, 0.95, midiToFreq(67), 0.7, false);
  AudioBuffer wavBuf(2, buf.size());
  std::copy(buf.begin(), buf.end(), wavBuf.plane(0));
  std::copy(buf.begin(), buf.end(), wavBuf.plane(1));
  expect(writeWavFile(wavPath, wavBuf, static_cast<int>(kSr), 16), "wrote test WAV");
  const auto wavBytesBefore = fs::file_size(wavPath);

  Song base = makeEmptySong();
  Channel smpCh;
  smpCh.id = base.allocateId();
  smpCh.name = "Lead Sample";
  smpCh.plugin = defaultPluginState("gl.sampler");
  smpCh.plugin.data = wavPath;
  base.channels.push_back(smpCh);
  Pattern pat;
  pat.id = base.allocateId();
  pat.name = "Pattern 1";
  base.patterns.push_back(pat);
  Clip clip;
  clip.id = base.allocateId();
  clip.kind = ClipKind::Audio;
  clip.source = smpCh.id;
  clip.start = 0;
  clip.length = 240;
  base.playlist.push_back(clip);

  // Test extraction from both clip and channel.
  a2m::AudioInput clipIn, chIn;
  expect(a2m::extractFromClip(base, clip.id, clipIn) && !clipIn.mono.empty(), "extractFromClip succeeds");
  expect(a2m::extractFromChannel(base, smpCh.id, chIn) && !chIn.mono.empty(), "extractFromChannel succeeds");

  a2m::Options opts;
  opts.mode = a2m::Mode::Melody;
  opts.bpm = base.tempo;
  opts.ppq = base.ppq;
  const a2m::AnalysisResult ar = a2m::analyze(chIn, opts);
  expect(ar.notes.size() == 2, "extracted 2 notes from channel WAV");

  // Single-step undo/redo & byte-identical JSON check.
  Document doc(base);
  const std::string jsonBefore = projectToText(doc.song());
  const size_t posBefore = doc.history().position();

  a2m::ApplyOptions ao;
  ao.targetChannel = a2m::TargetChannel::NewInstrument;
  ao.targetPattern = a2m::TargetPattern::NewPattern;
  ao.sourceChannel = smpCh.id;
  ao.currentPattern = pat.id;
  ao.sourceName = smpCh.name;
  ao.mode = a2m::Mode::Melody;

  const a2m::ApplyResult applied = a2m::apply(doc, ar.notes, ao);
  expect(applied.ok() && applied.noteCount == 2, "apply succeeded with 2 notes");
  expect(doc.history().position() == posBefore + 1, "apply recorded as a single undo step");
  expect(doc.history().labels().back() == "Convert to MIDI", "undo label is 'Convert to MIDI'");
  expect(doc.song().channel(applied.channel) != nullptr, "new instrument channel exists");
  const Pattern* newPat = doc.song().pattern(applied.pattern);
  expect(newPat && newPat->notes.count(applied.channel) && newPat->notes.at(applied.channel) == ar.notes,
         "new pattern contains exact extracted notes");
  expect(fs::file_size(wavPath) == wavBytesBefore, "source WAV file untouched");

  expect(doc.undo(), "undo succeeded");
  expect(projectToText(doc.song()) == jsonBefore, "undo restores project JSON byte-for-byte identical");
  expect(doc.redo(), "redo succeeded");
  expect(doc.song().pattern(applied.pattern) && doc.song().pattern(applied.pattern)->notes.at(applied.channel) == ar.notes,
         "redo restores exact extracted notes");

  // Audition preview synth produces finite non-silent audio.
  const SamplePtr preview = a2m::synthesizePreview(ar.notes, opts, kSr);
  expect(preview && preview->frames() > 1000, "audition preview renders non-empty Sample");
  float peak = 0.0f;
  bool allFinite = true;
  if (preview) {
    for (float v : preview->left) {
      if (!std::isfinite(v)) allFinite = false;
      peak = std::max(peak, std::fabs(v));
    }
  }
  expect(allFinite && peak > 0.05f && peak <= 1.0f, "audition preview is finite and audible");

  // Collaboration sync: Ann applies Sample to MIDI -> Ben receives exact channel/pattern/notes; undo/redo syncs!
  using namespace gl::collab;
  using namespace sim;
  Clock clock;
  Net net(259);
  Peer ann, ben;
  ann.label = "Ann";
  ben.label = "Ben";
  for (Peer* p : {&ann, &ben}) p->id = crypto::Identity::generate();
  ann.doc.reset(base);
  ann.folder = sim::tmpDir("k259_ann");
  ben.folder = sim::tmpDir("k259_ben");
  std::string err;
  ann.s = Session::create(ann.doc, config(ann.folder, ann.id, ann.label, &clock), &err);
  expect(ann.s != nullptr, "collab: Ann session created");
  if (!ann.s) return;
  net.add(&ann);
  ben.s = Session::join(ben.doc, config(ben.folder, ben.id, ben.label, &clock), ticketOf(*ann.s), &err);
  ann.s->admitMember(memberOf(ben));
  net.add(&ben);
  net.connect(&ann, &ben);
  settle(net, {&ann, &ben}, clock);

  const a2m::ApplyResult collabApplied = a2m::apply(ann.doc, ar.notes, ao);
  settle(net, {&ann, &ben}, clock);
  const Pattern* benPat = ben.doc.song().pattern(collabApplied.pattern);
  expect(ben.doc.song().channel(collabApplied.channel) != nullptr, "collab: new MIDI channel synced to Ben");
  expect(benPat && benPat->notes.count(collabApplied.channel) && benPat->notes.at(collabApplied.channel) == ar.notes,
         "collab: extracted MIDI notes synced cleanly to Ben");

  ann.doc.undo();
  settle(net, {&ann, &ben}, clock);
  expect(ben.doc.song().channel(collabApplied.channel) == nullptr, "collab: undo removes MIDI channel on Ben");

  ann.doc.redo();
  settle(net, {&ann, &ben}, clock);
  expect(ben.doc.song().channel(collabApplied.channel) != nullptr, "collab: redo restores MIDI channel on Ben");
}

void testEdgeCases() {
  a2m::Options o;

  // 1. 0 samples / nullptr.
  {
    const a2m::AnalysisResult r = a2m::analyze(nullptr, 0, kSr, o);
    expect(r.notes.empty() && !r.cancelled, "edge: nullptr / 0 samples returns empty cleanly");
  }

  // 2. Pure silence across all 3 modes.
  {
    std::vector<float> sil(static_cast<size_t>(1.5 * kSr), 0.0f);
    for (int m = 0; m < static_cast<int>(a2m::Mode::Count); ++m) {
      o.mode = static_cast<a2m::Mode>(m);
      const a2m::AnalysisResult r = a2m::analyze(sil.data(), sil.size(), kSr, o);
      expect(r.notes.empty(), "edge: silence produces 0 notes in every mode");
    }
  }

  // 3. Pure DC offset -> 0 notes.
  {
    std::vector<float> dc(static_cast<size_t>(1.0 * kSr), 0.5f);
    o.mode = a2m::Mode::Melody;
    const a2m::AnalysisResult r = a2m::analyze(dc.data(), dc.size(), kSr, o);
    expect(r.notes.empty(), "edge: pure DC produces 0 notes");
  }

  // 4. NaN / +Inf / -Inf samples -> 100% finite, zero crashes.
  {
    std::vector<float> dirty(static_cast<size_t>(0.6 * kSr), 0.0f);
    addTone(dirty, 0.05, 0.50, midiToFreq(60), 0.6, false);
    dirty[100] = std::numeric_limits<float>::quiet_NaN();
    dirty[200] = std::numeric_limits<float>::infinity();
    dirty[300] = -std::numeric_limits<float>::infinity();
    for (int m = 0; m < static_cast<int>(a2m::Mode::Count); ++m) {
      o.mode = static_cast<a2m::Mode>(m);
      const a2m::AnalysisResult r = a2m::analyze(dirty.data(), dirty.size(), kSr, o);
      bool finiteWave = true;
      for (float v : r.waveMin)
        if (!std::isfinite(v)) finiteWave = false;
      for (float v : r.waveMax)
        if (!std::isfinite(v)) finiteWave = false;
      for (float v : r.waveRms)
        if (!std::isfinite(v)) finiteWave = false;
      expect(finiteWave, "edge: NaN/Inf input produces 100% finite waveform & notes");
    }
  }

  // 5. Ultra-short sample (12 samples) & heavily clipped audio (+-10.0f).
  {
    std::vector<float> tiny(12, 0.5f);
    const a2m::AnalysisResult rTiny = a2m::analyze(tiny.data(), tiny.size(), kSr, o);
    expect(rTiny.notes.empty(), "edge: ultra-short 12-sample input returns empty cleanly");

    std::vector<float> clipped(static_cast<size_t>(0.8 * kSr), 0.0f);
    addTone(clipped, 0.05, 0.70, midiToFreq(69), 15.0, false);
    for (float& v : clipped) v = std::clamp(v, -10.0f, 10.0f);
    o.mode = a2m::Mode::Melody;
    const a2m::AnalysisResult rClip = a2m::analyze(clipped.data(), clipped.size(), kSr, o);
    expect(rClip.notes.size() == 1 && rClip.notes[0].pitch == 69, "edge: heavily clipped A4 still detects A4 (69)");
  }

  // 6. Cancellation token respected immediately.
  {
    std::vector<float> buf(static_cast<size_t>(1.0 * kSr), 0.0f);
    addTone(buf, 0.0, 0.9, midiToFreq(60), 0.7, false);
    std::atomic<bool> cancel{true};
    const a2m::AnalysisResult r = a2m::analyze(buf.data(), buf.size(), kSr, o, &cancel);
    expect(r.cancelled && r.notes.empty(), "edge: cancellation token aborts cleanly");
  }
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k259_s2m");
  testMelody4NoteSine();
  testMelody8NoteSaw();
  testMelodyFinePitchAndVibrato();
  testPolyphonicChords();
  testRhythmAndThreeBand();
  testQuantizeMinLenAndScaleSnap();
  testUndoRedoJsonAndCollab();
  testEdgeCases();
  return finish();
}
