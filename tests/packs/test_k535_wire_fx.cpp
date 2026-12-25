// Gridline - K-535 triage item 2a (handoff/help/K535_ISSUES_TRIAGE.md): the shared model effects (ModelFx) read
// the chorus and delay controls Halftone and Alloy show but never used. Each control now changes the output, and
// every one of them at its default leaves the output exactly as before (the goldens hold).
//   Chorus cross: the right voice's sweep phase against the left, in cycles of the chorus LFO; its default
//     (-0.25, Alloy -32 of 128) is the quarter cycle the chorus always used.
//   Chorus spread: the stereo width of the chorus's wet signal; its default (full) is the width it always had.
//   Delay offset: the right echo's time against the left (-1..1 = half as long .. twice as long; 0 = same).
//   Delay pan (Halftone): the echoes' balance. Delay low / high cut (Halftone): filters in the echo path, off at
//   their ends. Delay damping (Halftone): darker repeats; off is the damping the delay always had.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/models/harmor.h"
#include "../../src/packs/models/metal.h"

using namespace gl;
namespace mt = gl::packs::models::metal;
namespace hm = gl::packs::models::hm;

namespace {
constexpr double kSr = 48000;
constexpr int kBlock = 480;
struct Out {
  std::vector<float> L, R;
};
Out render(const PluginState& s, int blocks = 320) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  Out o;
  std::vector<float> L(kBlock), R(kBlock);
  for (int b = 0; b < blocks; ++b) {
    if (b == 0) g->noteOn(1, 60, 0.9f, 0);
    if (b == 40) g->noteOff(1, 0);
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    o.L.insert(o.L.end(), L.begin(), L.end()), o.R.insert(o.R.end(), R.begin(), R.end());
  }
  return o;
}
// relative difference of two renders (0 = identical)
double diff(const Out& a, const Out& b) {
  double d = 0, e = 0;
  for (size_t i = 0; i < a.L.size(); ++i) {
    d += std::pow(a.L[i] - b.L[i], 2) + std::pow(a.R[i] - b.R[i], 2);
    e += std::pow(a.L[i], 2) + std::pow(a.R[i], 2);
  }
  return e > 0 ? std::sqrt(d / e) : (d > 0 ? 1 : 0);
}
bool finite(const Out& o) {
  for (size_t i = 0; i < o.L.size(); ++i)
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) return false;
  return true;
}
void changes(const PluginState& base, int param, float value, const char* name) {
  const Out a = render(base);
  PluginState s = base;
  s.params[static_cast<size_t>(param)] = value;
  const Out b = render(s);
  const double d = diff(a, b);
  std::printf("%-34s relative change %.4f\n", name, d);
  expect(finite(b) && d > 0.01, (std::string(name) + " changes the output").c_str());
}
}  // namespace

int main() {
  PluginState al = defaultPluginState("gl.alloy");
  al.params[mt::AlChOrder] = 1, al.params[mt::AlDlOn] = 1, al.params[mt::AlRvOn] = 0;
  changes(al, mt::AlChCross, 64, "Alloy chorus cross");
  changes(al, mt::AlChSpread, 0, "Alloy chorus spread");
  changes(al, mt::AlDlOffset, 400, "Alloy delay offset");

  PluginState hs = defaultPluginState("gl.harmor");
  hs.params[hm::FxChOrder] = 1, hs.params[hm::FxDlOn] = 1, hs.params[hm::FxRvOn] = 0;
  changes(hs, hm::FxChCross, 0.5f, "Halftone chorus cross");
  changes(hs, hm::FxChSpread, 0, "Halftone chorus spread");
  changes(hs, hm::FxDlOffset, 0.8f, "Halftone delay offset");
  changes(hs, hm::FxDlPan, -0.9f, "Halftone delay pan");
  changes(hs, hm::FxDlLowCut, 2000, "Halftone delay low cut");
  changes(hs, hm::FxDlHighCut, 800, "Halftone delay high cut");
  changes(hs, hm::FxDlDamp, 1, "Halftone delay damping");
  return finish();
}
