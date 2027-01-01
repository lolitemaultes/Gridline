// The short measure test_c080_old_sound compares: the level of ten pieces of a render, of the sound itself and of its
// first difference (weighted to the highs), in dB. The same code made the 0.7.9 values, built against 0.7.9.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include "../../src/core/FlexStandin.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"

namespace oldsound {

struct Case {
  const char* name;
  const char* type;
  size_t params079;                            // how many parameters 0.7.9 saved
  std::vector<std::pair<int, float>> values;   // moved from the defaults
  bool imported = false;                       // the Preset Stand-in: with the name of an imported preset
};

inline std::vector<std::pair<int, float>> much(int category) {
  using namespace gl::flex;
  return {{DlyOn, 1.f}, {RevOn, 1.f}, {DlyMix, 0.9f}, {RevMix, 0.9f}, {DlyMod, 0.9f}, {DlyColor, 0.1f}, {RevMod, 0.9f}, {RevModSpeed, 0.9f}, {PTemplate, static_cast<float>(category)}};
}

inline std::vector<Case> cases() {
  return {
      {"Twin String, waveguide, defaults", "gl.twinstring", 115, {{114, 0.f}}},
      // A plucked string with a damped upper string, the exciter short: 0.7.9's rumble at its strongest.
      {"Twin String, waveguide, a pluck", "gl.twinstring", 115, {{114, 0.f}, {0, 0.5f}, {6, 0.82f}, {8, 0.3f}, {9, 0.45f}, {11, 0.7f}, {14, 0.6f}, {17, 0.3f}, {27, 0.16f}, {29, 0.62f}, {111, 4.f}}},
      {"Twin String, reference engine", "gl.twinstring", 115, {}},
      // The controls 0.7.9 stored and did not play, all the way up with much delay and reverb. (On the Keys, FM and Pluck
      // engines, which play as in 0.7.9: Analog Synth starts its triangle anew since K-481, about 40 dB below the note.)
      {"Preset Stand-in, keys", "gl.flex", 49, much(5), true},
      {"Preset Stand-in, an electric piano", "gl.flex", 49, much(6), true},
      {"Preset Stand-in, keys without effects", "gl.flex", 49, {{gl::flex::DlyOn, 0.f}, {gl::flex::RevOn, 0.f}, {gl::flex::Macro8, 0.f}, {gl::flex::PTemplate, 5.f}}, true},
  };
}

// A state of today.
inline gl::PluginState fresh(const Case& c) {
  gl::PluginState s = gl::defaultPluginState(c.type);
  for (const auto& [k, v] : c.values) s.params[static_cast<size_t>(k)] = v;
  if (c.imported) s.data = gl::flex::makeData("Test pack", "Test preset");
  return s;
}

// The state as 0.7.9 saved it: that many parameters, no more.
inline gl::PluginState saved079(const Case& c) {
  gl::PluginState s = fresh(c);
  s.params.resize(c.params079);
  return s;
}

// Three notes, one after the other; left and right.
inline std::vector<float> render(const gl::PluginState& st) {
  constexpr double kSr = 44100;
  constexpr int kBlock = 441, kBlocks = 300;
  std::vector<float> out;
  auto g = gl::packs::createGenerator(st.type);
  if (!g) return out;
  gl::ChannelAux aux;
  gl::packs::prepareAux(st, aux);
  gl::ProcessContext ctx;
  ctx.sampleRate = kSr, ctx.tempo = 120;
  std::vector<float> L(kBlock), R(kBlock);
  const double pitch[3] = {48, 60, 67};
  for (int b = 0; b < kBlocks; ++b) {
    std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
    if (b % 100 == 0) g->noteOn(static_cast<uint32_t>(1 + b / 100), pitch[b / 100], 0.8f, 0);
    if (b % 100 == 70) g->noteOff(static_cast<uint32_t>(1 + b / 100), 0);
    g->process(st, aux, ctx, L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end()), out.insert(out.end(), R.begin(), R.end());
  }
  return out;
}

inline std::vector<double> print(const gl::PluginState& st) {
  const std::vector<float> x = render(st);
  std::vector<double> v;
  constexpr size_t kParts = 10;
  for (size_t p = 0; p < kParts && !x.empty(); ++p) {
    double a = 0, d = 0;
    const size_t n = x.size() / kParts;
    for (size_t i = p * n + 1; i < (p + 1) * n; ++i) a += static_cast<double>(x[i]) * x[i], d += (static_cast<double>(x[i]) - x[i - 1]) * (static_cast<double>(x[i]) - x[i - 1]);
    v.push_back(10 * std::log10(a / static_cast<double>(n) + 1e-12)), v.push_back(10 * std::log10(d / static_cast<double>(n) + 1e-12));
  }
  return v;
}

// The largest difference between two measures, in dB (1000: not the same number of values).
inline double apart(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.empty() || a.size() != b.size()) return 1000;
  double m = 0;
  for (size_t i = 0; i < a.size(); ++i) m = std::max(m, std::fabs(a[i] - b[i]));
  return m;
}

}  // namespace oldsound
