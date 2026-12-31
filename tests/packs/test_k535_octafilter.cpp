// Gridline - K-535: Octafilter's Low control on the gain filters (shelves, peak) and the ladder: a default unit
// switched to a shelf or peak must not jump in level.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/creative/creative.h"

using namespace gl;
using namespace gl::packs::creative;

namespace {
// The largest gain (dB) of `s` over sines from 40 Hz to 16 kHz.
double maxGainDb(const PluginState& s, double* atHz = nullptr) {
  const double sr = 44100;
  double best = -200;
  for (double hz = 40; hz < 16000; hz *= std::pow(2.0, 1.0 / 6.0)) {
    auto fx = packs::createEffect(s.type);
    ChannelAux aux;
    packs::prepareAux(s, aux);
    ProcessContext ctx;
    ctx.sampleRate = sr;
    ctx.tempo = 120;
    const int n = 16384;
    std::vector<float> L(n), R(n);
    for (int i = 0; i < n; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = static_cast<float>(0.01 * std::sin(2 * M_PI * hz * i / sr));
    for (int i = 0; i < n; i += 256) fx->processAux(s, aux, ctx, L.data() + i, R.data() + i, std::min(256, n - i));
    double pk = 0;
    for (int i = n / 2; i < n; ++i) pk = std::max(pk, static_cast<double>(std::fabs(L[static_cast<size_t>(i)])));
    const double db = 20 * std::log10(std::max(1e-12, pk / 0.01));
    if (db > best) best = db, atHz ? *atHz = hz : 0;
  }
  return best;
}
}  // namespace

int main() {
  for (int model : {0, 1}) {
    PluginState s = defaultPluginState("gl.octafilter");
    s.params[static_cast<size_t>(OfModel)] = static_cast<float>(model);
    const double base = maxGainDb(s);
    for (int type : {FtPeak, FtLowShelf, FtHighShelf, FtLadder}) {
      PluginState t = s;
      t.params[static_cast<size_t>(unitParam(0, UType))] = static_cast<float>(type);
      double at = 0;
      const double g = maxGainDb(t, &at);
      std::printf("# model %d type %d: max gain %.1f dB at %.0f Hz (default type %.1f dB)\n", model, type, g, at, base);
    }
  }
  // Low's modulation applies to the gain filters (it scales the knob as in the Legacy engine): a constant 0.5 envelope
  // on unit 1's Low takes a peak at Low 1 (+36 dB) to 0.5 (0 dB). The Reference engine read the knob alone.
  for (int model : {0, 1}) {
    PluginState s = defaultPluginState("gl.octafilter");
    s.params[static_cast<size_t>(OfModel)] = static_cast<float>(model);
    s.params[static_cast<size_t>(unitParam(0, UType))] = static_cast<float>(FtPeak);
    s.data = "OF1\nE 0 " + std::to_string(TLow) + " 0 -1 -1|0,0.5,0,0 64,0.5,0,0\n";
    const double g = maxGainDb(s);
    std::printf("# model %d: peak with Low 1 modulated by 0.5: max gain %.1f dB\n", model, g);
    expect(g < 8.0, model ? "Octafilter Reference: Low's modulation sets the peak's gain (it used the knob alone)"
                          : "Octafilter Legacy: Low's modulation sets the peak's gain");
  }
  return finish();
}
