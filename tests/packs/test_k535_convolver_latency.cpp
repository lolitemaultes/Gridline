// Gridline - K-535 triage item 4 (handoff/help/K535_ISSUES_TRIAGE.md): the Convolver's Reported latency is reported
// to the engine for delay compensation (latencyFor), and the dry path is delayed by it inside the effect, so after
// compensation the dry sound stays in time and the wet sound comes that many samples earlier (it trims a response's
// leading silence). At 0 (the default) nothing changes.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/spacefx/spacefx.h"

using namespace gl;
namespace sf = gl::packs::spacefx;

namespace {
// an impulse through the effect with only its dry path open; the sample index where it comes out
int dryImpulse(const PluginState& s) {
  auto fx = packs::createEffect(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  std::vector<float> L(48000, 0.f), R(48000, 0.f);
  L[0] = R[0] = 1.f;
  for (int i = 0; i < 48000; i += 256) fx->processAux(s, aux, ctx, L.data() + i, R.data() + i, std::min(256, 48000 - i));
  for (int i = 0; i < 48000; ++i)
    if (std::fabs(L[i]) > 0.5f) return i;
  return -1;
}
}  // namespace

int main() {
  PluginState s = defaultPluginState("gl.convolver");
  s.params[sf::CvDry] = 1, s.params[sf::CvWet] = 0;
  auto fx = packs::createEffect("gl.convolver");
  expect(fx && fx->latencyFor(s, 48000) == 0, "Reported latency 0: the convolver reports none");
  const int at0 = dryImpulse(s);
  PluginState l = s;
  l.params[sf::CvLatency] = 512;
  expect(fx && fx->latencyFor(l, 48000) == 512, "Reported latency 512: the convolver reports 512 samples");
  const int at512 = dryImpulse(l);
  std::printf("dry impulse at %d (latency 0), %d (latency 512)\n", at0, at512);
  expect(at0 == 0, "at 0 the dry path is not delayed");
  expect(at512 == 512, "the dry path is delayed by the reported latency (in time after compensation)");
  return finish();
}
