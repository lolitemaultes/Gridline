// Gridline - K-694: with much feedback neither Tracer (Distortion off) nor Plasma's frequency shifter from before
// grows without end, and at ordinary levels the guard changes nothing (twice the input is twice the output).
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/plasma/plasma.h"
#include "../../src/packs/plasma/plasma_dsp.h"
#include "../Check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

using namespace gl;
namespace pl = gl::packs::plasma;

namespace {
using Set = std::vector<std::pair<int, float>>;
using Knobs = std::vector<std::pair<const char*, double>>;

std::vector<float> noise(double gain, int seconds) {
  std::vector<float> x;
  unsigned z = 1;
  for (int i = 0; i < seconds * 48000; ++i) z = z * 1664525u + 1013904223u, x.push_back(static_cast<float>(gain * (static_cast<double>(z >> 8) / 8388608.0 - 1)));
  return x;
}
std::vector<float> bursts(int seconds) {  // 60 Hz, 50 ms in every half second
  std::vector<float> x;
  for (int i = 0; i < seconds * 48000; ++i) x.push_back(i % 24000 < 2400 ? static_cast<float>(std::sin(2 * 3.14159265358979 * 60 * i / 48000.0)) : 0.f);
  return x;
}
std::vector<float> tracer(const Set& set, std::vector<float> l) {
  PluginState st = defaultPluginState("gl.delay");
  st.params[pp::DlyDistType] = 0;
  for (const auto& [k, v] : set) st.params[static_cast<size_t>(k)] = v;
  std::vector<float> r = l;
  auto fx = createEffect(st.type);
  ProcessContext c;
  c.sampleRate = 48000;
  ChannelAux aux;
  for (size_t i = 0; i < l.size(); i += 256) fx->processAux(st, aux, c, &l[i], &r[i], static_cast<int>(std::min<size_t>(256, l.size() - i)));
  return l;
}
std::vector<float> shifter(const Knobs& keys, bool imported, std::vector<float> l) {
  PluginState st = defaultPluginState("gl.plasma");
  auto set = [&](int p, double v) { st.params[static_cast<size_t>(pl::fxP(0, p))] = static_cast<float>(v); };
  set(pl::X_Type, pl::FxBode), set(pl::X_On, 1);
  const auto& defs = pl::fxParams(pl::FxBode);
  for (size_t i = 0; i < defs.size(); ++i) set(pl::X_P0 + static_cast<int>(i), pl::fxDefaultNorm(pl::FxBode, static_cast<int>(i)));
  if (imported) set(pl::X_P0 + pl::fxParamIndex(pl::FxBode, "glLaw"), 1);
  for (const auto& [k, v] : keys) {
    const int i = pl::fxParamIndex(pl::FxBode, k);
    expect(i >= 0, "a setting of the shifter");
    set(pl::X_P0 + i, pl::fxNorm(pl::FxBode, i, v));
  }
  pl::Aux aux;
  aux.model = pl::defaultModel();
  auto bank = pl::makeFxBank(st, &aux, 48000);
  std::vector<float> r = l;
  pl::FxContext c;
  c.sr = 48000;
  for (size_t i = 0; i + 32 <= l.size(); i += 32) pl::fxProcess(*bank->unit[0], pl::FxBode, &st.params[static_cast<size_t>(pl::fxP(0, pl::X_P0))], &l[i], &r[i], 32, c, &aux, 0);
  return l;
}
double loudest(const std::vector<float>& x) {
  double m = 0;
  for (float v : x) m = std::isfinite(v) ? std::max(m, std::fabs(static_cast<double>(v))) : 1e99;
  return m;
}
void stays(const char* what, const std::vector<float>& x) {
  const double m = loudest(x);
  std::printf("%s: loudest %.3g\n", what, m);
  expect(m < 32, what);  // +30 dB
}
void scales(const char* what, const std::vector<float>& one, const std::vector<float>& two) {
  bool same = loudest(one) > 0.01;
  for (size_t i = 0; i < one.size(); ++i) same = same && two[i] == 2 * one[i];
  expect(same, what);
}
}  // namespace

int main() {
  using namespace pp;
  for (int model : {0, 1}) {
    const float m = static_cast<float>(model);
    std::printf("Tracer, %s model\n", model ? "Reference" : "Legacy");
    for (int type : {0, 1, 2}) {  // (each model reads its own choice of stereo type)
      const float t = static_cast<float>(type);
      stays("Tracer, feedback 112 %", tracer({{DlyModel, m}, {DlyType3, t}, {DlyMode, t}, {DlyFeedback, 1.12f}}, noise(1, 40)));
      stays("Tracer, feedback 125 %, short", tracer({{DlyModel, m}, {DlyType3, t}, {DlyMode, t}, {DlyFeedback, 1.25f}, {DlyTicks, 48}, {DlyTime, 3}}, noise(1, 20)));
    }
    stays("Tracer, feedback 93 % with diffusion and rate reduction",
          tracer({{DlyModel, m}, {DlyFeedback, 0.93f}, {DlyDiffusion, 0.46f}, {DlyDiffSpread, 0.41f}, {DlyTicks, 85}, {DlyRate3, 11200}, {DlyRateReduce, 11200}}, noise(1, 40)));
    stays("Tracer, feedback 112 % with resonance",
          tracer({{DlyModel, m}, {DlyFeedback, 1.12f}, {DlyResonance, 0.9f}, {DlyCutoff3, 10900}, {DlyCutoff, 10900}, {DlyFilterType, 1}}, bursts(40)));
    const Set ordinary = {{DlyModel, m}, {DlyFeedback, 0.6f}, {DlyTicks, 48}, {DlyTime, 3}};
    scales("Tracer: ordinary feedback passes untouched", tracer(ordinary, noise(0.125, 3)), tracer(ordinary, noise(0.25, 3)));
  }
  stays("Plasma shifter, feedback 90 %", shifter({{"kParamWet", 100}, {"kParamFeedback", 90}, {"kParamDelayBalance", -61}, {"kParamShift", 8.6}, {"kParamRange", 1.56}}, false, noise(1, 30)));
  stays("Plasma shifter, feedback 91 %", shifter({{"kParamWet", 100}, {"kParamFeedback", 91}, {"kParamDelayBalance", 96}, {"kParamShift", 25}}, false, noise(1, 60)));
  stays("Plasma shifter with blur", shifter({{"kParamWet", 100}, {"kParamFeedback", 95}, {"kParamDelayBalance", 94}, {"kParamShift", -23}, {"kParamBlur", 60}}, false, noise(1, 60)));
  stays("Plasma shifter, imported, with blur",
        shifter({{"kParamWet", 100}, {"kParamFeedback", 97.6}, {"kParamDelayBalance", -96}, {"kParamShift", -14}, {"kParamRange", 0.23}, {"kParamBlur", 93}}, true, noise(1, 90)));
  for (bool imported : {false, true}) {
    const Knobs ordinary = {{"kParamWet", 100}, {"kParamFeedback", 60}, {"kParamShift", 20}};
    scales("Plasma shifter: ordinary feedback passes untouched", shifter(ordinary, imported, noise(0.125, 3)), shifter(ordinary, imported, noise(0.25, 3)));
  }
  return finish();
}
