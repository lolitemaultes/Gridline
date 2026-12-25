// Gridline - K-535: Tercet (gl.synth) LFO -> Volume took the LFO amount twice (the LFO value already carries it,
// then the dip was scaled by it again), so the default 20 % gave a 0.4 dB wobble under a 0.9 dB drop. At 20 % the
// gain now dips between 1 and 0.8: about 1.9 dB from the loudest to the softest 10 ms of a held note.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/engine/Generators.h"
#include "../Check.h"

using namespace gl;

namespace {

constexpr double kSr = 48000;

// 10 ms RMS levels between 0.5 s and 2.5 s of a held C4.
std::vector<double> levels(float target, float amount) {
  PluginState s = defaultPluginState("gl.synth");
  s.params[pp::SynLfoTarget] = target;
  s.params[pp::SynLfoAmount] = amount;
  s.params[pp::SynLfoRate] = 2;
  auto g = createGenerator(s.type);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(2.5 * kSr);
  std::vector<float> L(n), R(n);
  g->noteOn(1, 60, 1.f, 0);
  for (size_t p = 0; p < n; p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
  const size_t w = static_cast<size_t>(0.01 * kSr);
  std::vector<double> out;
  for (size_t p = static_cast<size_t>(0.5 * kSr); p + w <= n; p += w) {
    double e = 0;
    for (size_t i = p; i < p + w; ++i) e += static_cast<double>(L[i]) * L[i];
    out.push_back(std::sqrt(e / static_cast<double>(w)));
  }
  return out;
}

// The LFO's own gain (the note with the LFO over the same note without, window by window): its loudest over its
// softest in dB. The note's own beating cancels out.
double wobbleDb(float amount) {
  const std::vector<double> a = levels(3, amount), b = levels(0, amount);
  double lo = 1e9, hi = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    const double r = a[i] / std::max(1e-12, b[i]);
    lo = std::min(lo, r), hi = std::max(hi, r);
  }
  return lo > 0 ? 20 * std::log10(hi / lo) : 999;
}

}  // namespace

int main() {
  const double at20 = wobbleDb(0.2f), at100 = wobbleDb(1.f), at0 = wobbleDb(0);
  std::printf("LFO -> Volume gain swing: at 20 %% %.2f dB, at 100 %% %.2f dB, at 0 %% %.2f dB\n", at20, at100, at0);
  const double law = -20 * std::log10(0.8);  // 1.94 dB
  expect(std::fabs(at20 - law) < 0.3, "LFO -> Volume at 20 %: the gain dips by 20 % (about 1.9 dB)");
  expect(at100 > 20, "LFO -> Volume at 100 %: the gain dips to nothing");
  expect(at0 < 0.05 && std::isfinite(at0), "LFO -> Volume at 0 %: steady and finite");
  return finish();
}
