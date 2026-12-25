// Gridline - K-535: Analog Synth's Ring modulation with its source oscillator switched off multiplied the
// oscillator by (1 - depth) + depth x 0 (the off source reads 0), so it turned the oscillator down (silent at
// full depth) instead of leaving it alone. With the source off, Ring now does nothing, as Sync already did.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/synths/synths.h"

using namespace gl;
namespace sy = gl::packs::synths;

namespace {

std::vector<float> render(const PluginState& s) {
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  std::vector<float> L(22050), R(22050);
  g->noteOn(1, 60, 1.f, 0);
  for (size_t p = 0; p < L.size(); p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, L.size() - p)));
  return L;
}
double rms(const std::vector<float>& x) {
  double e = 0;
  for (size_t i = 4410; i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
  return std::sqrt(e / static_cast<double>(x.size() - 4410));
}

}  // namespace

int main() {
  // Osc 1 alone (2 and 3 off); osc 1's ring source is osc 3 ((k + 2) % 3).
  PluginState plain = defaultPluginState("gl.analog");
  for (int k = 0; k < 3; ++k) plain.params[static_cast<size_t>(sy::anOsc(k, sy::OscOn))] = k == 0 ? 1.f : 0.f;
  PluginState ring = plain;
  ring.params[static_cast<size_t>(sy::anOsc(0, sy::OscMod))] = sy::ModRing;
  ring.params[static_cast<size_t>(sy::anOsc(0, sy::OscModAmt))] = 1.f;
  const std::vector<float> a = render(plain), b = render(ring);
  const double ra = rms(a), rb = rms(b);
  bool same = true;
  for (size_t i = 0; i < a.size(); ++i) same = same && a[i] == b[i];
  std::printf("# osc 1 alone: rms %.4f; with Ring at full depth from the switched-off osc 3: rms %.4f\n", ra, rb);
  expect(ra > 1e-3, "analog: osc 1 sounds");
  expect(same, "analog: Ring from a switched-off oscillator leaves osc 1 as it is");
  return finish();
}
