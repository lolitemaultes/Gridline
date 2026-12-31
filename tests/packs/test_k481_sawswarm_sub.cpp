// Gridline - K-481 (coordinator decision on the user's 12-14 go-ahead): Saw Swarm's Sub phase defaults to 0.5.
//   With Sub square on, the sub is the difference of two saws offset by the phase, so the phase is its pulse
//   width: at 0 or 1 the two saws cancel. The default was 1.0, so a user who turned Sub square on from Init heard
//   nothing. Now:
//   1. Init with Sub square on (and the sub level up) is audible: the sub changes the output.
//   2. A state saved with Sub phase 1.0 keeps 1.0 (it is the saved value, not the default).
//   3. A state saved too short to hold Sub phase keeps the old default 1.0 (legacyDefaults), so no saved
//      project changes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Program.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"
#include "packs/synths/va.h"

using namespace gl;
using namespace gl::packs::synths::va;

namespace {

std::vector<float> renderOf(const PluginState& st) {
  auto g = packs::createGenerator("gl.sawswarm");
  std::vector<float> L(24064, 0.f), R(24064, 0.f);  // 94 blocks of 256
  if (!g) return L;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = 120;
  for (int pos = 0; pos < 24064; pos += 256) {
    if (pos == 0) g->noteOn(1, 48, 0.8f, 0);
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, 256);
  }
  return L;
}

double rmsDiff(const std::vector<float>& a, const std::vector<float>& b) {
  double s = 0;
  for (size_t i = 0; i < a.size(); ++i) s += (a[i] - b[i]) * static_cast<double>(a[i] - b[i]);
  return std::sqrt(s / static_cast<double>(a.size()));
}

}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.sawswarm");
  expect(info != nullptr, "Saw Swarm is in the catalogue");
  if (!info) return finish();

  // 1. Init + Sub square + sub level: the sub is heard.
  PluginState on = defaultPluginState("gl.sawswarm");
  on.params[SwSubSquare] = 1.f;
  on.params[SwSubLevel] = 1.f;
  PluginState off = on;
  off.params[SwSubLevel] = 0.f;
  const double d = rmsDiff(renderOf(on), renderOf(off));
  std::printf("# Sub square on Init: the sub adds %.4f RMS (default Sub phase %.2f)\n", d, static_cast<double>(on.params[SwSubPhase]));
  expect(d > 0.01, "Init with Sub square on: the square sub is audible (default Sub phase is not 0 or 1)");

  // 2. A saved 1.0 stays 1.0.
  PluginState saved = defaultPluginState("gl.sawswarm");
  saved.params[SwSubPhase] = 1.f;
  normalizePluginState(saved);
  expect(saved.params[SwSubPhase] == 1.f, "a state saved with Sub phase 1.0 keeps 1.0");

  // 3. A state too short to hold Sub phase keeps the old default.
  PluginState shortS = defaultPluginState("gl.sawswarm");
  shortS.params.resize(SwSubPhase);
  normalizePluginState(shortS);
  expect(shortS.params.size() > static_cast<size_t>(SwSubPhase) && shortS.params[SwSubPhase] == 1.f,
         "a state saved before Sub phase keeps the old default 1.0");
  return finish();
}
