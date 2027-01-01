// Gridline - K-535 triage item 2 (Halftone, handoff/help/K535_ISSUES_TRIAGE.md): the harmonizer's shift step, gap
// and gap step shape its copies. Copy n (1, 2, ...) puts harmonic k at k x 2^e(n) + shift(n), where
//   e(n) = n (1 + gap) + (gap step + 1) n (n - 1) / 2   (octaves up; each copy's gap grows by gap step + 1)
//   shift(n) = shift + (shift step + 1) (n - 1)          (harmonics; each copy moves by shift step + 1 more)
// At their defaults (shift step -1, gap 0, gap step -1) that is today's octave copies with a constant shift.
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
std::vector<float> render(const PluginState& s, int blocks = 80) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 40, 0.9f, 0);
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
  for (int p = 0; p < 2; ++p) {
    PluginState base = defaultPluginState("gl.harmor");
    if (p == 1) base.params[hm::pf(0, hm::PfEnabled)] = 0, base.params[hm::pf(1, hm::PfEnabled)] = 1;
    base.params[hm::pf(p, hm::PfHzMix)] = 1, base.params[hm::pf(p, hm::PfHzStrength)] = 1, base.params[hm::pf(p, hm::PfHzWidth)] = 1;
    const std::vector<float> ref = render(base);
    struct Case {
      int field;
      float value;
      const char* name;
    } cases[] = {{hm::PfHzShiftStep, 2, "harm shift step"}, {hm::PfHzGap, 1, "harm gap"}, {hm::PfHzGapStep, 1, "harm gap step"}};
    for (const Case& c : cases) {
      PluginState s = base;
      s.params[static_cast<size_t>(hm::pf(p, c.field))] = c.value;
      const std::vector<float> o = render(s);
      const double d = diff(ref, o);
      const std::string n = std::string(p == 0 ? "A " : "B ") + c.name;
      std::printf("%-22s relative change %.4f\n", n.c_str(), d);
      expect(finite(o) && d > 0.005, (n + " changes the output").c_str());
    }
  }
  return finish();
}
