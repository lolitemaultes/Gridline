// Gridline - K-535 triage item 2b (handoff/help/K535_ISSUES_TRIAGE.md): Alloy's LFO shape knobs (tension, skew and
// width of the volume, cutoff, resonance, pitch and unison pitch LFOs: 15 knobs, -128..128) shape the drawn LFO.
// They warp the LFO's phase: width plays the curve in a shorter part of each cycle and holds the end (or, negative,
// the start) for the rest; skew moves the curve's middle earlier or later in the cycle; tension makes the cycle run
// slow then fast (positive) or fast then slow (negative). At 0 (their default) the LFO is exactly as before.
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
namespace hm = gl::packs::models::hm;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 480;
std::vector<float> render(const PluginState& s, int blocks = 120) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 60, 0.9f, 0);
  for (int b = 0; b < blocks; ++b) {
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
}  // namespace

int main() {
  // every enveloped articulator gets a drawn LFO (a ramp up then down, about 3 cycles a second)
  mt::AlloyData d;
  for (int a = 0; a < mt::kAlloyEnvArts; ++a) {
    hm::Curve& c = d.arts[static_cast<size_t>(a)].lfo;
    c.enabled = true;
    c.pts = {hm::Pt{0, 0.2f, 0, 0}, hm::Pt{0.5f, 0.9f, 0, 0}, hm::Pt{0.5f, 0.2f, 0, 0}};
  }
  PluginState base = defaultPluginState("gl.alloy");
  base.data = mt::serializeAlloy(d);
  base.params[mt::AlRvOn] = 0, base.params[mt::AlDlOn] = 0, base.params[mt::AlChOrder] = 0;
  base.params[mt::AlUniOrder] = 4;  // unison copies, so the unison pitch LFO has a detune to move
  for (int a = 0; a < mt::kAlloyEnvArts; ++a) base.params[static_cast<size_t>(mt::alKnob(a, mt::AkLfoSpeed))] = 40000;
  const std::vector<float> ref = render(base);
  expect(finite(ref), "a render with five drawn LFOs is finite");
  const char* names[] = {"volume", "cutoff", "resonance", "pitch", "unison pitch"};
  const int knobs[] = {mt::AkLfoTension, mt::AkLfoSkew, mt::AkLfoWidth};
  const char* kn[] = {"tension", "skew", "width"};
  for (int a = 0; a < mt::kAlloyEnvArts; ++a)
    for (int k = 0; k < 3; ++k)
      for (float v : {100.0f, -100.0f}) {
        PluginState s = base;
        s.params[static_cast<size_t>(mt::alKnob(a, knobs[k]))] = v;
        const std::vector<float> o = render(s);
        const double r = diff(ref, o);
        std::printf("%-13s LFO %-7s %+5.0f: relative change %.4f\n", names[a], kn[k], v, r);
        expect(finite(o) && r > 0.005, (std::string(names[a]) + " LFO " + kn[k] + (v > 0 ? " +" : " -") + " changes the output").c_str());
      }
  return finish();
}
