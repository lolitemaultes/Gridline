// Gridline - K-535 triage item 2 (Alloy, handoff/help/K535_ISSUES_TRIAGE.md): the X / Y maps follow the Mod X /
// Mod Y controls while a note plays (they were read once, at the note's start), and Mod smooth glides them to a
// new value over about 50 ms instead of jumping. With Mod X / Y still, a note sounds exactly as before.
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
// a held note; at block `at` Mod X jumps to `x` (-1: never)
std::vector<float> render(PluginState s, int at, float x, int blocks = 80) {
  auto g = packs::createGenerator(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> out, L(kBlock), R(kBlock);
  g->noteOn(1, 57, 0.9f, 0);
  for (int b = 0; b < blocks; ++b) {
    if (b == at) s.params[mt::AlModX] = x;
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    g->process(s, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end());
  }
  return out;
}
double diff(const std::vector<float>& a, const std::vector<float>& b, size_t from = 0, size_t to = 0) {
  double d = 0, e = 0;
  if (to == 0) to = a.size();
  for (size_t i = from; i < to; ++i) d += std::pow(a[i] - b[i], 2), e += std::pow(a[i], 2);
  return e > 0 ? std::sqrt(d / e) : (d > 0 ? 1 : 0);
}
}  // namespace

int main() {
  // the volume follows Mod X through a drawn map: quiet at 0, full at the top
  mt::AlloyData d;
  d.arts[mt::AaVolume].maps[mt::AmX].pts = {hm::Pt{0, 0.05f, 0, 0}, hm::Pt{1, 1, 0, 0}};
  PluginState s = defaultPluginState("gl.alloy");
  s.data = mt::serializeAlloy(d);
  s.params[mt::AlRvOn] = 0, s.params[mt::AlDlOn] = 0, s.params[mt::AlChOrder] = 0;
  s.params[mt::AlSeed1] = 7, s.params[mt::AlSeed2] = 9, s.params[mt::AlDecay] = 10000;
  s.params[mt::AlModX] = 64;
  const std::vector<float> still = render(s, -1, 0), moved = render(s, 30, 500);
  const double after = diff(still, moved, 32 * kBlock, 80 * kBlock), before = diff(still, moved, 0, 30 * kBlock);
  std::printf("Mod X moved mid-note: change before %.4f, after %.4f\n", before, after);
  expect(before == 0, "before Mod X moves, the note is unchanged");
  expect(after > 0.3, "the X map follows Mod X while the note plays");
  PluginState sm = s;
  sm.params[mt::AlModSmooth] = 1;
  const std::vector<float> smooth = render(sm, 30, 500);
  // right after the jump the smoothed level is still on its way; later they agree
  const double early = diff(moved, smooth, 30 * kBlock, 30 * kBlock + 960), late = diff(moved, smooth, 60 * kBlock, 80 * kBlock);
  std::printf("Mod smooth: first 20 ms after the jump %.4f, later %.4f\n", early, late);
  expect(early > 0.05, "Mod smooth glides the jump");
  expect(late < 0.01, "Mod smooth arrives at the same level");
  expect(diff(still, render(sm, -1, 0)) == 0, "Mod smooth with Mod X still changes nothing");
  return finish();
}
