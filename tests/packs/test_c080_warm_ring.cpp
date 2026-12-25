// Gridline - 0.8.0: Warm Trio's ring modulation keeps the plain tones of a Sine turned towards sine^4.
//   The Sine shape is s(x) = (1 - m) sin x + m sin^4 x with m = (floor(96 w) + 4) / 96 from the width w, and
//   sin^4 x = 3/8 - cos(2x)/2 + cos(4x)/8: it stands off zero by d = 3m/8. Ring 1x2 multiplies two of them, so each
//   plain tone comes through d times beside the sum and difference tones. Against the sum tone, whose amplitude is
//   (1 - m)^2 / 2, a plain tone's is d (1 - m), so their ratio is 0.75 m / (1 - m), whatever the levels are.
//   K-481 took d off the wave itself, and with it both plain tones (0.7.9's songs lost them); the output's 5 Hz
//   blocker alone keeps the sound free of an offset (test_k481_warm_dc).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/synths/dco.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::synths::dco;

namespace {

constexpr double kSr = 48000, kPi2 = 6.283185307179586;

// The amplitude of the tone at `hz` in x[from ..] (Hann window, so the other tones do not leak in).
double toneAt(const std::vector<float>& x, size_t from, double hz) {
  double re = 0, im = 0, sum = 0;
  const size_t n = x.size() - from;
  for (size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * std::cos(kPi2 * static_cast<double>(i) / static_cast<double>(n)), t = static_cast<double>(i) / kSr;
    re += w * static_cast<double>(x[from + i]) * std::cos(kPi2 * hz * t), im += w * static_cast<double>(x[from + i]) * std::sin(kPi2 * hz * t), sum += w;
  }
  return 2.0 * std::hypot(re, im) / sum;
}

std::vector<float> held(const PluginState& st, double pitch) {
  auto g = packs::createGenerator(st.type);
  std::vector<float> L(static_cast<size_t>(2 * kSr), 0.f), R(L.size(), 0.f);
  if (!g) return L;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120;
  constexpr int kBlock = 256;
  for (size_t at = 0; at + kBlock <= L.size(); at += kBlock) {
    if (at == 0) g->noteOn(1, pitch, 0.8f, 0);
    g->process(st, aux, ctx, L.data() + at, R.data() + at, kBlock);
  }
  return L;
}

}  // namespace

int main() {
  for (const float width : {0.5f, 0.25f}) {
    PluginState st = defaultPluginState("gl.warmsynth");
    auto set = [&](int i, float v) { st.params[static_cast<size_t>(i)] = v; };
    set(WmOsc1Shape, WsSine), set(WmOsc1Shape + 1, WsSine), set(WmOsc1Pw, width), set(WmOsc2Pw, width);
    set(WmOsc2On, 1), set(WmOsc2Coarse, 7), set(WmRing, 1), set(WmAmpS, 1);
    const double m = (std::floor(static_cast<double>(width) * 96.0) + 4.0) / 96.0, want = 0.75 * m / (1.0 - m);
    const double f1 = 440.0, f2 = 440.0 * std::exp2((7.0 - 0.04) / 12.0);  // oscillator 2 sits 4 cents low
    const std::vector<float> x = held(st, 69);
    const size_t from = static_cast<size_t>(kSr);  // past the attack: a steady note
    const double sum = toneAt(x, from, f1 + f2), a = toneAt(x, from, f1) / sum, b = toneAt(x, from, f2) / sum;
    std::printf("# width %.2f: sum tone %.5f, plain tones %.4f and %.4f of it, worked out %.4f\n", static_cast<double>(width), sum, a, b, want);
    const std::string w = "Ring 1x2, two Sines at width " + std::to_string(static_cast<int>(width * 100)) + " %: ";
    expect(sum > 0.001, (w + "the sum tone sounds").c_str());
    expect(std::fabs(a / want - 1.0) < 0.02, (w + "oscillator 1's own tone is as loud as the wave says").c_str());
    expect(std::fabs(b / want - 1.0) < 0.02, (w + "oscillator 2's own tone is as loud as the wave says").c_str());
  }
  return finish();
}
