// Gridline — K-484: the single-plugin manifest (src/packs/singles.manifest) matches the catalogue.
// Every member of Gridline Suite and Suite Mini has exactly one line: its suite, the registry
// group whose code makes it (a pack, or "builtin" for the plugins of src/engine and src/app), its
// file name (the same for every format: Plasma.clap, Plasma.vst3, Plasma.component), and the
// groups of the plugins it creates itself (Junction, Flex, ...). The build makes one file per line
// (cmake/GridlineSingles.cmake), linking only the groups named, so a wrong group is a plugin that
// cannot make its own sound.
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginSuite.h"
#include "../src/core/Singles.h"
#include "../src/engine/Effects.h"
#include "../src/engine/Generators.h"
#include "../src/packs/Packs.h"
#include "Check.h"

using namespace gl;

// The groups outside the plugin's own line whose code prepares something for it (tables, sounds), as it opens and with
// each switch and list in every position: its single file has to hold them, or it plays without what they prepare.
std::set<std::string> lacking(const singles::Line& l, const std::set<std::string>& groups) {
  std::set<std::string> held{l.group}, out;
  for (const auto& u : l.uses) {
    if (u == "all") return out;
    held.insert(u);
  }
  std::vector<PluginState> states{defaultPluginState(l.type)};
  if (const PluginInfo* info = findPlugin(l.type))
    for (size_t k = 0; k < info->params.size(); ++k) {
      const ParamDesc& d = info->params[k];
      const int n = d.kind == ParamKind::Toggle ? 2 : d.kind == ParamKind::Choice ? static_cast<int>(d.choices.size()) : 0;
      for (int v = 0; v < n; ++v)
        if (static_cast<float>(v) != states[0].params[k]) states.push_back(states[0]), states.back().params[k] = static_cast<float>(v);
    }
  for (const auto& g : groups) {
    if (held.count(g) || g == "hosted") continue;
    for (const auto& st : states) {
      ChannelAux aux;
      if (packs::prepareAuxIn(g, st, aux) || aux.custom || aux.ins || !aux.samples.empty() || !aux.slices.empty()) {
        out.insert(g);
        break;
      }
    }
  }
  return out;
}

int main() {
  std::ifstream in(GRIDLINE_SINGLES_MANIFEST);
  std::stringstream ss;
  ss << in.rdbuf();
  std::string err;
  const std::vector<singles::Line> lines = singles::parseManifest(ss.str(), &err);
  expect(in.good() || in.eof(), "the manifest file is readable");
  expect(err.empty(), ("the manifest parses" + (err.empty() ? std::string() : ": " + err)).c_str());

  const std::set<std::string> groups(packs::groupNames().begin(), packs::groupNames().end());
  expect(groups.count("builtin") == 1 && groups.count("plasma") == 1 && groups.count("mini") == 1, "the registry names its groups");

  std::map<std::string, const singles::Line*> byType;
  std::set<std::string> files;
  bool unique = true, filesUnique = true;
  for (const auto& l : lines) {
    unique = byType.emplace(l.type, &l).second && unique;
    filesUnique = files.insert(l.suite + "/" + l.file).second && filesUnique;
  }
  expect(unique, "each type has one line");
  expect(filesUnique, "file names are unique within a suite");

  size_t members = 0;
  int missing = 0, wrongSuite = 0, wrongGroup = 0, wrongFile = 0, badUses = 0, unmade = 0;
  for (const auto& s : suite::suites())
    for (const auto& m : suite::members(s.id)) {
      ++members;
      auto it = byType.find(m.type);
      if (it == byType.end()) {
        std::printf("# missing: %s %s\n", m.type.c_str(), m.name.c_str());
        ++missing;
        continue;
      }
      const singles::Line& l = *it->second;
      if (l.suite != s.id) ++wrongSuite;
      const std::string g = packs::groupOfType(m.type);
      if (l.group != g) {
        std::printf("# %s: manifest group %s, registry %s\n", m.type.c_str(), l.group.c_str(), g.c_str());
        ++wrongGroup;
      }
      if (l.file != singles::fileName(m.name)) {
        std::printf("# %s: manifest file %s, expected %s\n", m.type.c_str(), l.file.c_str(), singles::fileName(m.name).c_str());
        ++wrongFile;
      }
      for (const auto& u : l.uses)
        if (u != "all" && !groups.count(u)) ++badUses;
      // The plugin is made by its group's own code.
      const bool made = m.instrument ? packs::createGeneratorIn(g, m.type) != nullptr : packs::createEffectIn(g, m.type) != nullptr;
      if (!made) {
        std::printf("# %s is not made by group %s\n", m.type.c_str(), g.c_str());
        ++unmade;
      }
    }
  int unprepared = 0;
  for (const auto& l : lines)
    for (const auto& g : lacking(l, groups)) {
      std::printf("# %s: group %s prepares its data, but its file does not hold it\n", l.type.c_str(), g.c_str());
      ++unprepared;
    }
  expect(unprepared == 0, "each file holds the groups that prepare its plugin's data");
  std::printf("# %zu members, %zu manifest lines\n", members, lines.size());
  expect(members >= 150, "both suites have their members");
  expect(missing == 0, "every member has a manifest line");
  expect(lines.size() == members, "the manifest names only members");
  expect(wrongSuite == 0, "suites match");
  expect(wrongGroup == 0, "groups match the registry");
  expect(wrongFile == 0, "file names come from the plugin names");
  expect(badUses == 0, "the groups a plugin uses exist");
  expect(unmade == 0, "each group makes its own plugins");

  // File names: letters and digits only, from the words of the name.
  expect(singles::fileName("Hi-hat") == "HiHat", "file name of Hi-hat");
  expect(singles::fileName("Turntable (old)") == "TurntableOld", "file name of Turntable (old)");
  expect(singles::fileName("Plasma") == "Plasma", "file name of Plasma");

  // Malformed lines are reported, comments and blank lines are not.
  std::string e2;
  singles::parseManifest("# comment\n\ngl.a gridline builtin A -\n", &e2);
  expect(e2.empty(), "comments and blank lines parse");
  singles::parseManifest("gl.a gridline\n", &e2);
  expect(!e2.empty(), "a short line is an error");
  const auto u = singles::parseManifest("gl.a gridline flexpack Flex builtin,plasma\n", &e2);
  expect(u.size() == 1 && u[0].uses.size() == 2 && u[0].uses[1] == "plasma", "uses are a comma list");
  return finish();
}
