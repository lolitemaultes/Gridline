// Gridline - K-538: Formula Mod's `in` (the input's peak envelope) fell by 0.9995 each sample, so it let go
// twice as fast at 88.2 kHz as at 44.1 kHz. It now falls at the same rate in time at every sample rate (as
// before at 44.1 kHz).
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/modulation/modulation.h"
#include "packs/modulation/modulation_dsp.h"
#include "packs/Packs.h"
using namespace gl;
namespace mod = gl::packs::modulation;

namespace {
// Seconds from the end of a full-scale burst until `in` (formula "in", no smoothing) reads below 0.5.
double halfTime(double sr) {
  PluginState st = defaultPluginState("gl.formulactl");
  st.data = "in";
  st.params[mod::FmSmooth] = 0.0f;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  std::unique_ptr<Effect> fx = createEffect(st.type);
  if (!fx) return -1;
  ProcessContext ctx;
  ctx.sampleRate = sr, ctx.tempo = 120, ctx.ppq = 96;
  const int n = 64;
  std::vector<float> L(n), R(n);
  long t = 0;
  for (int b = 0; b < static_cast<int>(0.1 * sr / n); ++b) {  // 0.1 s of a full-scale square
    for (int i = 0; i < n; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = (i & 8) ? 1.f : -1.f;
    fx->processAux(st, aux, ctx, L.data(), R.data(), n);
  }
  for (;; ++t) {
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    fx->processAux(st, aux, ctx, L.data(), R.data(), n);
    float o = 0;
    fx->controlOutputs(&o, 1);
    if (o < 0.5f) break;
    if (t > 100000) return -1;
  }
  return static_cast<double>((t + 1) * n) / sr;
}
}  // namespace

int main() {
  const double base = halfTime(44100.0);
  std::printf("# in falls to 0.5 after %.4f s at 44.1 kHz\n", base);
  expect(base > 0.02 && base < 0.04, "44.1 kHz: in halves in about 31 ms (0.9995 a sample)");
  for (double sr : {48000.0, 88200.0, 96000.0, 192000.0}) {
    const double t = halfTime(sr);
    char name[120];
    std::snprintf(name, sizeof name, "%.0f Hz: in halves in %.4f s, as at 44.1 kHz (%.4f s)", sr, t, base);
    expect(std::fabs(t - base) < 0.004, name);
  }
  return finish();
}
