// Gridline - K-535: Peak Follower's outputs froze after switching the engine from Reference back to Legacy:
// the Reference flag was set when it ran and never cleared, so the outputs kept returning the last Reference
// values. The Legacy engine now owns the outputs again as soon as it runs.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace md = gl::packs::modulation;

namespace {

void run(Effect& fx, const PluginState& st, int blocks) {
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  ctx.ppq = 96;
  ctx.playing = true;
  std::vector<float> L(256), R(256);
  for (int b = 0; b < blocks; ++b) {
    for (int i = 0; i < 256; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * static_cast<float>(std::sin(0.05 * i));
    ctx.tick = b * 256 / 48000.0 * 2.0 * ctx.ppq;
    fx.process(st, ctx, L.data(), R.data(), 256);
  }
}

}  // namespace

int main() {
  PluginState st = defaultPluginState("gl.peakctl");
  auto fx = createEffect("gl.peakctl");
  expect(fx != nullptr, "peak follower: created");
  if (!fx) return finish();
  // Reference: a base of half scale, no peak or LFO amount.
  st.params[md::PkModel] = 1;
  st.params[md::PkRBase] = 32768, st.params[md::PkRAmount] = 0, st.params[md::LfRBase] = 0, st.params[md::LfRAmount] = 0;
  run(*fx, st, 100);
  float ref[3] = {}, leg[3] = {};
  fx->controlOutputs(ref, 3);
  // Back to Legacy: a base of a quarter, no amount (the Peak output is exactly 0.25 once the ramp settles).
  st.params[md::PkModel] = 0;
  st.params[md::PkBase] = 0.25f, st.params[md::PkAmount] = 0, st.params[md::LfBase] = 0, st.params[md::LfAmount] = 0;
  run(*fx, st, 100);
  fx->controlOutputs(leg, 3);
  std::printf("# reference outputs %.3f %.3f %.3f, then legacy %.3f %.3f %.3f\n", ref[0], ref[1], ref[2], leg[0], leg[1], leg[2]);
  expect(std::fabs(ref[1] - 0.5f) < 0.01f, "peak follower: the reference engine drives the outputs");
  expect(std::fabs(leg[1] - 0.25f) < 0.01f, "peak follower: after switching back, the legacy engine drives the outputs");
  return finish();
}
