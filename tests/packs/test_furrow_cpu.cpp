// Gridline - K-541 Furrow (gl.furrow): what it costs. One stereo effect at 48 kHz on noise, in the time this thread
// used (not the clock on the wall, so other programs count little), as a share of one core:
//   - as it opens: well under a tenth of the limit;
//   - the plan's worst case: 32 notches in four layers, both sides apart, feedback, all four effects with the dearest type
//     of drive and of filter, in Glide and in Shift. Its budget is 8 % of a core; the test fails above twice that (16 %);
//   - more than the plan reckoned with: both bands kept as well, restarts on hits and eight knobs moved by the LFOs.
//     The figure is printed.
//   - asleep (long silence): a small part of that; the song's clock and the LFOs still run.
// Only optimised builds without sanitizers are timed; the others check that the output is finite.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "packs/furrow/furrow.h"
#include "packs/furrow/furrow_mod.h"

using namespace gl;
namespace fw = gl::packs::furrow;

namespace {

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(undefined_behavior_sanitizer) || __has_feature(thread_sanitizer)
#define GL_TEST_SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define GL_TEST_SANITIZED 1
#endif
#if defined(GL_TEST_SANITIZED) || !defined(NDEBUG)
constexpr bool kTimed = false;
#else
constexpr bool kTimed = true;
#endif

constexpr double kFs = 48000;
constexpr int kBlock = 256;
constexpr double kBudget = 8, kLimit = 2 * kBudget;  // % of one core

double threadSeconds() {
#if defined(CLOCK_THREAD_CPUTIME_ID)
  timespec t{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
#else
  return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
}

struct Cost {
  double percent = 0;  // of one core: the middle one of the half seconds measured
  bool finite = true;
};
Cost cost(const PluginState& st, double seconds, double level = 0.2) {
  auto fx = createEffect("gl.furrow");
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = kFs, ctx.tempo = 120;
  std::vector<double> parts;
  Cost out;
  uint32_t seed = 7;
  const int blocks = static_cast<int>(0.5 * kFs) / kBlock;
  const int halves = std::max(3, static_cast<int>(std::lround(2 * seconds)));
  std::vector<float> l(static_cast<size_t>(blocks) * kBlock), r(l.size());
  for (int half = 0; half < halves; ++half) {
    for (size_t i = 0; i < l.size(); ++i)
      for (auto* v : {&l, &r}) {
        seed = seed * 1664525u + 1013904223u;
        (*v)[i] = static_cast<float>(level * (static_cast<double>(seed >> 8) / 8388608.0 - 1.0));
      }
    // (K-830: the half second's blocks are timed together, not each. Reading this clock can take 20 us, on NetBSD in a
    // virtual machine; twice around every block that was more than a sleeping block costs.)
    const double t0 = threadSeconds();
    for (int b = 0; b < blocks; ++b) fx->processAux(st, aux, ctx, l.data() + b * kBlock, r.data() + b * kBlock, kBlock);
    const double used = threadSeconds() - t0;
    for (size_t i = 0; i < l.size(); ++i)
      if (!std::isfinite(l[i]) || !std::isfinite(r[i])) out.finite = false;
    if (half > 0) parts.push_back(100 * used * kFs / (static_cast<double>(blocks) * kBlock));  // (the first one warms up)
  }
  std::sort(parts.begin(), parts.end());
  out.percent = parts[parts.size() / 2];
  return out;
}

PluginState opened() {
  PluginState st;
  st.type = "gl.furrow";
  normalizePluginState(st);
  return st;
}

PluginState heaviest(int mode, int drive, int filter, bool more) {
  PluginState st = opened();
  const std::vector<std::pair<int, float>> sets = {
      {fw::FwMode, static_cast<float>(mode)}, {fw::FwRate, 2.f}, {fw::FwStereo, 0.5f}, {fw::FwCount, 32.f}, {fw::FwLayers, 3.f}, {fw::FwSpread, 1.f}, {fw::FwOffset, 3.f},
      {fw::FwFbOn, 1.f}, {fw::FwFbAmount, 0.7f},
      {fw::FwFiOn, 1.f}, {fw::FwFiType, static_cast<float>(filter)}, {fw::FwFiSpread, 7.f}, {fw::FwDrOn, 1.f}, {fw::FwDrType, static_cast<float>(drive)}, {fw::FwDrDrive, 18.f}, {fw::FwDrHq, 1.f},
      {fw::FwSpOn, 1.f}, {fw::FwSpLift, 0.5f}, {fw::FwSpTame, 0.5f}, {fw::FwEqOn, 1.f}, {fw::FwEqLoGain, 4.f}, {fw::FwEqBellGain, -4.f}, {fw::FwEqHiGain, 4.f}};
  for (const auto& [p, v] : sets) st.params[static_cast<size_t>(p)] = v;
  if (!more) return st;
  for (const int p : {fw::FwLowOn, fw::FwHighOn, fw::FwScope, fw::FwSlope}) st.params[static_cast<size_t>(p)] = 1;
  st.params[fw::FwRestart] = 2;  // On hits: the trigger listens
  fw::ModData m;
  const int targets[] = {fw::FwFocus, fw::FwPinch, fw::FwSharp, fw::FwOffset, fw::FwFbTime, fw::FwLowFreq, fw::FwFiCutoff, fw::FwEqBellFreq};
  for (int k = 0; k < 8; ++k) m.links.push_back({k + 1, k % fw::kLfos, targets[k], 0.3f, false});
  st.data = fw::writeMod(m);
  return st;
}

}  // namespace

int main() {
  const Cost open = cost(opened(), 3);
  std::printf("# as it opens: %.2f %% of a core\n", open.percent);
  expect(open.finite, "as it opens: finite");

  // The dearest type of drive and of filter, then ten seconds with them.
  int drive = 0, filter = 0;
  double most = 0;
  bool finite = true;
  for (int k = 0; k < 7; ++k) {
    const Cost c = cost(heaviest(0, k, 0, false), 1.5);
    finite = finite && c.finite;
    if (c.percent > most) most = c.percent, drive = k;
  }
  most = 0;
  for (int k = 0; k < 5; ++k) {
    const Cost c = cost(heaviest(0, drive, k, false), 1.5);
    finite = finite && c.finite;
    if (c.percent > most) most = c.percent, filter = k;
  }
  expect(finite, "every type of drive and of filter together: finite");
  for (int mode = 0; mode < 2; ++mode) {
    const std::string name = mode == 0 ? "Glide" : "Shift";
    const Cost c = cost(heaviest(mode, drive, filter, false), kTimed ? 10 : 1.5), m = cost(heaviest(mode, drive, filter, true), kTimed ? 10 : 1.5);
    std::printf("# %s, the plan's worst case: %.2f %% of a core (budget %g, limit %g; drive type %d, filter type %d); with kept bands, hits and eight links: %.2f %%\n", name.c_str(), c.percent, kBudget,
                kLimit, drive, filter, m.percent);
    expect(c.finite && m.finite, (name + ": finite").c_str());
    if (kTimed) expect(c.percent < kLimit, (name + ", the plan's worst case: under twice the plan's budget").c_str());
  }
  if (kTimed) expect(open.percent < kLimit / 10, "as it opens: under a tenth of that");
  const Cost quiet = cost(opened(), 10, 0);
  std::printf("# asleep: %.3f %% of a core\n", quiet.percent);
  if (kTimed) expect(quiet.finite && quiet.percent < 0.25 * open.percent, "after a long silence it sleeps: under a quarter of its cost with sound");
  return finish();
}
