// Gridline - K-535: Membrane Pad's Reference engine read "Mid repeat" as trunc(3 x index), so 2x, 3x and 4x
// all restarted the middle band's envelope three times. It now restarts it once, twice and three times
// (index 1, 2, 3), the same count the Modal engine takes from the choice.
// Modal Shape: the free-bar ratio series started at (1/3)^2, so turning Shape down dragged the lowest mode
// down to a ninth of the fundamental (before the material curve), up to ~3.2 octaves below the pitch
// the editor shows. The series now starts at 1, like the membrane's: Shape changes the overtones only.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/models/drums.h"
#include "packs/models/drums_voice.h"

using namespace gl;
namespace dr = gl::packs::models::dr;

namespace {

constexpr double kSr = 44100;

// Energy of one strike over 1.5 s, Reference engine, the middle band's level following its envelope, Mid repeat = `repeat` (choice index).
double strikeEnergy(int repeat, std::vector<float>* outL = nullptr) {
  PluginState s = defaultPluginState("gl.membranepad");
  s.params[dr::PdEngine] = 1.f;
  s.params[dr::MdRetrig] = static_cast<float>(repeat);
  s.params[dr::MdMidLevel] = 0.5f;     // 0 dB at rest
  s.params[dr::MdMidLevelMod] = 1.f;   // +24 dB as the mid envelope falls: each restart dips it again
  s.params[dr::MdMidAttack] = 0.f;     // fastest mid envelope: it falls below 1% in ~10 ms, then restarts
  s.params[dr::MdMemDecay] = 0.9f;
  s.params[dr::MdHold] = 1.f;
  s.params[dr::MdMalletAmp] = 0.6f;
  s.params[dr::MdMalletNoise] = 1.f;
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(1.5 * kSr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  g->noteOn(1, 60, 1.f, 0);
  for (size_t pos = 0; pos < n; pos += 256) {
    const int k = static_cast<int>(std::min<size_t>(256, n - pos));
    g->process(s, aux, ctx, L.data() + pos, R.data() + pos, k);
  }
  double e = 0;
  bool finite = true;
  for (size_t i = 0; i < n; ++i) {
    finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]);
    e += static_cast<double>(L[i]) * L[i] + static_cast<double>(R[i]) * R[i];
  }
  expect(finite, "membrane pad ref: finite output");
  if (outL) *outL = L;
  return e;
}

// Goertzel magnitude of `x` at `hz`.
double tone(const std::vector<float>& x, double hz) {
  const double w = 2 * M_PI * hz / kSr, c = 2 * std::cos(w);
  double s1 = 0, s2 = 0;
  for (float v : x) {
    const double s0 = v + c * s1 - s2;
    s2 = s1, s1 = s0;
  }
  return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / static_cast<double>(x.size());
}

// One Modal strike with Shape `shape`; returns {level at the shown fundamental, strongest level below it}.
std::pair<double, double> modalLow(float shape) {
  PluginState s = defaultPluginState("gl.membranepad");
  s.params[dr::PdEngine] = 0.f;
  s.params[dr::MdShape] = shape;
  s.params[dr::MdMaterial] = 0.f;      // ratio^0.7: the stray mode lands at ~0.21 f0 (old code)
  s.params[dr::MdTension] = 1.f;       // no slack-membrane glide
  s.params[dr::MdLowFreq] = 0.f;
  s.params[dr::MdMemDecay] = 0.95f;
  s.params[dr::MdHold] = 1.f;
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(1.0 * kSr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  g->noteOn(1, 60, 1.f, 0);
  for (size_t pos = 0; pos < n; pos += 256) g->process(s, aux, ctx, L.data() + pos, R.data() + pos, static_cast<int>(std::min<size_t>(256, n - pos)));
  const double f0 = dr::mdFundamental(s.params.data());
  double below = 0;
  for (double hz = 8; hz < f0 * 0.8; hz *= 1.02) below = std::max(below, tone(L, hz));
  return {tone(L, f0), below};
}

}  // namespace

int main() {
  for (float shape : {1.f, 0.5f, 0.f}) {
    const auto [atF0, below] = modalLow(shape);
    std::printf("# modal shape %.1f: fundamental %.6f, strongest below %.6f\n", shape, atF0, below);
    expect(atF0 > 1e-4, "membrane pad modal: the shown fundamental sounds");
    expect(below < atF0 * 0.5, "membrane pad modal: no mode rings below the shown fundamental");
  }
  double e[4];
  for (int r = 0; r < 4; ++r) e[r] = strikeEnergy(r);
  std::printf("# mid repeat energy: off %.4f, 2x %.4f, 3x %.4f, 4x %.4f\n", e[0], e[1], e[2], e[3]);
  expect(e[0] > 1e-3, "membrane pad ref: a strike sounds");
  // Each restart pulls the middle band back to 0 dB from its +24 dB swell, so every extra repeat takes
  // energy away: off > 2x > 3x > 4x (by more than 1% each).
  expect(e[1] < e[0] * 0.99, "membrane pad ref: 2x repeats the middle band");
  expect(e[2] < e[1] * 0.99, "membrane pad ref: 3x repeats it more than 2x");
  expect(e[3] < e[2] * 0.99, "membrane pad ref: 4x repeats it more than 3x");
  return finish();
}
