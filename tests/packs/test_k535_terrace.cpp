// Gridline - K-535: Terrace's follower set to "Band 4" while the effect runs 3 bands heard nothing (the band
// does not exist, so the follower read 0 and every route from it stood still). It now hears the top band, the
// one that covers Band 4's range in 3-band mode, and reads exactly what "High" reads.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/terrace/terrace.h"

using namespace gl;
namespace tr = gl::packs::terrace;

namespace {

constexpr double kSr = 48000;

// The follower's reading after half a second of a 10 kHz sine at half scale.
float follower(int bandsChoice, int source) {
  PluginState st = defaultPluginState(tr::kType);
  st.params[tr::TrBands] = static_cast<float>(bandsChoice);
  st.params[tr::TrFolSource] = static_cast<float>(source);
  auto fx = createEffect(tr::kType);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.playing = false;
  std::vector<float> L(256), R(256);
  long t = 0;
  for (int blk = 0; blk < 94; ++blk) {
    for (int i = 0; i < 256; ++i, ++t) L[i] = R[i] = 0.5f * static_cast<float>(std::sin(2 * M_PI * 10000.0 * t / kSr));
    fx->process(st, ctx, L.data(), R.data(), 256);
  }
  tr::Live live;
  expect(tr::liveView(fx.get(), live), "the live view reads");
  return live.follower;
}

}  // namespace

int main() {
  const float b4of3 = follower(0, 4), high3 = follower(0, 3), b4of4 = follower(1, 4), in3 = follower(0, 0);
  std::printf("follower: 3 bands, Band 4 %.4f; 3 bands, High %.4f; 4 bands, Band 4 %.4f; 3 bands, Input %.4f\n", b4of3, high3,
              b4of4, in3);
  expect(high3 > 0.1f, "3 bands: the follower on High hears a 10 kHz tone");
  expect(b4of3 > 0.1f, "3 bands: the follower on Band 4 is not silent");
  expect(std::fabs(b4of3 - high3) < 1e-6f, "3 bands: Band 4 hears the top band, as High does");
  expect(b4of4 > 0.1f, "4 bands: Band 4 still hears its own band");
  return finish();
}
