// Gridline - K-535: Spline Scratch's read head standing still read the same sample again and again, so a
// parked head held a DC level (Position mode with a flat spline: up to 0.38 for as long as the note is held,
// and the same for a head stopped at the end of its path). A stopped record is silent: each voice now has a
// 5 Hz DC blocker, as the other K-481 instruments do, so a held level dies away while scratches are untouched.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "packs/models/metal.h"

using namespace gl;
namespace mt = gl::packs::models::metal;

namespace {

constexpr double kSr = 44100;

std::vector<float> render(const PluginState& st0, double onSec, double totalSec) {
  PluginState st = st0;
  normalizePluginState(st);
  auto g = packs::createGenerator(st.type);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  const int total = static_cast<int>(totalSec * kSr), off = static_cast<int>(onSec * kSr);
  std::vector<float> L(static_cast<size_t>(total)), R(static_cast<size_t>(total));
  for (int pos = 0; pos < total; pos += 256) {
    const int n = std::min(256, total - pos);
    if (pos == 0) g->noteOn(1, 60, 0.8f, 0);
    if (off >= pos && off < pos + n) g->noteOff(1, off - pos);
    g->process(st, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  return L;
}
// Mean and RMS of [a, b) seconds.
void stats(const std::vector<float>& x, double a, double b, double& mean, double& rms) {
  const size_t i0 = static_cast<size_t>(a * kSr), i1 = std::min(x.size(), static_cast<size_t>(b * kSr));
  double s = 0, q = 0;
  for (size_t i = i0; i < i1; ++i) s += x[i], q += static_cast<double>(x[i]) * x[i];
  mean = s / static_cast<double>(i1 - i0), rms = std::sqrt(q / static_cast<double>(i1 - i0));
}

}  // namespace

int main() {
  // The built-in phrase still plays.
  PluginState s;
  s.type = "gl.splinescratch";
  normalizePluginState(s);
  const std::vector<float> play = render(s, 0.4, 0.6);
  double mPlay, rPlay;
  stats(play, 0.05, 0.35, mPlay, rPlay);
  bool finite = true;
  for (float v : play) finite = finite && std::isfinite(v);
  std::printf("# phrase: rms %.4f\n", rPlay);
  expect(finite && rPlay > 1e-3, "spline scratch: the phrase plays");
  // Position mode with a flat spline: the head parked at 30 / 55 / 80 % of the phrase while the note is held
  // (old: a held level, mean = rms, up to 0.38). After 0.3 s it must be silent.
  mt::SsData d;
  for (auto& k : d.keys) k = mt::ssDefaultPatch();
  for (float at : {0.3f, 0.55f, 0.8f}) {
    mt::SsPatch q = mt::ssDefaultPatch();
    q.used = true;
    q.pos = {{0, at, 0.5f, mt::SsLinear, false}, {1, at, 0.5f, mt::SsLinear, false}};
    d.keys[60] = q;
    PluginState t2 = s;
    t2.data = mt::serializeScratchSpl(d);
    t2.params[mt::SsSplineMode] = 0;
    const std::vector<float> parked = render(t2, 1.0, 1.0);
    double mP, rP;
    stats(parked, 0.3, 0.9, mP, rP);
    std::printf("# position mode, parked at %.2f: mean %.5f rms %.5f\n", at, mP, rP);
    expect(rP < 1e-3, "spline scratch: a parked head is silent (no held level)");
  }
  return finish();
}
