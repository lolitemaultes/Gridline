// Gridline - K-481 batch 19 (2026-12-16): every Gridline Suite Mini effect holds exactly its target of 10 factory
//   presets, the Visual group holds its target (Graticule 6; Spectrogram, Level Meter, Clock, Notes 4), and no two
//   presets of one plugin share a name. A bank that grows or shrinks changes this pin with it.
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../Check.h"

using namespace gl;

int main() {
  std::vector<std::pair<std::string, size_t>> want = {
      {"gl.scope", 6}, {"gl.spectro", 4}, {"gl.meter", 4}, {"gl.clock", 4}, {"gl.notes", 4}};
  for (const auto& p : pluginCatalog())
    if (p.category == "Gridline Suite Mini") want.push_back({p.type, 10});
  expect(want.size() == 40, "35 Minis and 5 visual effects");
  for (const auto& [t, n] : want) {
    const PluginInfo* p = findPlugin(t);
    expect(p != nullptr, (t + " registered").c_str());
    if (!p) continue;
    expect(p->presets.size() == n, (t + " has exactly " + std::to_string(n) + " factory presets").c_str());
    std::set<std::string> names;
    for (const auto& pr : p->presets) names.insert(pr.name);
    expect(names.size() == p->presets.size(), (t + ": preset names are unique").c_str());
  }
  return finish();
}
