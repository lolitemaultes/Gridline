// Gridline - K-535: Alloy (gl.alloy). The timbre Release sets the tail after a note lifts. Every voice
// ended 0.3 s after its release: the stock volume envelope's last segment ran to 0 and ended it (or,
// with the volume envelope off, the gate faded over a fixed 0.6 s), whatever Release asked for.
// A volume envelope the user has drawn still cuts as drawn. The pre-decay part of each harmonic
// now takes the release too (with Decay at its maximum it never faded and would hold forever).
// The stock volume envelope's release runs over that tail times the Vol env Release knob (128 = 1x), so
// the knob shortens or stretches the fade (it was dead with the stock curve).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/metal.h"

using namespace gl;
namespace mt = gl::packs::models::metal;

namespace {
constexpr double kSr = 48000;
// Seconds after the release until the voice is 60 dB under its level at the release (-1: not within 15 s).
double tail(PluginState s) {
  s.params[mt::AlRvOn] = 0, s.params[mt::AlDlOn] = 0, s.params[mt::AlChOrder] = 0;  // the voice alone
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> L(480), R(480);
  auto rms = [&] {
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), 480);
    double e = 0;
    for (float v : L) e += static_cast<double>(v) * v;
    return std::sqrt(e / 480);
  };
  g->noteOn(1, 60, 0.8f, 0);
  double r0 = 0;
  for (int b = 0; b < 100; ++b) r0 = rms();  // held 1 s
  g->noteOff(1, 0);
  for (int b = 0; b < 1500; ++b) {
    if (rms() < r0 * 1e-3) return (b + 1) * 0.01;
  }
  return -1;
}
// The Release knob's time to -60 dB (s): the harmonics' release law in alloy_dsp.cpp.
double releaseSec(double release) { return ((std::pow(21.0, release / 10000.0) - 1.0) * 997.5 + 50.0) * 0.001; }
bool near(double t, double want) { return t > 0.75 * want && t < 1.25 * want; }
PluginState withRelease(float release, const std::string& data = "") {
  PluginState s = defaultPluginState("gl.alloy");
  s.params[mt::AlDecay] = 10000;  // the harmonics hold while the key is down: only Release shapes the tail
  s.params[mt::AlRelease] = release;
  s.data = data;
  return s;
}
}  // namespace

int main() {
  // stock volume envelope
  const double t2 = tail(withRelease(2000)), t8 = tail(withRelease(8000));
  std::printf("stock volume envelope: Release 2000 tail %.2f s, Release 8000 tail %.2f s\n", t2, t8);
  std::printf("Release law: 2000 -> %.2f s, 8000 -> %.2f s\n", releaseSec(2000), releaseSec(8000));
  expect(near(t2, releaseSec(2000)), "stock envelope: Release 2000 tail follows the Release law");
  expect(near(t8, releaseSec(8000)), "stock envelope: Release 8000 tail follows the Release law");
  // the Vol env Release knob from the default state: a quarter (32) shortens the tail, the maximum (512) does
  // not shorten it; both change the output
  auto volRel = [](float knob) {
    PluginState s = withRelease(8000);
    s.params[static_cast<size_t>(mt::alKnob(mt::AaVolume, mt::AkRelease))] = knob;
    return s;
  };
  const double k32 = tail(volRel(32)), k128 = tail(volRel(128)), k512 = tail(volRel(512));
  std::printf("Vol env Release 32 / 128 / 512, Release 8000: tails %.2f / %.2f / %.2f s\n", k32, k128, k512);
  expect(k32 > 0 && k32 < 0.6 * k128, "Vol env Release (stock curve): a lower knob shortens the tail");
  expect(k512 < 0 || k512 >= 0.95 * k128, "Vol env Release (stock curve): a higher knob does not shorten it");
  // volume envelope off: the gate follows the timbre release
  mt::AlloyData off;
  off.arts[mt::AaVolume].env.enabled = false;
  const double o2 = tail(withRelease(2000, mt::serializeAlloy(off))), o8 = tail(withRelease(8000, mt::serializeAlloy(off)));
  std::printf("volume envelope off: Release 2000 tail %.2f s, Release 8000 tail %.2f s\n", o2, o8);
  expect(o2 > 0.6 * releaseSec(2000) && o2 < 1.25 * releaseSec(2000), "envelope off: Release 2000 tail follows the Release law");
  expect(o8 > 0.6 * releaseSec(8000) && o8 < 1.25 * releaseSec(8000), "envelope off: Release 8000 tail follows the Release law");
  // a user-drawn volume envelope (release segment 0.1 s) still cuts as drawn
  mt::AlloyData drawn;
  drawn.arts[mt::AaVolume].env.pts.back().dt = 0.1f;
  const double d8 = tail(withRelease(8000, mt::serializeAlloy(drawn)));
  std::printf("drawn volume envelope (0.1 s release), Release 8000: tail %.2f s\n", d8);
  expect(d8 > 0 && d8 < 0.2, "a drawn volume envelope cuts the tail as drawn");
  return finish();
}
