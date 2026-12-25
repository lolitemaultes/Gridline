// Gridline - Autox (gl.autox): the catalogue entry, the YIN detector on synthetic voices, the
// correction in both engines (key and scale, note states, Flex, Hold, MIDI targets), transparency,
// the Studio engine keeping formants where Live moves them, the reported latency against the
// measured one, block-size invariance, no allocation on the audio thread, silence, extremes.
// Every signal here is synthetic (harmonic voices with fixed formants, vibrato, breath noise).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../../src/core/Params.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/autox/autox.h"
#include "../../src/packs/autox/autox_core.h"
#include "../Check.h"

// Counts allocations while armed (the audio thread's part of a run).
static std::atomic<bool> gArmed{false};
static std::atomic<long> gAllocs{0};
void* operator new(std::size_t n) {
  if (gArmed.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return operator new(n); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11  // (GCC 11 added this warning)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace ax = gl::packs::autox;
namespace core = gl::packs::autox::core;

namespace {

constexpr double kSr = 48000;
constexpr double kPi = 3.14159265358979323846;

struct Buf {
  std::vector<float> L, R;
};

double midiHz(double m) { return 440.0 * std::exp2((m - 69.0) / 12.0); }
double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

// The fixed spectral envelope of the synthetic voice (an open vowel), linear amplitude.
double envelope(double f) {
  static const double F[3] = {730, 1090, 2440}, B[3] = {160, 190, 260}, A[3] = {1.0, 0.55, 0.3};
  double e = 0.03;
  for (int i = 0; i < 3; ++i) e += A[i] * std::exp(-0.5 * ((f - F[i]) / B[i]) * ((f - F[i]) / B[i]));
  return e * std::pow(std::max(f, 80.0) / 100.0, -0.6);
}

// A harmonic voice following the pitch contour (MIDI note per sample), formants fixed.
Buf voice(const std::function<double(double)>& midiAt, double sec, double breath = 0, uint32_t seed = 11) {
  const size_t n = static_cast<size_t>(sec * kSr);
  Buf b{std::vector<float>(n), std::vector<float>(n)};
  double ph = 0, amp[96] = {};
  int K = 0;
  double lp = 0;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kSr, f0 = midiHz(midiAt(t));
    if (i % 32 == 0) {
      K = std::min(96, static_cast<int>(5200.0 / f0));
      for (int k = 1; k <= K; ++k) amp[k - 1] = envelope(k * f0);
    }
    ph += 2 * kPi * f0 / kSr;
    if (ph > 2 * kPi) ph -= 2 * kPi;
    double s = 0;
    for (int k = 1; k <= K; ++k) s += amp[k - 1] * std::sin(k * ph);
    if (breath > 0) {
      seed = seed * 1664525u + 1013904223u;
      const double w = static_cast<double>(seed >> 8) / 8388608.0 - 1.0;
      lp += (w - lp) * 0.35;
      s += breath * lp * 4.0;
    }
    // a gentle onset and release
    const double g = std::min({1.0, t / 0.02, (sec - t) / 0.02});
    b.L[i] = b.R[i] = static_cast<float>(0.12 * s * std::max(0.0, g));
  }
  return b;
}

std::function<double(double)> steady(double m, double vibCt = 0, double vibHz = 5.5) {
  return [=](double t) { return m + vibCt / 100.0 * std::sin(2 * kPi * vibHz * t); };
}

PluginState state(std::initializer_list<std::pair<int, double>> v) {
  PluginState s = defaultPluginState(ax::kType);
  for (const auto& [k, x] : v) s.params[static_cast<size_t>(k)] = static_cast<float>(x);
  return s;
}

Buf run(const PluginState& st, Buf in, int block = 256, MidiPortBus* ports = nullptr, Effect** keep = nullptr,
        std::unique_ptr<Effect>* own = nullptr) {
  auto fx = createEffect(st.type);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.ports = ports;
  fx->prepareHost(st, kSr);
  const int n = static_cast<int>(in.L.size());
  for (int i = 0; i < n; i += block) fx->process(st, ctx, in.L.data() + i, in.R.data() + i, std::min(block, n - i));
  if (keep) *keep = fx.get();
  if (own) *own = std::move(fx);
  return in;
}

// Median detected pitch (MIDI) of a buffer between two times, by a fresh detector.
double medianPitch(const std::vector<float>& x, double t0, double t1, double fmin = 60, double fmax = 1200) {
  core::Detector d;
  d.configure(kSr, fmin, fmax);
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

// Mean deviation (dB) of the harmonic levels from the voice's envelope (gain removed), for the
// harmonics between 250 Hz and 3.5 kHz at pitch f0, over a Hann window at `at`.
double formantError(const std::vector<float>& x, double at, double f0) {
  const int N = 8192;
  const size_t s0 = static_cast<size_t>(at * kSr);
  std::vector<double> got, want;
  for (int k = 1; k * f0 < 3500; ++k) {
    const double f = k * f0;
    if (f < 250) continue;
    double re = 0, im = 0;
    for (int i = 0; i < N; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1));
      const double ph = 2 * kPi * f * i / kSr;
      re += x[s0 + static_cast<size_t>(i)] * w * std::cos(ph);
      im += x[s0 + static_cast<size_t>(i)] * w * std::sin(ph);
    }
    got.push_back(10 * std::log10(re * re + im * im + 1e-30));
    want.push_back(20 * std::log10(envelope(f)));
  }
  double off = 0;
  for (size_t i = 0; i < got.size(); ++i) off += got[i] - want[i];
  off /= static_cast<double>(got.size());
  double e = 0;
  for (size_t i = 0; i < got.size(); ++i) e += std::fabs(got[i] - want[i] - off);
  return e / static_cast<double>(got.size());
}

bool finite(const Buf& b) {
  for (size_t i = 0; i < b.L.size(); ++i)
    if (!std::isfinite(b.L[i]) || !std::isfinite(b.R[i])) return false;
  return true;
}
float peak(const Buf& b) {
  float p = 0;
  for (size_t i = 0; i < b.L.size(); ++i) p = std::max({p, std::fabs(b.L[i]), std::fabs(b.R[i])});
  return p;
}

// ------------------------------------------------------------------ catalogue

void testCatalogue() {
  const PluginInfo* info = findPlugin(ax::kType);
  expect(info != nullptr, "catalogue: gl.autox is listed");
  if (!info) return;
  expect(info->kind == PluginKind::Effect, "catalogue: an effect");
  expect(info->params.size() == static_cast<size_t>(ax::AxCount), "catalogue: every parameter described");
  expect(info->midiInput, "catalogue: reads MIDI notes (targets)");
  expect(info->editorWidth == 1000, "catalogue: editor width");
  // K-400b asked for ten presets; the user-approved K-481 plan took the bank to 16 (batch 17; the K-400b ten come first, unchanged).
  expect(info->presets.size() == 16, "catalogue: 16 factory presets (K-481 batch 17; the K-400b ten come first)");
  const PluginState d = defaultPluginState(ax::kType);
  expect(d.params[ax::AxScale] == 0 && info->params[ax::AxScale].choices[0] == "Chromatic", "defaults: scale is Chromatic");
  expect(d.params[ax::AxEngine] == ax::EnLive, "defaults: Live engine");
  expect(d.params[ax::AxMix] == 1 && d.params[ax::AxKeepFormants] == 1, "defaults: full mix, formants kept");
  bool inRange = true;
  for (const auto& p : info->presets)
    for (const auto& [k, v] : p.values) inRange = inRange && k >= 0 && k < ax::AxCount && info->params[static_cast<size_t>(k)].clamp(v) == v;
  expect(inRange, "presets: every value in its parameter's range");
  bool presetsOk = true;
  const Buf in = voice(steady(57.3), 0.6);
  for (size_t i = 0; i < info->presets.size(); ++i) {
    const Buf o = run(presetState(*info, i), in);
    presetsOk = presetsOk && finite(o) && peak(o) > 0.01f && peak(o) < 2.0f;
  }
  expect(presetsOk, "presets: each one plays a voice cleanly");
  PluginState shortState;
  shortState.type = ax::kType;
  shortState.params = {3, 1, 0, 0, 0};
  normalizePluginState(shortState);
  expect(shortState.params.size() == static_cast<size_t>(ax::AxCount) && shortState.params[ax::AxKey] == 3 &&
             shortState.params[ax::AxSpeed] == static_cast<float>(info->params[ax::AxSpeed].def),
         "normalize: a short state keeps its values and gets the defaults");
}

void testScaleHelpers() {
  const uint16_t cMaj = ax::scalePitchClasses(0, 1), aMin = ax::scalePitchClasses(9, 2);
  expect(cMaj == aMin, "scales: C major and A minor share their notes");
  expect(ax::scalePitchClasses(2, 7) == ((1 << 2) | (1 << 4) | (1 << 6) | (1 << 9) | (1 << 11)), "scales: D pentatonic major");
  expect(ax::effectiveNoteState(ax::NsScale, cMaj, 1) == ax::NsOff && ax::effectiveNoteState(ax::NsScale, cMaj, 2) == ax::NsTune &&
             ax::effectiveNoteState(ax::NsPass, cMaj, 2) == ax::NsPass,
         "scales: per-note states over the scale");
}

// ------------------------------------------------------------------ detector

void testDetector() {
  struct Case {
    const char* name;
    double midi, vib, breath, fmin, fmax;
  };
  const Case cases[] = {{"soprano", 72.4, 40, 0, 170, 1100}, {"alto", 60.2, 30, 0, 85, 900}, {"tenor", 52.1, 30, 0, 85, 900},
                        {"bass", 41.3, 25, 0, 48, 400},      {"breathy", 57.0, 20, 0.12, 85, 900}};
  for (const Case& c : cases) {
    const Buf in = voice(steady(c.midi, c.vib), 2.0, c.breath);
    core::Detector d;
    d.configure(kSr, c.fmin, c.fmax);
    d.setTracking(0.5);
    std::vector<double> err;
    int frames = 0, voiced = 0;
    for (size_t i = 0; i < in.L.size(); ++i) {
      if (!d.push(in.L[i])) continue;
      const double t = static_cast<double>(i) / kSr;
      if (t < 0.15 || t > 1.9) continue;
      ++frames;
      if (!d.voiced()) continue;
      ++voiced;
      // the estimate stands for the middle of its window
      const double tc = t - (d.window() + d.period()) * 0.5 / kSr;
      err.push_back(std::fabs(hzMidi(d.hz()) - steady(c.midi, c.vib)(tc)) * 100.0);
    }
    std::sort(err.begin(), err.end());
    const double med = err.empty() ? 1e9 : err[err.size() / 2], p95 = err.empty() ? 1e9 : err[err.size() * 95 / 100];
    std::printf("# detector %-8s voiced %d/%d  median %.2f ct  p95 %.2f ct\n", c.name, voiced, frames, med, p95);
    const std::string n = c.name;
    expect(voiced >= frames * 9 / 10, ("detector: " + n + " found voiced").c_str());
    expect(med < (c.breath > 0 ? 6.0 : 3.0) && p95 < (c.breath > 0 ? 25.0 : 12.0), ("detector: " + n + " pitch error").c_str());
  }
  // Octaves: a voice whose second harmonic is stronger than its first stays at its pitch.
  {
    const size_t n = static_cast<size_t>(kSr);
    std::vector<float> x(n);
    const double f = midiHz(50);
    for (size_t i = 0; i < n; ++i) {
      const double t = static_cast<double>(i) / kSr;
      x[i] = static_cast<float>(0.05 * std::sin(2 * kPi * f * t) + 0.2 * std::sin(4 * kPi * f * t) + 0.08 * std::sin(6 * kPi * f * t));
    }
    const double m = medianPitch(x, 0.2, 0.95, 85, 900);
    expect(std::fabs(m - 50) < 0.1, "detector: a weak fundamental is not taken for the octave above");
  }
  // Noise and silence are not notes.
  {
    core::Detector d;
    d.configure(kSr, 85, 900);
    d.setTracking(0.5);
    uint32_t seed = 3;
    int voiced = 0, frames = 0;
    for (int i = 0; i < 48000; ++i) {
      seed = seed * 1664525u + 1013904223u;
      if (d.push(0.2 * (static_cast<double>(seed >> 8) / 8388608.0 - 1.0))) ++frames, voiced += d.voiced();
    }
    expect(voiced * 10 < frames, "detector: white noise is (almost) never a note");
    core::Detector q;
    q.configure(kSr, 85, 900);
    int qv = 0;
    for (int i = 0; i < 48000; ++i)
      if (q.push(0.0)) qv += q.voiced();
    expect(qv == 0, "detector: silence is never a note");
  }
  // Other rates: 44.1 and 96 kHz (decimated) read the same pitch.
  for (double sr : {44100.0, 96000.0}) {
    core::Detector d;
    d.configure(sr, 85, 900);
    std::vector<double> v;
    for (int i = 0; i < static_cast<int>(sr); ++i) {
      const double t = i / sr;
      double s = 0;
      for (int k = 1; k < 20; ++k) s += envelope(k * 196.0) * std::sin(2 * kPi * k * 196.0 * t);
      if (d.push(0.1 * s) && d.voiced() && t > 0.2) v.push_back(hzMidi(d.hz()));
    }
    std::sort(v.begin(), v.end());
    const double m = v.empty() ? 0 : v[v.size() / 2];
    expect(std::fabs(m - hzMidi(196.0)) < 0.03, sr < 50000 ? "detector: 44.1 kHz" : "detector: 96 kHz (decimated)");
  }
}

// ------------------------------------------------------------------ correction

void testCorrection() {
  for (int engine : {ax::EnLive, ax::EnStudio}) {
    const std::string en = engine == ax::EnLive ? "Live" : "Studio";
    // Chromatic, hard: 35 ct sharp of A3 lands on A3.
    {
      const Buf o = run(state({{ax::AxEngine, engine}, {ax::AxSpeed, 1}}), voice(steady(57.35), 1.6));
      const double m = medianPitch(o.L, 0.4, 1.5);
      std::printf("# %s hard tune: %.2f ct off A3\n", en.c_str(), (m - 57) * 100);
      expect(std::fabs(m - 57) < 0.06, (en + ": hard tune lands on the nearest note").c_str());
    }
    // Key and scale: C major, a sung C# (+30 ct) goes to D, the nearer note of the scale.
    {
      const Buf o = run(state({{ax::AxEngine, engine}, {ax::AxSpeed, 1}, {ax::AxScale, 1}}), voice(steady(61.3), 1.4));
      expect(std::fabs(medianPitch(o.L, 0.4, 1.3) - 62) < 0.08, (en + ": a note outside the scale goes to the nearest scale note").c_str());
    }
    // Note states: A set to pass through is left alone; A set to off sends the voice to a neighbour.
    {
      PluginState s = state({{ax::AxEngine, engine}, {ax::AxSpeed, 1}});
      s.params[ax::AxNote0 + 9] = ax::NsPass;
      const Buf o = run(s, voice(steady(57.3), 1.4));
      expect(std::fabs(medianPitch(o.L, 0.4, 1.3) - 57.3) < 0.06, (en + ": a pass-through note is not corrected").c_str());
      s.params[ax::AxNote0 + 9] = ax::NsOff;
      const Buf o2 = run(s, voice(steady(57.3), 1.4));
      expect(std::fabs(medianPitch(o2.L, 0.4, 1.3) - 58) < 0.08, (en + ": an off note goes to the nearest note left").c_str());
    }
  }
  // Retune speed: a slow speed is still on the way after 30 ms, a fast one is there.
  {
    core::Controller c;
    c.configure(kSr);
    core::Settings s;
    s.speedMs = 100;
    c.update(true, midiHz(57.4), 0.003, s);
    double shift = 0;
    for (int i = 0; i < static_cast<int>(0.03 * kSr); ++i) shift = c.tick(s);
    expect(shift < -0.05 && shift > -0.25, "speed: 100 ms is part of the way after 30 ms");
    for (int i = 0; i < static_cast<int>(0.6 * kSr); ++i) shift = c.tick(s);
    expect(std::fabs(shift + 0.4) < 0.01, "speed: and there after 600 ms");
  }
  // Humanize slows the retune on a held note, not its start.
  {
    core::Controller a, b;
    a.configure(kSr), b.configure(kSr);
    core::Settings sa, sb;
    sa.speedMs = sb.speedMs = 10;
    sb.humanize = 1;
    a.update(true, midiHz(57.0), 0.003, sa);
    b.update(true, midiHz(57.0), 0.003, sb);
    for (int i = 0; i < static_cast<int>(0.6 * kSr); ++i) a.tick(sa), b.tick(sb);
    a.update(true, midiHz(57.3), 0.003, sa);  // the held note drifts 30 ct
    b.update(true, midiHz(57.3), 0.003, sb);
    double xa = 0, xb = 0;
    for (int i = 0; i < static_cast<int>(0.02 * kSr); ++i) xa = a.tick(sa), xb = b.tick(sb);
    expect(xa < -0.2 && xb > -0.1, "humanize: a drift on a long note is corrected slowly");
  }
  // Flex: deviations inside the window stay; beyond it, only the excess is removed.
  {
    core::Controller c;
    c.configure(kSr);
    core::Settings s;
    s.speedMs = 1;
    s.flexSemis = 0.4;
    c.update(true, midiHz(57.3), 0.003, s);
    double x = 0;
    for (int i = 0; i < 4800; ++i) x = c.tick(s);
    expect(std::fabs(x) < 1e-6, "flex: 30 ct inside a 40 ct window is left alone");
    c.update(true, midiHz(57.45), 0.003, s);
    for (int i = 0; i < 4800; ++i) x = c.tick(s);
    expect(std::fabs(x + 0.05) < 0.005, "flex: 45 ct is pulled back to the window's edge");
  }
  // Hold keeps the note it has; the natural vibrato amount scales the sung vibrato.
  {
    const Buf in = voice([](double t) { return t < 0.7 ? 60.2 : 61.75; }, 1.5);
    const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxHold, 1}}), in);
    expect(std::fabs(medianPitch(o.L, 1.0, 1.4) - 60) < 0.1, "hold: the target stays while the voice moves on");
    const Buf o2 = run(state({{ax::AxSpeed, 1}}), in);
    expect(std::fabs(medianPitch(o2.L, 1.0, 1.4) - 62) < 0.1, "hold off: the voice gets the next note");
  }
  {
    core::Detector d;
    auto vibDepth = [](const std::vector<float>& x) {
      core::Detector det;
      det.configure(kSr, 85, 900);
      double lo = 1e9, hi = -1e9;
      for (size_t i = 0; i < x.size(); ++i)
        if (det.push(x[i]) && det.voiced() && static_cast<double>(i) / kSr > 0.5) {
          const double m = hzMidi(det.hz());
          lo = std::min(lo, m), hi = std::max(hi, m);
        }
      return (hi - lo) * 50.0;  // half the swing, cents
    };
    const Buf in = voice(steady(57.0, 40, 5), 1.6);
    const double keep = vibDepth(run(state({{ax::AxSpeed, 1}, {ax::AxNatVib, 0}}), in).L);
    const double cut = vibDepth(run(state({{ax::AxSpeed, 1}, {ax::AxNatVib, -1}}), in).L);
    const double slowKeep = vibDepth(run(state({{ax::AxSpeed, 200}, {ax::AxNatVib, 0}}), in).L);
    const double more = vibDepth(run(state({{ax::AxSpeed, 200}, {ax::AxNatVib, 1}}), in).L);
    std::printf("# vibrato 40 ct: hard %.1f, hard -100%% %.1f, slow %.1f, slow +100%% %.1f ct\n", keep, cut, slowKeep, more);
    expect(slowKeep > 25 && more > slowKeep * 1.4, "natural vibrato: +100% deepens the sung vibrato");
    expect(cut < keep + 5 && cut < 20, "natural vibrato: -100% flattens it");
  }
  // Added vibrato: after its delay, at its depth.
  {
    const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 50}, {ax::AxVibRate, 5}, {ax::AxVibDelay, 300}}), voice(steady(57.0), 1.6));
    core::Detector det;
    det.configure(kSr, 85, 900);
    double early = 0, late = 0;
    for (size_t i = 0; i < o.L.size(); ++i)
      if (det.push(o.L[i]) && det.voiced()) {
        const double t = static_cast<double>(i) / kSr, dev = std::fabs(hzMidi(det.hz()) - 57) * 100;
        if (t > 0.1 && t < 0.3) early = std::max(early, dev);
        if (t > 0.8 && t < 1.5) late = std::max(late, dev);
      }
    std::printf("# added vibrato 50 ct: before the delay %.1f ct, after %.1f ct\n", early, late);
    expect(early < 8 && late > 38 && late < 60, "added vibrato: starts after its delay at its depth");
  }
  // Transpose and Fine shift on top.
  {
    const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxTranspose, 3}, {ax::AxFine, 20}}), voice(steady(57.1), 1.4));
    expect(std::fabs(medianPitch(o.L, 0.4, 1.3) - 60.2) < 0.08, "transpose and fine: added after the correction");
  }
  // Reference A4 = 432: a voice at 432 Hz is already in tune.
  {
    const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxReference, 432}}), voice(steady(hzMidi(432.0)), 1.2));
    expect(std::fabs(medianPitch(o.L, 0.4, 1.1) - hzMidi(432.0)) < 0.05, "reference: notes follow A4");
  }
}

void testMidiTargets() {
  MidiPortBus ports;
  ports.set(0, 64, 100);  // E4 held
  const Buf in = voice(steady(62.4), 1.4);
  const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxMidiTargets, 1}}), in, 256, &ports);
  expect(std::fabs(medianPitch(o.L, 0.4, 1.3) - 64) < 0.08, "MIDI targets: a held note is the target");
  ports.set(0, 64, 0);
  ports.set(0, 52, 100);  // E3: the octave is ignored unless kept
  const Buf o2 = run(state({{ax::AxSpeed, 1}, {ax::AxMidiTargets, 1}}), in, 256, &ports);
  expect(std::fabs(medianPitch(o2.L, 0.4, 1.3) - 64) < 0.08, "MIDI targets: the nearest note of the held pitch class");
  const Buf o3 = run(state({{ax::AxSpeed, 1}, {ax::AxMidiTargets, 1}, {ax::AxMidiOctave, 1}}), in, 256, &ports);
  expect(std::fabs(medianPitch(o3.L, 0.4, 1.3) - 52) < 0.08, "MIDI targets: kept octave");
  const Buf o4 = run(state({{ax::AxSpeed, 1}, {ax::AxMidiTargets, 1}, {ax::AxMidiPort, 5}}), in, 256, &ports);
  expect(std::fabs(medianPitch(o4.L, 0.4, 1.3) - 62.4) < 0.08, "MIDI targets: notes on another port are not heard");
  MidiPortBus none;
  const Buf o5 = run(state({{ax::AxSpeed, 1}, {ax::AxMidiTargets, 1}}), in, 256, &none);
  expect(std::fabs(medianPitch(o5.L, 0.4, 1.3) - 62.4) < 0.08, "MIDI targets: nothing held passes the voice through");
}

// ------------------------------------------------------------------ sound quality

void testTransparencyAndFormants() {
  // In tune and Live: the output is the input, a few samples late.
  {
    const Buf in = voice(steady(57.0), 1.0);
    const Buf o = run(state({}), in);
    double best = 0;
    int lag = -1;
    for (int d = 0; d < 1200; ++d) {
      double s = 0, a = 0, b = 0;
      for (size_t i = 12000; i < 40000; ++i) s += in.L[i - static_cast<size_t>(d)] * o.L[i], a += in.L[i - static_cast<size_t>(d)] * in.L[i - static_cast<size_t>(d)], b += o.L[i] * o.L[i];
      const double c = s / std::sqrt(a * b + 1e-30);
      if (c > best) best = c, lag = d;
      if (c > 0.999) break;  // the first lag that matches (later periods match too)
    }
    std::printf("# Live transparency: correlation %.5f at %d samples (%.2f ms)\n", best, lag, lag * 1000 / kSr);
    expect(best > 0.999, "Live: an in-tune voice comes out unchanged");
    expect(lag >= 0 && lag < static_cast<int>(0.012 * kSr), "Live: and only a few ms late");
    const int L = createEffect(ax::kType)->latencyFor(state({}), kSr);
    expect(std::abs(lag - L) <= static_cast<int>(kSr / midiHz(57.0)) / 2 + 2, "Live: the wet signal sits at the reported latency");
  }
  // Studio at ratio 1 keeps the harmonic levels.
  {
    const Buf in = voice(steady(50.0), 1.4);
    const Buf o = run(state({{ax::AxEngine, ax::EnStudio}}), in);
    const double e = formantError(o.L, 0.5, midiHz(50)), e0 = formantError(in.L, 0.5, midiHz(50));
    std::printf("# Studio in tune: harmonic levels off by %.2f dB (input %.2f dB)\n", e, e0);
    expect(e < e0 + 1.0, "Studio: an in-tune voice keeps its harmonic levels");
  }
  // +5 semitones: Studio keeps the formants, Live moves them.
  for (double base : {50.0, 57.0}) {
    const Buf in = voice(steady(base), 1.4);
    const Buf live = run(state({{ax::AxTranspose, 5}, {ax::AxSpeed, 1}}), in);
    const Buf studio = run(state({{ax::AxTranspose, 5}, {ax::AxSpeed, 1}, {ax::AxEngine, ax::EnStudio}}), in);
    const double f = midiHz(base + 5);
    const double el = formantError(live.L, 0.6, f), es = formantError(studio.L, 0.6, f);
    std::printf("# +5 st from %.0f: formant error Live %.2f dB, Studio %.2f dB\n", base, el, es);
    expect(es + 2.5 < el, "Studio: keeps formants on a +5 st shift where Live moves them");
    expect(std::fabs(medianPitch(studio.L, 0.4, 1.3) - (base + 5)) < 0.06 && std::fabs(medianPitch(live.L, 0.4, 1.3) - (base + 5)) < 0.06,
           "both engines: +5 st lands on the note");
  }
  // K-400b E4: Live HQ keeps the formants on +-5 st as Studio does, at about 9 ms.
  for (double base : {50.0, 57.0})
    for (int sh : {5, -5}) {
      const Buf in = voice(steady(base), 1.4);
      const Buf hq = run(state({{ax::AxTranspose, sh}, {ax::AxSpeed, 1}, {ax::AxEngine, ax::EnLiveHq}}), in);
      const Buf st = run(state({{ax::AxTranspose, sh}, {ax::AxSpeed, 1}, {ax::AxEngine, ax::EnStudio}}), in);
      const double f = midiHz(base + sh), e = formantError(hq.L, 0.6, f), p = medianPitch(hq.L, 0.4, 1.3), es = formantError(st.L, 0.6, f);
      std::printf("# Live HQ %+d st from %.0f: formant error %.2f dB (Studio %.2f dB), pitch %.2f\n", sh, base, e, es, p);
      // within 2 dB, or as close as Studio comes (PSOLA pitching an A3 down a fourth sits at 2.3 dB in both)
      expect((e < 2.0 || e < es + 0.5) && std::fabs(p - (base + sh)) < 0.06,
             ("Live HQ: " + std::to_string(sh) + " st keeps the formants as Studio does and lands on the note").c_str());
    }
  {
    const int L = createEffect(ax::kType)->latencyFor(state({{ax::AxEngine, ax::EnLiveHq}}), kSr);
    std::printf("# Live HQ latency (alto / tenor): %d samples (%.1f ms)\n", L, L * 1000 / kSr);
    expect(L > 0 && L <= static_cast<int>(0.010 * kSr), "Live HQ: 10 ms or less for alto / tenor");
  }
  // K-400b: Studio pitching down a long way (-7 and -12 st, the "Octave below" preset) lands on the
  // note and keeps the formants. Grains wider than one period used to repeat the source period: the
  // octave below stayed at the sung pitch.
  for (double down : {-7.0, -12.0}) {
    const double base = 55.0;
    const Buf in = voice(steady(base), 1.4);
    const Buf o = run(state({{ax::AxEngine, ax::EnStudio}, {ax::AxTranspose, down}, {ax::AxSpeed, 1}}), in);
    const double got = medianPitch(o.L, 0.4, 1.3, 60, 900), e = formantError(o.L, 0.6, midiHz(base + down));
    std::printf("# Studio %+.0f st: pitch %.2f (want %.2f), formant error %.2f dB\n", down, got, base + down, e);
    expect(std::fabs(got - (base + down)) < 0.06, down < -10 ? "Studio: an octave down lands an octave down" : "Studio: -7 st lands on the note");
    expect(e < 3.0, down < -10 ? "Studio: an octave down keeps the formants" : "Studio: -7 st keeps the formants");
  }
  {
    const PluginInfo* in = findPlugin(ax::kType);
    PluginState st = defaultPluginState(ax::kType);
    for (const auto& pr : in->presets)
      if (pr.name == "Octave below")
        for (const auto& [k, v] : pr.values) st.params[static_cast<size_t>(k)] = v;
    st.params[ax::AxMix] = 1.0f;  // the wet part alone
    const Buf o = run(st, voice(steady(57.0), 1.4));
    expect(std::fabs(medianPitch(o.L, 0.4, 1.3, 40, 900) - 45.0) < 0.1, "preset Octave below: the wet voice is an octave below");
  }
  // Throat moves the formants up (Studio).
  {
    const Buf in = voice(steady(50.0), 1.4);
    const Buf o = run(state({{ax::AxEngine, ax::EnStudio}, {ax::AxThroat, 4}}), in);
    const Buf o0 = run(state({{ax::AxEngine, ax::EnStudio}}), in);
    expect(formantError(o.L, 0.6, midiHz(50)) > formantError(o0.L, 0.6, midiHz(50)) + 2.0 &&
               std::fabs(medianPitch(o.L, 0.4, 1.3) - 50) < 0.06,
           "Studio: Throat changes the formants, not the pitch");
  }
}

// ------------------------------------------------------------------ latency

void testLatency() {
  for (int engine : {ax::EnLive, ax::EnStudio, ax::EnLiveHq})
  for (int voiceRange = 0; voiceRange < ax::VcCount; ++voiceRange) {
    const char* en = engine == ax::EnLive ? "Live" : engine == ax::EnStudio ? "Studio" : "Live HQ";
    PluginState s = state({{ax::AxEngine, engine}, {ax::AxVoice, voiceRange}, {ax::AxMix, 0}});
    auto fx = createEffect(ax::kType);
    const int L = fx->latencyFor(s, kSr);
    const size_t n = static_cast<size_t>(kSr * 0.5);
    Buf in{std::vector<float>(n), std::vector<float>(n)};
    in.L[1000] = in.R[1000] = 1.0f;
    const Buf o = run(s, in);
    size_t at = 0;
    for (size_t i = 0; i < n; ++i)
      if (std::fabs(o.L[i]) > 0.5f) at = i;
    expect(L > 0 && static_cast<int>(at) - 1000 == L,
           ("latency: " + std::string(en) + " reports the delay it has (voice " + std::to_string(voiceRange) + ")").c_str());
    std::printf("# %s latency, voice %d: %d samples (%.1f ms)\n", en, voiceRange, L, L * 1000 / kSr);
  }
  {
    auto fx = createEffect(ax::kType);
    const int live = fx->latencyFor(state({}), kSr);
    expect(live > 0 && live < static_cast<int>(0.005 * kSr), "latency: Live reports a resting delay of a few ms");
    expect(fx->latencyFor(state({{ax::AxEngine, ax::EnStudio}, {ax::AxVoice, ax::VcBass}}), 44100) ==
               ax::latencyFor(ax::EnStudio, ax::VcBass, 44100),
           "latency: a pure function of the settings and rate");
  }
  // The Studio wet path lines up with the reported latency (within one period) and the dry one.
  {
    const Buf in = voice([](double t) { return t < 0.6 ? 55.0 : 57.0; }, 1.2);
    PluginState s = state({{ax::AxEngine, ax::EnStudio}});
    const int L = createEffect(ax::kType)->latencyFor(s, kSr);
    const Buf o = run(s, in);
    double best = 0;
    int lag = 0;
    for (int d = 0; d < 3 * L; d += 2) {
      double sum = 0;
      for (size_t i = 20000; i < 50000; ++i) sum += in.L[i] * o.L[i + static_cast<size_t>(d)];
      if (sum > best) best = sum, lag = d;
    }
    expect(std::abs(lag - L) <= static_cast<int>(kSr / midiHz(55.0)), "latency: the Studio wet signal is aligned to the report");
  }
  // Live's moving delay stays short on average, also with corrections up.
  {
    Effect* fx = nullptr;
    std::unique_ptr<Effect> keep;
    const Buf o = run(state({{ax::AxSpeed, 1}}), voice(steady(56.6), 1.0), 256, nullptr, &fx, &keep);
    ax::Live lv;
    expect(ax::liveView(fx, lv) && lv.voiced && lv.target == 57 && std::fabs(lv.sung - 56.6f) < 0.05f, "telemetry: sung note and target");
    expect(lv.liveDelayMs > 0 && lv.liveDelayMs < 12, "telemetry: Live delay of a few ms");
    expect(std::fabs(lv.correction - 40) < 3, "telemetry: applied correction in cents");
    (void)o;
  }
}

// ------------------------------------------------------------------ robustness

void testBlocksAndAllocation() {
  const Buf in = voice([](double t) { return 55.3 + 0.5 * std::sin(t * 3); }, 1.2, 0.03);
  for (int engine : {ax::EnLive, ax::EnStudio}) {
    PluginState s = state({{ax::AxEngine, engine}, {ax::AxSpeed, 8}, {ax::AxHumanize, 0.5}, {ax::AxVibDepth, 20}, {ax::AxMix, 0.8}});
    const Buf ref = run(s, in, 1024);
    double worst = 0;
    for (int b : {1, 32, 64, 333}) {
      const Buf o = run(s, in, b);
      for (size_t i = 0; i < o.L.size(); ++i) worst = std::max({worst, std::fabs(static_cast<double>(o.L[i]) - ref.L[i]), std::fabs(static_cast<double>(o.R[i]) - ref.R[i])});
    }
    expect(worst < 1e-6, engine == ax::EnLive ? "blocks: Live output is the same for any block size" : "blocks: Studio output is the same for any block size");
  }
  // No allocation while processing, also when the voice range, engine and every switch change.
  {
    auto fx = createEffect(ax::kType);
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    MidiPortBus ports;
    ports.set(3, 60, 90);
    ctx.ports = &ports;
    PluginState s = defaultPluginState(ax::kType);
    fx->prepareHost(s, kSr);
    Buf x = in;
    gAllocs = 0;
    gArmed = true;
    int pos = 0;
    for (int step = 0; step < 12; ++step) {
      s.params[ax::AxEngine] = static_cast<float>(step % 2);
      s.params[ax::AxVoice] = static_cast<float>(step % ax::VcCount);
      s.params[ax::AxMidiTargets] = static_cast<float>(step / 3 % 2);
      s.params[ax::AxThroat] = static_cast<float>(step - 6);
      for (int k = 0; k < 8 && pos + 512 <= static_cast<int>(x.L.size()); ++k, pos += 512) fx->process(s, ctx, x.L.data() + pos, x.R.data() + pos, 512);
      if (step == 5) fx->reset();
    }
    gArmed = false;
    expect(gAllocs.load() == 0, "audio thread: no allocation in process or reset");
  }
}

void testSilenceAndExtremes() {
  for (int engine : {ax::EnLive, ax::EnStudio}) {
    const size_t n = 48000;
    Buf z{std::vector<float>(n), std::vector<float>(n)};
    const Buf o = run(state({{ax::AxEngine, engine}, {ax::AxTranspose, 7}, {ax::AxVibDepth, 100}}), z);
    expect(peak(o) == 0.0f, engine == ax::EnLive ? "silence in, silence out (Live)" : "silence in, silence out (Studio)");
  }
  const PluginInfo* info = findPlugin(ax::kType);
  if (!info) return;
  const Buf v = voice([](double t) { return 48 + 30 * t; }, 1.0, 0.05);  // a wide sweep through every range
  uint32_t seed = 5;
  Buf noise{std::vector<float>(48000), std::vector<float>(48000)};
  for (size_t i = 0; i < noise.L.size(); ++i) {
    seed = seed * 1664525u + 1013904223u;
    noise.L[i] = 0.9f * (static_cast<float>(seed >> 8) / 8388608.f - 1.f);
    noise.R[i] = -noise.L[i];
  }
  bool ok = true;
  for (int mode = 0; mode < 3; ++mode)
    for (int engine : {ax::EnLive, ax::EnStudio}) {
      PluginState s = defaultPluginState(ax::kType);
      for (size_t k = 0; k < info->params.size(); ++k) {
        const ParamDesc& p = info->params[k];
        double val = mode == 0 ? p.min : mode == 1 ? p.max : p.min + (p.max - p.min) * ((k * 7919) % 101) / 100.0;
        if (p.kind == ParamKind::Choice) val = mode == 0 ? 0 : static_cast<double>(p.choices.size() - 1) * (mode == 1 ? 1 : 0.5);
        s.params[k] = static_cast<float>(p.clamp(val));
      }
      s.params[ax::AxEngine] = static_cast<float>(engine);
      s.params[ax::AxOutput] = 0;
      for (const Buf* in : {static_cast<const Buf*>(&v), static_cast<const Buf*>(&noise)}) {
        const Buf o = run(s, *in, 199);
        ok = ok && finite(o) && peak(o) < 8.0f;
      }
    }
  expect(ok, "extremes: every parameter at its ends gives finite, bounded output");
}

}  // namespace

// ------------------------------------------------------------------ K-400b additions

// Level (dB) of the frequency f in x over [t0, t0 + 0.2 s] (Hann).
double toneDb(const std::vector<float>& x, double t0, double f) {
  const int N = static_cast<int>(0.2 * kSr);
  const size_t s0 = static_cast<size_t>(t0 * kSr);
  double re = 0, im = 0;
  for (int i = 0; i < N; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / (N - 1)), ph = 2 * kPi * f * i / kSr;
    re += x[s0 + static_cast<size_t>(i)] * w * std::cos(ph), im += x[s0 + static_cast<size_t>(i)] * w * std::sin(ph);
  }
  return 10 * std::log10(re * re + im * im + 1e-30);
}
double rms(const std::vector<float>& x, double t0, double t1) {
  double e = 0;
  size_t n = 0;
  for (size_t i = static_cast<size_t>(t0 * kSr); i < static_cast<size_t>(t1 * kSr) && i < x.size(); ++i) e += x[i] * x[i], ++n;
  return std::sqrt(e / static_cast<double>(std::max<size_t>(1, n)));
}
// Largest sample-to-sample step from `from` (a click shows as a step far above the voice's own).
float maxStep(const std::vector<float>& x, size_t from, size_t to = 0) {
  float m = 0;
  if (to == 0 || to > x.size()) to = x.size();
  for (size_t i = std::max<size_t>(from, 1); i < to; ++i) m = std::max(m, std::fabs(x[i] - x[i - 1]));
  return m;
}

void testCompatibility() {
  // An Autox saved before K-400b holds 35 parameters: it loads with the new ones at defaults that
  // sound exactly as before (test_pitch_core's hash pins the old output bit for bit).
  PluginState old = defaultPluginState(ax::kType);
  old.params.resize(ax::AxOutput + 1);
  old.params[ax::AxSpeed] = 7;
  normalizePluginState(old);
  expect(old.params.size() == static_cast<size_t>(ax::AxCount) && old.params[ax::AxSpeed] == 7.f, "old project: grows to every parameter, keeps its values");
  const PluginState def = defaultPluginState(ax::kType);
  bool same = true;
  for (int k = ax::AxOn; k < ax::AxCount; ++k) same = same && old.params[static_cast<size_t>(k)] == def.params[static_cast<size_t>(k)];
  expect(same && old.params[ax::AxOn] == 1.f && old.params[ax::AxVibOnset] == 150.f && old.params[ax::AxHarm2] == static_cast<float>(ax::HiNone),
         "old project: the new parameters take the defaults that sound as before");
  const Buf in = voice(steady(57.3, 20), 1.0);
  const Buf a = run(old, in), b = run(state({{ax::AxSpeed, 7}}), in);
  expect(a.L == b.L, "old project: renders the same as a fresh state with its values");
  expect(ax::kScaleCount == 18 && ax::scalePitchClasses(0, 9) == ax::kScaleMask[9], "scales: the old ten keep their indices, eight appended");
  // States users saved from the six factory presets before K-400b (their 35 values, written out
  // here as those presets set them): each loads with the same values and renders as before.
  struct OldPreset {
    const char* name;
    std::initializer_list<std::pair<int, double>> v;
  };
  const OldPreset olds[6] = {
      {"Natural polish", {{ax::AxSpeed, 40}, {ax::AxHumanize, 0.4}}},
      {"Hard tune", {{ax::AxSpeed, 1}}},
      {"Gentle live", {{ax::AxSpeed, 90}, {ax::AxHumanize, 0.6}, {ax::AxFlex, 15}}},
      {"Steady with vibrato", {{ax::AxSpeed, 12}, {ax::AxNatVib, 0.8}}},
      {"Low voice", {{ax::AxVoice, ax::VcLowMale}, {ax::AxSpeed, 30}, {ax::AxHumanize, 0.3}}},
      {"Octave below", {{ax::AxEngine, ax::EnStudio}, {ax::AxTranspose, -12}, {ax::AxSpeed, 30}, {ax::AxMix, 0.5}}},
  };
  const Buf phrase = voice([](double t) { return t < 0.5 ? 50.3 : 52.8; }, 1.0, 0.01);
  for (const OldPreset& op : olds) {
    PluginState saved = state(op.v);
    saved.params.resize(ax::AxOutput + 1);  // as an older project holds it
    const std::vector<float> before = saved.params;
    PluginState loaded = saved;
    normalizePluginState(loaded);
    bool kept = loaded.params.size() == static_cast<size_t>(ax::AxCount);
    for (size_t k = 0; kept && k < before.size(); ++k) kept = loaded.params[k] == before[k];
    for (int k = ax::AxOn; kept && k < ax::AxCount; ++k) kept = loaded.params[static_cast<size_t>(k)] == def.params[static_cast<size_t>(k)];
    const Buf o = run(loaded, phrase), ref = run(state(op.v), phrase);
    expect(kept && o.L == ref.L && finite(o) && peak(o) > 0.02f, (std::string("old preset ") + op.name + ": loads with identical values and sounds").c_str());
  }
}

void testOnAndListen() {
  const Buf in = voice(steady(57.3), 2.0);
  // On off: the input at the reported latency (so delay compensation holds), ramped without a click.
  for (int engine : {ax::EnLive, ax::EnStudio}) {
    auto fx = createEffect(ax::kType);
    PluginState st = state({{ax::AxSpeed, 1}, {ax::AxEngine, engine}});
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    fx->prepareHost(st, kSr);
    Buf o = in;
    const int n = static_cast<int>(o.L.size()), half = n / 2;
    for (int i = 0; i < n; i += 256) {
      if (i >= half) st.params[ax::AxOn] = 0;
      fx->process(st, ctx, o.L.data() + i, o.R.data() + i, std::min(256, n - i));
    }
    const int lat = fx->latencyFor(st, kSr);
    double err = 0;
    for (int i = half + static_cast<int>(0.1 * kSr); i < n; ++i)
      err = std::max(err, std::fabs(static_cast<double>(o.L[static_cast<size_t>(i)]) - in.L[static_cast<size_t>(i - lat)]));
    expect(err < 1e-4, engine ? "On off (Studio): the input at the latency" : "On off (Live): the input at the latency");
    const size_t h = static_cast<size_t>(half);
    const float steadyStep = maxStep(o.L, h / 2, h - 2000), around = maxStep(o.L, h - 256, h + static_cast<size_t>(0.05 * kSr));
    expect(around < steadyStep * 1.6f, engine ? "On off (Studio): no click at the switch" : "On off (Live): no click at the switch");
  }
  // Correction only: an in-tune voice gives (almost) nothing, an out-of-tune one the difference.
  {
    const Buf inT = voice(steady(57.0), 1.4);
    const Buf o = run(state({{ax::AxSpeed, 1}, {ax::AxListen, ax::LsCorrection}, {ax::AxEngine, ax::EnStudio}}), inT);
    const Buf o2 = run(state({{ax::AxSpeed, 1}, {ax::AxListen, ax::LsCorrection}, {ax::AxEngine, ax::EnStudio}}), voice(steady(57.4), 1.4));
    std::printf("# correction only: in tune %.4f, 40 ct off %.4f (voice %.4f)\n", rms(o.L, 0.5, 1.3), rms(o2.L, 0.5, 1.3), rms(inT.L, 0.5, 1.3));
    expect(rms(o.L, 0.5, 1.3) < 0.2 * rms(inT.L, 0.5, 1.3) && rms(o2.L, 0.5, 1.3) > 0.5 * rms(inT.L, 0.5, 1.3),
           "Hear correction: little for an in-tune voice, the difference for an out-of-tune one");
  }
}

void testFlexDetune() {
  // A minor pentatonic: A3 is the target of a voice 60 ct sharp of it.
  const Buf in = voice(steady(57.6), 1.4);
  const Buf dz = run(state({{ax::AxSpeed, 1}, {ax::AxScale, 8}, {ax::AxKey, 9}, {ax::AxFlex, 50}}), in);
  const Buf sm = run(state({{ax::AxSpeed, 1}, {ax::AxScale, 8}, {ax::AxKey, 9}, {ax::AxFlex, 50}, {ax::AxFlexShape, ax::FsSmooth}}), in);
  const double pdz = medianPitch(dz.L, 0.4, 1.3), psm = medianPitch(sm.L, 0.4, 1.3);
  std::printf("# Flex 50 ct on a 60 ct miss: dead zone -> %.2f, smooth -> %.2f\n", pdz, psm);
  expect(std::fabs(pdz - 57.5) < 0.05, "Flex dead zone: only the part beyond Flex is corrected");
  expect(psm < pdz - 0.1 && psm > 57.0, "Flex smooth: a big miss is corrected further, not all of it");
  const Buf dt = run(state({{ax::AxSpeed, 1}, {ax::AxDetune0 + 9, 30}}), voice(steady(56.8), 1.4));
  expect(std::fabs(medianPitch(dt.L, 0.4, 1.3) - 57.3) < 0.05, "per-note detune: A tuned 30 ct sharp");
}

double pitchSpread(const std::vector<float>& x, double t0, double t1) {
  core::Detector d;
  d.configure(kSr, 85, 900);
  double lo = 1e9, hi = -1e9;
  for (size_t i = 0; i < x.size(); ++i)
    if (d.push(x[i]) && d.voiced()) {
      const double t = static_cast<double>(i) / kSr;
      if (t >= t0 && t <= t1) lo = std::min(lo, hzMidi(d.hz())), hi = std::max(hi, hzMidi(d.hz()));
    }
  return hi - lo;
}

void testVibratoPlus() {
  const Buf in = voice(steady(57.0), 2.4);
  const Buf sine = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 60}, {ax::AxVibDelay, 0}}), in);
  const Buf tri = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 60}, {ax::AxVibDelay, 0}, {ax::AxVibShape, ax::VsTriangle}}), in);
  const Buf sq = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 60}, {ax::AxVibDelay, 0}, {ax::AxVibShape, ax::VsSquare}}), in);
  expect(sine.L != tri.L && tri.L != sq.L && finite(tri) && finite(sq), "vibrato shapes: each sounds different");
  // Onset: a long onset leaves the start of a note nearly still.
  const Buf slow = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 60}, {ax::AxVibDelay, 0}, {ax::AxVibOnset, 1000}}), in);
  expect(pitchSpread(slow.L, 0.2, 0.45) < 0.5 * pitchSpread(sine.L, 0.2, 0.45), "vibrato onset: a slow onset starts gently");
  const Buf var = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 60}, {ax::AxVibDelay, 0}, {ax::AxVibVariation, 1}}), in);
  expect(var.L != sine.L && finite(var), "vibrato variation: drifts");
  // Level: the added vibrato moves the level too (Live and Studio).
  for (int engine : {ax::EnLive, ax::EnStudio}) {
    const Buf lv = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 1}, {ax::AxVibDelay, 0}, {ax::AxVibLevel, 1}, {ax::AxEngine, engine}}), in);
    double lo = 1e9, hi = 0;
    for (double t = 0.8; t < 2.0; t += 0.02) lo = std::min(lo, rms(lv.L, t, t + 0.02)), hi = std::max(hi, rms(lv.L, t, t + 0.02));
    expect(hi > 1.6 * lo, engine ? "vibrato level (Studio): the level moves" : "vibrato level (Live): the level moves");
  }
  const Buf fm = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 40}, {ax::AxVibDelay, 0}, {ax::AxVibFormant, 1}, {ax::AxEngine, ax::EnStudio}}), in);
  const Buf f0 = run(state({{ax::AxSpeed, 1}, {ax::AxVibDepth, 40}, {ax::AxVibDelay, 0}, {ax::AxEngine, ax::EnStudio}}), in);
  expect(fm.L != f0.L && finite(fm), "vibrato formant (Studio): the formants move with it");
}

// A melody in a key (scale degrees, the tonic and fifth weighted as songs do).
void testHeardKey() {
  static const int majorDeg[14] = {0, 4, 7, 4, 2, 0, 5, 9, 7, 11, 0, 2, 4, 0}, minorDeg[14] = {0, 3, 7, 3, 2, 0, 5, 8, 7, 10, 0, 2, 3, 0};
  static const int keys[8] = {0, 2, 4, 5, 7, 9, 10, 3};
  int right = 0, tried = 0;
  for (int c = 0; c < 8; ++c) {
    const int key = keys[c], minor = c % 2;
    const int* deg = minor ? minorDeg : majorDeg;
    const double noteLen = 0.6;
    const int count = 14;
    auto mel = [&](double t) {
      const int i = std::min(count - 1, static_cast<int>(t / noteLen));
      return 60.0 + key + deg[i] - (key > 4 ? 12 : 0) + 0.1 * std::sin(2 * kPi * 5 * t);
    };
    const Buf in = voice(mel, noteLen * count);
    Effect* fx = nullptr;
    std::unique_ptr<Effect> own;
    run(state({}), in, 256, nullptr, &fx, &own);
    ax::Live lv;
    ax::liveView(fx, lv);
    int k = -1, sc = -1;
    float share = 0;
    ++tried;
    if (ax::guessKey(lv.pcSeconds, k, sc, share) && k == key && sc == (minor ? 2 : 1)) ++right;
    else std::printf("# heard key: wanted %d %s, got %d %d (%.2f)\n", key, minor ? "minor" : "major", k, sc, static_cast<double>(share));
    if (c == 0) {
      ax::resetHeardKey(fx);
      Buf z = voice(steady(57), 0.05);
      ProcessContext ctx;
      ctx.sampleRate = kSr;
      fx->process(state({}), ctx, z.L.data(), z.R.data(), 256);
      ax::liveView(fx, lv);
      float tot = 0;
      for (float v : lv.pcSeconds) tot += v;
      expect(tot < 0.1f, "heard key: forgets on request");
    }
  }
  std::printf("# heard key: %d of %d right\n", right, tried);
  expect(right == tried, "heard key: the right key and mode in 8 keys");
  // Stable: the guess for a melody in E minor sung over and over stays the same after 10 s.
  {
    const int* deg = minorDeg;
    const double noteLen = 0.6;
    auto mel = [&](double t) {
      const int i = static_cast<int>(t / noteLen) % 14;
      return 64.0 + deg[i] - 12 + 0.1 * std::sin(2 * kPi * 5 * t);
    };
    const Buf in = voice(mel, 24.0);
    auto fx = createEffect("gl.autox");
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    const PluginState st = state({});
    std::vector<float> l(256), r(256);
    int changes = 0, last = -1, guesses = 0;
    for (size_t pos = 0; pos + 256 <= in.L.size(); pos += 256) {
      std::copy(in.L.begin() + static_cast<long>(pos), in.L.begin() + static_cast<long>(pos + 256), l.begin());
      std::copy(in.R.begin() + static_cast<long>(pos), in.R.begin() + static_cast<long>(pos + 256), r.begin());
      fx->process(st, ctx, l.data(), r.data(), 256);
      const double t = static_cast<double>(pos + 256) / kSr;
      if (t < 10 || std::fmod(t, 1.0) > 256.0 / kSr) continue;
      ax::Live lv;
      ax::liveView(fx.get(), lv);
      int k = -1, sc = -1;
      float share = 0;
      if (!ax::guessKey(lv.pcSeconds, k, sc, share)) continue;
      const int code = k * 100 + sc;
      ++guesses;
      if (last >= 0 && code != last) ++changes;
      last = code;
    }
    expect(guesses >= 12 && changes == 0 && last == 4 * 100 + 2, "heard key: stays on E minor from 10 s on");
  }
}

void testHarmony() {
  // E4 sung in C major; a third above is G4, a fifth above B4, an octave below E3.
  const Buf in = voice(steady(64.0), 1.6);
  auto st = [](int iv1, int iv2, int mode) {
    return state({{ax::AxEngine, ax::EnStudio}, {ax::AxSpeed, 1}, {ax::AxKey, 0}, {ax::AxScale, 1}, {ax::AxHarmMode, mode}, {ax::AxHarm1, iv1},
                  {ax::AxHarm2, iv2}, {ax::AxHarmLevel, 0}, {ax::AxHarmHumanize, 0}});
  };
  const Buf off = run(st(ax::HiThirdUp, ax::HiNone, ax::HmOff), in);
  const Buf third = run(st(ax::HiThirdUp, ax::HiNone, ax::HmScale), in);
  const Buf two = run(st(ax::HiFifthUp, ax::HiOctaveDown, ax::HmScale), in);
  const double g4 = midiHz(67), b4 = midiHz(71), e3 = midiHz(52);
  std::printf("# harmony: G4 off %.1f on %.1f dB; B4 %.1f, E3 %.1f dB (off %.1f, %.1f)\n", toneDb(off.L, 0.9, g4), toneDb(third.L, 0.9, g4),
              toneDb(two.L, 0.9, b4), toneDb(two.L, 0.9, e3), toneDb(off.L, 0.9, b4), toneDb(off.L, 0.9, e3));
  expect(toneDb(third.L, 0.9, g4) > toneDb(off.L, 0.9, g4) + 15, "harmony: a third above E in C major is G (scale step)");
  expect(toneDb(two.L, 0.9, b4) > toneDb(off.L, 0.9, b4) + 15 && toneDb(two.L, 0.9, e3) > toneDb(off.L, 0.9, e3) + 15,
         "harmony: a fifth above and an octave below together");
  expect(ax::harmonySemis(64, ax::HiThirdUp, ax::scalePitchClasses(0, 1)) == 3 && ax::harmonySemis(60, ax::HiThirdUp, ax::scalePitchClasses(0, 1)) == 4 &&
             ax::harmonySemis(60, ax::HiThirdUp, 0xFFF) == 4 && ax::harmonySemis(60, ax::HiSixthDown, ax::scalePitchClasses(0, 1)) == -8,
         "harmony: intervals follow the scale (chromatic: major intervals)");
  // Spread puts the first voice to the left.
  const Buf wide = run(state({{ax::AxEngine, ax::EnStudio}, {ax::AxSpeed, 1}, {ax::AxHarmMode, ax::HmScale}, {ax::AxHarmLevel, 0}, {ax::AxHarmSpread, 1}}), in);
  expect(toneDb(wide.L, 0.9, midiHz(68)) > toneDb(wide.R, 0.9, midiHz(68)) + 10, "harmony: spread pans the first voice left");
  // MIDI chord: the held notes are the harmony.
  MidiPortBus ports;
  ports.set(0, 60, 100);
  ports.set(0, 67, 100);
  const Buf midi = run(st(0, ax::HiNone, ax::HmMidi), in, 256, &ports);
  expect(toneDb(midi.L, 0.9, midiHz(60)) > toneDb(off.L, 0.9, midiHz(60)) + 15 && toneDb(midi.L, 0.9, midiHz(67)) > toneDb(off.L, 0.9, midiHz(67)) + 15,
         "harmony: MIDI chord voices go to the held notes");
  {  // K-535: MIDI port picks the port the chord is read from (it read every port)
    auto onPort = [&](int port) {
      PluginState s = st(0, ax::HiNone, ax::HmMidi);
      s.params[static_cast<size_t>(ax::AxMidiPort)] = static_cast<float>(port);
      return run(s, in, 256, &ports);
    };
    const Buf other = onPort(1), same = onPort(0);
    std::printf("# harmony, chord on port 0: C4 with MIDI port 1 %.1f dB, port 0 %.1f dB (off %.1f)\n", toneDb(other.L, 0.9, midiHz(60)),
                toneDb(same.L, 0.9, midiHz(60)), toneDb(off.L, 0.9, midiHz(60)));
    expect(toneDb(other.L, 0.9, midiHz(60)) < toneDb(off.L, 0.9, midiHz(60)) + 3, "harmony: a chord held on another port is not voiced");
    expect(toneDb(same.L, 0.9, midiHz(60)) > toneDb(off.L, 0.9, midiHz(60)) + 15, "harmony: a chord held on the chosen port is voiced");
  }
  // Double: the same pitch, a wider image.
  const Buf dbl = run(state({{ax::AxEngine, ax::EnStudio}, {ax::AxSpeed, 1}, {ax::AxHarmMode, ax::HmDouble}, {ax::AxHarm2, ax::HiThirdUp},
                             {ax::AxHarmSpread, 1}, {ax::AxHarmLevel, 0}}),
                      in);
  double side = 0, mid = 0;
  for (size_t i = static_cast<size_t>(0.5 * kSr); i < static_cast<size_t>(1.4 * kSr); ++i)
    side += (dbl.L[i] - dbl.R[i]) * (dbl.L[i] - dbl.R[i]), mid += (dbl.L[i] + dbl.R[i]) * (dbl.L[i] + dbl.R[i]);
  expect(side > 0.05 * mid && std::fabs(medianPitch(dbl.L, 0.5, 1.4) - 64) < 0.1, "double: a wider image at the same pitch");
  // Live: no harmony (Studio only).
  const Buf live = run(state({{ax::AxSpeed, 1}, {ax::AxHarmMode, ax::HmScale}, {ax::AxHarmLevel, 0}}), in);
  const Buf live0 = run(state({{ax::AxSpeed, 1}}), in);
  expect(live.L == live0.L, "harmony: Live HQ and Studio only (Live unchanged)");
  // Live HQ makes the harmony too (E8 runs in Studio and Live HQ).
  const Buf hq = run(state({{ax::AxEngine, ax::EnLiveHq}, {ax::AxSpeed, 1}, {ax::AxKey, 0}, {ax::AxScale, 1}, {ax::AxHarmMode, ax::HmScale},
                            {ax::AxHarmLevel, 0}, {ax::AxHarmHumanize, 0}}),
                     in);
  const Buf hq0 = run(state({{ax::AxEngine, ax::EnLiveHq}, {ax::AxSpeed, 1}}), in);
  expect(toneDb(hq.L, 0.9, g4) > toneDb(hq0.L, 0.9, g4) + 15, "harmony (Live HQ): a third above E in C major is G");
  // Every key, major and minor and the appended scales: each voice lands on a note of the scale, in its direction.
  bool onScale = true;
  for (int key = 0; key < 12; ++key)
    for (int sc = 1; sc < ax::kScaleCount; ++sc) {
      const uint16_t m = ax::scalePitchClasses(key, sc);
      for (int n = 48; n < 72; ++n) {
        if (!(m & (1 << (n % 12)))) continue;
        for (int iv = 0; iv < ax::HiNone; ++iv) {
          const int d = ax::harmonySemis(n, iv, m);
          const bool up = iv < ax::HiThirdDown;
          if (!(m & (1 << (((n + d) % 12 + 12) % 12))) || (up ? d <= 0 : d >= 0) || std::abs(d) > 12) onScale = false;
        }
      }
    }
  expect(onScale, "harmony: every voice lands on a scale note, in every key and scale");
  expect(finite(third) && finite(two) && finite(dbl) && finite(midi) && peak(two) < 1.5f, "harmony: finite, bounded");
}

void testPresets() {
  const PluginInfo* in = findPlugin(ax::kType);
  const Buf v = voice([](double t) { return t < 0.8 ? 57.3 : 60.2; }, 1.6, 0.02);
  const float stepIn = maxStep(v.L, 1000);
  for (const auto& pr : in->presets) {
    PluginState st = defaultPluginState(ax::kType);
    for (const auto& [k, x] : pr.values) st.params[static_cast<size_t>(k)] = x;
    const Buf o = run(st, v);
    const float stepOut = maxStep(o.L, 4000);
    const bool ok = finite(o) && peak(o) > 0.02f && peak(o) < 1.0f && stepOut < 3.0f * stepIn + 0.02f;
    if (!ok)
      std::printf("# preset %s: peak %.3f step %.4f (input %.4f)\n", pr.name.c_str(), static_cast<double>(peak(o)), static_cast<double>(stepOut),
                  static_cast<double>(stepIn));
    expect(ok, ("preset " + pr.name + ": sounds, bounded, no clicks").c_str());
    // in key: the lead lands on a semitone (plus Transpose); a preset with a slow retune or a half dry
    // mix is measured on its wet voice alone (Mix 100 %), holding the note long enough to settle
    PluginState wet = st;
    wet.params[ax::AxMix] = 1;
    wet.params[ax::AxHarmMode] = ax::HmOff;
    const Buf w = run(wet, voice(steady(57.3), 2.0));
    const double m = medianPitch(w.L, 1.2, 1.9);
    const double want = 57.0 + st.params[ax::AxTranspose];
    const double tol = 0.08 + st.params[ax::AxFlex] / 100.0;  // Flex leaves that much on purpose
    expect(std::fabs(m - want) < tol, ("preset " + pr.name + ": in key (" + std::to_string(m) + ")").c_str());
  }
}

void testHarmonyAllocation() {
  auto fx = createEffect(ax::kType);
  PluginState s = state({{ax::AxEngine, ax::EnStudio}});
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  fx->prepareHost(s, kSr);
  Buf x = voice(steady(60.2), 4.0);
  int pos = 0;
  fx->process(s, ctx, x.L.data(), x.R.data(), 512);
  pos += 512;
  gAllocs = 0;
  gArmed = true;
  for (int mode = 0; mode < ax::HmCount; ++mode)
    for (int on = 0; on < 2; ++on) {
      s.params[ax::AxHarmMode] = static_cast<float>(mode);
      s.params[ax::AxHarm2] = static_cast<float>(on ? ax::HiFifthUp : ax::HiNone);
      s.params[ax::AxVibLevel] = static_cast<float>(on);
      s.params[ax::AxListen] = static_cast<float>(on);
      s.params[ax::AxOn] = static_cast<float>(1 - on);
      for (int k = 0; k < 4 && pos + 512 <= static_cast<int>(x.L.size()); ++k, pos += 512) fx->process(s, ctx, x.L.data() + pos, x.R.data() + pos, 512);
    }
  gArmed = false;
  expect(gAllocs.load() == 0, "audio thread: no allocation with harmonies, listen and on switching");
}

// K-466 round 4: Humanize through the whole plugin (the param audit's row): a long note that drifts
// sharp is followed more loosely, so the tuned voice keeps part of the drift; at 0 it is held on the note.
void testHumanizeWholePlugin() {
  const auto drift = [](double t) { return t < 0.7 ? 57.0 : 57.0 + std::min(0.45, (t - 0.7) * 0.9); };
  for (int engine : {static_cast<int>(ax::EnLive), static_cast<int>(ax::EnStudio)}) {
    const Buf in = voice(drift, 1.8);
    const Buf a = run(state({{ax::AxEngine, engine}, {ax::AxSpeed, 10}, {ax::AxHumanize, 0}}), in);
    const Buf b = run(state({{ax::AxEngine, engine}, {ax::AxSpeed, 10}, {ax::AxHumanize, 1}}), in);
    const double ma = medianPitch(a.L, 1.0, 1.3), mb = medianPitch(b.L, 1.0, 1.3);
    float diff = 0;
    for (size_t i = 0; i < a.L.size(); ++i) diff = std::max(diff, std::fabs(a.L[i] - b.L[i]));
    std::printf("humanize engine %d: median %.3f (off) %.3f (on), largest sample difference %.3f\n", engine, ma, mb,
                static_cast<double>(diff));
    expect(std::fabs(ma - 57.0) < 0.1, "humanize 0: a drifting long note is held on the note");
    expect(mb - ma > 0.1, "humanize 1: the drift is followed loosely (part of it stays)");
    expect(diff > 0.01f, "humanize changes the output");
  }
}

int main() {
  testCatalogue();
  testScaleHelpers();
  testDetector();
  testCorrection();
  testMidiTargets();
  testTransparencyAndFormants();
  testLatency();
  testBlocksAndAllocation();
  testSilenceAndExtremes();
  testCompatibility();
  testOnAndListen();
  testFlexDetune();
  testVibratoPlus();
  testHeardKey();
  testHarmony();
  testPresets();
  testHarmonyAllocation();
  testHumanizeWholePlugin();
  return finish();
}
