// Gridline - K-535: Mini Interval's grains read about half a grain back (1 + G/2 samples), but its dry path was
// not delayed and no latency was reported: at Mix below 100 % dry and wet were out of line and combed (at 0 st
// with no jitter, a plain comb). The dry path now waits as long and the latency is reported: at 0 st the output
// is the input, delayed by exactly the reported latency, at any Mix.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/mini/mini.h"

using namespace gl;
namespace mn = gl::packs::mini;

int main() {
  const double sr = 48000;
  PluginState st = defaultPluginState("gl.miniinterval");
  st.params[mn::interval::Pitch] = 0, st.params[mn::interval::Fine] = 0, st.params[mn::interval::Jitter] = 0;
  st.params[mn::interval::Grain] = 40;  // G = 1920 samples: the grains sit 1 + G/2 = 961 samples back
  st.params[mn::interval::Mix] = 0.5f;
  auto fx = createEffect("gl.miniinterval");
  const int lat = fx->latencyFor(st, sr);
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = 120;
  const size_t n = 48000;
  std::vector<float> in(n), L(n), R(n);
  uint32_t seed = 7;
  for (size_t i = 0; i < n; ++i) {
    seed = seed * 1664525u + 1013904223u;
    in[i] = static_cast<float>(seed >> 8) / 16777216.0f - 0.5f;
  }
  L = in, R = in;
  for (size_t p = 0; p < n; p += 256) fx->process(st, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
  // After 0.2 s (the mix settled): the output against the input `lat` samples back.
  double err = 0, ein = 0, eout = 0;
  for (size_t i = 9600; i < n; ++i) {
    const double ref = in[i - static_cast<size_t>(std::max(0, lat))];
    err += (L[i] - ref) * (L[i] - ref), ein += ref * ref, eout += static_cast<double>(L[i]) * L[i];
  }
  const double levelDb = 10 * std::log10(eout / ein), errDb = 10 * std::log10(err / ein + 1e-30);
  std::printf("# reported latency %d samples; at Mix 50 the output is %.2f dB vs the input, %.1f dB away from it delayed by the latency\n", lat, levelDb,
              errDb);
  expect(lat == 961, "interval: reports the grains' read-back (1 + G/2) as latency");
  expect(std::fabs(levelDb) < 0.1, "interval at 0 st, Mix 50: no comb (the level is the input's)");
  expect(errDb < -60, "interval at 0 st: the output is the input, delayed by the reported latency");
  return finish();
}
