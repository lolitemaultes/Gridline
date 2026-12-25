// Gridline - K-535: Utility's gain, pan, width, invert and swap jumped from one block to the next when they
// moved (automation, a drag): a step in the output, heard as a click. They now move over 5 ms; a setting that
// does not move sounds as before, sample for sample.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "engine/Effects.h"

using namespace gl;

namespace {

// Largest sample-to-sample step on either side when `change` is applied after 4 blocks of steady input
// (left 0.5, right 0.2: DC, so any step comes from the setting).
double maxStep(const std::function<void(PluginState&)>& change, PluginState base) {
  auto fx = createEffect("gl.utility");
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  std::vector<float> L(256), R(256);
  double prevL = 0, prevR = 0, worst = 0;
  bool first = true;
  for (int b = 0; b < 12; ++b) {
    if (b == 4) change(base);
    std::fill(L.begin(), L.end(), 0.5f), std::fill(R.begin(), R.end(), 0.2f);
    fx->process(base, ctx, L.data(), R.data(), 256);
    for (int i = 0; i < 256; ++i) {
      if (!first && b >= 2) worst = std::max({worst, std::fabs(L[static_cast<size_t>(i)] - prevL), std::fabs(R[static_cast<size_t>(i)] - prevR)});
      prevL = L[static_cast<size_t>(i)], prevR = R[static_cast<size_t>(i)], first = false;
    }
  }
  return worst;
}

}  // namespace

int main() {
  const PluginState base = defaultPluginState("gl.utility");
  struct Case {
    const char* name;
    std::function<void(PluginState&)> f;
  } cases[] = {
      {"gain 0 -> +12 dB", [](PluginState& s) { s.params[pp::UtlGain] = 12; }},
      {"pan centre -> full left", [](PluginState& s) { s.params[pp::UtlPan] = -1; }},
      {"width 1 -> 0", [](PluginState& s) { s.params[pp::UtlWidth] = 0; }},
      {"invert on", [](PluginState& s) { s.params[pp::UtlInvert] = 1; }},
      {"swap on", [](PluginState& s) { s.params[pp::UtlSwap] = 1; }},
  };
  for (const auto& c : cases) {
    const double w = maxStep(c.f, base);
    std::printf("# %s: largest step %.4f\n", c.name, w);
    expect(w < 0.05, (std::string("utility: ") + c.name + " moves without a step").c_str());
  }
  // Steady settings: no movement at all after the first block.
  const double still = maxStep([](PluginState&) {}, base);
  expect(still == 0.0, "utility: a setting that does not move gives a steady output");
  return finish();
}
