// Gridline - K-481 (user decision, 2026-12-15): Pluck carries an output DC blocker, as DCO Synth, Saw Swarm and
//   Warm Trio do. Its plucked-string loop keeps the offset of each note's noise burst and nothing removed it: the
//   default patch sat at 0.62 % of full scale on the generic phrase, and a long, ungated voicing at several %.
//   The preset check's DC measure (mean of the phrase render) stays below 0.5 % for each case here.
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/engine/PresetCheck.h"
#include "../Check.h"

using namespace gl;

namespace {

// The preset check's DC (in % of full scale) for Pluck with `values` over its defaults, on `category`'s phrase.
double dcOf(std::vector<std::pair<int, float>> values, const std::string& category) {
  const PluginInfo* info = findPlugin("gl.pluck");
  if (!info) return 1e9;
  PluginInfo one = *info;
  one.presets.clear();
  PluginInfo::Preset p;
  p.name = "Case";
  p.values = std::move(values);
  p.category = category;
  one.presets.push_back(p);
  const auto rs = presetcheck::checkPlugin(one);
  return rs.size() == 1 ? rs[0].dcPct : 1e9;
}

}  // namespace

int main() {
  using namespace gl::pp;
  struct Case {
    std::vector<std::pair<int, float>> values;
    const char* category;
    const char* what;
  };
  const std::vector<Case> cases = {
      {{}, "Init", "the default patch, generic phrase"},
      {{{PlkDamping, 0.2f}, {PlkBrightness, 0.75f}, {PlkDecay, 12.f}, {PlkGate, 0.f}, {PlkRelease, 1.5f}}, "Pluck",
       "a long ungated voicing, arpeggio"},
      {{{PlkDamping, 0.05f}, {PlkBrightness, 1.f}, {PlkDecay, 15.f}, {PlkPosition, 0.5f}, {PlkGate, 0.f}, {PlkRelease, 2.f}}, "Bell",
       "a ringing wire voicing, arpeggio"},
  };
  for (const auto& c : cases) {
    const double dc = dcOf(c.values, c.category);
    std::printf("# Pluck, %s: DC %.3f %%\n", c.what, dc);
    expect(dc < 0.5, (std::string("Pluck, ") + c.what + ": the phrase's DC stays below 0.5 % of full scale").c_str());
  }
  return finish();
}
