// Gridline - K-481 (user decision, 2026-12-15): Warm Trio carries an output DC blocker, as DCO Synth and Saw Swarm
//   do (batch 5). Its pulse wave is not zero-mean (even at the width law's centre, 0.48) and nothing after the
//   oscillators removes DC, so a held pulse chord sits off zero: 0.6-0.9 % of full scale at the centre width,
//   2-13 % at narrower widths, on the preset check's phrases. The preset check's DC measure (mean of the phrase
//   render) stays below 0.5 % for each case here.
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/PresetCheck.h"
#include "../Check.h"
#include "packs/synths/dco.h"

using namespace gl;

namespace {

// The preset check's DC (in % of full scale) for Warm Trio's Init with extra values, on `category`'s phrase.
double dcOf(std::vector<std::pair<int, float>> extra, const std::string& category) {
  const PluginInfo* info = findPlugin("gl.warmsynth");
  if (!info) return 1e9;
  PluginInfo one = *info;
  one.presets.clear();
  for (const auto& p : info->presets)
    if (p.name == "Init") one.presets.push_back(p);
  if (one.presets.size() != 1) return 1e9;
  for (const auto& kv : extra) one.presets[0].values.push_back(kv);
  one.presets[0].category = category;
  const auto rs = presetcheck::checkPlugin(one);
  return rs.size() == 1 ? rs[0].dcPct : 1e9;
}

}  // namespace

int main() {
  using namespace gl::packs::synths::dco;
  struct Case {
    std::vector<std::pair<int, float>> extra;
    const char* category;
    const char* what;
  };
  const std::vector<Case> cases = {
      {{{WmOsc1Shape, WsPulse}, {WmOsc1Pw, 0.48f}, {WmAmpS, 1.f}}, "Pad", "held chord, pulse at the centre width (0.48)"},
      {{{WmOsc1Shape, WsPulse}, {WmOsc1Pw, 0.3f}, {WmAmpS, 1.f}}, "Pad", "held chord, pulse width 0.3"},
      {{{WmOsc1Shape, WsPulse}, {WmOsc1Pw, 0.2f}, {WmOsc1Coarse, -12.f}}, "Bass", "bass line, pulse width 0.2"},
  };
  for (const auto& c : cases) {
    const double dc = dcOf(c.extra, c.category);
    std::printf("# Warm Trio, %s: DC %.3f %%\n", c.what, dc);
    expect(dc < 0.5, (std::string("Warm Trio, ") + c.what + ": the phrase's DC stays below 0.5 % of full scale").c_str());
  }
  // 0.8.0: every factory preset too. The Sine shape itself stands off zero again (its ring modulation needs that,
  // test_c080_warm_ring), so the output blocker is what keeps them on zero.
  if (const PluginInfo* info = findPlugin("gl.warmsynth"))
    for (const auto& r : presetcheck::checkPlugin(*info)) {
      std::printf("# Warm Trio, %s: DC %.3f %%\n", r.preset.c_str(), r.dcPct);
      expect(r.dcPct < 0.5, ("Warm Trio, " + r.preset + ": the phrase's DC stays below 0.5 % of full scale").c_str());
    }
  // A Sine at the default width (half sine^4) stands furthest off zero.
  for (const char* cat : {"Pad", "Bass"}) {
    const double dc = dcOf({{WmOsc1Shape, WsSine}, {WmAmpS, 1.f}}, cat);
    std::printf("# Warm Trio, Sine at the default width, %s phrase: DC %.3f %%\n", cat, dc);
    expect(dc < 0.5, (std::string("Warm Trio, Sine at the default width, ") + cat + " phrase: DC below 0.5 % of full scale").c_str());
  }
  return finish();
}
