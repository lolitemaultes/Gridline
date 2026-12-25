// Gridline - K-481 (user decision, 2026-12-14): DCO Synth and Saw Swarm carry an output DC blocker.
//   Their oscillators restart at each note and their only high pass sits before the amp (DCO Synth) or there is
//   none (Saw Swarm), so a phrase of enveloped notes averages away from zero: DCO Synth 'Polar Strings' 0.54 % and
//   'Night Arp' 0.52 % of full scale on the preset check, and Saw Swarm with hard sync up to 21 % (sync frequency
//   0.15). The preset check's DC measure (mean of the phrase render) stays below 0.5 % for each case here.
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/PresetCheck.h"
#include "../Check.h"
#include "packs/synths/va.h"

using namespace gl;

namespace {

// The preset check's DC (in % of full scale) for one preset of `type`, optionally with extra values.
double dcOf(const std::string& type, const std::string& preset, std::vector<std::pair<int, float>> extra = {},
            const std::string& category = "") {
  const PluginInfo* info = findPlugin(type);
  if (!info) return 1e9;
  PluginInfo one = *info;
  one.presets.clear();
  for (const auto& p : info->presets)
    if (p.name == preset) one.presets.push_back(p);
  if (one.presets.size() != 1) return 1e9;
  for (const auto& kv : extra) one.presets[0].values.push_back(kv);
  if (!category.empty()) one.presets[0].category = category;
  const auto rs = presetcheck::checkPlugin(one);
  return rs.size() == 1 ? rs[0].dcPct : 1e9;
}

}  // namespace

int main() {
  struct Case {
    const char* type;
    const char* preset;
    std::vector<std::pair<int, float>> extra;
    const char* category;
    const char* what;
  };
  using namespace gl::packs::synths::va;
  const std::vector<Case> cases = {
      {"gl.dcosynth", "Polar Strings", {}, "", "DCO Synth 'Polar Strings'"},
      {"gl.dcosynth", "Night Arp", {}, "", "DCO Synth 'Night Arp'"},
      {"gl.sawswarm", "Init", {{SwSyncOn, 1.f}, {SwSyncFreq, 0.15f}}, "Lead", "Saw Swarm, hard sync at 0.15"},
      {"gl.sawswarm", "Init", {{SwSyncOn, 1.f}, {SwSyncFreq, 0.35f}}, "Lead", "Saw Swarm, hard sync at 0.35"},
  };
  for (const auto& c : cases) {
    const double dc = dcOf(c.type, c.preset, c.extra, c.category);
    std::printf("# %s: DC %.3f %%\n", c.what, dc);
    expect(dc < 0.5, (std::string(c.what) + ": the phrase's DC stays below 0.5 % of full scale").c_str());
  }
  return finish();
}
