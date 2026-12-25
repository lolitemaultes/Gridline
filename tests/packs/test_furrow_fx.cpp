// Gridline - K-541 Furrow (gl.furrow): the four effects behind the notches: what each knob does to the sound, the order,
// the kept bands, loudness, switching without a click, silence and block sizes.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "packs/furrow/furrow.h"
#include "packs/furrow/furrow_fx.h"
#include "packs/furrow/furrow_mod.h"

using namespace gl;
namespace fw = gl::packs::furrow;

namespace {

constexpr double kFs = 48000, kPi = 3.14159265358979323846;
using Sets = std::vector<std::pair<int, float>>;
struct Stereo {
  std::vector<float> l, r;
};
Sets plus(Sets a, const Sets& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}
// No notches: the effects alone.
PluginState state(const Sets& sets) {
  PluginState st;
  st.type = "gl.furrow";
  normalizePluginState(st);
  st.params[fw::FwCount] = 0, st.params[fw::FwAuto] = 0;
  for (const auto& [p, v] : sets) st.params[static_cast<size_t>(p)] = v;
  return st;
}
using Tweak = std::function<void(ProcessContext&, PluginState&, int)>;
Stereo through(PluginState st, Stereo io, int block = 256, double fs = kFs, const Tweak& tweak = {}) {
  auto fx = createEffect("gl.furrow");
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = fs, ctx.tempo = 120;
  const int n = static_cast<int>(io.l.size());
  for (int i = 0; i < n; i += block) {
    if (tweak) tweak(ctx, st, i);
    fx->processAux(st, aux, ctx, io.l.data() + i, io.r.data() + i, std::min(block, n - i));
  }
  return io;
}
Stereo tone(double seconds, double f, double level = 0.1, double fs = kFs) {
  Stereo s;
  s.l.resize(static_cast<size_t>(seconds * fs));
  for (size_t i = 0; i < s.l.size(); ++i) s.l[i] = static_cast<float>(level * std::sin(2 * kPi * f * static_cast<double>(i) / fs));
  s.r = s.l;
  return s;
}
// Noise with 3 dB less an octave, `rms` loud.
Stereo pink(int n, double rms = 0.2, uint32_t seed = 1) {
  std::vector<double> v[2];
  for (auto& ch : v) {
    double b0 = 0, b1 = 0, b2 = 0, e = 0;
    for (int i = 0; i < n; ++i) {
      seed = seed * 1664525u + 1013904223u;
      const double w = static_cast<double>(seed >> 8) / 8388608.0 - 1.0;
      b0 = 0.99765 * b0 + w * 0.0990460, b1 = 0.96300 * b1 + w * 0.2965164, b2 = 0.57000 * b2 + w * 1.0526913;
      ch.push_back(b0 + b1 + b2 + w * 0.1848), e += ch.back() * ch.back();
    }
    for (double& x : ch) x *= rms / std::sqrt(e / n);
  }
  return {{v[0].begin(), v[0].end()}, {v[1].begin(), v[1].end()}};
}
double rmsDb(const std::vector<float>& v, size_t from = 0) {
  double e = 0;
  for (size_t i = from; i < v.size(); ++i) e += static_cast<double>(v[i]) * static_cast<double>(v[i]);
  return 10 * std::log10(e / static_cast<double>(v.size() - from) + 1e-30);
}
// The level of one tone in v (dB, 0 = 1.0), over whole windows.
double at(const std::vector<float>& v, double f, size_t from, double fs = kFs) {
  std::complex<double> z = 0;
  double sum = 0;
  const size_t n = v.size() - from;
  for (size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n));
    z += w * static_cast<double>(v[from + i]) * std::polar(1.0, -2 * kPi * f * static_cast<double>(i) / fs), sum += w;
  }
  return 20 * std::log10(2 * std::abs(z) / sum + 1e-15);
}
// What the effects do to a quiet tone, dB.
double gain(const PluginState& st, double f, double level = 0.01, bool right = false) {
  const Stereo o = through(st, tone(0.6, f, level));
  return at(right ? o.r : o.l, f, 9600) - 20 * std::log10(level);
}
double peak(const std::vector<float>& v, size_t from = 0) {
  float p = 0;
  for (size_t i = from; i < v.size(); ++i) p = std::max(p, std::fabs(v[i]));
  return static_cast<double>(p);
}
bool finite(const Stereo& s) {
  for (size_t i = 0; i < s.l.size(); ++i)
    if (!std::isfinite(s.l[i]) || !std::isfinite(s.r[i])) return false;
  return true;
}
bool same(const Stereo& a, const Stereo& b) { return a.l == b.l && a.r == b.r; }
bool near(double a, double b, double by) { return std::fabs(a - b) <= by; }

const Sets kFilter = {{fw::FwFiOn, 1.f}}, kDrive = {{fw::FwDrOn, 1.f}}, kSpan = {{fw::FwSpOn, 1.f}}, kEq = {{fw::FwEqOn, 1.f}};
const Sets kAll = plus(plus(kFilter, kDrive), plus(kSpan, kEq));

void filterTests() {
  auto f = [](float type, const Sets& more = {}) { return state(plus(plus(kFilter, {{fw::FwFiType, type}, {fw::FwFiCutoff, 1000.f}}), more)); };
  expect(gain(f(0), 100) > -0.3 && gain(f(0), 8000) < -30, "Low: lets the lows through, 12 dB an octave");
  expect(gain(f(2), 8000) > -0.5 && gain(f(2), 100) < -35, "High: the highs");
  expect(near(gain(f(1), 1000), 0, 0.2) && gain(f(1), 60) < -15 && gain(f(1), 15000) < -15, "Band: what lies around the cutoff, no louder there");
  expect(gain(f(3), 1000) < -40 && near(gain(f(3), 100), 0, 0.3) && near(gain(f(3), 10000), 0, 0.3), "Notch: all but the cutoff");
  expect(near(gain(f(0, {{fw::FwFiReso, 1.f}}), 1000), 20, 0.5) && near(gain(f(0, {{fw::FwFiReso, 0.f}}), 1000), -6, 0.3), "Resonance: from -6 to +20 dB at the cutoff");
  expect(near(gain(f(0, {{fw::FwFiMix, 0.5f}}), 15000), -6, 0.3), "Mix: half of it");
  expect(same(through(f(0, {{fw::FwFiMix, 0.f}}), pink(9600)), pink(9600)), "Mix 0 %: the sound as it came in, bit for bit");
  const Sets wide = {{fw::FwFiSpread, 12.f}, {fw::FwFiReso, 1.f}};
  expect(near(gain(f(0, wide), 1000 / std::sqrt(2.0)), 20, 0.5) && near(gain(f(0, wide), 1000 * std::sqrt(2.0), 0.01, true), 20, 0.5), "Spread: left half of it down, right half of it up");
  {
    NoteHitBus hits;
    const Stereo o = through(f(0, {{fw::FwFiTrack, 1.f}, {fw::FwFiReso, 1.f}}), tone(0.6, 2000, 0.01), 256, kFs, [&](ProcessContext& ctx, PluginState&, int i) {
      hits.count = i == 0;
      hits.hits[0] = {}, hits.hits[0].note = 72, hits.hits[0].kind = NoteHitBus::Input;
      ctx.hits = &hits;
    });
    expect(near(at(o.l, 2000, 9600) + 40, 20, 0.5), "Key track: an octave above middle C doubles the cutoff");
  }
  const Stereo loud = tone(0.6, 200, 0.3);
  const Stereo bent = through(f(0, {{fw::FwFiDrive, 18.f}}), loud);
  std::printf("# Filter drive 18 dB: third harmonic %.1f dB under the tone\n", at(bent.l, 200, 9600) - at(bent.l, 600, 9600));
  expect(at(bent.l, 200, 9600) - at(bent.l, 600, 9600) < 20 && at(through(f(0), loud).l, 600, 9600) < -90, "Drive: bends the sound, and not at 0 dB");
  auto folded = [](const Stereo& o) {  // the share of a 5 kHz tone that is no multiple of it
    double all = 0, real = 0;
    const std::vector<float> v(o.l.begin() + 4800, o.l.end());
    for (float x : v) all += static_cast<double>(x) * static_cast<double>(x);
    for (int h = 1; h <= 4; ++h) {
      std::complex<double> z = 0;
      for (size_t i = 0; i < v.size(); ++i) z += static_cast<double>(v[i]) * std::polar(1.0, -2 * kPi * 5000 * h * static_cast<double>(i) / kFs);
      real += 2 * std::norm(z) / static_cast<double>(v.size());
    }
    return 10 * std::log10(std::max(all - real, 1e-12) / real);
  };
  const double fold = folded(through(f(2, {{fw::FwFiCutoff, 20.f}, {fw::FwFiReso, 0.f}, {fw::FwFiDrive, 18.f}}), tone(1.1, 5000, 0.2)));
  std::printf("# Filter drive 18 dB, 5 kHz: false tones %.0f dB\n", fold);
  expect(fold < -60, "Filter drive: few false tones");
  // Howl
  for (float hz : {60.f, 440.f, 3000.f}) {
    Stereo in = tone(3, 50, 0.01);
    for (size_t i = 48000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0;
    const Stereo o = through(f(4, {{fw::FwFiCutoff, hz}, {fw::FwFiReso, 1.f}}), in);
    double best = -99, where = 0;
    const std::vector<float> sung(o.l.begin(), o.l.begin() + 48000);
    for (double c = -100; c <= 100; c += 2) {
      const double a = at(sung, static_cast<double>(hz) * std::pow(2.0, c / 1200), 24000);
      if (a > best) best = a, where = c;
    }
    const std::vector<float> after(o.l.end() - 4800, o.l.end());
    std::printf("# Howl at %.0f Hz: %.1f dB, %+.0f cents; two seconds after the sound %.0f dB\n", static_cast<double>(hz), best, where, rmsDb(after));
    expect(near(best, -10.5, 3) && std::fabs(where) <= 12, "Howl sings at the cutoff, in tune, at a level of its own");
    expect(rmsDb(after) < best - 50, "and dies away when the sound stops");
  }
  expect(peak(through(f(4, {{fw::FwFiReso, 1.f}}), tone(1, 1000, 1)).l) < 1.6, "Howl stays in bounds with a loud sound");
}

void driveTests() {
  const char* const names[] = {"Soft", "Valve", "Edge", "Fold", "Rectify", "Tape", "Bits"};
  auto d = [](int type, float db, const Sets& more = {}) { return state(plus(plus(kDrive, {{fw::FwDrType, static_cast<float>(type)}, {fw::FwDrDrive, db}}), more)); };
  const Stereo in = pink(96000);
  for (int t = 0; t < fw::kDriveTypes; ++t) {
    double least = 99, most = -99;
    std::printf("# %s:", names[t]);
    for (float db : {0.f, 6.f, 12.f, 24.f, 36.f}) {
      const double by = rmsDb(through(d(t, db), in).l, 4800) - rmsDb(in.l, 4800);
      std::printf(" %+.2f", by), least = std::min(least, by), most = std::max(most, by);
    }
    std::printf(" dB at 0, 6, 12, 24, 36 dB\n");
    expect(least > -2 && most < 2, (std::string(names[t]) + ": turned up, it gets dirtier, not louder").c_str());
    // False tones: of a 5 kHz tone, everything that is not a multiple of 5 kHz.
    double alias[2];
    for (int hq = 0; hq < 2; ++hq) {
      const Stereo o = through(d(t, 18, {{fw::FwDrHq, static_cast<float>(hq)}}), tone(2, 5000, 0.2));
      double real = 0, all = 0;
      const std::vector<float> v(o.l.begin() + 48000, o.l.end());
      const double mean = [&] { double s = 0; for (float x : v) s += static_cast<double>(x); return s / static_cast<double>(v.size()); }();
      for (float x : v) all += (static_cast<double>(x) - mean) * (static_cast<double>(x) - mean);
      for (int h = 1; h <= 4; ++h) {
        std::complex<double> z = 0;
        for (size_t i = 0; i < v.size(); ++i) z += static_cast<double>(v[i]) * std::polar(1.0, -2 * kPi * 5000 * h * static_cast<double>(i) / kFs);
        real += 2 * std::norm(z) / static_cast<double>(v.size());
      }
      alias[hq] = 10 * std::log10(std::max(all - real, 1e-12) / real);
    }
    std::printf("# %s, 5 kHz, 18 dB: false tones %.0f dB, with oversampling %.0f dB\n", names[t], alias[0], alias[1]);
    expect(alias[1] < (t == fw::DrBits ? -20 : -50) && alias[1] < alias[0] - 6, "oversampling takes the false tones down");
  }
  for (float hq : {0.f, 1.f}) {
    double far = 0;
    for (double f : {40.0, 300.0, 2000.0, 8000.0, 15000.0}) far = std::max(far, std::fabs(gain(d(0, 0, {{fw::FwDrHq, hq}}), f, 0.003) - 20 * std::log10(fw::driveSetting(0, 0, 0).level)));
    std::printf("# Drive, a quiet sound: at most %.2f dB from even\n", far);
    expect(far < 0.3, "a quiet sound keeps its highs and lows");
    expect(near(gain(d(0, 36, {{fw::FwDrHq, hq}, {fw::FwDrMix, 0.f}}), 15000), 0, 0.3) && near(gain(d(2, 0, {{fw::FwDrHq, hq}, {fw::FwDrMix, 0.5f}}), 15000), 0, 0.4), "Mix: the dry share is in step with the wet one");
  }
  const double flat = gain(d(0, 0), 100), high = gain(d(0, 0), 8000);
  std::printf("# Tone +6: %+.2f dB at 100 Hz, %+.2f at 8 kHz\n", gain(d(0, 0, {{fw::FwDrTone, 6.f}}), 100) - flat, gain(d(0, 0, {{fw::FwDrTone, 6.f}}), 8000) - high);
  expect(near(gain(d(0, 0, {{fw::FwDrTone, 6.f}}), 100) - flat, -6, 1) && near(gain(d(0, 0, {{fw::FwDrTone, 6.f}}), 8000) - high, 6, 1), "Tone: the lows down and the highs up");
  expect(near(gain(d(0, 0, {{fw::FwDrOut, -12.f}}), 1000) - gain(d(0, 0), 1000), -12, 0.1), "Output: dB for dB");
  const Stereo o = tone(1, 200, 0.2);
  auto second = [&](const PluginState& st) { const Stereo x = through(st, o); return at(x.l, 400, 9600) - at(x.l, 200, 9600); };
  std::printf("# second harmonic: Soft %.0f, with bias %.0f, Valve %.0f dB\n", second(d(0, 12)), second(d(0, 12, {{fw::FwDrBias, 0.5f}})), second(d(1, 12)));
  expect(second(d(0, 12)) < -80 && second(d(0, 12, {{fw::FwDrBias, 0.5f}})) > -30 && second(d(1, 12)) > -30, "Bias and Valve bring in even harmonics");
  for (int t = 0; t < fw::kDriveTypes; ++t) {
    Stereo z;
    z.l.assign(9600, 0.f), z.r = z.l;
    expect(peak(through(d(t, 30, {{fw::FwDrBias, 1.f}}), z).l) == 0, "silence stays silence, bias or not");
  }
}

void spanTests() {
  auto s = [](const Sets& more) { return state(plus(kSpan, more)); };
  for (double f : {50.0, 200.0, 1000.0, 3000.0, 12000.0}) expect(near(gain(s({{fw::FwSpDepth, 0.f}}), f), 0, 0.02), "Depth 0 %: every frequency at its own level");
  for (double f : {200.0, 3000.0}) expect(near(gain(s({{fw::FwSpDepth, 0.f}, {fw::FwSpMix, 0.5f}}), f), 0, 0.02), "Mix: dry and wet in step at the splits");
  const Sets full = {{fw::FwSpDepth, 1.f}, {fw::FwSpLift, 1.f}, {fw::FwSpTame, 1.f}};
  std::printf("# lift alone, loud %+.2f; tame alone, quiet %+.2f dB\n", gain(s(plus(full, {{fw::FwSpTame, 0.f}})), 1000, 0.7), gain(s(plus(full, {{fw::FwSpLift, 0.f}})), 1000, 0.003));
  const double quiet = gain(s(full), 1000, 0.003), loud = gain(s(full), 1000, 0.7), hiss = gain(s(full), 1000, 0.00005);
  std::printf("# Span at full depth: a quiet tone %+.1f dB, a loud one %+.1f, one of -86 dB %+.1f\n", quiet, loud, hiss);
  expect(quiet > 8 && loud < -10 && std::fabs(hiss) < 0.5, "quiet parts are lifted, loud ones tamed, hiss is left alone");
  expect(near(gain(s(plus(full, {{fw::FwSpLift, 0.f}})), 1000, 0.003), 0, 0.05) && near(gain(s(plus(full, {{fw::FwSpTame, 0.f}})), 1000, 0.7), 0, 0.5), "Lift and Tame each do their own part");
  {  // the bands are on their own: a loud bass does not pull the highs down
    Stereo in = tone(1, 60, 0.6), hi = tone(1, 6000, 0.02);
    for (size_t i = 0; i < in.l.size(); ++i) in.l[i] += hi.l[i], in.r[i] += hi.r[i];
    const Stereo o = through(s(plus(full, {{fw::FwSpLift, 0.f}})), in);
    expect(at(o.l, 60, 24000) < at(in.l, 60, 24000) - 10 && near(at(o.l, 6000, 24000), at(in.l, 6000, 24000), 0.3), "a loud bass is tamed, the highs beside it are not");
    const Stereo w = through(s(plus(full, {{fw::FwSpLift, 0.f}, {fw::FwSpLowX, 40.f}})), in);
    expect(near(at(w.l, 60, 24000), at(o.l, 60, 24000), 6), "the low split moves where the bands meet");
  }
  auto settle = [&](float speed) {  // how long a loud tone takes to come down
    const Stereo o = through(s(plus(full, {{fw::FwSpSpeed, speed}})), tone(0.5, 1000, 0.7));
    const double end = peak(o.l, 21600);
    int last = 0;
    for (size_t i = 0; i + 48 < o.l.size(); i += 48) {
      double p = 0;
      for (size_t k = i; k < i + 48; ++k) p = std::max(p, std::fabs(static_cast<double>(o.l[k])));
      if (p > 1.12 * end) last = static_cast<int>(i / 48);
    }
    return last;
  };
  const int slow = settle(0), fast = settle(1);
  std::printf("# Span catches a loud tone within %d ms, at full speed %d ms\n", slow, fast);
  expect(fast <= 8 && slow > 4 * fast, "Speed: from slow to at once");
  double worst = 0;
  for (double level : {0.1, 0.2, 0.3}) {
    const Stereo in = pink(144000, level);
    const double by = rmsDb(through(s({}), in).l, 48000) - rmsDb(in.l, 48000);
    std::printf("# Span as it opens, pink noise of %.0f dB: %+.2f dB\n", 20 * std::log10(level), by), worst = std::max(worst, std::fabs(by));
  }
  expect(worst < 3, "as it opens, it leaves an ordinary sound about as loud");
}

void eqTests() {
  auto e = [](const Sets& more) { return state(plus(kEq, more)); };
  double far = 0;
  for (double f : {30.0, 1000.0, 15000.0}) far = std::max(far, std::fabs(gain(e({}), f)));
  expect(far < 0.01, "at 0 dB the EQ is flat");
  expect(near(gain(e({{fw::FwEqLoGain, 12.f}}), 25), 12, 0.6) && near(gain(e({{fw::FwEqLoGain, 12.f}}), 120), 6, 0.3) && near(gain(e({{fw::FwEqLoGain, 12.f}}), 2000), 0, 0.1), "Low shelf: 12 dB below, half of it at its frequency");
  expect(near(gain(e({{fw::FwEqBellGain, -15.f}, {fw::FwEqBellFreq, 700.f}}), 700), -15, 0.1) && near(gain(e({{fw::FwEqBellGain, -15.f}, {fw::FwEqBellFreq, 700.f}}), 15000), 0, 0.2), "Bell: its gain at its frequency");
  const double narrow = gain(e({{fw::FwEqBellGain, 12.f}, {fw::FwEqBellQ, 6.f}}), 1500), wide = gain(e({{fw::FwEqBellGain, 12.f}, {fw::FwEqBellQ, 0.3f}}), 1500);
  expect(narrow < 2 && wide > 8, "Q: how wide the bell is");
  expect(near(gain(e({{fw::FwEqHiGain, 9.f}}), 20000), 9, 1) && near(gain(e({{fw::FwEqHiGain, 9.f}}), 300), 0, 0.1), "High shelf: up to 20 kHz");
  expect(near(gain(e({{fw::FwEqOut, 6.f}}), 1000), 6, 0.01), "Output: dB for dB");
}

void orderTests() {
  std::set<std::vector<float>> sounds;
  const PluginInfo* info = findPlugin("gl.furrow");
  const Stereo in = pink(9600);
  bool named = true;
  static const char* const names[4] = {"Filter", "Drive", "Span", "EQ"};
  for (int o = 0; o < 24; ++o) {
    sounds.insert(through(state(plus(kAll, {{fw::FwOrder, static_cast<float>(o)}, {fw::FwDrDrive, 18.f}, {fw::FwEqBellGain, 12.f}, {fw::FwSpDepth, 1.f}, {fw::FwFiDrive, 6.f}})), in).l);
    std::string n;
    for (int u : fw::fxOrder(o)) n += std::string(n.empty() ? "" : " > ") + names[u];
    named = named && n == info->params[fw::FwOrder].choices[static_cast<size_t>(o)];
  }
  expect(sounds.size() == 24 && named, "24 orders, each with its own sound, in the order its name says");
  // Kept bands: with "Notches and effects" the kept lows skip the drive.
  const Sets kept = plus(kDrive, {{fw::FwLowOn, 1.f}, {fw::FwLowFreq, 500.f}, {fw::FwSlope, 1.f}, {fw::FwDrType, 2.f}, {fw::FwDrDrive, 24.f}});
  const Stereo lows = tone(1, 80, 0.3);
  const Stereo a = through(state(kept), lows), b = through(state(plus(kept, {{fw::FwScope, 1.f}})), lows);
  auto third = [](const Stereo& s) { return at(s.l, 240, 9600) - at(s.l, 80, 9600); };
  std::printf("# kept lows, third harmonic: %.0f dB, with the effects skipped %.0f dB\n", third(a), third(b));
  expect(third(a) > -20 && third(b) < -60, "kept bands skip the effects when they are told to");
}

double above(const std::vector<float>& v, size_t from) {  // what a 300 Hz tone has above 4 kHz, dB under it
  double z[8] = {}, e = 0, t = 0;
  const double k = std::exp(-2 * kPi * 4000 / kFs);
  for (size_t i = 0; i < v.size(); ++i) {
    double x = static_cast<double>(v[i]);
    if (i >= from) t = std::max(t, std::fabs(x));
    for (int p = 0; p < 4; ++p) {
      const double y = k * (z[2 * p + 1] + x - z[2 * p]);
      z[2 * p] = x, z[2 * p + 1] = y, x = y;
    }
    if (i >= from) e = std::max(e, std::fabs(x));
  }
  return 20 * std::log10(e / t + 1e-12);
}

void changeTests() {
  const Stereo in = tone(1.2, 300, 0.05);
  const Sets on = plus(kAll, {{fw::FwDrType, 1.f}, {fw::FwDrDrive, 3.f}});
  const double rest = above(through(state(on), in).l, 9600);
  auto flip = [&](const std::string& name, int p, float a, float b) {
    const double k = above(through(state(plus(on, {{p, a}})), in, 256, kFs, [&](ProcessContext&, PluginState& st, int i) { st.params[static_cast<size_t>(p)] = i / 9600 % 2 ? b : a; }).l, 9600);
    if (k > -50) std::printf("# %s: %.1f dB above 4 kHz\n", name.c_str(), k);
    expect(k < std::max(-45.0, rest + 6), ("changed under a tone, no click: " + name).c_str());
  };
  std::printf("# at rest %.1f dB above 4 kHz\n", rest);
  const PluginInfo* info = findPlugin("gl.furrow");
  for (int p = fw::FwOrder; p <= fw::FwEqOut; ++p) {
    const ParamDesc& d = info->params[static_cast<size_t>(p)];
    if (p == fw::FwOrder) flip(d.name, p, 0, 23);
    else if (p == fw::FwFiType) for (float t : {1.f, 2.f, 3.f, 4.f}) flip(d.name, p, 0, t);
    else if (p == fw::FwDrType) for (float t : {0.f, 5.f}) flip(d.name, p, 1, t);
    else if (d.kind != ParamKind::Continuous) flip(d.name, p, 0, 1);
    else if (p != fw::FwDrDrive && p != fw::FwDrBias) flip(d.name, p, static_cast<float>(d.fromNormalized(0.4)), static_cast<float>(d.fromNormalized(0.6)));
  }
}

void hostTests() {
  const PluginInfo* info = findPlugin("gl.furrow");
  {  // every knob of every effect does something
    const Sets base = plus(kAll, {{fw::FwFiReso, 0.4f}, {fw::FwFiDrive, 6.f}, {fw::FwDrDrive, 12.f}, {fw::FwEqLoGain, 6.f}, {fw::FwEqBellGain, 6.f}, {fw::FwEqHiGain, 6.f}, {fw::FwFiMix, 0.8f}, {fw::FwDrMix, 0.8f}, {fw::FwSpMix, 0.8f}});
    NoteHitBus hits;
    const Tweak note = [&](ProcessContext& ctx, PluginState&, int i) {
      hits.count = i == 0;
      hits.hits[0] = {}, hits.hits[0].note = 72, hits.hits[0].kind = NoteHitBus::Input;
      ctx.hits = &hits;
    };
    const Stereo in = pink(9600), ref = through(state(base), in, 256, kFs, note);
    int dead = 0;
    for (int p = fw::FwOrder; p <= fw::FwEqOut; ++p) {
      const auto i = static_cast<size_t>(p);
      const PluginState st = state(base);
      const ParamDesc& d = info->params[i];
      const float other = d.kind == ParamKind::Continuous ? static_cast<float>(d.fromNormalized(std::fmod(d.toNormalized(static_cast<double>(st.params[i])) + 0.4, 1.0))) : st.params[i] < 0.5f ? 1.f : 0.f;
      PluginState moved = st;
      moved.params[i] = other;
      if (same(through(moved, in, 256, kFs, note), ref)) ++dead, std::printf("# %s does nothing\n", d.name.c_str());
    }
    expect(dead == 0, "every control of the effects changes the sound");
    double latest = 0;
    Stereo click;
    click.l.assign(256, 0.f), click.l[0] = 0.5f, click.r = click.l;
    for (const Sets& s : {kFilter, kDrive, kSpan, kEq}) latest = std::max(latest, std::fabs(static_cast<double>(through(state(s), click).l[0])) > 0 ? 0.0 : 1.0);
    expect(latest == 0, "no latency: an impulse comes out in the frame it went in");
  }
  {
    const Sets busy = plus(kAll, {{fw::FwCount, 8.f}, {fw::FwAuto, 1.f}, {fw::FwRate, 1.3f}, {fw::FwLowOn, 1.f}, {fw::FwFiReso, 0.7f}, {fw::FwDrDrive, 20.f}, {fw::FwEqBellGain, 9.f}, {fw::FwScope, 1.f}});
    fw::ModData m;
    for (int p = fw::FwOrder; p <= fw::FwEqOut; ++p)
      if (fw::canModulate(p)) m.links.push_back({0, static_cast<int>(m.links.size()) % 4, p, 0.2f, false});
    PluginState st = state(busy);
    st.data = fw::writeMod(m);
    const Stereo in = pink(24000);
    const auto changes = [](ProcessContext&, PluginState& s, int i) { s.params[fw::FwOrder] = i >= 9984 ? 7.f : 0.f, s.params[fw::FwFiType] = i >= 16640 ? 4.f : 0.f; };
    const Stereo ref = through(st, in, 1664, kFs, changes);
    bool eq = true;
    for (int b : {1, 32, 128, 416}) eq = eq && same(through(st, in, b, kFs, changes), ref);
    expect(eq && finite(ref) && !same(ref, in), "all of it moving and changing: the same in every block size");
    expect(same(through(st, in, 24000), through(st, in, 333)), "and in blocks that do not fit the ticks");
  }
  {
    bool ok = true;
    double top = 0;
    std::string who;
    for (double fs : {22050.0, 44100.0, 96000.0, 192000.0})
      for (const Sets& s : {kFilter, kDrive, kSpan, kEq, kAll})
        for (int type = 0; type < 7; ++type)
          for (double n : {0.0, 1.0}) {
            PluginState st = state(s);
            for (int p = fw::FwFiOn; p < fw::FwEqOut; ++p)
              if (info->params[static_cast<size_t>(p)].kind == ParamKind::Continuous) st.params[static_cast<size_t>(p)] = static_cast<float>(info->params[static_cast<size_t>(p)].fromNormalized(n));
            st.params[fw::FwDrOut] = st.params[fw::FwSpOut] = 0, st.params[fw::FwFiType] = static_cast<float>(type % 5), st.params[fw::FwDrType] = static_cast<float>(type);
            const Stereo o = through(st, pink(static_cast<int>(fs / 10)), 256, fs);
            ok = ok && finite(o);
            if (peak(o.l) > top) top = peak(o.l), who = std::to_string(s.size()) + " type " + std::to_string(type) + (n > 0 ? " up" : " down");
          }
    std::printf("# the effects at the ends of their ranges: loudest %.1f (%s)\n", top, who.c_str());
    expect(ok, "every range at either end, every type and sample rate: finite");
  }
  {  // Auto level, with the effects behind it
    const Stereo in = pink(144000);
    double far = 0;
    for (const Sets& s : {Sets{}, kDrive, plus(kDrive, {{fw::FwDrDrive, 24.f}}), plus(kDrive, {{fw::FwDrType, 1.f}, {fw::FwDrDrive, 12.f}}), plus(kDrive, {{fw::FwDrType, 5.f}, {fw::FwDrDrive, 12.f}}), kSpan, kEq})
      for (float count : {2.f, 8.f, 16.f})
        for (float layers : {0.f, 1.f}) {
          auto by = [&](float notches) { return rmsDb(through(state(plus(s, {{fw::FwCount, notches}, {fw::FwAuto, 1.f}, {fw::FwLayers, layers}, {fw::FwRate, 0.5f}})), in).l, 24000) - rmsDb(in.l, 24000); };
          const double d = by(count);
          if (std::fabs(d) > std::fabs(far)) far = d;
        }
    std::printf("# Auto level with Drive, Span and EQ: at most %+.2f dB from the sound that came in\n", far);
    expect(std::fabs(far) < 2.5, "Auto level holds with the effects behind the notches");
  }
}

}  // namespace

int main() {
  filterTests();
  driveTests();
  spanTests();
  eqTests();
  orderTests();
  changeTests();
  hostTests();
  return finish();
}
