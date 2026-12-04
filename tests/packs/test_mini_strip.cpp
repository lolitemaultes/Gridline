// Gridline - Suite Mini editors (the Strip layout): the redrawn editors change nothing a project,
// a preset or the stand-in mapping depends on.
//  1. Every one of the 35 keeps its parameters exactly: count, order, names, units, ranges,
//     defaults, kinds, scales, choices, and its factory presets (pinned in a fixture written by
//     the code before the redraw: tests/fixtures/mini_strip_params.txt).
//  2. States saved before the redraw (tests/fixtures/mini_strip_states.json: a full state with
//     every value away from its default, and a short state from an older version) load with every
//     parameter identical, the missing ones at their defaults.
//  3. The sound: each plugin's default state and every factory preset render the same signal
//     twice with the same result; with GRIDLINE_MINI_RENDER_DUMP=<file> the test writes one hash
//     per render (compare a dump from before a change with one from after it: bit-identical).
// GRIDLINE_MINI_STRIP_WRITE=<dir> writes the two fixtures (run once, on the code before a change).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/packs/mini/mini.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::mini;

namespace {

std::string fmtD(double v) {
  char b[48];
  std::snprintf(b, sizeof b, "%.9g", v);
  return b;
}

// One line per parameter and preset of a plugin.
std::string fingerprint(const PluginInfo& p) {
  std::ostringstream o;
  o << p.type << " params " << p.params.size() << " width " << fmtD(p.editorWidth) << "\n";
  for (size_t k = 0; k < p.params.size(); ++k) {
    const ParamDesc& d = p.params[k];
    o << "  " << k << " '" << d.name << "' '" << d.unit << "' " << fmtD(d.min) << " " << fmtD(d.max) << " " << fmtD(d.def) << " kind "
      << static_cast<int>(d.kind) << " scale " << static_cast<int>(d.scale);
    for (const auto& c : d.choices) o << " |" << c;
    o << "\n";
  }
  for (const auto& pr : p.presets) {
    o << "  preset '" << pr.name << "'";
    for (const auto& [k, v] : pr.values) o << " " << k << "=" << fmtD(v);
    o << "\n";
  }
  return o.str();
}

// A value away from the default, inside the range, the same on every computer.
float awayValue(const ParamDesc& d, size_t k) {
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    return n > 1 ? static_cast<float>((static_cast<int>(d.def) + 1 + static_cast<int>(k) % (n - 1)) % n) : static_cast<float>(d.def);
  }
  const double f = 0.17 + 0.61 * static_cast<double>((k * 7) % 11) / 10.0;
  double v = d.min + (d.max - d.min) * f;
  if (std::fabs(v - d.def) < 1e-6) v = d.min + (d.max - d.min) * 0.5 * f;
  return static_cast<float>(d.clamp(v));
}

uint64_t fnv(const std::vector<float>& a, uint64_t h = 1469598103934665603ull) {
  for (float x : a) {
    uint32_t u;
    std::memcpy(&u, &x, 4);
    for (int i = 0; i < 4; ++i) h = (h ^ ((u >> (8 * i)) & 0xffu)) * 1099511628211ull;
  }
  return h;
}

// A test signal: a decaying chord with noise bursts (hits for the dynamics), two seconds, stereo.
void signal(std::vector<float>& L, std::vector<float>& R) {
  const size_t n = 96000;
  L.assign(n, 0.0f);
  R.assign(n, 0.0f);
  uint32_t seed = 12345;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / 48000.0;
    const double ph = std::fmod(t, 0.25);
    const double env = std::exp(-ph * 14.0);
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    const double nz = static_cast<double>(static_cast<int32_t>(seed)) / 2147483648.0;
    const double s = 0.3 * std::sin(2 * 3.14159265358979 * 110 * t) + 0.2 * std::sin(2 * 3.14159265358979 * 277 * t) + 0.25 * nz * (ph < 0.02 ? 1 : 0.05);
    L[i] = static_cast<float>(s * env);
    R[i] = static_cast<float>(0.8 * s * env + 0.05 * std::sin(2 * 3.14159265358979 * 660 * t));
  }
}

uint64_t render(const PluginState& s) {
  auto fx = createEffect(s.type);
  if (!fx) return 0;
  std::vector<float> L, R;
  signal(L, R);
  ProcessContext c;
  c.sampleRate = 48000.0;
  for (size_t off = 0; off < L.size(); off += 256) {
    const int n = static_cast<int>(std::min<size_t>(256, L.size() - off));
    fx->process(s, c, L.data() + off, R.data() + off, n);
  }
  return fnv(R, fnv(L));
}

std::string readFile(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

}  // namespace

int main() {
  const char* writeDir = std::getenv("GRIDLINE_MINI_STRIP_WRITE");
  const std::string fxParams = "tests/fixtures/mini_strip_params.txt", fxStates = "tests/fixtures/mini_strip_states.json";

  // ---- fixtures (written once, by the code before the redraw) ----
  if (writeDir) {
    std::string all;
    Json states = Json::makeObject();
    for (const Entry& e : kEntries) {
      const PluginInfo* p = findPlugin(e.type);
      if (!p) continue;
      all += fingerprint(*p);
      PluginState full = defaultPluginState(e.type);
      for (size_t k = 0; k < full.params.size(); ++k) full.params[k] = awayValue(p->params[k], k);
      PluginState shortS = full;
      shortS.params.resize(full.params.size() / 2);
      Json o = Json::makeObject();
      o.object["full"] = pluginStateToJson(full);
      o.object["short"] = pluginStateToJson(shortS);
      states.object[e.type] = o;
    }
    std::ofstream(std::string(writeDir) + "/mini_strip_params.txt") << all;
    std::ofstream(std::string(writeDir) + "/mini_strip_states.json") << jsonStringify(states) << "\n";
    std::printf("# fixtures written to %s\n", writeDir);
  }

  // ---- 1. parameters and presets as before ----
  {
    const std::string want = readFile(fxParams);
    expect(!want.empty(), "the parameter fixture is there");
    std::string got;
    int n = 0;
    for (const Entry& e : kEntries)
      if (const PluginInfo* p = findPlugin(e.type)) got += fingerprint(*p), ++n;
    expect(n == 35, "all 35 Mini plugins are in the catalogue");
    if (got != want) {
      // First differing line, to show what moved.
      std::istringstream a(got), b(want);
      std::string la, lb;
      while (std::getline(a, la) && std::getline(b, lb))
        if (la != lb) {
          std::printf("# now:    %s\n# before: %s\n", la.c_str(), lb.c_str());
          break;
        }
    }
    expect(got == want, "every parameter (id, order, name, unit, range, default, kind, scale, choices) and preset is unchanged");
  }

  // ---- 2. states saved before the redraw load identically ----
  {
    Json root;
    const bool parsed = jsonParse(readFile(fxStates), root) && root.is(Json::Type::Object);
    expect(parsed, "the saved-state fixture parses");
    int fullOk = 0, shortOk = 0;
    for (const Entry& e : kEntries) {
      const PluginInfo* p = findPlugin(e.type);
      if (!p || !parsed) continue;
      auto it = root.object.find(e.type);
      if (it == root.object.end()) {
        std::printf("# %s: no saved state\n", e.type);
        continue;
      }
      PluginState full = pluginStateFromJson(it->second.object["full"]);
      PluginState shortS = pluginStateFromJson(it->second.object["short"]);
      normalizePluginState(full);
      normalizePluginState(shortS);
      bool fo = full.type == e.type && full.params.size() == p->params.size();
      bool so = shortS.type == e.type && shortS.params.size() == p->params.size();
      for (size_t k = 0; fo && k < p->params.size(); ++k)
        if (full.params[k] != awayValue(p->params[k], k)) fo = false, std::printf("# %s full: param %zu %g\n", e.type, k, full.params[k]);
      const size_t half = p->params.size() / 2;
      for (size_t k = 0; so && k < p->params.size(); ++k) {
        const float want = k < half ? awayValue(p->params[k], k) : static_cast<float>(p->params[k].def);
        if (shortS.params[k] != want) so = false, std::printf("# %s short: param %zu %g (want %g)\n", e.type, k, shortS.params[k], want);
      }
      fullOk += fo;
      shortOk += so;
    }
    expect(fullOk == 35, "a full state saved before the redraw loads with every parameter identical (35 plugins)");
    expect(shortOk == 35, "an older, shorter state loads its values and fills the rest with the defaults (35 plugins)");
  }

  // ---- 3. the sound: default and every preset, rendered twice the same; dump for before / after ----
  {
    const char* dump = std::getenv("GRIDLINE_MINI_RENDER_DUMP");
    std::string lines;
    bool same = true, made = true;
    int renders = 0;
    for (const Entry& e : kEntries) {
      const PluginInfo* p = findPlugin(e.type);
      if (!p) continue;
      std::vector<std::pair<std::string, PluginState>> cases;
      cases.push_back({"default", defaultPluginState(e.type)});
      for (const auto& pr : p->presets) {
        PluginState s = defaultPluginState(e.type);
        for (const auto& [k, v] : pr.values) s.params[static_cast<size_t>(k)] = v;
        cases.push_back({pr.name, s});
      }
      for (const auto& [name, s] : cases) {
        const uint64_t h1 = render(s), h2 = render(s);
        if (h1 == 0) made = false;
        if (h1 != h2) same = false, std::printf("# %s %s renders differ\n", e.type, name.c_str());
        char b[64];
        std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h1));
        lines += std::string(e.type) + " '" + name + "' " + b + "\n";
        ++renders;
      }
    }
    if (dump) std::ofstream(dump) << lines;
    expect(made, "every Mini plugin is created");
    expect(same && renders > 35 * 3, "the default state and every factory preset render the same twice");
  }
  return finish();
}
