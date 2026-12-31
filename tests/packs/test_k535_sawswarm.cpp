// Gridline - K-535: Saw Swarm (gl.sawswarm) in mono with the octaver: a key released while an earlier
// key is still held moves the octave voice back to that key too. It stayed on the released key, so
// when the last key lifted nothing released it and it droned on.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/synths/va.h"
#include "../Check.h"

using namespace gl;
namespace va = gl::packs::synths::va;

namespace {
constexpr double kSr = 48000;
struct Rig {
  PluginState s = defaultPluginState("gl.sawswarm");
  std::unique_ptr<Generator> g;
  ChannelAux aux;
  ProcessContext ctx;
  std::vector<float> L, R;
  explicit Rig(bool mono) {
    s.params[static_cast<size_t>(va::SwMono)] = mono ? 1.f : 0.f;
    s.params[static_cast<size_t>(va::SwOctaver)] = 1;
    g = packs::createGenerator(s.type);
    packs::prepareAux(s, aux);
    ctx.sampleRate = kSr;
    ctx.tempo = 120;
  }
  double run(double secs) {  // RMS of the last 0.1 s
    const size_t n = static_cast<size_t>(secs * kSr);
    L.assign(n, 0.f), R.assign(n, 0.f);
    for (size_t p = 0; p < n; p += 256) g->process(s, aux, ctx, L.data() + p, R.data() + p, static_cast<int>(std::min<size_t>(256, n - p)));
    double e = 0;
    const size_t a = n - static_cast<size_t>(0.1 * kSr);
    for (size_t i = a; i < n; ++i) e += static_cast<double>(L[i]) * L[i];
    return std::sqrt(e / static_cast<double>(n - a));
  }
};
}  // namespace

int main() {
  for (bool mono : {true, false}) {
    Rig r(mono);
    r.g->noteOn(1, 60, 0.9f, 0);
    r.run(0.3);
    r.g->noteOn(2, 64, 0.9f, 0);
    const double both = r.run(0.3);
    r.g->noteOff(2, 0);  // the later key lifts while the first is held
    r.run(0.3);
    r.g->noteOff(1, 0);
    const double after = r.run(4.0);
    std::printf("%s + octaver: playing %.4f, 4 s after the last key lifted %.6f, active %d\n", mono ? "mono" : "poly", both, after, r.g->active() ? 1 : 0);
    expect(both > 1e-3, mono ? "mono: it plays" : "poly: it plays");
    expect(after < 1e-5, mono ? "mono + octaver: nothing sounds once every key has lifted" : "poly + octaver: nothing sounds once every key has lifted");
  }
  return finish();
}
