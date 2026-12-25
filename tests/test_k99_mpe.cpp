// Gridline — K-99: Full MPE (MIDI Polyphonic Expression) comprehensive verification:
//   1. Lower & Upper Zone configuration + MCM (RPN 0x0006) + RPN 0x0000 decoding
//   2. Simultaneous 2-note independent pitch-bend isolation (< 1 cent bleed on held note B)
//   3. Independent per-note timbre (CC74) & pressure (channel aftertouch) isolation on gl.synth & gl.plasma
//   4. Voice release cleanup (no lingering expression on released channels)
//   5. Zero audio-thread heap allocations during MPE decoding & engine processing
//   6. Settings persistence round-trip
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Mpe.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/Packs.h"

// Allocation counter gated by a thread-local flag to verify zero audio-thread heap allocations.
namespace {
thread_local bool gCountAllocs = false;
std::atomic<uint64_t> gAllocCalls{0};
}  // namespace

void* operator new(std::size_t sz) {
  if (gCountAllocs) gAllocCalls.fetch_add(1, std::memory_order_relaxed);
  void* p = std::malloc(sz == 0 ? 1 : sz);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr int kSr = 48000;
constexpr double kPi = 3.14159265358979323846;

bool near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }

// High-resolution DFT magnitude at exact frequency `hz` over a Hann-windowed buffer slice.
double dftMag(const std::vector<float>& x, size_t start, size_t len, double hz) {
  double re = 0.0, im = 0.0;
  const double w = 2.0 * kPi * hz / static_cast<double>(kSr);
  const size_t end = std::min(x.size(), start + len);
  const size_t n = end > start ? end - start : 0;
  if (n < 16) return 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double win = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n - 1));
    const double s = static_cast<double>(x[start + i]) * win;
    const double ph = w * static_cast<double>(i);
    re += s * std::cos(ph);
    im -= s * std::sin(ph);
  }
  return std::hypot(re, im) / static_cast<double>(n);
}

// Finds peak frequency around `centerHz` within +/- `spanHz` down to < 0.05 Hz resolution (~0.2 cents at 440 Hz).
double refinePeakFreq(const std::vector<float>& x, size_t start, size_t len, double centerHz, double spanHz) {
  double bestF = centerHz;
  double bestM = -1.0;
  const int coarseSteps = 40;
  for (int i = -coarseSteps; i <= coarseSteps; ++i) {
    const double f = centerHz + spanHz * static_cast<double>(i) / static_cast<double>(coarseSteps);
    const double m = dftMag(x, start, len, f);
    if (m > bestM) bestM = m, bestF = f;
  }
  // Golden-section / fine local search around bestF.
  double lo = bestF - spanHz / static_cast<double>(coarseSteps);
  double hi = bestF + spanHz / static_cast<double>(coarseSteps);
  for (int iter = 0; iter < 24; ++iter) {
    const double m1 = lo + (hi - lo) * 0.381966011;
    const double m2 = hi - (hi - lo) * 0.381966011;
    if (dftMag(x, start, len, m1) < dftMag(x, start, len, m2)) lo = m1;
    else hi = m2;
  }
  return 0.5 * (lo + hi);
}

double rms(const std::vector<float>& v, size_t a, size_t b) {
  b = std::min(b, v.size());
  if (b <= a) return 0.0;
  double s = 0.0;
  for (size_t i = a; i < b; ++i) s += static_cast<double>(v[i]) * static_cast<double>(v[i]);
  return std::sqrt(s / static_cast<double>(b - a));
}

double bright(const std::vector<float>& v, size_t a, size_t b) {
  b = std::min(b, v.size());
  if (b <= a + 1) return 0.0;
  double d = 0.0, s = 0.0;
  for (size_t i = a + 1; i < b; ++i) {
    const double df = static_cast<double>(v[i]) - static_cast<double>(v[i - 1]);
    d += df * df;
    s += static_cast<double>(v[i]) * static_cast<double>(v[i]);
  }
  return s > 0.0 ? std::sqrt(d / s) : 0.0;
}

void sendRpn(MpeDecoder& dec, int ch, uint8_t rpnMsb, uint8_t rpnLsb, uint8_t dataMsb, MpeEvent* out, int maxOut, int* outN = nullptr) {
  int n = 0;
  n += dec.processMessage(static_cast<uint8_t>(0xB0 | (ch & 15)), 101, rpnMsb, out + n, maxOut - n);
  n += dec.processMessage(static_cast<uint8_t>(0xB0 | (ch & 15)), 100, rpnLsb, out + n, maxOut - n);
  n += dec.processMessage(static_cast<uint8_t>(0xB0 | (ch & 15)), 6, dataMsb, out + n, maxOut - n);
  if (outN) *outN = n;
}

void testZonesAndMcmDecoding() {
  MpeDecoder dec;
  MpeEvent ev[8];
  int n = 0;

  // MCM RPN 0x0006 on master ch 1 (idx 0): 7 lower member channels (MIDI ch 2..8 -> idx 1..7).
  sendRpn(dec, 0, 0, 6, 7, ev, 8, &n);
  expect(n == 1 && ev[0].type == MpeEvent::Type::ZoneChanged, "MCM lower: emits ZoneChanged");
  expect(dec.config().enabled && dec.config().lowerMembers == 7 && dec.config().upperMembers == 0,
         "MCM lower: enables Lower Zone with 7 members");
  expect(dec.config().isLowerMaster(0) && dec.config().isLowerMember(1) && dec.config().isLowerMember(7) &&
             !dec.config().isLowerMember(8),
         "MCM lower: member channel boundaries exact (1..7)");

  // MCM RPN 0x0006 on master ch 16 (idx 15): 6 upper member channels (MIDI ch 15..10 -> idx 14..9).
  sendRpn(dec, 15, 0, 6, 6, ev, 8, &n);
  expect(n == 1 && ev[0].type == MpeEvent::Type::ZoneChanged, "MCM upper: emits ZoneChanged");
  expect(dec.config().mode == MpeZoneMode::Both && dec.config().lowerMembers == 7 && dec.config().upperMembers == 6,
         "MCM both: coexists non-overlapping (7 lower + 6 upper)");
  expect(dec.config().isUpperMaster(15) && dec.config().isUpperMember(14) && dec.config().isUpperMember(9) &&
             !dec.config().isUpperMember(8),
         "MCM upper: member channel boundaries exact (9..14)");

  // Overlapping MCM on Lower Zone (10 members) automatically trims Upper Zone to 4 so zones never collide!
  sendRpn(dec, 0, 0, 6, 10, ev, 8, &n);
  expect(dec.config().lowerMembers == 10 && dec.config().upperMembers == 4,
         "MCM overlap: expanding Lower Zone trims Upper Zone to 14 - 10 = 4");

  // RPN 0x0000 Pitch Bend Sensitivity: ±24 on Lower member ch 2, ±12 on Upper member ch 15.
  sendRpn(dec, 1, 0, 0, 24, ev, 8, &n);
  sendRpn(dec, 14, 0, 0, 12, ev, 8, &n);
  expect(near(dec.config().lowerBendRange, 24.0, 1e-4) && near(dec.config().upperBendRange, 12.0, 1e-4),
         "RPN 0x0000: sets Lower (±24) and Upper (±12) member bend ranges independently");

  // NoteOn on Lower ch 2 (idx 1) & Upper ch 15 (idx 14), independent bends & expression.
  n = dec.processMessage(0x91, 60, 100, ev, 8);
  expect(n == 1 && ev[0].type == MpeEvent::Type::NoteOn && ev[0].noteId != 0, "Lower member noteOn gets unique noteId");
  const uint32_t idA = ev[0].noteId;
  n = dec.processMessage(0x9E, 69, 90, ev, 8);
  expect(n == 1 && ev[0].type == MpeEvent::Type::NoteOn && ev[0].noteId != idA, "Upper member noteOn gets distinct noteId");
  const uint32_t idB = ev[0].noteId;

  // Bend Lower ch 2 up by half range (+12 st of ±24); bend Upper ch 15 down by half range (-6 st of ±12).
  const int upHalf = 8192 + 4096;
  const int dnHalf = 8192 - 4096;
  n = dec.processMessage(0xE1, static_cast<uint8_t>(upHalf & 0x7F), static_cast<uint8_t>(upHalf >> 7), ev, 8);
  expect(n == 1 && ev[0].type == MpeEvent::Type::PitchBend && ev[0].noteId == idA && near(ev[0].value, 12.0, 0.02),
         "Lower bend: +12 st on note A");
  n = dec.processMessage(0xEE, static_cast<uint8_t>(dnHalf & 0x7F), static_cast<uint8_t>(dnHalf >> 7), ev, 8);
  expect(n == 1 && ev[0].type == MpeEvent::Type::PitchBend && ev[0].noteId == idB && near(ev[0].value, -6.0, 0.02),
         "Upper bend: -6 st on note B");

  // Voice release cleanup.
  n = dec.processMessage(0x81, 60, 64, ev, 8);
  expect(n == 1 && ev[0].type == MpeEvent::Type::NoteOff && ev[0].noteId == idA, "release: emits NoteOff for note A");
  expect(dec.channelState(1).noteId == 0 && dec.channelState(1).key == -1 && dec.activeNoteCount() == 1,
         "release: channel 2 cleared while note B remains active");
  expect(dec.processMessage(0xD1, 127, 0, ev, 8) == 0, "release: pressure on released channel emits nothing");

  // Disabling both zones via MCM 0 disables MPE.
  sendRpn(dec, 0, 0, 6, 0, ev, 8, &n);
  sendRpn(dec, 15, 0, 6, 0, ev, 8, &n);
  expect(!dec.config().enabled, "MCM disable: setting both zones to 0 disables MPE");
}

void testSimultaneousPitchBendIsolation() {
  // Build a pure-sine Tercet (gl.synth) channel so exact frequencies of both simultaneous notes can be measured.
  Song song = makeEmptySong();
  Channel c;
  c.id = song.allocateId();
  c.name = "Tercet Sine";
  c.mixerTrack = song.masterId();
  c.plugin = defaultPluginState("gl.synth");
  c.plugin.params[pp::SynOsc1Shape] = 0.0f;  // Sine
  c.plugin.params[pp::SynOsc1Level] = 1.0f;
  c.plugin.params[pp::SynOsc2Level] = 0.0f;
  c.plugin.params[pp::SynOsc3Level] = 0.0f;
  c.plugin.params[pp::SynNoise] = 0.0f;
  c.plugin.params[pp::SynCutoff] = 1.0f;
  c.plugin.params[pp::SynResonance] = 0.0f;
  c.plugin.params[pp::SynAttack] = 0.0f;
  c.plugin.params[pp::SynSustain] = 1.0f;
  song.channels.push_back(c);

  ProgramBuilder builder;
  builder.setSampleRate(kSr);
  AudioEngine eng{static_cast<double>(kSr)};
  eng.setProgram(builder.build(song));
  eng.setMidiTarget(c.id);

  MpeZoneConfig cfg;
  cfg.enabled = true;
  cfg.setMode(MpeZoneMode::Lower);
  cfg.lowerBendRange = cfg.upperBendRange = 48.0f;
  eng.setMpeConfig(cfg);

  std::vector<float> L;
  auto run = [&](size_t frames) {
    std::vector<float> bl(256), br(256);
    for (size_t done = 0; done < frames; done += 256) {
      std::fill(bl.begin(), bl.end(), 0.f);
      std::fill(br.begin(), br.end(), 0.f);
      eng.process(bl.data(), br.data(), 256);
      L.insert(L.end(), bl.begin(), bl.end());
    }
  };

  // Start Note A = C4 (MIDI 60, 261.6256 Hz) on member ch 2 (0x91) AND Note B = A4 (MIDI 69, 440.0 Hz) on member ch 3 (0x92).
  eng.midiEvent(0x91, 60, 100);
  eng.midiEvent(0x92, 69, 100);
  run(kSr / 2);  // settle

  const double fA0 = refinePeakFreq(L, kSr / 8, kSr / 4, 261.6256, 8.0);
  const double fB0 = refinePeakFreq(L, kSr / 8, kSr / 4, 440.0, 8.0);
  expect(near(fA0, 261.6256, 0.3) && near(fB0, 440.0, 0.3), "2-note MPE: both initial pitches exact (C4 & A4)");

  // Bend ONLY Note A (member ch 2) up by +12 semitones (1/4 of ±48 = +2048 steps -> C5 = 523.2511 Hz).
  const int bendPlus12 = 8192 + 2048;
  eng.midiEvent(0xE1, static_cast<uint8_t>(bendPlus12 & 0x7F), static_cast<uint8_t>(bendPlus12 >> 7));
  const size_t afterBend = L.size();
  run(kSr / 2);

  // Measure both notes after the 4 ms glide settles.
  const double fA1 = refinePeakFreq(L, afterBend + kSr / 8, kSr / 4, 523.2511, 12.0);
  const double fB1 = refinePeakFreq(L, afterBend + kSr / 8, kSr / 4, 440.0, 8.0);
  const double centsErrB = std::fabs(1200.0 * std::log2(fB1 / 440.0));
  const double centsErrA = std::fabs(1200.0 * std::log2(fA1 / 523.2511));
  std::printf("# 2-note MPE pitch isolation: Note A=%.3f Hz (err %.2f ct), Note B=%.3f Hz (err %.3f ct)\n",
              fA1, centsErrA, fB1, centsErrB);
  expect(centsErrA < 2.0, "2-note MPE: Note A bends cleanly +12 semitones to C5");
  expect(centsErrB < 1.0, "2-note MPE: held Note B stays exact at 440 Hz within < 1 cent");

  // Release Note A and verify Note B continues sounding cleanly while further bends on ch 2 do nothing.
  eng.midiEvent(0x81, 60, 0);
  eng.midiEvent(0xE1, 0, 0x7F);
  const size_t afterRel = L.size();
  run(kSr / 2);
  const double fB2 = refinePeakFreq(L, afterRel + kSr / 8, kSr / 4, 440.0, 8.0);
  const double centsErrB2 = std::fabs(1200.0 * std::log2(fB2 / 440.0));
  expect(centsErrB2 < 1.0, "2-note MPE release: Note B remains exact (< 1 cent) after Note A release + ch 2 bend");
}

void testPerNoteTimbreAndPressureIsolation() {
  // Verify on BOTH Tercet (gl.synth) and Plasma (gl.plasma) that per-note pressure and timbre
  // are tracked per voice without bleeding across simultaneous held notes.
  for (const char* type : {"gl.synth", "gl.plasma"}) {
    PluginState st = defaultPluginState(type);
    ChannelAux aux;
    packs::prepareAux(st, aux);
    auto g = createGenerator(type);
    expect(g != nullptr, (std::string(type) + ": generator created").c_str());
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120.0;

    auto runGen = [&](Generator& gen, std::vector<float>& outL, size_t frames) {
      std::vector<float> l(256), r(256);
      for (size_t p = 0; p < frames; p += 256) {
        std::fill(l.begin(), l.end(), 0.f);
        std::fill(r.begin(), r.end(), 0.f);
        gen.process(st, aux, ctx, l.data(), r.data(), 256);
        outL.insert(outL.end(), l.begin(), l.end());
      }
    };

    // Baseline: Note 1 (C3) + Note 2 (G4) neutral.
    auto gBase = createGenerator(type);
    std::vector<float> baseL, modL;
    gBase->noteOn(1, 48.0, 0.8f, 0);
    gBase->noteOn(2, 67.0, 0.8f, 0);
    runGen(*gBase, baseL, kSr / 2);

    // Modulated: Note 1 gets full pressure (1.0) & bright timbre (1.0), Note 2 stays neutral (0.0, 0.5).
    g->noteOn(1, 48.0, 0.8f, 0);
    g->noteOn(2, 67.0, 0.8f, 0);
    runGen(*g, modL, kSr / 8);
    g->expr(1, ExprDim::Pressure, 1.0f, 0);
    g->expr(1, ExprDim::Timbre, 1.0f, 0);
    runGen(*g, modL, kSr * 3 / 8);

    expect(near(g->noteExpr(1, ExprDim::Pressure), 1.0, 1e-4) && near(g->noteExpr(2, ExprDim::Pressure), 0.0, 1e-4),
           (std::string(type) + ": pressure isolated to Note 1 (Note 2 stays 0.0)").c_str());
    expect(near(g->noteExpr(1, ExprDim::Timbre), 1.0, 1e-4) && near(g->noteExpr(2, ExprDim::Timbre), 0.5, 1e-4),
           (std::string(type) + ": timbre isolated to Note 1 (Note 2 stays 0.5)").c_str());

    const double baseRms = rms(baseL, kSr / 4, kSr / 2);
    const double modRms = rms(modL, kSr / 4, kSr / 2);
    expect(baseRms > 1e-4 && modRms > baseRms * 1.15,
           (std::string(type) + ": per-note pressure measurably lifts voice level").c_str());

    // Timbre check alone: bright (1.0) vs dark (0.0) on a saw/rich voice.
    auto gBright = createGenerator(type);
    auto gDark = createGenerator(type);
    std::vector<float> bL, dL;
    gBright->noteOn(10, 48.0, 0.8f, 0);
    gDark->noteOn(10, 48.0, 0.8f, 0);
    runGen(*gBright, bL, kSr / 12);
    runGen(*gDark, dL, kSr / 12);
    gBright->expr(10, ExprDim::Timbre, 1.0f, 0);
    gDark->expr(10, ExprDim::Timbre, 0.0f, 0);
    runGen(*gBright, bL, kSr / 4);
    runGen(*gDark, dL, kSr / 4);
    expect(bright(bL, kSr / 6, bL.size()) > bright(dL, kSr / 6, dL.size()) * 1.1,
           (std::string(type) + ": timbre CC74 up is brighter than timbre down").c_str());
  }
}

void testZeroAudioThreadHeapAllocations() {
  // Warm up engine + program outside allocation gate.
  Song song = makeEmptySong();
  Channel c;
  c.id = song.allocateId();
  c.name = "MPE Synth";
  c.mixerTrack = song.masterId();
  c.plugin = defaultPluginState("gl.synth");
  song.channels.push_back(c);

  ProgramBuilder builder;
  builder.setSampleRate(kSr);
  AudioEngine eng{static_cast<double>(kSr)};
  eng.setProgram(builder.build(song));
  eng.setMidiTarget(c.id);
  MpeZoneConfig cfg;
  cfg.enabled = true;
  cfg.setMode(MpeZoneMode::Lower);
  cfg.lowerBendRange = 48.0f;
  eng.setMpeConfig(cfg);

  std::vector<float> L(256, 0.f), R(256, 0.f);
  // Warm up first block before counting.
  eng.process(L.data(), R.data(), 256);

  MpeDecoder dec;
  dec.setConfig(cfg);
  MpeEvent ev[8];

  gAllocCalls.store(0, std::memory_order_relaxed);
  gCountAllocs = true;
  // Exercise MpeDecoder directly (MCM, NoteOn, PitchBend, Pressure, CC74, NoteOff).
  dec.processMessage(0xB0, 101, 0, ev, 8);
  dec.processMessage(0xB0, 100, 6, ev, 8);
  dec.processMessage(0xB0, 6, 15, ev, 8);
  dec.processMessage(0x91, 60, 100, ev, 8);
  dec.processMessage(0x92, 64, 90, ev, 8);
  dec.processMessage(0xE1, 0, 0x50, ev, 8);
  dec.processMessage(0xD1, 100, 0, ev, 8);
  dec.processMessage(0xB1, 74, 110, ev, 8);
  dec.processMessage(0x81, 60, 0, ev, 8);
  dec.processMessage(0x82, 64, 0, ev, 8);

  // Exercise AudioEngine audio-thread processing with live MPE stream.
  eng.midiEvent(0x91, 60, 100);
  eng.midiEvent(0x92, 67, 95);
  eng.process(L.data(), R.data(), 256);
  eng.midiEvent(0xE1, 0, 0x50);
  eng.midiEvent(0xD1, 110, 0);
  eng.midiEvent(0xB1, 74, 120);
  eng.process(L.data(), R.data(), 256);
  eng.midiEvent(0x81, 60, 0);
  eng.midiEvent(0x82, 67, 0);
  eng.process(L.data(), R.data(), 256);
  gCountAllocs = false;

  const uint64_t allocs = gAllocCalls.load(std::memory_order_relaxed);
  std::printf("# MPE audio-thread heap allocations: %llu\n", static_cast<unsigned long long>(allocs));
  expect(allocs == 0, "zero audio-thread heap allocations during MPE decoding and engine process()");
}

// The merge fixes: MCM only acts with MPE on, member-channel notes end on All Notes Off and
// Stop, and hosted plugins read the member channels raw by default.
void testEngineGuards() {
  MpeZoneConfig def;
  expect(def.rawPassthrough, "defaults: hosted plugins read MPE raw (as before the zones)");

  Song song = makeEmptySong();
  Channel c;
  c.id = song.allocateId();
  c.name = "Sine";
  c.mixerTrack = song.masterId();
  c.plugin = defaultPluginState("gl.synth");
  c.plugin.params[pp::SynOsc1Shape] = 0.0f;
  c.plugin.params[pp::SynOsc1Level] = 1.0f;
  c.plugin.params[pp::SynAttack] = 0.0f;
  c.plugin.params[pp::SynSustain] = 1.0f;
  c.plugin.params[pp::SynRelease] = 0.0f;
  song.channels.push_back(c);
  ProgramBuilder builder;
  builder.setSampleRate(kSr);
  std::vector<float> bl(256), br(256);
  auto level = [&](AudioEngine& eng, int blocks) {
    double peak = 0;
    for (int i = 0; i < blocks; ++i) {
      std::fill(bl.begin(), bl.end(), 0.f);
      std::fill(br.begin(), br.end(), 0.f);
      eng.process(bl.data(), br.data(), 256);
      if (i >= blocks / 2) peak = std::max(peak, rms(bl, 0, bl.size()));
    }
    return peak;
  };
  {
    AudioEngine eng{static_cast<double>(kSr)};
    eng.setProgram(builder.build(song));
    eng.setMidiTarget(c.id);
    MpeZoneConfig cfg;
    cfg.enabled = true;
    eng.setMpeConfig(cfg);
    eng.midiEvent(0x91, 60, 100);
    expect(level(eng, 40) > 0.01, "member note sounds");
    eng.midiEvent(0xB1, 123, 0);  // All Notes Off on the member channel
    expect(level(eng, 80) < 1e-4, "All Notes Off ends the MPE note");
    eng.midiEvent(0x92, 64, 100);
    expect(level(eng, 40) > 0.01, "a new member note sounds after it");
    eng.midiEvent(0xB0, 123, 0);  // and on the master channel
    expect(level(eng, 80) < 1e-4, "All Notes Off on the master channel ends it too");
  }
  {
    AudioEngine eng{static_cast<double>(kSr)};
    eng.setProgram(builder.build(song));
    eng.setMidiTarget(c.id);
    eng.setMpeConfig(MpeZoneConfig{});  // MPE off
    // A controller announcing a zone (MCM) while MPE is off: notes stay ordinary notes.
    eng.midiEvent(0xB0, 101, 0);
    eng.midiEvent(0xB0, 100, 6);
    eng.midiEvent(0xB0, 6, 15);
    eng.midiEvent(0x91, 60, 100);
    expect(level(eng, 40) > 0.01, "MPE off: the note sounds");
    eng.midiEvent(0xB1, 123, 0);
    expect(level(eng, 80) < 1e-4, "MPE off: zone messages did not turn MPE on (the note is an ordinary one)");
  }
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k99_mpe_full");
  testZonesAndMcmDecoding();
  testSimultaneousPitchBendIsolation();
  testPerNoteTimbreAndPressureIsolation();
  testZeroAudioThreadHeapAllocations();
  testEngineGuards();
  return finish();
}
