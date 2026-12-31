// Gridline - K-535: Cloister (gl.hall) Reference's modulation depth is a share of each line's length; the lengths
// already follow the sample rate, so the depth must not grow with it (it was 2.2 times deeper at 96 kHz).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/spacefx/spacefx.h"

using namespace gl;
namespace sx = gl::packs::spacefx;

namespace {
// RMS width (Hz) of the tail's spectrum around 1 kHz: a 1 kHz tone into the reverb, the tail from 1 to 3 s.
double tailWidth(double sr, float depth) {
  PluginState s = defaultPluginState("gl.hall");
  s.params[static_cast<size_t>(sx::HvModel)] = 1;
  s.params[static_cast<size_t>(sx::HvModDepth)] = depth, s.params[static_cast<size_t>(sx::HvModFreq)] = 1;
  s.params[static_cast<size_t>(sx::HvDecay)] = 12, s.params[static_cast<size_t>(sx::HvWet)] = 0, s.params[static_cast<size_t>(sx::HvDry)] = -60;
  auto fx = packs::createEffect(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(sr * 3.0);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  for (size_t i = 0; i < static_cast<size_t>(sr * 0.5); ++i) L[i] = R[i] = static_cast<float>(0.2 * std::sin(2 * M_PI * 1000.0 * static_cast<double>(i) / sr));
  for (size_t i = 0; i < n; i += 256) fx->processAux(s, aux, ctx, L.data() + i, R.data() + i, static_cast<int>(std::min<size_t>(256, n - i)));
  const size_t a = static_cast<size_t>(sr * 1.0);
  double tot = 0, mom = 0;
  for (double f = 940; f <= 1060; f += 1) {
    double re = 0, im = 0;
    for (size_t i = a; i < n; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i - a) / static_cast<double>(n - a));
      re += w * L[i] * std::cos(2 * M_PI * f * static_cast<double>(i) / sr), im += w * L[i] * std::sin(2 * M_PI * f * static_cast<double>(i) / sr);
    }
    const double p = re * re + im * im;
    tot += p, mom += p * (f - 1000) * (f - 1000);
  }
  return std::sqrt(mom / std::max(1e-30, tot));
}
}  // namespace

int main() {
  // (depth 0.05, where the width still follows the depth: past about 0.3 the tail's spread saturates)
  const double w44 = tailWidth(44100, 0.05f), w96 = tailWidth(96000, 0.05f);
  std::printf("# K-535 Cloister Reference tail width at 1 kHz: 44.1 kHz %.2f Hz, 96 kHz %.2f Hz (ratio %.2f)\n", w44, w96, w96 / w44);
  expect(w96 / w44 < 1.35 && w96 / w44 > 0.75, "Cloister Reference: the modulation's pitch wobble is the same at 44.1 and 96 kHz");
  return finish();
}
