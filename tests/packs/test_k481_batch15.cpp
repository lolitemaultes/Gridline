// Gridline - K-481 batch 15 (2026-12-15): the factory banks of the second dynamics group hold exactly their target
//   of 16 presets each (Crest, Enhance, Loudness, Sidechain Ducker, Tideline, Transient Split), and no two presets of
//   one plugin share a name. A bank that grows or shrinks changes this pin with it.
#include <cstdio>
#include <set>
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../Check.h"

using namespace gl;

int main() {
  const char* const kTypes[] = {"gl.master", "gl.enhance", "gl.emphasis", "gl.scduck", "gl.tideline", "gl.transplit"};
  for (const char* t : kTypes) {
    const PluginInfo* p = findPlugin(t);
    expect(p != nullptr, (std::string(t) + " registered").c_str());
    if (!p) continue;
    expect(p->presets.size() == 16, (std::string(t) + " has exactly 16 factory presets").c_str());
    std::set<std::string> names;
    for (const auto& pr : p->presets) names.insert(pr.name);
    expect(names.size() == p->presets.size(), (std::string(t) + ": preset names are unique").c_str());
  }
  return finish();
}
