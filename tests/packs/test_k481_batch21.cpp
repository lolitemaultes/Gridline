// Gridline - K-481 batch 21 (2026-12-16): the factory banks of the Synth group hold exactly their targets (Finger Bass,
//   Pluck Model and Sample Keys 24, Plasma 48), and no two presets of one plugin share a name. A bank that grows or shrinks changes this pin with it.
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include "../../src/core/PluginInfo.h"
#include "../Check.h"

using namespace gl;

int main() {
  const std::pair<const char*, size_t> kWant[] = {{"gl.fingerbass", 24}, {"gl.plucker", 24}, {"gl.samplekeys", 24}, {"gl.plasma", 48}};
  for (const auto& [t, n] : kWant) {
    const PluginInfo* p = findPlugin(t);
    expect(p != nullptr, (std::string(t) + " registered").c_str());
    if (!p) continue;
    expect(p->presets.size() == n, (std::string(t) + " has exactly " + std::to_string(n) + " factory presets").c_str());
    std::set<std::string> names;
    for (const auto& pr : p->presets) names.insert(pr.name);
    expect(names.size() == p->presets.size(), (std::string(t) + ": preset names are unique").c_str());
  }
  return finish();
}
