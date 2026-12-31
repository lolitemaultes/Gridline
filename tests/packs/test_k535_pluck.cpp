// Gridline - K-535: Pluck's damping read its neighbour one slot past the loop (the loop wraps at its length,
// the buffer is a slot or two longer), a slot written only at the pluck: it fed a constant into the string,
// which never fully died, and with Gate off the voice never ended (it only went when stolen). The neighbour
// now wraps with the loop; the strings die away and the voices end.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/engine/Generators.h"
#include "../Check.h"

using namespace gl;

int main() {
  constexpr double kSr = 44100;
  for (double note : {57.3, 64.0, 71.7}) {  // loop lengths with and without a fraction
    PluginState s = defaultPluginState("gl.pluck");
    s.params[pp::PlkDamping] = 0.6f;
    s.params[pp::PlkDecay] = 1.0f;
    s.params[pp::PlkGate] = 0;  // the note rings out by itself
    auto g = createGenerator(s.type);
    ChannelAux aux;
    ProcessContext ctx;
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
    std::vector<float> L(256), R(256);
    g->noteOn(1, note, 1.f, 0);
    double early = 0, late = 0;
    int endedAt = -1;
    bool finite = true;
    for (int b = 0; b < static_cast<int>(20.0 * kSr / 256); ++b) {
      std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
      g->process(s, aux, ctx, L.data(), R.data(), 256);
      for (int i = 0; i < 256; ++i) {
        finite = finite && std::isfinite(L[static_cast<size_t>(i)]);
        const double a = std::fabs(L[static_cast<size_t>(i)]);
        if (b * 256 < 0.2 * kSr) early = std::max(early, a);
        else if (b * 256 > 12.0 * kSr) late = std::max(late, a);
      }
      if (endedAt < 0 && !g->active()) endedAt = b * 256;
    }
    std::printf("# note %.1f: peak %.4f, after 12 s %.7f, voice ended at %.2f s\n", note, early, late, endedAt < 0 ? -1.0 : endedAt / kSr);
    expect(finite, "pluck: finite");
    expect(early > 1e-3, "pluck: the string sounds");
    expect(late < early * 1e-4, "pluck: the damped string dies away (below -80 dB after 12 s)");
    expect(endedAt >= 0, "pluck: with Gate off, the voice ends by itself");
  }
  return finish();
}
