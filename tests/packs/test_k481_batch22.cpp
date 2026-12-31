// Gridline - K-481 batch 22 (2026-12-16): the factory banks of the Modulation group hold exactly their target of 20 presets
//   each (Auto Pan, Bucket Chorus, Chorus, Ensemble, Flanger, Freq Shifter, Phaser, Retro Phaser, Shuttle, Swirl), and
//   no two presets of one plugin share a name. A bank that grows or shrinks changes this pin with it.
#include <cstdio>
#include <set>
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../Check.h"

using namespace gl;

int main() {
  const char* const kTypes[] = {"gl.autopan", "gl.bbdchorus", "gl.chorus",  "gl.ensemble", "gl.flanger",
                                "gl.freqshift", "gl.phaser",   "gl.vphaser", "gl.timegate", "gl.swirl"};
  for (const char* t : kTypes) {
    const PluginInfo* p = findPlugin(t);
    expect(p != nullptr, (std::string(t) + " registered").c_str());
    if (!p) continue;
    expect(p->presets.size() == 20, (std::string(t) + " has exactly 20 factory presets").c_str());
    std::set<std::string> names;
    for (const auto& pr : p->presets) names.insert(pr.name);
    expect(names.size() == p->presets.size(), (std::string(t) + ": preset names are unique").c_str());
  }
  return finish();
}
