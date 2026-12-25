// Gridline - K-541 Furrow (gl.furrow): the notch engine, its motion and restarts, layers, comb offset, feedback, kept
// bands and levels, the trigger, and the parameter list that saved songs rely on.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/ParamText.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "packs/furrow/furrow.h"
#include "packs/furrow/furrow_engine.h"

using namespace gl;
namespace fw = gl::packs::furrow;

namespace {

constexpr double kFs = 48000;
using Sets = std::vector<std::pair<int, float>>;
struct Stereo {
  std::vector<float> l, r;
};

PluginState state(const Sets& sets = {}) {
  PluginState st;
  st.type = "gl.furrow";
  normalizePluginState(st);
  for (const auto& [p, v] : sets) st.params[static_cast<size_t>(p)] = v;
  return st;
}

Stereo noise(int n, uint32_t seed = 1, float level = 0.25f) {
  Stereo s;
  s.l.resize(static_cast<size_t>(n)), s.r.resize(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i)
    for (auto* v : {&s.l, &s.r}) {
      seed = seed * 1664525u + 1013904223u;
      (*v)[static_cast<size_t>(i)] = level * (static_cast<float>(seed >> 8) / 8388608.0f - 1.0f);
    }
  return s;
}

using Tweak = std::function<void(ProcessContext&, PluginState&, int)>;
void run(Effect& fx, PluginState st, Stereo& io, int block, double fs = kFs, const Tweak& tweak = {}) {
  ProcessContext ctx;
  ctx.sampleRate = fs;
  ctx.tempo = 120;
  const int n = static_cast<int>(io.l.size());
  for (int i = 0; i < n; i += block) {
    if (tweak) tweak(ctx, st, i);
    fx.process(st, ctx, io.l.data() + i, io.r.data() + i, std::min(block, n - i));
  }
}
Stereo through(const PluginState& st, Stereo in, int block = 256, double fs = kFs, const Tweak& tweak = {}) {
  auto fx = createEffect("gl.furrow");
  run(*fx, st, in, block, fs, tweak);
  return in;
}

double peak(const std::vector<float>& v, size_t from = 0) {
  double p = 0;
  for (size_t i = from; i < v.size(); ++i) p = std::max(p, static_cast<double>(std::fabs(v[i])));
  return p;
}
bool finite(const Stereo& s) {
  for (size_t i = 0; i < s.l.size(); ++i)
    if (!std::isfinite(s.l[i]) || !std::isfinite(s.r[i])) return false;
  return true;
}
double rmsDb(const std::vector<float>& v, size_t from = 0) {
  double e = 1e-30;
  for (size_t i = from; i < v.size(); ++i) e += static_cast<double>(v[i]) * static_cast<double>(v[i]);
  return 10 * std::log10(e / static_cast<double>(v.size() - from));
}

// The loudest moment above 4 kHz after the first half second, in dB of `ref`: what a click leaves of a low tone.
double clickDb(const std::vector<float>& v, double ref) {
  std::vector<double> y(v.begin(), v.end());
  const double k = std::exp(-2 * fw::kPi * 4000 / kFs);
  for (int pass = 0; pass < 4; ++pass) {
    double x = 0, h = 0;
    for (double& s : y) h = k * (h + s - x), x = s, s = h;
  }
  double top = 1e-12;
  for (size_t i = 24000; i < y.size(); ++i) top = std::max(top, std::fabs(y[i]) / ref);
  return 20 * std::log10(top);
}

// |H| in dB at `f`, from the impulse response.
double gainDb(const std::vector<float>& ir, double f, double fs) {
  std::complex<double> z(0, 0), w = std::polar(1.0, -2 * fw::kPi * f / fs), p(1, 0);
  for (float x : ir) z += static_cast<double>(x) * p, p *= w;
  return 20 * std::log10(std::abs(z) + 1e-12);
}
std::vector<float> impulse(const PluginState& st, int n, double fs = kFs) {
  Stereo in;
  in.l.assign(static_cast<size_t>(n), 0.f), in.r = in.l;
  in.l[0] = in.r[0] = 1;
  return through(st, in, 256, fs).l;
}
// The notches of a response: minima deeper than `below` dB from 20 Hz to a little over 20 kHz.
int notches(const std::vector<float>& ir, double fs, double below) {
  constexpr int kGrid = 2400;
  int count = 0;
  double a = 0, b = 0;
  for (int i = 0; i < kGrid; ++i) {
    const double g = gainDb(ir, 20 * std::pow(1040.0, static_cast<double>(i) / (kGrid - 1)), fs);
    count += i > 1 && b < below && b < a && b <= g;
    a = b, b = g;
  }
  return count;
}

const Sets kStill = {{fw::FwRate, 0.f}, {fw::FwAuto, 0.f}, {fw::FwPinch, 0.f}};
Sets plus(Sets a, const Sets& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

// ---- the list ----
void listTests() {
  const PluginInfo* info = findPlugin("gl.furrow");
  expect(info != nullptr, "the catalogue has it");
  expect(createEffect("gl.furrow") != nullptr, "the registry makes it");
  if (!info) return;
  expect(!info->hidden && info->name == "Furrow", "the pickers show it");
  expect(info->params.size() == static_cast<size_t>(fw::FwParamCount) && fw::FwParamCount == 117, "117 parameters");
  std::set<std::string> names;
  bool ranges = true, trips = true;
  for (const ParamDesc& d : info->params) {
    names.insert(d.name);
    ranges = ranges && d.clamp(d.def) == d.def && d.max > d.min;
    for (double n = 0; n <= 1; n += 0.05) {
      const double v = d.fromNormalized(n);
      trips = trips && v >= d.min && v <= d.max && std::fabs(d.fromNormalized(d.toNormalized(v)) - v) <= 1e-9 * (d.max - d.min);
    }
    trips = trips && (d.kind != ParamKind::Continuous || (d.fromNormalized(0) == d.min && std::fabs(d.fromNormalized(1) - d.max) < 1e-9 * (d.max - d.min)));
  }
  expect(names.size() == info->params.size() && !names.count(""), "every parameter has a name of its own");
  expect(ranges, "defaults are in range");
  expect(trips, "every curve comes back to the value it left, and reaches both ends");
  const ParamDesc& rate = info->params[fw::FwRate];
  expect(rate.toNormalized(0) == 0.5 && std::fabs(rate.fromNormalized(0.75) - 2.5) < 1e-12, "Rate is fine near standing still (3/4 of the travel: 2.5 Hz)");
  // A song holds these numbers: a new parameter goes at the end, none moves.
  expect(fw::FwCount == 9 && fw::FwOffset == 15 && fw::FwFbOn == 18 && fw::FwLowOn == 26 && fw::FwWet == 32 && fw::FwOrder == 36 && fw::FwDrOn == 45 &&
             fw::FwSpOn == 53 && fw::FwEqOn == 62 && fw::FwTrSource == 71 && fw::FwLfo0 == 77,
         "the parameters' places");

  // Automation holds a choice as its place among the choices, so a list that grows moves the automation of the others:
  // these lengths are final (a further choice is a new parameter at the end).
  const std::pair<int, size_t> lists[] = {{fw::FwMode, 2}, {fw::FwClock, 2}, {fw::FwNote, 10}, {fw::FwFeel, 3}, {fw::FwDirection, 2}, {fw::FwRestart, 4}, {fw::FwLayers, 4}, {fw::FwFbPolarity, 2},
                                          {fw::FwScope, 2}, {fw::FwSlope, 2}, {fw::FwOrder, 24}, {fw::FwFiType, 5}, {fw::FwDrType, 7}, {fw::FwTrSource, 3}, {fw::FwLfo0 + fw::LfNote, 10}, {fw::FwLfo0 + fw::LfFeel, 3},
                                          {fw::FwLfo0 + fw::LfRestart, 4}, {fw::FwLfo0 + fw::LfPlay, 2}, {fw::FwLfo0 + fw::LfClock, 2}};
  bool fixed = true;
  size_t choices = 0;
  for (const auto& [i, n] : lists) fixed = fixed && info->params[static_cast<size_t>(i)].choices.size() == n;
  for (const ParamDesc& d : info->params) choices += d.kind == ParamKind::Choice;
  expect(fixed && choices == std::size(lists) + 3 * 5, "every list of choices has its final length");
  // The cubic curve: what a hint shows at both ends, in the middle and a quarter in; and typed text comes back.
  const struct {
    int p;
    const char *lo, *quarter, *mid, *hi;
  } shown[] = {{fw::FwRate, "-20.0 Hz", "-2.50 Hz", "0.00 Hz", "20.0 Hz"}, {fw::FwSkew, "-2.00 kHz", "-250 Hz", "0.00 Hz", "2.00 kHz"}, {fw::FwOffset, "-10.0 ms", "-1.2 ms", "0.0 ms", "10.0 ms"}};
  for (const auto& w : shown) {
    const ParamDesc& d = info->params[static_cast<size_t>(w.p)];
    const std::string got = d.format(d.fromNormalized(0)) + "|" + d.format(d.fromNormalized(0.25)) + "|" + d.format(d.fromNormalized(0.5)) + "|" + d.format(d.fromNormalized(1));
    const std::string want = std::string(w.lo) + "|" + w.quarter + "|" + w.mid + "|" + w.hi;
    expect(got == want, (d.name + " reads right along its travel: " + got).c_str());
    double back = 0;
    bool typed = true;
    for (double v : {d.min, d.min / 8, 0.0, d.max}) typed = typed && paramtext::parse(d, d.format(v), back) && d.format(back) == d.format(v);
    expect(typed, (d.name + ": a typed value is taken as shown").c_str());
  }

  for (size_t have : {size_t(0), size_t(10), size_t(77)}) {
    PluginState st;
    st.type = "gl.furrow";
    st.params.assign(have, std::numeric_limits<float>::quiet_NaN());
    if (have > 3) st.params[1] = 1e9f, st.params[2] = -1e9f;
    normalizePluginState(st);
    bool ok = st.params.size() == info->params.size();
    for (size_t i = 0; ok && i < st.params.size(); ++i) ok = st.params[i] >= static_cast<float>(info->params[i].min) && st.params[i] <= static_cast<float>(info->params[i].max);
    expect(ok, "a short or broken state comes back whole");
  }
}

// ---- the notches ----
void notchTests() {
  for (double fs : {44100.0, 48000.0, 96000.0, 192000.0})
    for (int n : {1, 4, 8, 16, 32}) {
      if (fs != 48000 && n != 8 && n != 32) continue;
      const auto ir = impulse(state(plus(kStill, {{fw::FwCount, static_cast<float>(n)}, {fw::FwSharp, 4.f}, {fw::FwPhase, 180.f}})), static_cast<int>(fs / 2), fs);
      const int found = notches(ir, fs, -20);
      std::printf("# %.0f Hz, %d asked: %d found\n", fs, n, found);
      expect(found == n, "as many notches as asked for");
    }
  {
    const Stereo in = noise(20000);
    const Stereo out = through(state({{fw::FwCount, 0.f}}), in);
    double worst = 0;
    for (size_t i = 0; i < in.l.size(); ++i) worst = std::max(worst, static_cast<double>(std::fabs(out.l[i] - in.l[i])));
    expect(worst < 1e-7, "no notches: the sound as it came in");
  }
  {  // a whole cycle of the motion is the same response again
    auto at = [](double theta) {
      fw::Ladder l;
      fw::LadderShape s{7.3, 900, 0.35, 1.6, 0.2, 60};
      l.build(s, theta, kFs);
      return l;
    };
    const fw::Ladder a = at(0.31), b = at(1.31), c = at(-4.69);
    bool same = a.n == b.n && a.n == c.n;
    for (int i = 0; same && i < a.n; ++i) same = std::fabs(a.k1[i] - b.k1[i]) < 1e-12 && std::fabs(a.g[i] - b.g[i]) < 1e-12 && std::fabs(a.k1[i] - c.k1[i]) < 1e-12;
    expect(same && b.j0 == a.j0 - 1, "one cycle on, the ladder is the same one slot further");
  }
  // Pinch gathers the notches at Focus, whatever Spacing is. Where they are pulled together most is the pair with the
  // least distance, counted on the same ladder without Pinch (its own steps grow or shrink along the scale). Focus lies
  // between the two or in the gap beside them: the notches move through Focus, and the scale is longer on one side of it.
  {
    int wrong = 0, asked = 0, few = 0;
    for (const double spacing : {0.0, 0.3, 0.6, 1.0})
      for (const double pinch : {0.2, 0.35, 1.0})
        for (const double focus : {100.0, 900.0, 8000.0})
          for (const double count : {2.0, 8.0, 32.0})
            for (const double theta : {0.0, 0.3, 0.6, 0.9}) {
              const fw::Axis bent({count, focus, pinch, 1.6, spacing, 0}, kFs), even({count, focus, 0, 1.6, spacing, 0}, kFs);
              auto place = [&](double hz) {  // where the ladder without Pinch has this frequency
                double a = 0, b = 1;
                for (int i = 0; i < 60; ++i) (even.hz((a + b) / 2) < hz ? a : b) = (a + b) / 2;
                return (a + b) / 2;
              };
              std::vector<double> at{0};  // (the ends of the scale stay where they are and count as places)
              for (int j = 0; j < 40; ++j)
                if (const double q = (j + theta) / count; q > 0 && q < 1) at.push_back(place(bent.hz(q)));
              at.push_back(1);
              size_t least = 1;
              for (size_t i = 2; i + 1 < at.size(); ++i)  // (not the cut steps at the two ends)
                if (at[i] - at[i - 1] < at[least] - at[least - 1] || least == 1) least = i;
              const double f = place(focus);
              const bool ok = at.size() < 5 || (f >= at[least >= 2 ? least - 2 : 0] - 1e-9 && f <= at[std::min(least + 1, at.size() - 1)] + 1e-9);
              ++asked, wrong += ok ? 0 : 1, few += at.size() < 5 ? 1 : 0;
              if (!ok && (wrong <= 4)) std::printf("# Spacing %.0f %%, Pinch %.0f %%, Focus %.0f Hz, %.0f notches: they gather at %.0f Hz\n", spacing * 100, pinch * 100, focus, count, even.hz((at[least] + at[least - 1]) / 2));
            }
    std::printf("# the closest pair away from Focus: %d of %d (%d of them hold too few notches to compare and pass by default: all those with 2)\n", wrong, asked, few);
    expect(few == asked / 3, "only the ladders of 2 notches are too short to compare");
    expect(wrong == 0, "Pinch gathers the notches at Focus at every Spacing");
  }
  {  // without Spacing or without Pinch: the plain formulas, to the bit. Always: in rising order, inside the range.
    bool same = true, rising = true, inside = true;
    double jump = 0, step = 0;
    const double l1000 = fw::Axis::log1000();
    for (const double focus : {20.0, 100.0, 900.0, 8000.0, 20000.0})
      for (double pinch = -1; pinch <= 1.001; pinch += 0.25)
        for (double spacing = 0; spacing <= 1.001; spacing += 0.25) {
          const fw::Axis a({8, focus, pinch, 1.6, spacing, 0}, kFs);
          double before = 0;
          for (int i = -100; i <= 1100; ++i) {
            const double q = i / 1000.0, hz = a.hz(q);
            rising = rising && hz >= before, inside = inside && hz >= 2 && hz <= 0.49 * kFs, before = hz;
            if (q < 0 || q > 1 || (spacing != 0 && pinch != 0)) continue;
            double at = q;
            const double fp = std::clamp(std::log(focus / 20.0) / l1000, 0.0, 1.0), bend = std::pow(4.0, pinch);
            if (bend != 1) {
              if (q < fp) at = fp - fp * std::pow((fp - q) / fp, bend);
              else if (fp < 1) at = fp + (1 - fp) * std::pow((q - fp) / (1 - fp), bend);
            }
            double f = 20.0 * std::exp(at * l1000);
            if (spacing > 0) f += spacing * (20.0 + at * 19980.0 - f);
            same = same && hz == std::clamp(f, 2.0, 0.49 * kFs);
          }
        }
    // Spacing and Pinch moved through 0 in small steps: the step over 0 is no larger than the ones around it.
    for (const double focus : {100.0, 900.0, 8000.0})
      for (int which = 0; which < 2; ++which)
        for (double q = 0.05; q < 1; q += 0.05) {
          auto hz = [&](double v) { return fw::Axis(which ? fw::LadderShape{8, focus, v, 1.6, 0.3, 0} : fw::LadderShape{8, focus, 0.35, 1.6, std::max(0.0, v), 0}, kFs).hz(q); };
          const double over = std::fabs(std::log(hz(1e-4) / hz(which ? -1e-4 : 0.0))) / (which ? 2 : 1), next = std::fabs(std::log(hz(2e-4) / hz(1e-4)));
          jump = std::max(jump, over - 1.5 * next), step = std::max(step, next);
        }
    std::printf("# Spacing and Pinch through 0: the step over 0 is at most %.2g above 1.5 of its neighbour (largest %.2g)\n", jump, step);
    expect(same, "without Spacing or without Pinch every notch stands where it did");
    expect(rising && inside, "the notches stand in rising order inside the range");
    expect(jump < 1e-6, "Spacing and Pinch pass 0 without a jump");
  }
  {  // the same while it sounds: both swept through 0 under a tone
    Stereo tone;
    for (int i = 0; i < 192000; ++i) tone.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 50 * i / kFs)));
    tone.r = tone.l;
    const Stereo out = through(state(plus(kStill, {{fw::FwCount, 8.f}})), tone, 64, kFs, [](ProcessContext&, PluginState& st, int at) {
      st.params[fw::FwSpacing] = std::max(0.0f, 0.2f * std::sin(static_cast<float>(at) / 6000));
      st.params[fw::FwPinch] = 0.4f * std::sin(static_cast<float>(at) / 4100);
    });
    std::printf("# Spacing and Pinch swept through 0 under a tone, above 4 kHz: %.1f dB\n", clickDb(out.l, 0.5));
    expect(finite(out) && clickDb(out.l, 0.5) < -80, "Spacing and Pinch swept through 0 do not click");
  }
  {  // a fraction of a notch: a quarter of the step, a quarter of the change (a jump would stay as large)
    auto change = [](float n, float by) {
      const auto a = impulse(state(plus(kStill, {{fw::FwCount, n}})), 24000), b = impulse(state(plus(kStill, {{fw::FwCount, n + by}})), 24000);
      double e = 0;
      for (size_t i = 0; i < a.size(); ++i) e += std::pow(static_cast<double>(a[i] - b[i]), 2);
      return std::sqrt(e);
    };
    double worst = 0;
    for (float n = 0.0f; n < 8.95f; n += 0.25f) {
      const double a = change(n, 0.0025f), b = change(n, 0.01f);
      if (b > 0) worst = std::max(worst, a / b);
    }
    std::printf("# a quarter of the step of the notch count: at most %.2f of the change\n", worst);
    expect(worst < 0.4, "the number of notches moves without a jump");
  }
}

// ---- the motion ----
double centreOfNotch(const Sets& sets, double seconds, const Tweak& tweak = {}) {  // the deepest place between 600 and 1500 Hz after `seconds`
  auto fx = createEffect("gl.furrow");
  const PluginState st = state(sets);
  Stereo quiet;
  quiet.l.assign(static_cast<size_t>(seconds * kFs), 0.f), quiet.r = quiet.l;
  run(*fx, st, quiet, 256, kFs, tweak);
  Stereo in;
  in.l.assign(4096, 0.f), in.r = in.l;
  in.l[0] = in.r[0] = 1;
  PluginState still = st;
  still.params[fw::FwRate] = 0;
  run(*fx, still, in, 256, kFs, tweak);
  double best = 0, low = 1e9;
  for (double f = 600; f < 1500; f *= 1.002)
    if (const double g = gainDb(in.l, f, kFs); g < low) low = g, best = f;
  return best;
}
void motionTests() {
  const Sets base = {{fw::FwAuto, 0.f}, {fw::FwPinch, 0.f}, {fw::FwCount, 4.f}, {fw::FwSharp, 4.f}, {fw::FwPhase, 180.f}};
  const double a = centreOfNotch(plus(base, {{fw::FwRate, 0.f}}), 1.0);
  const double up = centreOfNotch(plus(base, {{fw::FwRate, 0.1f}}), 1.0), down = centreOfNotch(plus(base, {{fw::FwRate, -0.1f}}), 1.0);
  std::printf("# notch at %.0f Hz, after a second up %.0f, down %.0f\n", a, up, down);
  expect(up > a * 1.1 && down < a / 1.1, "a positive rate moves the notches up, a negative one down");
  const double step = std::pow(1000.0, 0.1 / 4);
  expect(std::fabs(up / a / step - 1) < 0.05, "a tenth of a cycle a second is a tenth of the notches' distance");

  {  // a tone through the moving notches: no clicks where sections leave and come in again
    Stereo in;
    const int n = static_cast<int>(4 * kFs);
    in.l.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) in.l[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * fw::kPi * 50 * i / kFs));
    in.r = in.l;
    const Stereo out = through(state({{fw::FwRate, 3.f}, {fw::FwCount, 12.f}}), in);
    std::printf("# a 50 Hz tone through moving notches, above 4 kHz: %.1f dB\n", clickDb(out.l, 0.5));
    expect(clickDb(out.l, 0.5) < -90, "the motion has no clicks");
  }
  {  // Song: the same place of the song sounds the same, whatever played before
    const PluginState st = state({{fw::FwRestart, fw::RestartSong}, {fw::FwRate, 0.7f}, {fw::FwStereo, 0.f}});
    auto play = [&](double before) {
      auto fx = createEffect("gl.furrow");
      Stereo pre = noise(static_cast<int>(before * kFs) / 256 * 256, 5);
      run(*fx, st, pre, 256);
      Stereo in = noise(static_cast<int>(2 * kFs), 9);
      run(*fx, st, in, 256, kFs, [](ProcessContext& c, PluginState&, int i) { c.playing = true, c.tick = 96 * 8 + i * (120.0 * 96 / 60 / kFs); });
      return in;
    };
    const Stereo x = play(0.3), y = play(1.77), free = through(state({{fw::FwRate, 0.7f}}), noise(static_cast<int>(2 * kFs), 9));
    double d = 0, other = 0;
    for (size_t i = static_cast<size_t>(1.5 * kFs); i < x.l.size(); ++i) {
      d = std::max(d, static_cast<double>(std::fabs(x.l[i] - y.l[i])));
      other = std::max(other, static_cast<double>(std::fabs(x.l[i] - free.l[i])));
    }
    std::printf("# Song: %.2e apart (Free: %.2e)\n", d, other);
    expect(d < 1e-4 && other > 0.01, "Restart Song: the motion follows the song's position");
  }
  {  // Note clock: a cycle a bar
    fw::Engine e;
    e.reset(kFs);
    fw::Settings s;
    s.rate = 0.5;
    std::vector<float> z(fw::kTick, 0.f), y = z;
    for (int i = 0; i < static_cast<int>(2 * kFs) / fw::kTick; ++i) e.tick(s, false, 0), e.run(z.data(), y.data(), fw::kTick);
    expect(std::fabs(e.theta() - 1) < 1e-9, "half a cycle a second is one cycle after two");
    const double bar = centreOfNotch(plus(base, {{fw::FwClock, 1.f}, {fw::FwNote, 1.f}, {fw::FwDirection, 1.f}}), 0.8);  // 4 bars at 120: 8 s
    expect(std::fabs(bar / a / step - 1) < 0.06, "Note clock, 4 bars at 120: a tenth of a cycle after 0.8 s");
  }
}

// ---- Shift ----
void shiftTests() {
  for (double fs : {22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0}) {  // the pair: a quarter turn at every rate
    fw::TurnDesign d;
    d.set(fs);
    fw::TurnPair pair;
    const int n = static_cast<int>(fs);
    std::vector<float> a, b;
    for (int i = 0; i < n; ++i) {
      double x, y;
      pair.run(d, i == 0 ? 1 : 0, x, y);
      a.push_back(static_cast<float>(x)), b.push_back(static_cast<float>(y));
    }
    double worst = 0, level = 0;
    for (double f = 20; f < std::min(20000.0, 0.49 * fs); f *= 1.13) {
      std::complex<double> za(0, 0), zb(0, 0), w = std::polar(1.0, -2 * fw::kPi * f / fs), p(1, 0);
      for (int i = 0; i < n; ++i) za += static_cast<double>(a[static_cast<size_t>(i)]) * p, zb += static_cast<double>(b[static_cast<size_t>(i)]) * p, p *= w;
      worst = std::max(worst, std::fabs(std::arg(zb / za) * 180 / fw::kPi + 90));
      level = std::max(level, std::fabs(std::abs(za) - 1));
      const double formula = d.phase(f, fs);
      worst = std::max(worst, std::fabs(std::arg(za * std::polar(1.0, -formula))) * 180 / fw::kPi);
    }
    std::printf("# %.0f Hz: a quarter turn within %.2f degrees, %.2f cycles over the axis\n", fs, worst, d.turns);
    expect(worst < 1 && level < 1e-3, "Shift's pair stands a quarter turn apart, 20 Hz to 20 kHz");
  }
  const Sets base = plus(kStill, {{fw::FwMode, 1.f}, {fw::FwSharp, 4.f}});
  for (double fs : {48000.0, 96000.0})
    for (int n : {4, 8, 16, 32}) {
      const int found = notches(impulse(state(plus(base, {{fw::FwCount, static_cast<float>(n)}})), static_cast<int>(fs / 2), fs), fs, -20);
      std::printf("# Shift at %.0f Hz, %d asked: %d found\n", fs, n, found);
      expect(std::abs(found - n) <= 1, "Shift: the number of notches stays right, within one");
    }
  {  // it moves every notch by the same number of Hz: the wet sound of a tone is one tone, shifted by the rate
    for (float rate : {5.f, -5.f}) {
      Stereo in;
      for (int i = 0; i < 96000; ++i) in.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 3000 * i / kFs)));
      in.r = in.l;
      const Stereo out = through(state(plus(base, {{fw::FwRate, rate}, {fw::FwCount, 4.f}})), in);
      auto amp = [&](double f) {
        std::complex<double> z(0, 0);
        for (int i = 0; i < 48000; ++i) z += static_cast<double>(out.l[static_cast<size_t>(48000 + i)]) * std::polar(1.0, -2 * fw::kPi * f * i / kFs);
        return 20 * std::log10(std::abs(z) / 12000 / 0.5 + 1e-12);  // (dry and wet at half each)
      };
      const double up = amp(3005), down = amp(2995), dry = amp(3000);
      std::printf("# Shift at %+.0f Hz: 3000 Hz %.1f dB, 3005 Hz %.1f, 2995 Hz %.1f\n", static_cast<double>(rate), dry, up, down);
      expect(std::fabs(dry) < 0.5 && std::fabs(rate > 0 ? up : down) < 0.5 && (rate > 0 ? down : up) < -40, "Shift: one tone beside the dry one, the rate away, up for a positive rate");
    }
  }
  {
    const Stereo in = noise(20000);
    const Stereo out = through(state({{fw::FwMode, 1.f}, {fw::FwCount, 0.f}}), in);
    double worst = 0;
    for (size_t i = 0; i < in.l.size(); ++i) worst = std::max(worst, static_cast<double>(std::fabs(out.l[i] - in.l[i])));
    expect(worst < 1e-7, "Shift without notches: the sound as it came in");
    Stereo tone;
    for (int i = 0; i < 192000; ++i) tone.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 50 * i / kFs)));
    tone.r = tone.l;
    const Stereo sw = through(state({{fw::FwRate, 1.f}}), tone, 256, kFs, [](ProcessContext&, PluginState& st, int i) { st.params[fw::FwMode] = i / 9600 & 1 ? 1.f : 0.f; });
    std::printf("# Glide and Shift in turn under a tone: peak %.3f of 0.5, above 4 kHz %.1f dB\n", peak(sw.l), clickDb(sw.l, 0.5));
    expect(peak(sw.l) < 1.0 && clickDb(sw.l, 0.5) < -55, "changing between Glide and Shift does not click");
    // a long run, past the points where the counters are wound back
    Stereo z = noise(static_cast<int>(30 * kFs), 3);
    const Stereo fast = through(state({{fw::FwMode, 1.f}, {fw::FwRate, 20.f}}), tone);
    expect(clickDb(fast.l, 0.5) < -80 && finite(through(state({{fw::FwMode, 1.f}, {fw::FwRate, 20.f}}), z)), "Shift runs on past its counters' turn");
  }
  {
    double lo = 99, hi = -99;
    for (float layers : {0.f, 3.f})
      for (float spread : {0.f, 1.f})
        for (float count : {2.f, 8.f, 32.f}) {
          Stereo in = noise(96000, 12);
          const Stereo out = through(state({{fw::FwMode, 1.f}, {fw::FwLayers, layers}, {fw::FwSpread, spread}, {fw::FwCount, count}, {fw::FwRate, 1.f}, {fw::FwPinch, 0.f}}), in);
          const double d = rmsDb(out.l, 24000) - rmsDb(in.l, 24000);
          lo = std::min(lo, d), hi = std::max(hi, d);
        }
    std::printf("# Shift: Auto level keeps white noise within %+.1f .. %+.1f dB\n", lo, hi);
    expect(lo > -5 && hi < 3.5, "Shift: Auto level holds the loudness");
  }
}

// ---- feedback ----
double pinkDb(const Stereo& pink, const Sets& sets) {  // how much louder pink noise comes out
  const Stereo out = through(state(sets), pink);
  return rmsDb(out.l, 48000) - rmsDb(pink.l, 48000);
}
Stereo pinkNoise(int n, uint32_t seed) {  // equal power per octave
  Stereo pink = noise(n, seed);
  for (auto* v : {&pink.l, &pink.r}) {
    double b[3] = {0, 0, 0};
    for (float& x : *v) {
      const double w = static_cast<double>(x);
      b[0] = 0.99765 * b[0] + w * 0.0990460, b[1] = 0.96300 * b[1] + w * 0.2965164, b[2] = 0.57000 * b[2] + w * 1.0526913;
      x = static_cast<float>(0.3 * (b[0] + b[1] + b[2] + w * 0.1848));
    }
  }
  return pink;
}
void feedbackTests() {
  // Without notches the feedback is a plain echo: each round one time later and one amount quieter.
  const Sets echo = plus(kStill, {{fw::FwCount, 0.f}, {fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.5f}, {fw::FwFbDamp, 0.f}, {fw::FwFbClip, 0.f}, {fw::FwFbDc, 0.f}});
  for (float ms : {0.1f, 1.f, 6.f, 250.f}) {
    const auto ir = impulse(state(plus(echo, {{fw::FwFbTime, ms}})), 192000);
    double first = 0, second = 0, all = 0, moment = 0;
    const double d = static_cast<double>(ms) * 48;
    for (size_t i = 1; i < ir.size(); ++i) {
      const double x = static_cast<double>(ir[i]), at = static_cast<double>(i);
      if (at > 0.5 * d && at < 1.5 * d) first += x, moment += x * at;
      if (at > 1.5 * d && at < 2.5 * d) second += x;
      all += x;
    }
    std::printf("# feedback of 50 %%, %.1f ms: first echo %.3f after %.2f ms, second %.3f, all %.3f\n", static_cast<double>(ms), first, moment / first / 48, second, all);
    expect(std::fabs(ir[0] - 1) < 1e-6f && std::fabs(all - 1) < 0.01, "the direct sound stays, the echoes add up to amount / (1 - amount)");
    if (ms >= 1.f) expect(std::fabs(first - 0.5) < 0.02 && std::fabs(second - 0.25) < 0.02 && std::fabs(moment / first / 48 - static_cast<double>(ms)) < 0.02, "an echo a round, at the set time");
  }
  {
    const auto plain = impulse(state(plus(echo, {{fw::FwFbTime, 5.f}})), 48000), turned = impulse(state(plus(echo, {{fw::FwFbTime, 5.f}, {fw::FwFbPolarity, 1.f}})), 48000);
    const auto dark = impulse(state(plus(echo, {{fw::FwFbTime, 5.f}, {fw::FwFbDamp, 1.f}})), 48000);
    std::printf("# 1000 Hz: normal %+.1f, inverted %+.1f dB; 5000 Hz damped %+.1f dB\n", gainDb(plain, 1000, kFs), gainDb(turned, 1000, kFs), gainDb(dark, 5000, kFs));
    expect(gainDb(plain, 1000, kFs) > 5.5 && gainDb(turned, 1000, kFs) < -3 && gainDb(turned, 1100, kFs) > 5.5, "Invert moves the peaks between the others");
    expect(gainDb(plain, 5000, kFs) > 5 && std::fabs(gainDb(dark, 5000, kFs)) < 0.6 && gainDb(dark, 200, kFs) > 4, "Damp takes the highs out of the loop");
    const auto open = impulse(state(plus(echo, {{fw::FwFbTime, 1.f}, {fw::FwFbAmount, 0.9f}})), 96000), dc = impulse(state(plus(echo, {{fw::FwFbTime, 1.f}, {fw::FwFbAmount, 0.9f}, {fw::FwFbDc, 1.f}})), 96000);
    expect(gainDb(open, 0, kFs) > 19 && std::fabs(gainDb(dc, 0, kFs)) < 0.1, "the DC filter keeps an offset from building up");
  }
  // It never runs away: soft clip and DC filter off, all the amount, every corner; when the sound stops it dies away.
  double grows = -99, left = -999, top = 0;
  for (float mode : {0.f, 1.f})
    for (float ms : {0.1f, 6.f, 250.f})
      for (float damp : {0.f, 1.f})
        for (float invert : {0.f, 1.f}) {
          Stereo in = noise(static_cast<int>(8 * kFs), 5);
          for (size_t i = 4 * 48000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0;
          const Stereo out = through(state({{fw::FwMode, mode}, {fw::FwLayers, 3.f}, {fw::FwCount, 32.f}, {fw::FwRate, 0.f}, {fw::FwWet, 12.f}, {fw::FwAuto, 0.f}, {fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.995f}, {fw::FwFbTime, ms}, {fw::FwFbDamp, damp}, {fw::FwFbPolarity, invert}, {fw::FwFbClip, 0.f}, {fw::FwFbDc, 0.f}}), in);
          expect(finite(out), "feedback at its end: finite");
          auto part = [&](double from, double to) { return rmsDb(std::vector<float>(out.l.begin() + static_cast<long>(from * kFs), out.l.begin() + static_cast<long>(to * kFs))); };
          grows = std::max(grows, part(3, 4) - part(2, 3)), left = std::max(left, part(7.5, 8) - part(3.5, 4)), top = std::max(top, peak(out.l));
        }
  // (At 250 ms and 99.5 % a round is only 0.04 dB quieter: such an echo takes minutes to go.)
  std::printf("# feedback 99.5 %%, no clip: loudest %.1f, grows %+.1f dB a second at most, 3.5 s after the sound %.1f dB\n", top, grows, left);
  expect(grows < 2 && left < -3 && top < 16, "feedback at its end without Soft clip: it settles, and dies away");
  for (double turn = 0; turn < 1; turn += 0.125) {  // Shift standing at any place: also there one round is never louder
    Stereo in = noise(static_cast<int>(6 * kFs), 5);
    for (size_t i = 48000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0;
    const Stereo out = through(state({{fw::FwMode, 1.f}, {fw::FwRate, 0.f}, {fw::FwPhase, static_cast<float>(360 * turn)}, {fw::FwCount, 1.f}, {fw::FwAuto, 0.f}, {fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.995f}, {fw::FwFbTime, 2.f}, {fw::FwFbDamp, 0.f}, {fw::FwFbClip, 0.f}, {fw::FwFbDc, 0.f}}), in);
    const double after = rmsDb(std::vector<float>(out.l.end() - 24000, out.l.end())), at = rmsDb(std::vector<float>(out.l.begin() + 24000, out.l.begin() + 48000));
    expect(after < at - 20, "Shift standing still under full feedback dies away");
  }
  {  // Soft clip holds a loop that is fed loudly at its ceiling
    for (float ceil : {-24.f, 0.f}) {
      const Sets s = plus(echo, {{fw::FwFbAmount, 0.995f}, {fw::FwFbClip, 1.f}, {fw::FwFbCeiling, ceil}, {fw::FwFbTime, 4.f}});
      Stereo in;
      for (int i = 0; i < 96000; ++i) in.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 250 * i / kFs)));
      in.r = in.l;
      const Stereo out = through(state(s), in);
      const double lim = std::pow(10.0, static_cast<double>(ceil) / 20);
      std::printf("# Soft clip at %.0f dB: peak %.3f from 0.5\n", static_cast<double>(ceil), peak(out.l));
      expect(peak(out.l) < 0.5 + lim && peak(out.l) > 0.5 + 0.7 * lim, "Soft clip: what comes back stays under the ceiling");
    }
  }
  {  // turned on, off and about under a tone
    Stereo tone;
    for (int i = 0; i < 192000; ++i) tone.l.push_back(static_cast<float>(0.25 * std::sin(2 * fw::kPi * 50 * i / kFs)));
    tone.r = tone.l;
    const Stereo out = through(state({{fw::FwRate, 0.f}, {fw::FwFbAmount, 0.6f}}), tone, 256, kFs, [](ProcessContext&, PluginState& st, int i) {
      const int k = i / 9600;
      st.params[fw::FwFbOn] = k & 1 ? 1.f : 0.f, st.params[fw::FwFbPolarity] = k & 2 ? 1.f : 0.f, st.params[fw::FwFbClip] = k & 4 ? 0.f : 1.f, st.params[fw::FwFbDc] = k & 8 ? 0.f : 1.f;
    });
    std::printf("# Feedback, Polarity, Soft clip and DC filter switched under a tone: peak %.3f of 0.25, above 4 kHz %.1f dB\n", peak(out.l), clickDb(out.l, 0.25));
    expect(peak(out.l) < 0.7 && clickDb(out.l, 0.25) < -55, "the feedback's switches do not click");
  }
  // Auto level with feedback: from a little to all of it, with and without Soft clip.
  const Stereo pink = pinkNoise(static_cast<int>(5 * kFs), 21);
  Stereo soft = pink;
  for (auto* v : {&soft.l, &soft.r})
    for (float& x : *v) x *= 0.1f;
  double lo = 99, hi = -99, everyday = 0;
  for (int way = 0; way < 3; ++way)  // without Soft clip; with it, fed loudly and quietly
    for (float invert : {0.f, 1.f})
      for (float amount : {0.4f, 0.8f, 0.995f})
        for (float ms : {0.2f, 1.5f, 6.f, 120.f})
          for (float layers : {0.f, 3.f}) {
            if (amount > 0.99f && ms > 100) continue;  // (hundreds of rounds: it takes half a minute to build up)
            const double d = pinkDb(way == 2 ? soft : pink, {{fw::FwFbOn, 1.f}, {fw::FwFbPolarity, invert}, {fw::FwFbClip, way > 0 ? 1.f : 0.f}, {fw::FwFbAmount, amount}, {fw::FwFbTime, ms}, {fw::FwLayers, layers}});
            if (std::fabs(d) > 2.5) std::printf("# feedback %.1f %% %.1f ms, invert %.0f, %.0f layers, way %d: %+.1f dB\n", static_cast<double>(100 * amount), static_cast<double>(ms), static_cast<double>(invert), static_cast<double>(layers + 1), way, d);
            lo = std::min(lo, d), hi = std::max(hi, d);
            if (amount < 0.5f && layers == 0.f) everyday = std::max(everyday, std::fabs(d));
          }
  std::printf("# Auto level with feedback: pink noise %+.1f .. %+.1f dB; at 40 %% within %.1f dB\n", lo, hi, everyday);
  expect(lo > -5 && hi < 3.5, "Auto level holds the loudness with feedback");
  expect(everyday < 1.5, "at the feedback it opens with, Auto level holds the loudness closely");
}

// ---- the trigger ----
void triggerTests() {
  // Hits: 8 short drums a second and a half, the detector finds each once, wherever the settings stand.
  auto drums = [](int n, int every, double level) {
    Stereo s = noise(n, 8, 1.f);
    for (int i = 0; i < n; ++i) {
      const float e = static_cast<float>(level * std::exp(-(i % every) / 1500.0));
      s.l[static_cast<size_t>(i)] *= e, s.r[static_cast<size_t>(i)] *= e;
    }
    return s;
  };
  auto count = [](const Stereo& s, double sens, double hold) {
    fw::Detector d;
    d.aim(kFs, sens, 2, 80, hold);
    int hits = 0;
    for (size_t i = 0; i < s.l.size(); ++i) hits += d.run(0.5 * (std::fabs(static_cast<double>(s.l[i])) + std::fabs(static_cast<double>(s.r[i]))));
    return hits;
  };
  const Stereo beat = drums(96000, 12000, 0.5);
  std::printf("# hits found in 8 drums: %d, quiet %d, held %d; in steady noise %d\n", count(beat, 0.5, 60), count(drums(96000, 12000, 0.01), 0.5, 60), count(beat, 0.5, 400), count(noise(96000), 1, 10));
  expect(count(beat, 0.5, 60) == 8 && count(drums(96000, 12000, 0.01), 0.5, 60) == 8, "every drum is one hit, loud or quiet");
  expect(count(beat, 0.5, 400) == 4, "Hold: no second hit within its time");
  expect(count(noise(96000), 0.5, 10) <= 1 && count(drums(96000, 12000, 0.0005), 1, 10) == 0, "steady noise and what nobody hears are no hits");

  // Restart: after a hit or a note the motion is where it began. The motion is taken from the notch in clicks sent after it.
  const Sets base = plus(kStill, {{fw::FwRate, 0.5f}, {fw::FwCount, 4.f}, {fw::FwSharp, 4.f}, {fw::FwPhase, 180.f}});
  struct Case {
    const char* name;
    float restart, source;
    int event;  // 0 none, 1 a hit in the sound, 2 in the sidechain, 3 a MIDI note, 4 a note that goes to a MIDI port, 5 any other note
    bool starts;
  };
  const double home = centreOfNotch(plus(base, {{fw::FwRate, 0.f}}), 1.0), away = centreOfNotch(plus(base, {{fw::FwRestart, fw::RestartFree}}), 1.0);
  std::printf("# notch at rest %.0f Hz, after a second %.0f Hz\n", home, away);
  for (const Case& c : std::vector<Case>{{"Free", fw::RestartFree, 0, 1, false}, {"On hits, a hit", fw::RestartHits, 0, 1, true}, {"On hits, nothing", fw::RestartHits, 0, 0, false},
                                         {"On hits, sidechain", fw::RestartHits, 1, 2, true}, {"On hits listens to the sidechain only", fw::RestartHits, 1, 1, false}, {"On hits, source MIDI", fw::RestartHits, 2, 3, true},
                                         {"MIDI notes", fw::RestartNotes, 0, 3, true}, {"MIDI notes, a MIDI Out channel", fw::RestartNotes, 0, 4, true}, {"another channel's notes", fw::RestartNotes, 0, 5, false}, {"MIDI notes, a hit", fw::RestartNotes, 0, 1, false}}) {
    auto fx = createEffect("gl.furrow");
    const PluginState st = state(plus(base, {{fw::FwRestart, c.restart}, {fw::FwTrSource, c.source}}));
    const int at = 48000, n = at + 4800;  // the event after a second, the look at it 0.1 s later: 5 % of a cycle on
    Stereo s;
    s.l.assign(static_cast<size_t>(n), 0.f), s.r = s.l;
    std::vector<float> side(static_cast<size_t>(n), 0.f);
    NoteHitBus bus;
    for (int i = 0; i < 200; ++i) (c.event == 2 ? side : s.l)[static_cast<size_t>(at + i)] = c.event == 1 || c.event == 2 ? 0.5f : 0.f;
    ProcessContext ctx;
    ctx.sampleRate = kFs, ctx.tempo = 120, ctx.hits = &bus;
    for (int i = 0; i < n; i += 256) {
      bus.clear();
      if (i <= at && at < i + 256 && c.event >= 3) bus.add(1, at - i, 60, c.event == 4 ? 0 : -1, c.event == 3 ? NoteHitBus::Input : NoteHitBus::Note);
      const int m = std::min(256, n - i);
      fx->setSideIo(SideIo{side.data() + i, side.data() + i});
      fx->process(st, ctx, s.l.data() + i, s.r.data() + i, m);
    }
    Stereo ir;  // the ladder as it stands now
    ir.l.assign(4800, 0.f), ir.r = ir.l;
    ir.l[0] = ir.r[0] = 1;
    bus.clear();
    PluginState hold = st;
    fx->setSideIo(SideIo{});
    fx->process(hold, ctx, ir.l.data(), ir.r.data(), 4800);
    double deepest = 0, where = 0;
    for (double f = 300; f < 6000; f *= 1.01)
      if (const double g = gainDb(ir.l, f, kFs); g < deepest) deepest = g, where = f;
    (void)where;
    const double theta = c.starts ? 0.05 : 0.55;
    // Any notch of the four will do: they stand 1000^(1/4) apart.
    double off = std::log(where / home) / std::log(1000.0) * 4 - theta;
    off -= std::round(off);
    std::printf("# restart, %s: %.3f of a cycle from where it should be\n", c.name, off);
    expect(std::fabs(off) < 0.06, (std::string("restart: ") + c.name).c_str());
  }
  {  // a restart is quick and does not click
    fw::Engine e;
    e.reset(kFs);
    fw::Settings s;
    s.rate = 0.7;
    std::vector<float> z(fw::kTick, 0.f), y = z;
    for (int i = 0; i < 1000; ++i) e.tick(s, false, 0), e.run(z.data(), y.data(), fw::kTick);
    e.tick(s, false, 0, true);
    int ticks = 1;
    for (; ticks < 100 && std::fabs(e.theta() - std::round(e.theta())) > 0.03; ++ticks) e.tick(s, false, 0), e.run(z.data(), y.data(), fw::kTick);
    std::printf("# a restart takes %.1f ms\n", ticks * fw::kTick / 48.0);
    expect(ticks * fw::kTick < 0.02 * kFs, "a restart is there within 20 ms");
    for (float mode : {0.f, 1.f}) {
      NoteHitBus bus;
      Stereo tone;
      for (int i = 0; i < 192000; ++i) tone.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 50 * i / kFs)));
      tone.r = tone.l;
      const Stereo out = through(state({{fw::FwMode, mode}, {fw::FwRate, 1.3f}, {fw::FwRestart, fw::RestartNotes}}), tone, 256, kFs, [&](ProcessContext& c, PluginState&, int i) {
        bus.clear();
        if (i / 256 % 23 == 7) bus.add(0, 100, 60, -1, NoteHitBus::Input);
        c.hits = &bus;
      });
      std::printf("# restarts under a tone, %s: peak %.3f of 0.5, above 4 kHz %.1f dB\n", mode > 0 ? "Shift" : "Glide", peak(out.l), clickDb(out.l, 0.5));
      expect(peak(out.l) < 1.0 && clickDb(out.l, 0.5) < -60, "a restart does not click");
    }
  }
  {  // Focus follows notes
    NoteHitBus bus;
    auto notch = [&](float follow, int key) {
      return centreOfNotch(plus(kStill, {{fw::FwCount, 1.f}, {fw::FwSharp, 2.f}, {fw::FwFocus, 900.f}, {fw::FwPinch, 0.9f}, {fw::FwPhase, 318.f}, {fw::FwTrFollow, follow}}), 0.5, [&bus, key](ProcessContext& c, PluginState&, int i) {
        bus.clear();
        if (i == 0) bus.add(0, 3, key, -1, NoteHitBus::Input);
        c.hits = &bus;
      });
    };
    const double off = notch(0.f, 88), low = notch(1.f, 76), high = notch(1.f, 88);
    std::printf("# the notch with Focus follows notes off %.0f Hz, on E5 %.0f, E6 %.0f\n", off, low, high);
    expect(std::fabs(off / 900 - 1) < 0.03 && std::fabs(low / 659.3 - 1) < 0.03 && std::fabs(high / 1318.5 - 1) < 0.03, "Focus follows the notes");
  }
}

// ---- kept bands ----
// A tone below the edge and noise above it, over one cycle of the motion: how far the tone's level moves from the dry one.
void keptTests() {
  const int cycle = static_cast<int>(2 * kFs), from = static_cast<int>(kFs);
  double worst[2] = {0, 0};
  std::string where[2];
  for (float edge : {110.f, 150.f})
    for (double tone : {40.0, 55.0, 75.0}) {
      if (tone > static_cast<double>(edge) / 2) continue;  // an octave or more below the edge
      Stereo in = noise(from + cycle, 31, 0.1f);
      {  // the noise only from 600 Hz up
        double h[4] = {}, x[4] = {};
        const double k = std::exp(-2 * fw::kPi * 600 / kFs);
        for (float& v : in.l) {
          double u = static_cast<double>(v);
          for (int p = 0; p < 4; ++p) h[p] = k * (h[p] + u - x[p]), x[p] = u, u = h[p];
          v = static_cast<float>(u);
        }
      }
      for (size_t i = 0; i < in.l.size(); ++i) in.l[i] += static_cast<float>(0.25 * std::sin(2 * fw::kPi * tone * static_cast<double>(i) / kFs));
      in.r = in.l;
      auto level = [&](const std::vector<float>& v, int at) {  // of the tone, over a tenth of a second and whole periods
        const int n = static_cast<int>(std::lround(std::ceil(tone / 10) / tone * kFs));
        std::complex<double> z(0, 0);
        for (int i = 0; i < n; ++i) z += static_cast<double>(v[static_cast<size_t>(at + i)]) * std::polar(1.0, -2 * fw::kPi * tone * i / kFs);
        return 20 * std::log10(std::abs(z) * 2 / n / 0.25);
      };
      for (int steep : {0, 1})
        for (float mode : {0.f, 1.f})
          for (float autoLevel : {0.f, 1.f})
            for (float feedback : {0.f, 0.82f}) {
              const Stereo out = through(state({{fw::FwMode, mode}, {fw::FwRate, -0.5f}, {fw::FwLowOn, 1.f}, {fw::FwLowFreq, edge}, {fw::FwSlope, static_cast<float>(steep)}, {fw::FwAuto, autoLevel}, {fw::FwFbOn, feedback > 0 ? 1.f : 0.f}, {fw::FwFbAmount, feedback}, {fw::FwLayers, 1.f}}), in);
              for (int at = from; at + 6000 < from + cycle; at += 2400) {
                const double d = level(out.l, at);
                if (std::fabs(d) > std::fabs(worst[steep])) {
                  char t[160];
                  std::snprintf(t, sizeof t, "%.0f Hz under an edge at %.0f Hz, %s, Auto level %s, feedback %.0f %%", tone, static_cast<double>(edge), mode > 0 ? "Shift" : "Glide", autoLevel > 0 ? "on" : "off", static_cast<double>(100 * feedback));
                  worst[steep] = d, where[steep] = t;
                }
              }
            }
    }
  std::printf("# kept lows an octave and more below the edge move by %+.2f dB (%s); steep %+.2f dB (%s)\n", worst[0], where[0].c_str(), worst[1], where[1].c_str());
  expect(std::fabs(worst[0]) < 1.5, "Keep lows, 12 dB/oct: an octave below the edge the level stays within 1.5 dB");
  expect(std::fabs(worst[1]) < 0.5, "Keep lows, 24 dB/oct: an octave below the edge the level stays within 0.5 dB");
}

// The kept highs the same, and a tone that the feedback makes ring.
void keptAndRinging() {
  for (int steep : {0, 1}) {
    double worst = 0, edge = 0;
    for (float phase : {0.f, 45.f, 90.f, 135.f, 180.f, 225.f, 270.f, 315.f})
      for (float mode : {0.f, 1.f}) {
        const auto ir = impulse(state({{fw::FwMode, mode}, {fw::FwRate, 0.f}, {fw::FwPhase, phase}, {fw::FwLayers, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwHighFreq, 3000.f}, {fw::FwSlope, static_cast<float>(steep)}}), 48000);
        for (double f = 6000; f < 20000; f *= 1.03) worst = std::max(worst, std::fabs(gainDb(ir, f, kFs)));
      }
    const auto none = impulse(state({{fw::FwCount, 0.f}, {fw::FwOffset, 0.f}, {fw::FwHighOn, 1.f}, {fw::FwHighFreq, 3000.f}, {fw::FwSlope, static_cast<float>(steep)}, {fw::FwWet, -6.f}}), 48000);
    const double g = std::pow(10.0, -6.0 / 20);  // the notched side at -6 dB, in phase with the kept one: total = kept + g (1 - kept)
    edge = 20 * std::log10((std::pow(10.0, gainDb(none, 3000, kFs) / 20) - g) / (1 - g));
    std::printf("# kept highs an octave and more above the edge move by %.2f dB; at the edge the kept side has %.2f dB\n", worst, edge);
    expect(worst < (steep ? 0.5 : 1.5), "Keep highs: an octave above the edge the level stays");
    expect(std::fabs(edge + 3) < 0.15, "the edge is where the kept side is 3 dB down");
  }
  for (float clip : {0.f, 1.f}) {
    double top = 0, at = 0;
    for (double f = 180; f < 2200; f *= 1.012) {
      Stereo in;
      in.l.resize(48000);
      for (size_t i = 0; i < in.l.size(); ++i) in.l[i] = static_cast<float>(0.25 * std::sin(2 * fw::kPi * f * static_cast<double>(i) / kFs));
      in.r = in.l;
      const Stereo out = through(state({{fw::FwRate, 0.f}, {fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.82f}, {fw::FwFbTime, 3.f}, {fw::FwFbDamp, 0.f}, {fw::FwFbClip, clip}}), in);
      if (!finite(out)) top = 1e9;
      if (const double p = static_cast<double>(peak(out.l)) / 0.25; p > top) top = p, at = f;
    }
    std::printf("# feedback 82 %%, Soft clip %s: the tone that rings most, %.0f Hz, comes out %+.1f dB louder\n", clip > 0 ? "on" : "off", at, 20 * std::log10(top));
    expect(top < 1 / (1 - 0.82), "a tone the feedback makes ring: finite, and no louder than the loop can sum up to");
  }
}

// ---- latency, blocks, extremes ----
void hostTests() {
  auto fx = createEffect("gl.furrow");
  expect(fx->latencyFor(state(), kFs) == 0 && fx->latencySamples() == 0, "no latency reported");
  for (float mix : {0.f, 1.f}) expect(std::fabs(impulse(state({{fw::FwMix, mix}}), 64)[0]) > 0.1f, "an impulse comes out in the frame it went in");
  {
    Stereo in;
    in.l.assign(48000, 0.f), in.r = in.l;
    const Stereo out = through(state({{fw::FwLayers, 3.f}, {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}}), in);
    expect(peak(out.l) == 0 && peak(out.r) == 0, "silence in, silence out");
  }
  {  // the block size changes nothing, not even with everything moving
    const Sets busy = {{fw::FwRate, 1.3f}, {fw::FwLayers, 2.f}, {fw::FwSpread, 0.4f}, {fw::FwStereo, 0.6f}, {fw::FwOffset, 1.2f}, {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwSlope, 1.f},
                       {fw::FwFbOn, 1.f}, {fw::FwFbTime, 0.13f}, {fw::FwFbAmount, 0.8f}, {fw::FwRestart, fw::RestartHits}};
    Stereo in = noise(30000);
    for (size_t i = 0; i < in.l.size(); ++i)
      if (i % 9000 > 3000) in.l[i] *= 0.05f, in.r[i] *= 0.05f;  // (hits)
    bool same = true;
    for (float mode : {0.f, 1.f}) {
      const PluginState st = state(plus(busy, {{fw::FwMode, mode}}));
      const Stereo ref = through(st, in, 30000);
      for (int b : {1, 7, 32, 64, 333, 4096}) {
        const Stereo out = through(st, in, b);
        same = same && out.l == ref.l && out.r == ref.r;
      }
    }
    expect(same, "bit for bit the same in blocks of 1, 7, 32, 64, 333, 4096 and all at once");
  }
  {
    const PluginInfo* info = findPlugin("gl.furrow");
    bool ok = true;
    double top = 0;
    auto check = [&](const PluginState& st, double fs) {
      const Stereo out = through(st, noise(static_cast<int>(fs / 4), 3), 256, fs);
      const double p = std::max(peak(out.l), peak(out.r));
      top = std::max(top, p);
      if (!finite(out)) ok = false;
    };
    for (int i = 0; i <= fw::FwOut; ++i)
      for (double n : {0.0, 1.0}) {
        PluginState st = state();
        st.params[static_cast<size_t>(i)] = static_cast<float>(info->params[static_cast<size_t>(i)].fromNormalized(n));
        check(st, kFs);
      }
    for (double fs : {22050.0, 44100.0, 88200.0, 96000.0, 176400.0, 192000.0})
      for (double n : {0.0, 1.0}) {
        PluginState st = state();
        for (size_t i = 0; i < st.params.size(); ++i) st.params[i] = static_cast<float>(info->params[i].fromNormalized(n));
        st.params[fw::FwOut] = 0, st.params[fw::FwWet] = 0;
        for (int p : {fw::FwDrOut, fw::FwSpOut, fw::FwEqLoGain, fw::FwEqBellGain, fw::FwEqHiGain, fw::FwEqOut}) st.params[static_cast<size_t>(p)] = 0;  // (as every knob whose job is the level)
        check(st, fs);
      }
    std::printf("# loudest at the ends of the ranges: %.2f from 0.25 in\n", top);
    expect(ok && top < 4, "every parameter at either end, and all at once at every sample rate: finite and not loud");
  }
  {  // parameters thrown about every block
    uint32_t seed = 77;
    const PluginInfo* info = findPlugin("gl.furrow");
    const Stereo out = through(state(), noise(static_cast<int>(6 * kFs)), 128, kFs, [&](ProcessContext&, PluginState& st, int) {
      for (int k = 0; k < 4; ++k) {
        seed = seed * 1664525u + 1013904223u;
        const auto i = static_cast<size_t>((seed >> 8) % static_cast<uint32_t>(fw::FwWet));
        seed = seed * 1664525u + 1013904223u;
        st.params[i] = static_cast<float>(info->params[i].fromNormalized(static_cast<double>(seed >> 8) / 16777215.0));
      }
    });
    std::printf("# loudest while everything jumps: %.2f from 0.25 in\n", peak(out.l));
    expect(finite(out) && peak(out.l) < 4, "every setting jumping about: finite and not loud");
  }
  {  // the motion goes on while the engine leaves the effect out
    auto run1 = createEffect("gl.furrow"), rest = createEffect("gl.furrow");
    const PluginState st = state();
    Stereo z;
    z.l.assign(48000, 0.f), z.r = z.l;
    run(*run1, st, z, 256);
    ProcessContext ctx;
    ctx.sampleRate = kFs, ctx.tempo = 120;
    rest->rested(st, ChannelAux(), ctx, 48000);
    Stereo a = noise(4800), b = a;
    run(*run1, st, a, 256), run(*rest, st, b, 256);
    expect(a.l == b.l && a.r == b.r, "after a rest it sounds as if it had never rested");
  }
}

// ---- bands, sides, comb, level ----
void shapeTests() {
  {
    const Stereo in = noise(24000);
    const Stereo out = through(state({{fw::FwCount, 0.f}, {fw::FwAuto, 0.f}}), in);
    expect(out.l == in.l && out.r == in.r, "no kept bands and no notches: the input, bit for bit");
  }
  for (float steep : {0.f, 1.f})
    for (float edge : {60.f, 700.f}) {
      const auto ir = impulse(state({{fw::FwCount, 0.f}, {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwLowFreq, edge}, {fw::FwHighFreq, 20 * edge}, {fw::FwSlope, steep}}), 48000);
      double worst = 0;
      for (double f = 20; f < 23000; f *= 1.03) worst = std::max(worst, std::fabs(gainDb(ir, f, kFs)));
      expect(worst < 0.001, "kept bands and the rest add up to the level of the input at every frequency");
    }
  {
    const Sets loud = plus(kStill, {{fw::FwCount, 12.f}, {fw::FwSharp, 0.8f}, {fw::FwLowFreq, 400.f}, {fw::FwHighFreq, 3000.f}});
    const auto off = impulse(state(loud), 48000), kept = impulse(state(plus(loud, {{fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwSlope, 1.f}})), 48000);
    double before = 0, after = 0;
    for (double f = 25; f < 45; f *= 1.03) before = std::min(before, gainDb(off, f, kFs)), after = std::min(after, gainDb(kept, f, kFs));
    std::printf("# the deepest hole below 45 Hz: %.1f dB, with the lows kept %.2f dB\n", before, after);
    expect(before < -10 && after > -1.5, "kept lows keep their level under the notches");
  }
  {
    Stereo in = noise(24000);
    in.r = in.l;
    const Stereo same = through(state(), in), wide = through(state({{fw::FwStereo, 1.f}}), in);
    expect(same.l == same.r, "Stereo 0: both sides alike");
    double d = 0;
    for (size_t i = 0; i < wide.l.size(); ++i) d = std::max(d, static_cast<double>(std::fabs(wide.l[i] - wide.r[i])));
    expect(d > 0.05, "Stereo up: the sides differ");
  }
  for (float ms : {2.f, -2.f}) {  // the comb alone: holes at odd multiples of 1 / (2 x 2 ms) = 250 Hz
    const auto ir = impulse(state(plus(kStill, {{fw::FwCount, 0.f}, {fw::FwOffset, ms}})), 4800);
    expect(gainDb(ir, 250, kFs) < -40 && gainDb(ir, 750, kFs) < -40 && gainDb(ir, 500, kFs) > -0.1, "Offset 2 ms either way: a comb with holes at 250 and 750 Hz");
  }
  {
    const Sets deep = plus(kStill, {{fw::FwCount, 4.f}, {fw::FwSharp, 2.f}, {fw::FwPhase, 90.f}});
    const auto one = impulse(state(deep), 48000), three = impulse(state(plus(deep, {{fw::FwLayers, 2.f}})), 48000);
    double worst = 0;
    for (double f = 60; f < 9000; f *= 1.21) {
      const double a = gainDb(one, f, kFs), b = gainDb(three, f, kFs);
      if (a > -20) worst = std::max(worst, std::fabs(3 * a - b));
    }
    std::printf("# three layers against the cube of one: %.3f dB apart\n", worst);
    expect(worst < 0.1, "three layers: the response of one, cubed");
  }
  // The edges can cross (Low edge up to 2 kHz, High edge down to 1 kHz): nothing lies between them, nothing is notched.
  for (float steep : {0.f, 1.f}) {
    const Sets both = {{fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwSlope, steep}, {fw::FwLayers, 3.f}, {fw::FwCount, 32.f}, {fw::FwRate, 2.f}, {fw::FwOffset, 1.f}};
    double worst = 0;
    for (float low : {1000.f, 1500.f, 2000.f}) {
      const auto ir = impulse(state(plus(both, {{fw::FwLowFreq, low}, {fw::FwHighFreq, 1000.f}})), 48000);
      for (double f = 20; f < 23000; f *= 1.03) worst = std::max(worst, std::fabs(gainDb(ir, f, kFs)));
    }
    std::printf("# edges that meet or cross: %.1e dB from the input\n", worst);
    expect(worst < 0.001, "edges that meet or cross: every frequency passes at the level it came in");
    // The low edge swept through the high edge and back: a tone at the edge neither clicks nor gets louder.
    Stereo tone;
    for (int i = 0; i < 96000; ++i) tone.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 200 * i / kFs)));
    tone.r = tone.l;
    const Stereo out = through(state(plus(both, {{fw::FwHighFreq, 1000.f}, {fw::FwAuto, 0.f}, {fw::FwOffset, 0.f}})), tone, 256, kFs,
                               [](ProcessContext&, PluginState& st, int i) { st.params[fw::FwLowFreq] = static_cast<float>(1000 * std::pow(2.0, std::cos(2 * fw::kPi * i / 96000.0))); });
    std::printf("# the low edge swept across the high one: peak %.3f of 0.5, above 4 kHz %.1f dB\n", peak(out.l), clickDb(out.l, 0.5));
    // (Kept band and notches overlap at an edge: there a tone can come out up to 2.5 dB louder, crossing or not.)
    expect(peak(out.l) < 0.667 && clickDb(out.l, 0.5) < -80, "sweeping one edge across the other: no jump and no boost");
  }
  // The lift of Auto level itself: it follows the settings, not the motion.
  for (double n : {1.0, 2.0, 8.0, 32.0}) {
    fw::Engine e;
    e.reset(kFs);
    fw::Settings s;
    s.shape.count = n, s.shape.pinch = 0.35, s.layers = 3, s.spread = 0.5, s.rate = 0.5;
    std::vector<float> a(fw::kTick, 0.f), b = a;
    double lo = 99, hi = -99, step = 0, last = 0;
    for (int i = 0; i < 6 * 1500; ++i) {
      e.tick(s, false, 0), e.run(a.data(), b.data(), fw::kTick);
      if (i > 1500) lo = std::min(lo, e.lift()), hi = std::max(hi, e.lift()), step = std::max(step, std::fabs(e.lift() - last));
      last = e.lift();
    }
    std::printf("# %2.0f notches moving: Auto level between %.2f and %.2f dB, at most %.4f dB a tick\n", n, lo, hi, step);
    expect(hi - lo < 1.0, "Auto level does not pump with the motion");
  }
  {  // a tone while Layers, Spread and Notches jump
    Stereo tone;
    for (int i = 0; i < 192000; ++i) tone.l.push_back(static_cast<float>(0.5 * std::sin(2 * fw::kPi * 50 * i / kFs)));
    tone.r = tone.l;
    const Stereo out = through(state({{fw::FwRate, 0.f}}), tone, 256, kFs, [](ProcessContext&, PluginState& st, int i) {
      const int k = i / 9600;
      st.params[fw::FwLayers] = k & 1 ? 3.f : 0.f, st.params[fw::FwSpread] = k & 2 ? 1.f : 0.f, st.params[fw::FwCount] = k & 4 ? 32.f : 3.f;
    });
    std::printf("# Layers, Spread and Notches jumping under a tone: peak %.3f of 0.5, above 4 kHz %.1f dB\n", peak(out.l), clickDb(out.l, 0.5));
    // (29 notches rush through the tone in a few ms: it is bent as they pass, for a moment up to 8 dB louder, never cut.)
    expect(peak(out.l) < 1.25 && clickDb(out.l, 0.5) < -48, "Layers, Spread and Notches jump without a click or a burst");
  }
  {  // no tone comes out much louder, at rest, over the corners of the settings
    double top = -99, at = 0;
    for (float layers : {0.f, 1.f, 3.f})
      for (float spread : {0.f, 1.f})
        for (float pinch : {-0.9f, 0.f, 0.9f})
          for (float count : {2.f, 8.f, 32.f})
            for (float sharp : {0.5f, 1.6f}) {
              const auto ir = impulse(state({{fw::FwRate, 0.f}, {fw::FwLayers, layers}, {fw::FwSpread, spread}, {fw::FwPinch, pinch}, {fw::FwCount, count}, {fw::FwSharp, sharp}}), 12000);
              for (double f = 40; f < 10000; f *= 1.09)
                if (const double g = gainDb(ir, f, kFs); g > top) top = g, at = f;
            }
    std::printf("# Auto level: the loudest tone %+.1f dB, at %.0f Hz\n", top, at);
    expect(top < 7, "Auto level makes no tone more than about 6 dB louder");
    Stereo dc;
    dc.l.assign(96000, 0.1f), dc.r = dc.l;
    const Stereo out = through(state({{fw::FwRate, 0.f}, {fw::FwLayers, 3.f}, {fw::FwSpread, 1.f}, {fw::FwCount, 32.f}}), dc);
    expect(std::fabs(out.l.back() - 0.1f) < 0.002f, "an offset is not lifted");
  }
  // Auto level: a wide sound stays about as loud, at any number of layers, spread, pinch and skew.
  double low = 99, high = -99, spreadLow = 99;
  uint32_t seed = 5;
  Stereo pink = noise(static_cast<int>(3 * kFs), 21);
  for (auto* v : {&pink.l, &pink.r}) {  // pink noise (equal power per octave)
    double b[3] = {0, 0, 0};
    for (float& x : *v) {
      const double w = static_cast<double>(x);
      b[0] = 0.99765 * b[0] + w * 0.0990460, b[1] = 0.96300 * b[1] + w * 0.2965164, b[2] = 0.57000 * b[2] + w * 1.0526913;
      x = static_cast<float>(0.3 * (b[0] + b[1] + b[2] + w * 0.1848));
    }
  }
  for (float layers : {0.f, 1.f, 3.f})
    for (float spread : {0.f, 1.f})
      for (float pinch : {0.f, 0.9f})
        for (float count : {2.f, 8.f, 32.f}) {
          seed += 1;
          const Stereo out = through(state({{fw::FwLayers, layers}, {fw::FwSpread, spread}, {fw::FwPinch, pinch}, {fw::FwCount, count}, {fw::FwRate, 1.f}}), pink);
          const double d = rmsDb(out.l, 24000) - rmsDb(pink.l, 24000);
          if (std::fabs(d) > 2.5) std::printf("# layers %.0f spread %.0f pinch %.1f count %.0f: %+.1f dB\n", static_cast<double>(layers + 1), static_cast<double>(spread), static_cast<double>(pinch), static_cast<double>(count), d);
          double& lowest = layers == 3.f && spread == 1.f && count == 8.f ? spreadLow : low;
          lowest = std::min(lowest, d), high = std::max(high, d);
        }
  std::printf("# Auto level keeps pink noise within %+.1f .. %+.1f dB; four layers, Spread 100 %%, 8 notches: %+.1f dB\n", low, high, spreadLow);
  // That one setting may be 7 dB quieter (user 12-22): lifting it further would make single tones up to 8.6 dB louder.
  expect(low > -5 && high < 3.5, "Auto level holds the loudness");
  expect(spreadLow > -7, "four layers spread all the way at 8 notches: at most 7 dB quieter");
  for (const auto& [name, more] : std::vector<std::pair<const char*, Sets>>{{"as it opens", {}}, {"Shift", {{fw::FwMode, 1.f}}}, {"two layers", {{fw::FwLayers, 1.f}}}, {"two layers half spread", {{fw::FwLayers, 1.f}, {fw::FwSpread, 0.5f}}}}) {
    const Stereo out = through(state(more), pink);
    const double d = rmsDb(out.l, 24000) - rmsDb(pink.l, 24000);
    std::printf("# everyday settings, %s: pink noise %+.1f dB\n", name, d);
    expect(std::fabs(d) < 1.5, "at everyday settings Auto level holds the loudness closely");
  }
  // Extreme settings (the widest holes, everything stacked, spread and pinched): a wide sound gets quieter, by no more than
  // the help of Auto level says.
  // (Measured below 20 kHz: above it the ladder fades out, and what it leaves alone there is lifted with the rest.)
  auto heard = [](const std::vector<float>& x) {
    static const std::vector<double> tap = [] {
      std::vector<double> t(255);
      for (int i = 0; i < 255; ++i) {
        const double n = i - 127, w = 0.42 + 0.5 * std::cos(fw::kPi * n / 128) + 0.08 * std::cos(2 * fw::kPi * n / 128);
        t[static_cast<size_t>(i)] = w * (n == 0 ? 2 * 19000 / kFs : std::sin(2 * fw::kPi * 19000 / kFs * n) / (fw::kPi * n));
      }
      return t;
    }();
    std::vector<float> y(x.size());
    for (size_t i = tap.size(); i < x.size(); ++i) {
      double v = 0;
      for (size_t k = 0; k < tap.size(); ++k) v += tap[k] * static_cast<double>(x[i - k]);
      y[i] = static_cast<float>(v);
    }
    return y;
  };
  const Stereo white = noise(static_cast<int>(2 * kFs), 22);
  low = 99, high = -99;
  std::string where;
  for (const Stereo* in : {static_cast<const Stereo*>(&pink), &white})
    for (float mode : {0.f, 1.f})
      for (float sharp : {0.5f, 1.6f, 10.f})
        for (float spread : {0.f, 1.f})
          for (float pinch : {-1.f, 0.f, 1.f})
            for (float count : {2.f, 12.f, 32.f}) {
              const Stereo out = through(state({{fw::FwMode, mode}, {fw::FwLayers, 3.f}, {fw::FwSharp, sharp}, {fw::FwSpread, spread}, {fw::FwPinch, pinch}, {fw::FwCount, count}, {fw::FwRate, 1.f}}), *in);
              const double d = rmsDb(heard(out.l), 24000) - rmsDb(heard(in->l), 24000);
              if (d < low) {
                char text[96];
                std::snprintf(text, sizeof text, "%s, mode %.0f sharpness %.1f spread %.0f pinch %.0f notches %.0f", in == &pink ? "pink" : "white", static_cast<double>(mode), static_cast<double>(sharp), static_cast<double>(spread), static_cast<double>(pinch), static_cast<double>(count));
                low = d, where = text;
              }
              high = std::max(high, d);
            }
  std::printf("# extreme settings: noise %+.1f .. %+.1f dB; quietest: %s\n", low, high, where.c_str());
  {  // the loudest tone anywhere on the way of the notches, with the layers a quarter, a third and half a cycle apart
    double top = -99, topAt = 0;
    for (float layers : {1.f, 2.f, 3.f})
      for (float pinch : {-1.f, 0.f, 1.f})
        for (float count : {4.f, 12.f, 32.f})
          for (float sharp : {0.5f, 1.6f})
            for (float phase : {0.f, 22.5f, 45.f, 67.5f, 112.5f, 157.5f}) {
              const auto ir = impulse(state({{fw::FwRate, 0.f}, {fw::FwLayers, layers}, {fw::FwSpread, 1.f}, {fw::FwPinch, pinch}, {fw::FwCount, count}, {fw::FwSharp, sharp}, {fw::FwPhase, phase}}), 9600);
              for (double f = 60; f < 19000; f *= 1.045)
                if (const double g = gainDb(ir, f, kFs); g > top) top = g, topAt = f;
            }
    std::printf("# layers spread apart, all along the way: the loudest tone %+.1f dB, at %.0f Hz\n", top, topAt);
    expect(top < 8.5, "Auto level makes no tone more than about 8 dB louder at any place of the motion");
  }
  {  // above 20 kHz, where the ladder fades out, nothing is lifted beyond that either
    for (double fs : {44100.0, 48000.0, 96000.0, 192000.0}) {
      double top = -99, topAt = 0;
      for (float layers : {0.f, 3.f})
        for (float pinch : {-1.f, 0.f, 1.f})
          for (float count : {2.f, 12.f, 32.f})
            for (float sharp : {0.5f, 1.6f})
              for (float phase : {0.f, 67.5f, 157.5f, 270.f}) {
                const auto ir = impulse(state({{fw::FwRate, 0.f}, {fw::FwLayers, layers}, {fw::FwSpread, 1.f}, {fw::FwPinch, pinch}, {fw::FwCount, count}, {fw::FwSharp, sharp}, {fw::FwPhase, phase}}), static_cast<int>(fs / 20), fs);
                for (double f = 5000; f < std::min(40000.0, 0.48 * fs); f *= 1.04)
                  if (const double g = gainDb(ir, f, fs); g > top) top = g, topAt = f;
              }
      std::printf("# at %.0f Hz, up to 40 kHz: the loudest tone %+.1f dB, at %.0f Hz\n", fs, top, topAt);
      expect(top < 8.5, "Auto level lifts nothing by more than about 8 dB up to 40 kHz");
    }
  }
  expect(low > -9 && high < 3, "extreme settings make a wide sound at most about 9 dB quieter");
  // Where a kept band meets the notches the two overlap. Both sides of the edge are in phase, so no tone there comes out
  // louder than it went in.
  for (float slope : {0.f, 1.f})
    for (float layers : {0.f, 3.f}) {
      double edge = -99, at = 0;
      for (float top2 : {400.f, 4000.f})
        for (float count : {2.f, 8.f, 32.f})
          for (float sharp : {0.5f, 1.6f})
            for (float phase : {0.f, 90.f, 180.f, 270.f}) {
              const auto kept = impulse(state({{fw::FwRate, 0.f}, {fw::FwAuto, 0.f}, {fw::FwCount, count}, {fw::FwSharp, sharp}, {fw::FwPhase, phase}, {fw::FwSlope, slope}, {fw::FwLayers, layers},
                                               {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwLowFreq, top2 / 2}, {fw::FwHighFreq, std::max(1000.f, top2)}}), 9600);
              for (double f = 60; f < 16000; f *= 1.05)
                if (const double g = gainDb(kept, f, kFs); g > edge) edge = g, at = f;
            }
      std::printf("# kept bands, %s, %.0f layer(s): the loudest tone %+.2f dB at %.0f Hz\n", slope < 0.5f ? "12 dB/oct" : "24 dB/oct", static_cast<double>(layers + 1), edge, at);
      expect(edge < 0.1, "a kept band lifts no tone at its edge");
    }
}

// Silence: once the last sound is gone the notches sleep, and the next sound comes out as if they had not.
void sleepTests() {
  const Sets sets[] = {{}, {{fw::FwLayers, 3.f}, {fw::FwSpread, 0.5f}, {fw::FwRate, 3.f}, {fw::FwLowOn, 1.f}, {fw::FwOffset, 2.f}}, {{fw::FwMode, 1.f}, {fw::FwRate, 5.f}, {fw::FwLayers, 1.f}},
                       {{fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.6f}, {fw::FwFbTime, 90.f}, {fw::FwDrOn, 1.f}}};
  const int tone = 24000, still = static_cast<int>(8 * kFs), later = tone + still + 777;
  for (const Sets& set : sets) {
    const PluginState st = state(set);
    Stereo a = noise(later + tone);
    for (int i = tone; i < later; ++i) a.l[static_cast<size_t>(i)] = a.r[static_cast<size_t>(i)] = 0;
    Stereo b = a;
    for (int i = tone; i < later; ++i) b.l[static_cast<size_t>(i)] = b.r[static_cast<size_t>(i)] = 1e-30f;  // nothing to hear, but no silence: it stays awake
    a = through(st, a), b = through(st, b);
    double off = 0, gone = 0;
    for (size_t i = static_cast<size_t>(later); i < a.l.size(); ++i) off = std::max({off, std::fabs(static_cast<double>(a.l[i] - b.l[i])), std::fabs(static_cast<double>(a.r[i] - b.r[i]))});
    for (size_t i = static_cast<size_t>(later) - 4800; i < static_cast<size_t>(later); ++i) gone = std::max(gone, static_cast<double>(std::fabs(a.l[i])));
    std::printf("# after the silence: %g apart, in it %g\n", off, gone);
    expect(gone < fw::kNothing && off == 0, "after a silence the sound is bit for bit what it is without the sleep");
  }
  // The engine itself: asleep within five seconds, awake with the first sound.
  fw::Engine e;
  e.reset(kFs);
  fw::Settings s;
  s.loop = 0.5;
  float l[fw::kTick], r[fw::kTick];
  int slept = -1;
  for (int t = 0; t < 12000; ++t) {
    for (int i = 0; i < fw::kTick; ++i) l[i] = r[i] = t < 100 ? 0.3f * static_cast<float>(i % 7 - 3) : 0;
    e.tick(s, false, 0);
    e.run(l, r, fw::kTick);
    if (slept < 0 && e.asleep()) slept = t;
  }
  std::printf("# asleep %.2f s after the last sound\n", (slept - 100) * fw::kTick / kFs);
  expect(slept > 100 && slept < 7600, "asleep within five seconds of the last sound");
  l[5] = 0.5f;
  e.tick(s, false, 0);
  e.run(l, r, fw::kTick);
  expect(!e.asleep() && peak(std::vector<float>(l, l + fw::kTick)) > 0.05, "the first sound wakes it");
}

// An empty slot costs nothing: it is passed over until a section stands in it again. That section starts as in a chain
// that has never played: an empty memory, its own place, and from nothing. Also when the other side never left.
void emptySlots() {
  const double fs = kFs;
  fw::Ladder none, some, others;
  fw::LadderShape shape;
  shape.count = 0, none.build(shape, 0, fs);
  shape.count = 24, some.build(shape, 0.3, fs);  // the slots' first use, somewhere else
  shape.count = 9, others.build(shape, 0.7, fs);
  for (const bool otherStays : {false, true}) {
    fw::Sections used, fresh;
    used.reset(), fresh.reset();
    double x[fw::kTick][2], y[fw::kTick][2];
    uint32_t seed = 5;
    double off = 0, heard = 0;
    bool filled = false;
    for (int t = 0; t < 400; ++t) {
      const bool first = t < 100, again = t >= 250;
      used.aim(0, first ? some : again ? others : none, t == 0);
      used.aim(1, otherStays ? others : first ? some : again ? others : none, t == 0);
      fresh.aim(0, again ? others : none, t == 0);
      fresh.aim(1, otherStays || again ? others : none, t == 0);
      for (int i = 0; i < fw::kTick; ++i)
        for (int c = 0; c < 2; ++c) seed = seed * 1664525u + 1013904223u, x[i][c] = y[i][c] = static_cast<double>(seed >> 8) / 8388608.0 - 1;
      double in[fw::kTick][2];
      std::copy(&x[0][0], &x[0][0] + 2 * fw::kTick, &in[0][0]);
      used.run(x, fw::kTick), fresh.run(y, fw::kTick);
      if (first) filled = filled || x[9][0] != in[9][0];
      if (t < 102) continue;  // (two ticks: the fade out)
      for (int i = 0; i < fw::kTick; ++i) {
        off = std::max(off, std::fabs(x[i][0] - y[i][0]));
        if (!otherStays) off = std::max(off, std::fabs(x[i][1] - y[i][1]));
        if (again) heard = std::max(heard, std::fabs(x[i][0] - in[i][0]));
      }
    }
    std::printf("# a slot filled again%s: %g apart\n", otherStays ? " while the other side stays" : "", off);
    expect(filled && heard > 0.01 && off == 0, "a slot that was empty starts bit for bit like one never used");
  }
}

}  // namespace

int main() {
  listTests();
  notchTests();
  motionTests();
  shiftTests();
  feedbackTests();
  triggerTests();
  keptTests();
  keptAndRinging();
  hostTests();
  shapeTests();
  sleepTests();
  emptySlots();
  return finish();
}
