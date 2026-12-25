// Gridline - K-611: a preset file without saved extras loaded into a new plugin. Some plugins mark a new instance in its
// data (Crest: the newer law of its controls). An old preset has no mark, so the new instance's must go, or the preset
// would sound different from how it was saved. A sampler keeps its sample, an instrument its pattern.
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Presets.h"
#include "../../src/engine/Effects.h"
#include "../Check.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace gl;

namespace {
// Crest over a tone while one of its controls moves: where the marked law and the one from before differ.
std::vector<float> moved(PluginState st, int param, float to) {
  constexpr double kRate = 48000;
  auto fx = createEffect(st.type);
  ProcessContext ctx;
  ctx.sampleRate = kRate;
  fx->prepareHost(st, kRate);
  std::vector<float> l(24000), r;
  for (size_t i = 0; i < l.size(); ++i) l[i] = static_cast<float>(0.5 * std::sin(0.05 * static_cast<double>(i)) + 0.3 * std::sin(0.4 * static_cast<double>(i)));
  r = l;
  for (size_t i = 0; i < l.size(); i += 480) {
    if (i == 12000) st.params[static_cast<size_t>(param)] = to;
    fx->process(st, ctx, &l[i], &r[i], 480);
  }
  return l;
}
}  // namespace

int main(int argc, char** argv) {
  const PluginInfo& crest = *findPlugin("gl.master");
  expect(!crest.defaultData.empty(), "Crest marks a new instance");
  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_k611_mark").string();
  std::filesystem::create_directories(dir);
  PluginState before = defaultPluginState("gl.master"), back;
  before.data.clear();
  expect(savePresetFile(dir + "/old.glpreset", before) && loadPreset(dir + "/old.glpreset", "gl.master", back) && back.data.empty(), "a Crest preset file from before has no mark");
  expect(loadedPresetData(crest, back.data, crest.defaultData).empty(), "loaded into a new Crest it stays without");
  expect(loadedPresetData(crest, crest.defaultData, "") == crest.defaultData, "a preset file of a new Crest loaded into an old one brings the mark");
  const PluginInfo& sampler = *findPlugin("gl.sampler");
  expect(loadedPresetData(sampler, "", "a.wav") == "a.wav", "a sampler keeps its sample");
  expect(loadedPresetData(sampler, "b.wav", "a.wav") == "b.wav", "a preset with its own data brings it");
  // Preset files saved by 0.8.0 b16 itself (Crest's own save button; Drum crest): from a Crest added there, and from one
  // of an older song, without the mark.
  const std::string fixtures = argc > 1 ? argv[1] : "tests/fixtures";
  PluginState marked, plain;
  expect(loadPreset(fixtures + "/k611_b16_crest.json", "gl.master", marked) && marked.data == crest.defaultData, "b16: a new Crest's preset has the mark");
  expect(loadPreset(fixtures + "/k611_b16_crest_unmarked.json", "gl.master", plain) && plain.data.empty() && plain.params == marked.params, "b16: an older Crest's preset has none, all else is equal");
  const auto into = [&](PluginState st, const std::string& current) {  // as the preset menus load it into a Crest with that data
    st.data = loadedPresetData(crest, st.data, current);
    return st;
  };
  int param = -1;
  for (size_t k = 0; k < crest.params.size(); ++k)
    if (crest.params[k].name == "Master attack curve (ref.)") param = static_cast<int>(k);
  expect(param >= 0, "Crest has the control");
  if (param >= 0) {
    const float to = crest.params[static_cast<size_t>(param)].max;
    const std::vector<float> older = moved(plain, param, to), newer = moved(marked, param, to);
    expect(older != newer, "the two laws sound different while a control moves");
    expect(moved(into(plain, crest.defaultData), param, to) == older, "b16: the older preset in a new Crest sounds as it was saved");
    expect(moved(into(marked, ""), param, to) == newer, "b16: the newer preset in an older Crest too");
  }
  return finish();
}
