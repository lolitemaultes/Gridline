// Gridline - K-535 triage item 3 (handoff/help/K535_ISSUES_TRIAGE.md): ParamDesc::hidden marks a parameter that
// stays in the plugin's layout (saved projects and imports keep their slot and value) but is no control: the
// generic editors, parameter lists and the help registry leave it out (no GSF path, so no help topic is expected).
// The hidden ones: Folio's six unused program slots, Lattice's 45 ring-mod cells outside operator to operator,
// Plasma's Filter Balance on the two filter routes, Chater's reserved slots, the spare slots of Hex Synth, Saw Swarm
// and Twin String, and Seltmann's old Stretch mode. 0.8.0: what keeps the sound of songs saved before: Twin String's
// low cut and Preset Stand-in's effects (test_c080_old_sound), DCO Synth's level (test_k481_dco_level).
#include <cstdio>
#include <string>
#include "../Check.h"
#include "../../src/core/GsfRegistry.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/Packs.h"

using namespace gl;

namespace {
int hiddenCount(const PluginInfo& info) {
  int n = 0;
  for (const auto& d : info.params) n += d.hidden ? 1 : 0;
  return n;
}
bool hiddenNamed(const PluginInfo& info, const std::string& name) {
  for (const auto& d : info.params)
    if (d.name == name) return d.hidden;
  return false;
}
}  // namespace

int main() {
  struct Want {
    const char* type;
    int count;  // -1: at least one
    const char* sample;
  } want[] = {
      {"gl.waveprogram", 6, "(unused)"},
      {"gl.matrixfm", 45, "Matrix RM filter 1 output"},
      {"gl.plasma", 2, "Filter 1 Balance"},
      {"gl.chater", -1, ""},
      {"gl.hexsynth", 1, "(spare)"},
      {"gl.sawswarm", 1, "(unused)"},
      {"gl.twinstring", 2, "Low cut as before 0.8"},
      {"gl.seltmann", 1, "Stretch mode"},
      {"gl.dcosynth", 1, "Output level"},
      {"gl.flex", 1, "Effects as before 0.8"},
  };
  int total = 0;
  for (const Want& w : want) {
    const PluginInfo* info = findPlugin(w.type);
    expect(info != nullptr, (std::string(w.type) + " exists").c_str());
    if (!info) continue;
    const int n = hiddenCount(*info);
    total += n;
    std::printf("%-16s %d hidden\n", w.type, n);
    expect(w.count < 0 ? n > 0 : n == w.count, (std::string(w.type) + ": the right number of hidden parameters").c_str());
    if (*w.sample) expect(hiddenNamed(*info, w.sample), (std::string(w.type) + ": \"" + w.sample + "\" is hidden").c_str());
    for (size_t i = 0; i < info->params.size(); ++i)
      if (info->params[i].hidden) {
        const std::string p = gsf::paramPath(w.type, static_cast<int>(i));
        if (!p.empty()) {
          expect(false, (std::string(w.type) + " #" + std::to_string(i) + " hidden but has a help path " + p).c_str());
          break;
        }
      }
  }
  // nothing else is hidden
  int others = 0;
  for (const PluginInfo& info : pluginCatalog()) {
    bool listed = false;
    for (const Want& w : want) listed = listed || info.type == w.type;
    if (!listed) others += hiddenCount(info);
  }
  expect(others == 0, ("no other plugin hides a parameter (" + std::to_string(others) + ")").c_str());
  // a visible control keeps its path
  expect(!gsf::paramPath("gl.matrixfm", 0).empty(), "a visible parameter keeps its help path");
  std::printf("%d hidden in all\n", total);
  return finish();
}
