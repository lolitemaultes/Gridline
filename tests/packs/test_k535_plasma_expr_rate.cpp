// K-535 (A1): Plasma's per-note expression (MPE pressure and timbre) sounds the same at every Quality.
// Plasma's voices run oversampled (High 2x, Ultra 4x), but the per-note response took its smoothing and its 1.5 kHz
// brightness shelf at the base sample rate: at 2x the shelf sat at 3 kHz and the smoothing ran twice as fast,
// at 4x at 6 kHz and four times as fast. Now both are set for the rate the voice runs at.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/plasma/plasma.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::plasma;

namespace {

constexpr int kSr = 44100;

// One held note; from 0.1 s, timbre `timbre` on it. Returns the mono output from 0.3 s to 0.8 s (settled).
std::vector<float> render(int quality, float timbre) {
  PluginState st = defaultPluginState("gl.plasma");
  st.params[static_cast<size_t>(G_Quality)] = static_cast<float>(quality);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  std::unique_ptr<Generator> g = createGenerator("gl.plasma");
  ExprSettings ex;  // the channel's Expression: timbre drives the generic brightness response (pressure the level)
  ex.timbre = ExprUse::Brightness;
  g->setExpression(ex);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> L(kSr, 0.f), R(kSr, 0.f);
  g->noteOn(1, 57, 0.7f, 0);
  for (int p = 0; p < kSr; p += 256) {
    if (p <= kSr / 10 && p + 256 > kSr / 10 && timbre != 0.5f) g->expr(1, ExprDim::Timbre, timbre, 0);
    g->process(st, aux, ctx, L.data() + p, R.data() + p, std::min(256, kSr - p));
  }
  std::vector<float> m;
  for (int i = static_cast<int>(0.3 * kSr); i < static_cast<int>(0.8 * kSr); ++i) m.push_back(0.5f * (L[static_cast<size_t>(i)] + R[static_cast<size_t>(i)]));
  return m;
}

double rms(const std::vector<float>& x) {
  double e = 0;
  for (float v : x) e += static_cast<double>(v) * v;
  return std::sqrt(e / static_cast<double>(std::max<size_t>(1, x.size())));
}

// Energy in a band, from a one-pole band-pass made of two one-poles (low corner `lo`, high corner `hi`).
double band(const std::vector<float>& x, double lo, double hi) {
  const double aH = std::exp(-2 * 3.14159265358979 * lo / kSr), aL = 1 - std::exp(-2 * 3.14159265358979 * hi / kSr);
  double hpPrevX = 0, hp = 0, lp = 0, e = 0;
  for (float v : x) {
    hp = aH * (hp + v - hpPrevX);
    hpPrevX = v;
    lp += (hp - lp) * aL;
    e += lp * lp;
  }
  return std::sqrt(e / static_cast<double>(std::max<size_t>(1, x.size())));
}

}  // namespace

int main() {
  // The brightness lift (timbre 1 against neutral) in the 600 Hz - 1.2 kHz band, at each Quality.
  double lift[3] = {0, 0, 0};
  for (int q = 0; q < 3; ++q) {
    const std::vector<float> n = render(q, 0.5f), b = render(q, 1.0f);
    const double bn = band(n, 600, 1200), bb = band(b, 600, 1200);
    lift[q] = bn > 0 ? 20 * std::log10(bb / bn) : 0;
    char name[160];
    std::snprintf(name, sizeof name, "Quality %d: the note sounds (rms %.4f) and timbre lifts the band by %.2f dB", q, rms(n), lift[q]);
    expect(rms(n) > 1e-3 && std::isfinite(lift[q]), name);
  }
  for (int q = 1; q < 3; ++q) {
    char name[200];
    std::snprintf(name, sizeof name, "Quality %d lifts the 600 Hz - 1.2 kHz band as Draft does (%.2f dB against %.2f dB, within 0.5 dB)", q, lift[q], lift[0]);
    expect(std::fabs(lift[q] - lift[0]) < 0.5, name);
  }
  return finish();
}
