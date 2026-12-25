// Gridline - K-535: Sweep Kick's reference engine ended a voice at the end of the host block in which its
// level fell under the end threshold, so a short kick (amp decay <= 70) rendered differently with every
// block size. The voice now ends on its own sample clock: the same note is bit-identical in any block size.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "packs/models/drums.h"

using namespace gl;
namespace dr = gl::packs::models::dr;

namespace {

std::vector<float> render(const PluginState& s, int block) {
  auto g = createGenerator(s.type);
  ChannelAux aux;
  prepareChannelAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  const size_t n = 44100;
  std::vector<float> L(n, 0.f), R(n, 0.f);
  g->noteOn(1, 60, 1.f, 0);
  for (size_t p = 0; p < n; p += static_cast<size_t>(block))
    g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(static_cast<size_t>(block), n - p)));
  return L;
}

}  // namespace

int main() {
  for (float decay : {30.f, 50.f, 70.f}) {
    PluginState s = defaultPluginState("gl.sweepkick");
    s.params[dr::SkModel] = 1;
    s.params[dr::SkAmpDecay] = decay;
    const std::vector<float> a = render(s, 64), b = render(s, 256), c = render(s, 1000);
    size_t lastA = 0;
    for (size_t i = 0; i < a.size(); ++i)
      if (a[i] != 0.f) lastA = i;
    bool same = true, finite = true;
    size_t firstDiff = a.size();
    for (size_t i = 0; i < a.size(); ++i) {
      finite = finite && std::isfinite(a[i]);
      if (a[i] != b[i] || a[i] != c[i]) {
        same = false;
        firstDiff = std::min(firstDiff, i);
      }
    }
    std::printf("# amp decay %.0f: last sample %zu, first block-size difference at %zu\n", decay, lastA, firstDiff);
    expect(finite && lastA > 100, "sweep kick ref: the kick sounds");
    expect(same, "sweep kick ref: bit-identical with blocks of 64, 256 and 1000");
  }
  return finish();
}
