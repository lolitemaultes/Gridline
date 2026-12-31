// Gridline - K-535: Hardware Insert reports its round trip (Latency + Offset) to delay compensation whatever
// happens, but with no device, no return or in an offline render it passed the input on undelayed: the sound
// came out early by that much and the other tracks were shifted for nothing. The input it passes on now waits
// as long as it reports. (Latency 0 stays sample for sample.)
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "engine/Effects.h"

using namespace gl;

namespace {

// Where a unit impulse at sample 0 comes out (-1: nowhere in 512 samples).
int impulseAt(const PluginState& st, bool offline) {
  auto fx = createEffect("gl.hwinsert");
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  ctx.offline = offline;  // no device either way: deviceIn is null
  std::vector<float> L(512, 0.f), R(512, 0.f);
  L[0] = R[0] = 1.f;
  for (int p = 0; p < 512; p += 128) fx->process(st, ctx, L.data() + p, R.data() + p, 128);
  for (int i = 0; i < 512; ++i)
    if (L[static_cast<size_t>(i)] != 0.f) return i;
  return -1;
}

}  // namespace

int main() {
  PluginState st = defaultPluginState("gl.hwinsert");
  st.params[pp::HwLatency] = 100;
  auto fx = createEffect("gl.hwinsert");
  const int reported = fx->latencyFor(st, 48000);
  const int off = impulseAt(st, true), live = impulseAt(st, false);
  std::printf("# reported %d samples; the passed-on impulse comes out at %d (offline), %d (no device)\n", reported, off, live);
  expect(reported == 100, "hardware insert: reports the round trip");
  expect(off == reported, "hardware insert offline: the input passes on delayed as reported");
  expect(live == reported, "hardware insert without a device: the input passes on delayed as reported");
  st.params[pp::HwLatency] = 0;
  expect(impulseAt(st, true) == 0, "hardware insert at latency 0: sample for sample");
  return finish();
}
