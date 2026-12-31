// Gridline - K-535: Stereo Matrix's delay jumped to its new length when it moved, and from one side to the
// other when its sign changed: a step in the output (a click). A new delay now crossfades from the old tap over
// 5 ms; settled, the output is the one tap as before (a steady setting sounds the same, sample for sample).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/utility/utility.h"

using namespace gl;
namespace ut = gl::packs::utility;

namespace {

constexpr double kSr = 48000;

// Largest sample-to-sample step of either side for a 100 Hz sine (normal largest step 0.0065) when the delay
// goes from `from` to `to` ms after 20 blocks.
double maxStep(float from, float to) {
  PluginState st = defaultPluginState("gl.stereomatrix");
  st.params[ut::SmClassic] = 0;
  st.params[ut::SmDelay] = from;
  auto fx = createEffect("gl.stereomatrix");
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> L(256), R(256);
  double worst = 0, pl = 0, pr = 0;
  long t = 0;
  for (int b = 0; b < 60; ++b) {
    if (b == 20) st.params[ut::SmDelay] = to;
    for (int i = 0; i < 256; ++i, ++t) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.5f * static_cast<float>(std::sin(2 * M_PI * 100.0 * t / kSr));
    fx->process(st, ctx, L.data(), R.data(), 256);
    for (int i = 0; i < 256; ++i) {
      if (b >= 10) worst = std::max({worst, std::fabs(L[static_cast<size_t>(i)] - pl), std::fabs(R[static_cast<size_t>(i)] - pr)});
      pl = L[static_cast<size_t>(i)], pr = R[static_cast<size_t>(i)];
    }
  }
  return worst;
}

}  // namespace

int main() {
  // (7.3 ms: not a whole number of the sine's 10 ms periods, so a jump shows as a step)
  const double still = maxStep(7.3f, 7.3f), on = maxStep(0, 7.3f), cross = maxStep(7.3f, -7.3f);
  std::printf("# largest step: steady 7.3 ms %.4f, 0 -> 7.3 ms %.4f, +7.3 -> -7.3 ms %.4f\n", still, on, cross);
  expect(still < 0.007, "stereo matrix: a steady delay passes the sine as it is");
  expect(on < 0.03, "stereo matrix: the delay moves without a step");
  expect(cross < 0.03, "stereo matrix: the delay crosses sides without a step");
  return finish();
}
