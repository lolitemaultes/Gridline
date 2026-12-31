// Gridline - K-535: Ensemble kept old audio in lines that stopped running: going from 4 back to 8 lines
// (Legacy) replayed what lines 4-7 held from their last run, and switching the engine back replayed that
// engine's lines from before the switch. Lines that start running again, and the engine switched to, now
// start empty.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "packs/spacefx/spacefx.h"

using namespace gl;
namespace sf = gl::packs::spacefx;

namespace {

// Peak of the output over `blocks` blocks of noise (loud) or silence.
float run(Effect& fx, const PluginState& st, int blocks, bool noise, uint32_t& seed) {
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  std::vector<float> L(256), R(256);
  float peak = 0;
  for (int b = 0; b < blocks; ++b) {
    for (int i = 0; i < 256; ++i) {
      seed = seed * 1664525u + 1013904223u;
      L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = noise ? (static_cast<float>(seed >> 8) / 16777216.0f - 0.5f) : 0.f;
    }
    fx.process(st, ctx, L.data(), R.data(), 256);
    for (int i = 0; i < 256; ++i) peak = std::max({peak, std::fabs(L[static_cast<size_t>(i)]), std::fabs(R[static_cast<size_t>(i)])});
  }
  return peak;
}

}  // namespace

int main() {
  uint32_t seed = 1;
  {  // Legacy: 8 lines with noise, 4 lines until they are quiet, then 8 again, still silent in.
    PluginState st = defaultPluginState("gl.ensemble");
    st.params[sf::EnModel] = 0, st.params[sf::EnFeedback] = 0, st.params[sf::EnLines] = 1;
    auto fx = createEffect("gl.ensemble");
    const float loud = run(*fx, st, 100, true, seed);
    st.params[sf::EnLines] = 0;
    run(*fx, st, 100, false, seed);
    st.params[sf::EnLines] = 1;
    const float back = run(*fx, st, 40, false, seed);
    std::printf("# legacy 8 -> 4 -> 8 lines: noise peak %.3f, silent input after the switch back %.6f\n", loud, back);
    expect(loud > 0.1f, "ensemble legacy: sounds");
    expect(back < 1e-6f, "ensemble legacy: lines that start again hold no old audio");
  }
  {  // Reference with noise, Legacy until quiet, then Reference again, silent in.
    PluginState st = defaultPluginState("gl.ensemble");
    st.params[sf::EnModel] = 1;
    auto fx = createEffect("gl.ensemble");
    const float loud = run(*fx, st, 100, true, seed);
    st.params[sf::EnModel] = 0, st.params[sf::EnFeedback] = 0;
    run(*fx, st, 100, false, seed);
    st.params[sf::EnModel] = 1;
    const float back = run(*fx, st, 40, false, seed);
    std::printf("# reference -> legacy -> reference: noise peak %.3f, silent input after the switch back %.6f\n", loud, back);
    expect(loud > 0.1f, "ensemble reference: sounds");
    expect(back < 1e-6f, "ensemble: the engine switched back to holds no old audio");
  }
  {  // And Legacy -> Reference -> Legacy.
    PluginState st = defaultPluginState("gl.ensemble");
    st.params[sf::EnModel] = 0, st.params[sf::EnFeedback] = 0;
    auto fx = createEffect("gl.ensemble");
    run(*fx, st, 100, true, seed);
    st.params[sf::EnModel] = 1;
    run(*fx, st, 200, false, seed);
    st.params[sf::EnModel] = 0;
    const float back = run(*fx, st, 40, false, seed);
    std::printf("# legacy -> reference -> legacy: silent input after the switch back %.6f\n", back);
    expect(back < 1e-6f, "ensemble: legacy switched back to holds no old audio");
  }
  return finish();
}
