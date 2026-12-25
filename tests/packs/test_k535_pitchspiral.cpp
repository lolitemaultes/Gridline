// Gridline - K-535: Pitch Shifter's "Rising spiral" preset ran on the Hi-fi engine, whose delay feedback
// is never shifted again, so every echo came back at the same +7 semitones: it did not spiral. The preset
// now runs on the Music engine, where Post-shift feedback goes back through the shifter: each echo is a
// fifth above the one before.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/Packs.h"
#include "packs/spectral/spectral.h"

using namespace gl;

namespace {

constexpr double kSr = 48000;

// Strongest frequency (Goertzel scan, 100..2000 Hz, 1% steps) in [a, b).
double peakHz(const std::vector<float>& x, size_t a, size_t b) {
  double best = 0, bestHz = 0;
  for (double hz = 100; hz < 2000; hz *= 1.01) {
    const double w = 2 * M_PI * hz / kSr, c = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = a; i < b; ++i) {
      const double s0 = x[i] + c * s1 - s2;
      s2 = s1, s1 = s0;
    }
    const double m = s1 * s1 + s2 * s2 - c * s1 * s2;
    if (m > best) best = m, bestHz = hz;
  }
  return bestHz;
}

}  // namespace

int main() {
  PluginState st = defaultPluginState("gl.pitch");
  const PluginInfo* info = findPlugin("gl.pitch");
  bool found = false;
  for (const auto& p : info->presets)
    if (p.name == std::string("Rising spiral")) {
      for (const auto& [i, v] : p.values) st.params[static_cast<size_t>(i)] = v;
      found = true;
    }
  expect(found, "pitch spiral: the preset is there");
  auto fx = createEffect("gl.pitch");
  fx->prepareHost(st, kSr);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const size_t n = static_cast<size_t>(1.2 * kSr), burst = static_cast<size_t>(0.15 * kSr);
  std::vector<float> L(n, 0.f), R(n, 0.f);
  for (size_t i = 0; i < burst; ++i) L[i] = R[i] = 0.5f * static_cast<float>(std::sin(2 * M_PI * 220.0 * i / kSr));
  for (size_t pos = 0; pos < n; pos += 256) fx->processAux(st, aux, ctx, L.data() + pos, R.data() + pos, static_cast<int>(std::min<size_t>(256, n - pos)));
  bool finite = true;
  for (size_t i = 0; i < n; ++i) finite = finite && std::isfinite(L[i]);
  expect(finite, "pitch spiral: finite");
  // The pitch of every loud 50 ms window (above -40 dB): Hi-fi's echoes all sit at the first shift (330 Hz),
  // a spiral's climb a fifth per echo (330, ~490, ~730, ~1100 Hz).
  double lo = 1e9, hi = 0;
  for (size_t a = 0; a + 2400 <= n; a += 2400) {
    double e = 0;
    for (size_t i = a; i < a + 2400; ++i) e += static_cast<double>(L[i]) * L[i];
    if (10 * std::log10(e / 2400 + 1e-20) < -40) continue;
    const double hz = peakHz(L, a, a + 2400);
    lo = std::min(lo, hz), hi = std::max(hi, hz);
  }
  const double climb = hi > 0 && lo < 1e9 ? 12 * std::log2(hi / lo) : 0;
  std::printf("# loud windows from %.0f Hz up to %.0f Hz: %+.1f semitones\n", lo, hi, climb);
  expect(climb > 18.0, "pitch spiral: the echoes keep climbing (three fifths over the first second)");
  return finish();
}
