// Gridline - K-535 triage item 2 (Halftone, handoff/help/K535_ISSUES_TRIAGE.md): a part's image frequency mode and
// scale say how the image's frequency plane moves its partials. Each value v of the plane (in octaves, as it always
// read) scaled by Image freq scale:
//   Octaves (default): the partial moves v octaves (scale 1 = as before);
//   Hz / Wide Hz: the partial moves v x 100 Hz / v x 1000 Hz;
//   Unison: the partial moves v semitones (a fine detune).
// At Octaves and scale 1 (the defaults) the sound is exactly as before.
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
std::vector<float> render(const PluginState& s, int blocks = 60) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 48, 0.9f, 0);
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
    // a small image: 4 columns of 32 rows, every row loud, the frequency plane moving rows up and down
    hm::PatchData d;
    hm::ImageData& im = d.part[static_cast<size_t>(p)].image;
    im.cols = 4, im.rows = 32, im.colSec = 0.1f;
    im.gain.assign(4 * 32, 200);
    im.freq.resize(4 * 32);
    for (size_t i = 0; i < im.freq.size(); ++i) im.freq[i] = static_cast<int8_t>((i % 7) * 6 - 18);
    PluginState base = defaultPluginState("gl.harmor");
    base.data = hm::serializePatch(d);
    if (p == 1) base.params[hm::pf(0, hm::PfEnabled)] = 0, base.params[hm::pf(1, hm::PfEnabled)] = 1;
    const std::vector<float> ref = render(base);
    const std::string n = p == 0 ? "A " : "B ";
    expect(finite(ref), (n + "image part renders").c_str());
    struct Case {
      int field;
      float value;
      const char* name;
    } cases[] = {{hm::PfImgFreqScale, 0.25f, "image freq scale"}, {hm::PfImgFreqMode, 1, "image freq mode Hz"},
                 {hm::PfImgFreqMode, 2, "image freq mode Wide Hz"}, {hm::PfImgFreqMode, 3, "image freq mode Unison"}};
    for (const Case& c : cases) {
      PluginState s = base;
      s.params[static_cast<size_t>(hm::pf(p, c.field))] = c.value;
      const std::vector<float> o = render(s);
      const double r = diff(ref, o);
      std::printf("%-28s relative change %.4f\n", (n + c.name).c_str(), r);
      expect(finite(o) && r > 0.005, (n + c.name + " changes the output").c_str());
    }
  }
  return finish();
}
