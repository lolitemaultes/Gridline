// Gridline - K-535: Vocoder Reference: moving only the modulator high-pass, carrier low-pass or noise high-pass changes
// the sound (its design skipped them: they were not part of the redesign key, so the filters kept their first setting).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/spectral/spectral.h"

using namespace gl;
namespace sp = gl::packs::spectral;

namespace {
// The second half of a run whose state changes from `a` to `b` halfway (left: a voiced modulator, right: a saw carrier).
std::vector<float> secondHalf(const PluginState& a, const PluginState& b) {
  const int n = 88200;
  std::vector<float> L(n), R(n);
  double ph = 0, ph2 = 0;
  uint32_t seed = 3;
  for (int i = 0; i < n; ++i) {
    seed = seed * 1664525u + 1013904223u;
    const double nz = (seed >> 8) / 8388608.0 - 1.0;
    ph = std::fmod(ph + 140.0 / 44100.0, 1.0), ph2 = std::fmod(ph2 + 110.0 / 44100.0, 1.0);
    L[static_cast<size_t>(i)] = static_cast<float>(0.3 * (2 * ph - 1) * (0.5 + 0.5 * std::sin(i * 2e-4)) + 0.05 * nz);
    R[static_cast<size_t>(i)] = static_cast<float>(0.3 * (2 * ph2 - 1));
  }
  auto fx = createEffect(a.type);
  fx->prepareHost(a, 44100);
  ChannelAux aux;
  packs::prepareAux(a, aux);
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  for (int i = 0; i < n; i += 512) fx->processAux(i < n / 2 ? a : b, aux, ctx, L.data() + i, R.data() + i, std::min(512, n - i));
  return std::vector<float>(L.begin() + n / 2 + 4096, L.end());
}
}  // namespace

int main() {
  PluginState s = defaultPluginState("gl.vocoder");
  s.params[static_cast<size_t>(sp::VxModel)] = 1;
  s.params[static_cast<size_t>(sp::VxNoise)] = 1;  // (the noise high-pass filters the carrier noise)
  s.params[static_cast<size_t>(sp::VxModHp)] = 200, s.params[static_cast<size_t>(sp::VxNoiseHp)] = 200;
  // (the modulator high-pass and carrier low-pass filter their pass-throughs: heard at 0 dB)
  s.params[static_cast<size_t>(sp::VcModLevel)] = 0, s.params[static_cast<size_t>(sp::VcCarLevel)] = 0;
  // (no contour on the modulator pass-through and the noise, so both are heard whatever the consonant gate does)
  s.params[static_cast<size_t>(sp::VxContourMod)] = 0, s.params[static_cast<size_t>(sp::VxContourNoise)] = 0;
  const std::vector<float> same = secondHalf(s, s);
  struct Knob {
    int param;
    float to;
    const char* name;
  } knobs[] = {{sp::VxModHp, 8000.f, "modulator high-pass"}, {sp::VxCarLp, 300.f, "carrier low-pass"}, {sp::VxNoiseHp, 12000.f, "noise high-pass"}};
  for (const Knob& k : knobs) {
    PluginState b = s;
    b.params[static_cast<size_t>(k.param)] = k.to;
    const std::vector<float> moved = secondHalf(s, b);
    double d = 0, e = 0;
    for (size_t i = 0; i < same.size(); ++i) d += (moved[i] - same[i]) * (moved[i] - same[i]), e += same[i] * same[i];
    const double rel = std::sqrt(d / std::max(1e-12, e));
    std::printf("# K-535 vocoder Reference: %s moved alone: change %.3f\n", k.name, rel);
    expect(rel > 0.05, (std::string("Vocoder Reference: moving the ") + k.name + " alone changes the sound").c_str());
  }
  return finish();
}
