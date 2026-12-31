// Gridline - K-535: Step Bass's attack click fell by 0.7 every sample, so it lasted half as long at 96 kHz as at
// 44.1 kHz. Its fall is now set in time: the click (the note with Clicks on less the same note without) keeps
// its length, measured as the energy-weighted mean time of the difference, at both rates.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/strings.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::models::strs;

namespace {

std::vector<float> render(const PluginState& st, double sr, int total) {
  std::vector<float> L(static_cast<size_t>(total), 0.f), R(static_cast<size_t>(total), 0.f);
  auto g = packs::createGenerator(st.type);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = sr;
  ctx.tempo = 120;
  for (int pos = 0; pos < total; pos += 64) {
    const int n = std::min(64, total - pos);
    if (pos == 0) g->noteOn(1, 36, 0.8f, 0);
    ctx.tick = pos;
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  return L;
}

// The click's mean time in milliseconds (energy-weighted over the first 5 ms of the difference).
double clickMs(double sr) {
  PluginState on = defaultPluginState("gl.stepbass"), off = on;
  on.params[SbClicks] = 1;
  off.params[SbClicks] = 0;
  const int n = static_cast<int>(sr * 0.005);
  const std::vector<float> a = render(on, sr, n), b = render(off, sr, n);
  double e = 0, te = 0;
  for (int i = 0; i < n; ++i) {
    const double d = static_cast<double>(a[static_cast<size_t>(i)]) - b[static_cast<size_t>(i)], d2 = d * d;
    e += d2, te += d2 * i / sr;
  }
  return e > 0 ? 1000.0 * te / e : -1.0;
}

}  // namespace

int main() {
  const double t44 = clickMs(44100), t96 = clickMs(96000);
  std::printf("Step Bass click mean time: %.4f ms at 44.1 kHz, %.4f ms at 96 kHz\n", t44, t96);
  expect(t44 > 0 && t96 > 0, "the click is heard at both rates");
  expect(t96 > 0.8 * t44 && t96 < 1.25 * t44, "the click lasts as long at 96 kHz as at 44.1 kHz");
  return finish();
}
