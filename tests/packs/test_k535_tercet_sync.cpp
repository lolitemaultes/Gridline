// Gridline - K-535: Tercet's "Osc 2 to osc 1: Sync" restarted osc 2 at every cycle of osc 1 but then mixed
// only osc 1, so the synced oscillator was never heard and the mode changed nothing. It is now classic hard
// sync: osc 1 restarts osc 2 and both are heard at their own levels, so osc 2 alone repeats at osc 1's pitch.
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

constexpr double kSr = 44100;

// A held A2 (110 Hz) with osc 1 silent and osc 2 (a saw a fifth up) at 0.8; `mod` = the osc 2 -> osc 1 mode.
std::vector<float> render(float mod) {
  PluginState s = defaultPluginState("gl.synth");
  s.params[pp::SynModel] = 0;
  s.params[pp::SynOsc2Mod] = mod;
  s.params[pp::SynOsc1Level] = 0.f;
  s.params[pp::SynOsc2Level] = 0.8f;
  s.params[pp::SynOsc2Coarse] = 7.f;
  s.params[pp::SynOsc3Level] = 0.f;
  s.params[pp::SynLfoAmount] = 0.f;
  auto g = createGenerator(s.type);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(1.0 * kSr);
  std::vector<float> L(n), R(n);
  g->noteOn(1, 45, 1.f, 0);
  for (size_t p = 0; p < n; p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
  return L;
}

double rms(const std::vector<float>& x, size_t a, size_t b) {
  double e = 0;
  for (size_t i = a; i < b; ++i) e += static_cast<double>(x[i]) * x[i];
  return std::sqrt(e / static_cast<double>(b - a));
}

// Best normalized autocorrelation around osc 1's period (400.9 samples at 110 Hz).
double atOsc1Period(const std::vector<float>& x) {
  const size_t a = static_cast<size_t>(0.3 * kSr), len = 8192;
  double best = -1;
  for (size_t lag = 398; lag <= 404; ++lag) {
    double xy = 0, xx = 0, yy = 0;
    for (size_t i = a; i < a + len; ++i) xy += static_cast<double>(x[i]) * x[i + lag], xx += static_cast<double>(x[i]) * x[i], yy += static_cast<double>(x[i + lag]) * x[i + lag];
    best = std::max(best, xy / std::sqrt(std::max(1e-30, xx * yy)));
  }
  return best;
}

}  // namespace

int main() {
  const std::vector<float> sync = render(4), off = render(0);
  bool finite = true;
  for (float v : sync) finite = finite && std::isfinite(v);
  const double lvl = rms(sync, static_cast<size_t>(0.3 * kSr), static_cast<size_t>(0.9 * kSr));
  const double cSync = atOsc1Period(sync), cOff = atOsc1Period(off);
  std::printf("# sync: level %.4f, repeat at osc 1's period %.3f (unsynced osc 2: %.3f)\n", lvl, cSync, cOff);
  expect(finite, "tercet sync: finite");
  expect(lvl > 1e-3, "tercet sync: the synced osc 2 is heard");
  expect(cSync > 0.95, "tercet sync: osc 2 repeats at osc 1's pitch");
  expect(cOff < 0.8, "tercet sync: without sync, osc 2 runs at its own pitch");
  return finish();
}
