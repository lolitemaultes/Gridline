// Gridline - K-401 review: states saved before the editor makeovers load unchanged.
//
// tests/fixtures/k401_main_states.json was written by the build of main the makeovers start from:
// for each plugin whose editor was redrawn, one saved plugin state (every parameter away from its
// default) and the parameter table (name, range, default, kind, scale, number of choices). This
// test loads each state the way a project load does and checks every value survives, and that
// the parameter tables (ids, order, ranges, defaults) are still the same.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include "Check.h"
#include "../src/core/Json.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/Project.h"

using namespace gl;

int main(int argc, char** argv) {
  const std::string path = argc > 1 ? argv[1] : "tests/fixtures/k401_main_states.json";
  std::ifstream in(path);
  std::stringstream ss;
  ss << in.rdbuf();
  Json root;
  expect(jsonParse(ss.str(), root), "fixture parses");
  const Json* list = root.find("plugins");
  expect(list && list->is(Json::Type::Array) && !list->array.empty(), "fixture lists plugins");
  if (!list || !list->is(Json::Type::Array)) return finish();
  for (const Json& e : list->array) {
    const Json* js = e.find("state");
    const Json* table = e.find("table");
    if (!js || !table) {
      expect(false, "fixture entry has a state and a table");
      continue;
    }
    const std::string type = js->text("type");
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (type + ": still registered").c_str());
    if (!info) continue;
    // Parameter table: same count, names, ranges, defaults, kinds, scales, choice counts.
    // (A default worked out with the maths library can differ in its last bit on another libc: the
    // stored value is compared to 1e-9 of it; saved values below stay bit for bit.)
    auto closeDef = [](double a, double b) { return a == b || std::fabs(a - b) <= 1e-9 * std::max(std::fabs(a), std::fabs(b)); };
    bool sameTable = table->array.size() == info->params.size();
    std::string firstDiff;
    for (size_t i = 0; sameTable && i < table->array.size(); ++i) {
      const auto& row = table->array[i].array;
      const ParamDesc& d = info->params[i];
      const bool same = row.size() == 7 && row[0].str == d.name && row[1].number == d.min && row[2].number == d.max &&
                        closeDef(row[3].number, d.def) && static_cast<int>(row[4].number) == static_cast<int>(d.kind) &&
                        static_cast<int>(row[5].number) == static_cast<int>(d.scale) &&
                        static_cast<size_t>(row[6].number) == d.choices.size();
      if (!same) sameTable = false, firstDiff = " (first difference at parameter " + std::to_string(i) + ")";
    }
    expect(sameTable, (type + ": parameter ids, order, ranges and defaults unchanged" + firstDiff).c_str());
    // The saved state loads with every value as saved.
    const PluginState st = pluginStateFromJson(*js);
    const Json* saved = js->find("params");
    bool allKept = saved && st.params.size() == info->params.size() && saved->array.size() == info->params.size();
    int lost = -1;
    for (size_t i = 0; allKept && i < saved->array.size(); ++i)
      if (static_cast<float>(saved->array[i].number) != st.params[i]) allKept = false, lost = static_cast<int>(i);
    expect(allKept, (type + ": every saved parameter value survives the load" + (lost >= 0 ? " (lost " + std::to_string(lost) + ")" : "")).c_str());
    // And saves back to the same document.
    expect(jsonCompact(pluginStateToJson(st)) == jsonCompact(*js), (type + ": saves back unchanged").c_str());
  }
  return finish();
}
