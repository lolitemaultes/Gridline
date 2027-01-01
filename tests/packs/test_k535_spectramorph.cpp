// Gridline - K-535: Spectra Morph's morph motion position was rate x (time since the instance started), so a
// rate change jumped the position by (change x elapsed time): 0.05 Hz more after 50 s moved it half a cycle.
// The position now carries on from where it is when the rate changes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/models/metal.h"
#include "packs/models/metal_rt.h"

using namespace gl;
namespace mt = gl::packs::models::metal;

namespace {

constexpr double kSr = 48000;

double circDist(double a, double b) {
  double d = std::fabs(a - b);
  d -= std::floor(d);
  return std::min(d, 1.0 - d);
}

}  // namespace

int main() {
  PluginState s = defaultPluginState("gl.spectramorph");
  s.params[mt::SmMorphMode] = 1.f;  // circle
  s.params[mt::SmMorphRate] = 1.0f;
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> L(256), R(256);
  const int blocks = static_cast<int>(50.0 * kSr / 256);  // 50 s
  bool finite = true;
  for (int b = 0; b < blocks; ++b) {
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), 256);
  }
  float before = 0, after = 0, steady = 0;
  expect(mt::spectraMorphPhase(g.get(), before), "spectra morph: the motion phase reads");
  // One more block at the same rate: it moves by rate x block.
  g->process(s, aux, ctx, L.data(), R.data(), 256);
  mt::spectraMorphPhase(g.get(), steady);
  // Then the rate goes up by 5% (old code: 2.5 cycles off after 50 s): the next block moves by the new rate x block, nothing more.
  s.params[mt::SmMorphRate] = 1.05f;
  g->process(s, aux, ctx, L.data(), R.data(), 256);
  mt::spectraMorphPhase(g.get(), after);
  for (float v : L) finite = finite && std::isfinite(v);
  const double step = 256.0 / kSr;
  const double dSteady = circDist(steady, before + 1.0 * step), dAfter = circDist(after, steady + 1.05 * step);
  std::printf("# phase %.4f -> %.4f (same rate, off by %.5f) -> %.4f (rate +5%%, off by %.5f cycles)\n", before, steady, dSteady, after, dAfter);
  expect(finite, "spectra morph: finite output");
  expect(dSteady < 1e-3, "spectra morph: the motion advances with the rate");
  expect(dAfter < 1e-3, "spectra morph: a rate change does not jump the motion");
  return finish();
}
