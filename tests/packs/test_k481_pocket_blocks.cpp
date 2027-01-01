// Gridline - K-481 follow-up (2026-12-16): Pocket FX's Shaper (module 41) and Widener (module 15) give the same
//   output whatever the host block size, plainly and with every control moving on the 64-sample control grid.
//   The Shaper used to run its post stage on each block's end values and measure its auto level per block; the
//   Widener snapped its balance glide at block ends. Fail-first: before the fix the Shaper differed by ~0.1 at its
//   defaults and the Widener by ~4e-4 under automation.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/dynamics/dynamics.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::dynamics;

namespace {

constexpr double kSr = 44100;
constexpr int kLen = 22050, kGrid = 64;

std::vector<float> input(int ch) {
  std::vector<float> v(kLen);
  unsigned s = 7u + static_cast<unsigned>(ch);
  for (int i = 0; i < kLen; ++i) {
    s = s * 1664525u + 1013904223u;
    const double noise = (static_cast<double>(s >> 9) / 8388608.0 - 1) * 0.1;
    v[static_cast<size_t>(i)] = static_cast<float>(0.4 * std::sin(2 * 3.141592653589793 * 110 * i / kSr) * (i % 5000 < 2500 ? 1.0 : 0.3) + noise);
  }
  return v;
}

PluginState rack(int type, std::vector<std::pair<int, float>> ctl) {
  PluginState st = defaultPluginState("gl.pocketrack");
  float d[kPkParams];
  pocketModuleDefaults(type, d);
  st.params[static_cast<size_t>(pkParam(0, PkType))] = static_cast<float>(type);
  for (int i = 0; i < kPkParams; ++i) st.params[static_cast<size_t>(pkParam(0, PkP0 + i))] = d[i];
  for (const auto& c : ctl) st.params[static_cast<size_t>(pkParam(0, PkP0 + c.first))] = c.second;
  return st;
}

// Slot 1's continuous controls (not the module choice or the on switch) move at each grid point.
void automate(const PluginState& base, PluginState& st, int pos, int count) {
  for (int i = 1; i < count; ++i) {
    const size_t k = static_cast<size_t>(pkParam(0, PkP0 + i));
    const double v = base.params[k] + 0.12 * std::sin(2 * 3.141592653589793 * pos / (0.5 * kSr) + 0.37 * i);
    st.params[k] = static_cast<float>(std::clamp(v, 0.0, 1.0));
  }
}

double maxDiffVsBlocks(const PluginState& st0, int count, bool autoParams) {
  auto run = [&](int block) {
    PluginState st = st0;
    std::vector<float> L = input(0), R = input(1);
    auto fx = createEffect(st.type);
    if (!fx) return std::vector<float>();
    ChannelAux aux;
    packs::prepareAux(st, aux);
    fx->prepareHost(st, kSr);
    ProcessContext c;
    c.sampleRate = kSr, c.tempo = 128, c.ppq = 96, c.playing = true, c.offline = true;
    for (int pos = 0; pos < kLen;) {
      int n = std::min(block, kLen - pos);
      if (autoParams) {
        n = std::min(n, kGrid - pos % kGrid);
        if (pos % kGrid == 0) automate(st0, st, pos, count);
      }
      c.tick = pos * (c.tempo * c.ppq / 60.0) / kSr;
      c.jumped = pos == 0;
      fx->processAux(st, aux, c, L.data() + pos, R.data() + pos, n);
      pos += n;
    }
    L.insert(L.end(), R.begin(), R.end());
    return L;
  };
  const std::vector<float> ref = run(512);
  if (ref.empty()) return 1e9;
  double d = 0;
  for (int b : {333, 37, 1024}) {
    const std::vector<float> o = run(b);
    for (size_t i = 0; i < ref.size(); ++i) {
      const double e = std::fabs(static_cast<double>(ref[i]) - o[i]);
      if (!(e <= d)) d = std::isfinite(e) ? e : 1e9;
    }
  }
  return d;
}

}  // namespace

int main() {
  struct Case {
    const char* name;
    int type;
    std::vector<std::pair<int, float>> ctl;
  };
  const Case cases[] = {
      {"Shaper at its defaults", 41, {}},
      {"Shaper driven (curve 0.3, drive 0.7)", 41, {{1, 0.3f}, {5, 0.7f}}},
      {"Shaper with auto level and LFO to X", 41, {{1, 0.5f}, {2, 1}, {5, 0.5f}, {18, 0.4f}, {19, 0.6f}}},
      {"Widener amount 0.85", 15, {{1, 0.85f}}},
      {"Widener with balance off centre", 15, {{1, 0.6f}, {5, 0.3f}}},
  };
  for (const Case& k : cases) {
    const PluginState st = rack(k.type, k.ctl);
    const int count = pocketModuleParamCount(k.type);
    const double plain = maxDiffVsBlocks(st, count, false), automated = maxDiffVsBlocks(st, count, true);
    std::printf("# %s: max diff %g (automated %g)\n", k.name, plain, automated);
    expect(plain <= 1e-6, (std::string(k.name) + ": block-size invariant within -120 dB").c_str());
    expect(automated <= 1e-6, (std::string(k.name) + ": block-size invariant under automation within -120 dB").c_str());
  }
  return finish();
}
