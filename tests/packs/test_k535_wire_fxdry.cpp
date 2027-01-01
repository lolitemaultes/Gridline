// Gridline - K-535 triage item 2 (Halftone, handoff/help/K535_ISSUES_TRIAGE.md): a part's FX / dry sends it past
// the effects. From the middle to the left end an ever larger share of the part skips the distortion, the effects
// (chorus, delay, reverb) and the compressor; at the left end none of it goes through them. The middle and the right
// half send the whole part through the effects, as before (the default, the middle, is unchanged).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/harmor.h"

using namespace gl;
namespace hm = gl::packs::models::hm;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 480;
std::vector<float> render(const PluginState& s, int blocks = 150) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 52, 0.9f, 0);
  for (int b = 0; b < blocks; ++b) {
    if (b == 40) g->noteOff(1, 0);
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end()), out.insert(out.end(), R.begin(), R.end());
  }
  return out;
}
double diff(const std::vector<float>& a, const std::vector<float>& b) {
  double d = 0, e = 0;
  for (size_t i = 0; i < a.size(); ++i) d += std::pow(a[i] - b[i], 2), e += std::pow(a[i], 2);
  return e > 0 ? std::sqrt(d / e) : (d > 0 ? 1 : 0);
}
double energy(const std::vector<float>& v, size_t from) {
  double e = 0;
  for (size_t i = from; i < v.size(); ++i) e += static_cast<double>(v[i]) * v[i];
  return e;
}
}  // namespace

int main() {
  for (int p = 0; p < 2; ++p) {
    PluginState base = defaultPluginState("gl.harmor");
    if (p == 1) base.params[hm::pf(0, hm::PfEnabled)] = 0, base.params[hm::pf(1, hm::PfEnabled)] = 1;
    base.params[hm::FxRvOn] = 1, base.params[hm::FxRvMix] = 1, base.params[hm::FxDistType] = 1, base.params[hm::FxDistMix] = 1;
    const std::vector<float> ref = render(base);
    PluginState dry = base, right = base;
    dry.params[static_cast<size_t>(hm::pf(p, hm::PfFxMix))] = -1;
    right.params[static_cast<size_t>(hm::pf(p, hm::PfFxMix))] = 1;
    const std::vector<float> d = render(dry), r = render(right);
    const std::string n = p == 0 ? "A " : "B ";
    const double dd = diff(ref, d);
    std::printf("%sFX / dry -1: relative change %.4f; reverb tail energy %.4g -> %.4g\n", n.c_str(), dd, energy(ref, 2 * 60 * kBlock),
                energy(d, 2 * 60 * kBlock));
    expect(dd > 0.05, (n + "FX / dry at the left end changes the output").c_str());
    expect(energy(d, 2 * 60 * kBlock) < 0.05 * energy(ref, 2 * 60 * kBlock), (n + "FX / dry at the left end: no reverb tail").c_str());
    expect(diff(ref, r) == 0, (n + "FX / dry at the right end: the whole part through the effects, as the middle").c_str());
  }
  return finish();
}
