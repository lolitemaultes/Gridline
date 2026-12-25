// Gridline — K-484: the FL preset decoders a single-plugin file keeps (src/packs/singles.decoders,
// core/flp/FlpSingles.h). The checked-in table matches the decoders and the manifest; every FL
// decoder's types are known; the families listed here are FlpDecoderTable.cpp's, in its order; and
// each single's table gives every FL plugin that decodes to its type the full table's decoder.
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../src/core/Singles.h"
#include "../src/core/flp/Flp.h"
#include "../src/core/flp/FlpSingles.h"
#include "Check.h"

using namespace gl;

namespace {
std::string readFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
}  // namespace

int main() {
  const auto lines = singles::parseManifest(readFile(GRIDLINE_SINGLES_MANIFEST));
  std::vector<std::pair<std::string, bool>> types;
  for (const auto& l : lines) {
    bool all = false;
    for (const auto& u : l.uses) all = all || u == "all";
    types.emplace_back(l.type, all);
  }
  expect(types.size() >= 150, "the manifest lists the singles");
  expect(readFile(GRIDLINE_SINGLES_FLP) == flp::singlesFlpText(types),
         "src/packs/singles.decoders is current (gridline suite-info --flp src/packs/singles.manifest)");

  // The families are the full table's, in its order.
  const auto& full = flp::decoders();
  flp::SingleTable everything;
  everything.all = true;
  const auto rebuilt = flp::buildTable(everything);
  bool same = rebuilt.size() == full.size();
  for (const auto& [name, dec] : full) {
    auto it = rebuilt.find(name);
    same = same && it != rebuilt.end() && flp::sameDecoder(dec, it->second);
  }
  expect(same, "the decoder families rebuild the full table, decoder for decoder");

  // Every decoder's types are known (export encoders or the list of the others).
  int unknown = 0;
  for (const auto& [name, dec] : full)
    // ("": sampler and layer channels in a project; preset import never decodes an empty name)
    if (name != "Fruity Wrapper" && !name.empty() && flp::decoderTypes(name).empty()) {
      std::printf("# no type known for FL decoder '%s'\n", name.c_str());
      ++unknown;
    }
  expect(unknown == 0, "every FL decoder's types are known");

  // Each single: the FL plugins that decode to its type get the full table's decoder.
  int wrong = 0, kept = 0;
  for (const auto& [type, all] : types) {
    const flp::SingleTable s = flp::singleTable(type, all);
    const auto table = flp::buildTable(s);
    for (const auto& [name, dec] : full) {
      const auto t = flp::decoderTypes(name);
      bool mine = name == "Fruity Wrapper" || all;
      for (const auto& x : t) mine = mine || x == type;
      if (!mine) continue;
      ++kept;
      auto it = table.find(name);
      if (it == table.end() || !flp::sameDecoder(dec, it->second)) {
        std::printf("# %s: FL plugin '%s' not decoded as the full table does\n", type.c_str(), name.c_str());
        ++wrong;
      }
    }
    if (!all && table.size() != s.names.size()) ++wrong;
  }
  std::printf("# %d FL plugins checked across the singles\n", kept);
  expect(wrong == 0, "each single decodes its own FL presets as Gridline does");
  return finish();
}
