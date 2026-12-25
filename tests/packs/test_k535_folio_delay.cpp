// Gridline - K-535: Folio's program delay ran in a 65536-sample line, so one beat no longer fit below ~44 BPM
// at 48 kHz (~88 BPM at 96 kHz): the echo came early (at 1.37 s instead of 2 s at 30 BPM) while the editor
// showed the full time. The line now holds one beat down to Gridline's slowest tempo (10 BPM).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/samplers/dwave.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::samplers::dw;

namespace {

// Time (s) of the loudest 10 ms window after `fromSec`, for a short note at 0 through "Tom Pluck"'s delay.
double echoAt(double tempo, double sr, double fromSec, bool& finite) {
  PluginState st = defaultPluginState("gl.waveprogram");
  const PluginInfo* info = findPlugin("gl.waveprogram");
  bool found = false;
  for (const auto& p : info->presets)
    if (p.name == std::string("Tom Pluck")) {
      for (const auto& [i, v] : p.values) st.params[static_cast<size_t>(i)] = v;
      if (!p.data.empty()) st.data = p.data;
      found = true;
    }
  expect(found, "folio delay: the Tom Pluck preset is there");
  st.params[DwDelayTime] = 1.f;  // one beat
  st.params[DwDelayFb] = 0.f;    // a single echo
  auto g = packs::createGenerator(st.type);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  g->prepareHost(st, sr);
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = tempo;
  const int total = static_cast<int>(3.0 * sr), win = static_cast<int>(0.01 * sr);
  std::vector<float> L(static_cast<size_t>(total)), R(static_cast<size_t>(total));
  g->noteOn(1, 72, 0.9f, 0);
  for (int pos = 0; pos < total; pos += 256) {
    const int n = std::min(256, total - pos);
    if (pos <= static_cast<int>(0.05 * sr) && static_cast<int>(0.05 * sr) < pos + n) g->noteOff(1, static_cast<int>(0.05 * sr) - pos);
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  finite = true;
  for (int i = 0; i < total; ++i) finite = finite && std::isfinite(L[static_cast<size_t>(i)]) && std::isfinite(R[static_cast<size_t>(i)]);
  double best = -1, bestAt = 0;
  for (int w = static_cast<int>(fromSec * sr); w + win <= total; w += win / 2) {
    double e = 0;
    for (int i = w; i < w + win; ++i) e += static_cast<double>(L[static_cast<size_t>(i)]) * L[static_cast<size_t>(i)] + static_cast<double>(R[static_cast<size_t>(i)]) * R[static_cast<size_t>(i)];
    if (e > best) best = e, bestAt = w / sr;
  }
  return bestAt;
}

}  // namespace

int main() {
  bool finite = false;
  const double at120 = echoAt(120, 48000, 0.2, finite);
  expect(finite, "folio delay: finite at 120 BPM");
  const double at30 = echoAt(30, 48000, 1.0, finite);
  expect(finite, "folio delay: finite at 30 BPM");
  const double at30hi = echoAt(30, 96000, 1.0, finite);
  expect(finite, "folio delay: finite at 30 BPM, 96 kHz");
  std::printf("# one-beat echo: 120 BPM %.3f s, 30 BPM %.3f s (48 kHz), %.3f s (96 kHz)\n", at120, at30, at30hi);
  expect(std::fabs(at120 - 0.5) < 0.04, "folio delay: one beat at 120 BPM echoes at 0.5 s");
  expect(std::fabs(at30 - 2.0) < 0.04, "folio delay: one beat at 30 BPM echoes at 2 s (48 kHz)");
  expect(std::fabs(at30hi - 2.0) < 0.04, "folio delay: one beat at 30 BPM echoes at 2 s (96 kHz)");
  return finish();
}
