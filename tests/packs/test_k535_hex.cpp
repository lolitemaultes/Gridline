// Gridline - K-535: Hex Synth (gl.hexsynth).
//   1. The step sequencer follows a single held key (it played from C: no chord found left the root at C).
//   2. With the filter off, the filter row dims only what has nothing to do: the envelope's pitch amount
//      and, while it is not 0, the envelope stages stay lit (they still bend the pitch).
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/synths/hex.h"
#include "../../src/packs/synths/hex_laws.h"
#include "../Check.h"

using namespace gl;
namespace hx = gl::packs::synths::hex;

namespace {
constexpr double kSr = 48000, kPi = 3.14159265358979323846;
double goertzel(const std::vector<float>& x, size_t a, size_t b, double hz) {
  const double w = 2 * kPi * hz / kSr, c = 2 * std::cos(w);
  double s1 = 0, s2 = 0;
  for (size_t i = a; i < b; ++i) {
    const double s0 = x[i] + c * s1 - s2;
    s2 = s1, s1 = s0;
  }
  return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / static_cast<double>(b - a);
}
// Level at the held key's fundamental and at C in the same octave, sequencer on (every step on the root).
void seqKey(int key, double& atKey, double& atC) {
  PluginState s = defaultPluginState("gl.hexsynth");
  s.params[static_cast<size_t>(hx::HxSeqPlay)] = 1;
  for (int i = 0; i < 64; ++i) s.params[static_cast<size_t>(hx::HxSeqStep + i)] = 0.53f;  // step value 0: the root
  expect(hx::law::seqStep(0.53) == 0, "step value 0.53 is the root");
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(kSr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  g->noteOn(1, key, 0.8f, 0);
  for (size_t p = 0; p < n; p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
  const auto hz = [](double note) { return 440.0 * std::exp2((note - 69) / 12.0); };
  atKey = goertzel(L, n / 4, n, hz(key));
  atC = goertzel(L, n / 4, n, hz(key - key % 12));
}
}  // namespace

int main() {
  for (int key : {64, 67}) {
    double k = 0, c = 0;
    seqKey(key, k, c);
    std::printf("sequencer, key %d held: level at the key %.5f, at C %.5f\n", key, k, c);
    expect(k > 4 * c && k > 1e-4, ("sequencer plays from the held key " + std::to_string(key)).c_str());
  }
  // the filter row's dimming
  const float noPitch = 0.5f, pitch = 0.75f;  // env → pitch 0 / +12 st
  expect(hx::law::transpose(noPitch) == 0 && hx::law::transpose(pitch) == 12, "env pitch values");
  using hx::filterKnobIdle;
  expect(filterKnobIdle(hx::FtOff, hx::HxCutoff, noPitch) && filterKnobIdle(hx::FtOff, hx::HxFltEnvAmt, pitch) && filterKnobIdle(hx::FtOff, hx::HxFltLfo1, pitch),
         "filter off: cutoff, env amount and LFO 1 are idle");
  expect(!filterKnobIdle(hx::FtOff, hx::HxEnvToPitch, noPitch), "filter off: Env pitch stays lit (it is a pitch control)");
  expect(!filterKnobIdle(hx::FtOff, hx::HxFltA, pitch) && !filterKnobIdle(hx::FtOff, hx::HxFltR, pitch),
         "filter off, env pitch on: the envelope stages stay lit");
  expect(filterKnobIdle(hx::FtOff, hx::HxFltA, noPitch) && filterKnobIdle(hx::FtOff, hx::HxFltS, noPitch), "filter off, env pitch 0: the envelope stages are idle");
  expect(!filterKnobIdle(hx::FtLow, hx::HxCutoff, noPitch) && !filterKnobIdle(hx::FtLow, hx::HxFltA, noPitch), "filter on: nothing is idle");
  return finish();
}
