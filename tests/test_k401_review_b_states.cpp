// Gridline - the redesigned editors of Kick, Snare, Hi-Hat, Clap, Clipper, Stereo Width, Maximizer,
// Auto Pan, Pluck, Granular, Shuttle, Sub Focus, Graphic EQ, Freq Shifter, Analyzer and Tuner change
// only how the plugins look. A state saved before the redesign (tests/fixtures/k401b_saved_states.json,
// written by the parameter tables of 0.7.8) must load with every parameter value unchanged, and every
// parameter must keep its name, kind, range, default and choices, so old projects, presets and
// automation open and sound the same. Parameters a later feature appends after the 0.7.8 ones are
// allowed only where kLater lists them by name, in order; a loaded old state holds their defaults.
//   gridline_tests_k401_review_b_states            check against the fixture
//   gridline_tests_k401_review_b_states --write F  write the fixture (only from a 0.7.8 tree)
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/Project.h"

using namespace gl;

namespace {

const char* const kTypes[] = {"gl.kick",    "gl.snare",    "gl.hat",     "gl.clap",     "gl.clipper",  "gl.stereo",
                              "gl.maximizer", "gl.autopan", "gl.pluck",  "gl.granular", "gl.timegate", "gl.lowlift",
                              "gl.geq",     "gl.freqshift", "gl.analyzer", "gl.tuner"};

// Parameters appended after 0.7.8, per type, in order (nothing else may be added).
struct Later {
  const char* type;
  std::vector<const char*> names;
};
const Later kLater[] = {
    {"gl.timegate", {"Follow Kerf", "Kerf channel", "Gate open"}},  // K-504: Shuttle follows Kerf
};
const std::vector<const char*>* laterOf(const std::string& ty) {
  for (const Later& l : kLater)
    if (ty == l.type) return &l.names;
  return nullptr;
}

// A value away from the default for every parameter, so a load that falls back to defaults is caught.
float savedValue(const ParamDesc& d, size_t i) {
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    if (n <= 1) return static_cast<float>(d.def);
    const int v = (static_cast<int>(std::lround(d.def)) + 1 + static_cast<int>(i) % (n - 1)) % n;
    return static_cast<float>(v);
  }
  const double f = 0.23 + 0.5 * std::fmod(static_cast<double>(i) * 0.37, 1.0);
  return static_cast<float>(d.clamp(d.min + (d.max - d.min) * f));
}

Json describe(const ParamDesc& d) {
  Json o = Json::makeObject();
  o.object["name"] = Json::makeString(d.name);
  o.object["kind"] = Json::makeNumber(static_cast<double>(static_cast<int>(d.kind)));
  o.object["scale"] = Json::makeNumber(static_cast<double>(static_cast<int>(d.scale)));
  o.object["min"] = Json::makeNumber(d.min);
  o.object["max"] = Json::makeNumber(d.max);
  o.object["def"] = Json::makeNumber(d.def);
  Json ch = Json::makeArray();
  for (const auto& c : d.choices) ch.array.push_back(Json::makeString(c));
  o.object["choices"] = ch;
  return o;
}

bool near(double a, double b) { return std::fabs(a - b) <= 1e-6 * std::max(1.0, std::fabs(b)); }

int write(const char* path) {
  Json root = Json::makeArray();
  for (const char* ty : kTypes) {
    const PluginInfo* info = findPlugin(ty);
    if (!info) return 2;
    PluginState st;
    st.type = ty;
    Json params = Json::makeArray();
    for (size_t i = 0; i < info->params.size(); ++i) {
      st.params.push_back(savedValue(info->params[i], i));
      params.array.push_back(describe(info->params[i]));
    }
    Json e = Json::makeObject();
    e.object["state"] = pluginStateToJson(st);
    e.object["params"] = params;
    root.array.push_back(e);
  }
  std::ofstream(path) << jsonStringify(root, 1) << "\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--write") return write(argv[2]);
  std::ifstream in("tests/fixtures/k401b_saved_states.json");
  std::stringstream ss;
  ss << in.rdbuf();
  Json root;
  expect(jsonParse(ss.str(), root) && root.is(Json::Type::Array) && root.array.size() == std::size(kTypes), "fixture reads: 16 saved states");
  for (const Json& e : root.array) {
    const Json* js = e.find("state");
    const Json* jp = e.find("params");
    if (!js || !jp) {
      expect(false, "fixture entry has state and params");
      continue;
    }
    PluginState st = pluginStateFromJson(*js);
    normalizePluginState(st);
    const PluginInfo* info = findPlugin(st.type);
    const std::string ty = st.type;
    expect(info != nullptr, (ty + ": still registered").c_str());
    if (!info) continue;
    const std::vector<const char*>* later = laterOf(ty);
    const size_t added = later ? later->size() : 0;
    expect(info->params.size() == jp->array.size() + added, (ty + ": same parameter count as 0.7.8").c_str());
    bool laterOk = info->params.size() == jp->array.size() + added;
    for (size_t k = 0; laterOk && k < added; ++k) {
      const size_t i = jp->array.size() + k;
      laterOk = info->params[i].name == (*later)[k] && st.params.size() > i && near(st.params[i], info->params[i].def);
    }
    if (later) expect(laterOk, (ty + ": the parameters added after 0.7.8 are the listed ones, at the end, at their defaults").c_str());
    expect(st.params.size() == info->params.size(), (ty + ": loaded state has every parameter").c_str());
    const Json* saved = js->find("params");
    bool valuesSame = saved && saved->is(Json::Type::Array) && saved->array.size() + added == st.params.size();
    bool descSame = info->params.size() == jp->array.size() + added;
    for (size_t i = 0; valuesSame && i < saved->array.size(); ++i)
      if (!near(st.params[i], saved->array[i].number)) {
        std::printf("# %s param %zu: saved %g loaded %g\n", ty.c_str(), i, saved->array[i].number, static_cast<double>(st.params[i]));
        valuesSame = false;
      }
    for (size_t i = 0; descSame && i < jp->array.size(); ++i) {
      const ParamDesc& d = info->params[i];
      const Json& o = jp->array[i];
      bool same = o.text("name") == d.name && near(o.num("kind", -1), static_cast<int>(d.kind)) &&
                  near(o.num("scale", -1), static_cast<int>(d.scale)) && near(o.num("min", 1e300), d.min) &&
                  near(o.num("max", 1e300), d.max) && near(o.num("def", 1e300), d.def);
      const Json* ch = o.find("choices");
      same = same && ch && ch->array.size() == d.choices.size();
      for (size_t c = 0; same && c < d.choices.size(); ++c) same = ch->array[c].str == d.choices[c];
      if (!same) {
        std::printf("# %s param %zu (%s) differs from 0.7.8\n", ty.c_str(), i, d.name.c_str());
        descSame = false;
      }
    }
    expect(valuesSame, (ty + ": every saved value loads unchanged").c_str());
    expect(descSame, (ty + ": every parameter keeps its name, kind, range, default and choices").c_str());
  }
  return finish();
}
