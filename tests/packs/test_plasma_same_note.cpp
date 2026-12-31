// Gridline - Plasma's Limit Same Note (the parameter audit's fixed notes do not reach it): one key pressed again and
// again with a long release piles up voices with the switch off, and keeps one with it on; two keys still sound together.
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "packs/plasma/plasma.h"
#include "packs/plasma/plasma_dsp.h"

using namespace gl;
namespace pl = gl::packs::plasma;

namespace {
int voicesAfter(bool limit, const std::vector<double>& keys) {
  PluginState st = defaultPluginState(pl::kType);
  st.params[pl::G_SameNote] = limit ? 1.f : 0.f;
  st.params[static_cast<size_t>(pl::envP(0, pl::E_Release))] = 0.62f;  // about 3 s
  auto g = packs::createGenerator(pl::kType);
  pl::setSleepAllowed(g.get(), false);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  g->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0, ctx.tempo = 120.0, ctx.ppq = 96.0, ctx.playing = true, ctx.offline = true;
  std::vector<float> l(128), r(128);
  int at = 0;
  for (size_t n = 0; n < keys.size(); ++n) {
    g->noteOn(static_cast<uint32_t>(n + 1), keys[n], 0.9f, 0);
    for (int b = 0; b < 30; ++b, at += 128) {
      if (b == 15) g->noteOff(static_cast<uint32_t>(n + 1), 0);
      ctx.tick = at / 48000.0 * 2.0 * 96.0;
      g->process(st, aux, ctx, l.data(), r.data(), 128);
    }
  }
  pl::LiveView v;
  return pl::liveView(g.get(), v) ? v.voices : -1;
}
}  // namespace

int main() {
  const int off = voicesAfter(false, {60, 60, 60, 60, 60, 60}), on = voicesAfter(true, {60, 60, 60, 60, 60, 60}), two = voicesAfter(true, {60, 64, 60, 64});
  expect(off == 6, ("off: six presses of one key are six voices (" + std::to_string(off) + ")").c_str());
  expect(on == 1, ("on: they are one voice (" + std::to_string(on) + ")").c_str());
  expect(two == 2, ("on: two keys are two voices (" + std::to_string(two) + ")").c_str());
  return finish();
}
