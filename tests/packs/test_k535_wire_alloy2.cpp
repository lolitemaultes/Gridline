// Gridline - K-535 triage item 2 (Alloy, handoff/help/K535_ISSUES_TRIAGE.md): switches that did nothing now change
// the sound; each off (its default) leaves the output exactly as before.
//   Velocity to attack time / length: a hard note shortens the envelopes' attack / decay, a soft one lengthens them.
//   Natural EQ scale: the timbre EQ curves run across frequency (20 Hz .. 20 kHz) instead of the harmonic number.
//   Natural EQ weighting: the curves' axis gives more of their width to the low harmonics.
//   Release link: the harmonics' release follows the volume envelope's Release knob too (128 = 1x).
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/metal.h"

using namespace gl;
namespace mt = gl::packs::models::metal;
namespace hm = gl::packs::models::hm;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 480;
std::vector<float> render(const PluginState& s, float vel, int blocks = 200) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 48, vel, 0);
  for (int b = 0; b < blocks; ++b) {
    if (b == 60) g->noteOff(1, 0);
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end());
  }
  return out;
}
double diff(const std::vector<float>& a, const std::vector<float>& b) {
  double d = 0, e = 0;
  for (size_t i = 0; i < a.size(); ++i) d += std::pow(a[i] - b[i], 2), e += std::pow(a[i], 2);
  return e > 0 ? std::sqrt(d / e) : (d > 0 ? 1 : 0);
}
bool finite(const std::vector<float>& v) {
  for (float x : v)
    if (!std::isfinite(x)) return false;
  return true;
}
PluginState base() {
  PluginState s = defaultPluginState("gl.alloy");
  s.params[mt::AlRvOn] = 0, s.params[mt::AlDlOn] = 0, s.params[mt::AlChOrder] = 0;
  s.params[mt::AlSeed1] = 7, s.params[mt::AlSeed2] = 9;  // fixed timbres: renders compare
  return s;
}
void changes(const char* name, const std::function<void(PluginState&)>& prep, int param, float vel = 0.95f) {
  PluginState a = base();
  prep(a);
  PluginState b = a;
  b.params[static_cast<size_t>(param)] = 1;
  const auto ra = render(a, vel), rb = render(b, vel);
  const double d = diff(ra, rb);
  std::printf("%-30s relative change %.4f\n", name, d);
  expect(finite(rb) && d > 0.005, (std::string(name) + " changes the output").c_str());
}
}  // namespace

int main() {
  auto none = [](PluginState&) {};
  changes("Velocity to attack time", none, mt::AlVelAttTime);
  changes("Velocity to attack length", [](PluginState& s) {  // a volume envelope with a real decay (to 0.3 over 0.3 s)
    mt::AlloyData d;
    hm::Curve& c = d.arts[mt::AaVolume].env;
    c.pts = {hm::Pt{0, 0, 0, 0}, hm::Pt{0.01f, 1, 0, 0}, hm::Pt{0.3f, 0.3f, 0, 0}, hm::Pt{0.25f, 0, 0, 0}};
    c.sustain = 2, c.enabled = true;
    s.data = mt::serializeAlloy(d);
  }, mt::AlVelAttLen);
  // a drawn impulse EQ (bright to dark) for the natural EQ switches
  auto eq = [](PluginState& s) {
    mt::AlloyData d;
    hm::Curve& c = d.eq[mt::AeImpulse];
    c.pts = {hm::Pt{0, 0.9f, 0, 0}, hm::Pt{0.5f, 0.1f, 0, 0}, hm::Pt{0.5f, 0.9f, 0, 0}};
    s.data = mt::serializeAlloy(d);
  };
  changes("Natural EQ scale", eq, mt::AlNatScale);
  changes("Natural EQ weighting", eq, mt::AlNatWeight);
  changes("Release link", [](PluginState& s) { s.params[static_cast<size_t>(mt::alKnob(mt::AaVolume, mt::AkRelease))] = 32; },
          mt::AlRelLink);
  return finish();
}
