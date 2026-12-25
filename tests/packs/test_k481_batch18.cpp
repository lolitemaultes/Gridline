// Gridline - K-481 batch 18 (2026-12-16): the factory banks of the Misc group hold exactly their target of 10 presets each
//   (Analyzer, Loupe, Multi FX, Mute, Stereo Matrix, Stereo Width, Tuner, Turntable, Utility), and no two presets of
//   one plugin share a name. A bank that grows or shrinks changes this pin with it.
#include <cstdio>
#include <set>
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../Check.h"

using namespace gl;

int main() {
  const char* const kTypes[] = {"gl.analyzer", "gl.edison", "gl.effector", "gl.mute",   "gl.stereomatrix",
                                "gl.stereo",   "gl.tuner",  "gl.turntablefx", "gl.utility"};
  for (const char* t : kTypes) {
    const PluginInfo* p = findPlugin(t);
    expect(p != nullptr, (std::string(t) + " registered").c_str());
    if (!p) continue;
    expect(p->presets.size() == 10, (std::string(t) + " has exactly 10 factory presets").c_str());
    std::set<std::string> names;
    for (const auto& pr : p->presets) names.insert(pr.name);
    expect(names.size() == p->presets.size(), (std::string(t) + ": preset names are unique").c_str());
  }
  return finish();
}
