// Gridline - K-477 time-knob rule (user decision 2026-12-18): what the rule may NOT change.
//
// The rule (core/TimeKnob.cpp classify): a linear knob in seconds travels by the same even log curve as one in
// milliseconds (a 5 ms offset), and a time knob with that travel keeps only ticks at least 8 % of the ring apart.
// It changes where a knob points for a value and how a drag feels; it must not change a stored value or a sound.
//
// This test pins, against hashes made before the rule (tests/fixtures/time_rule_golden.tsv, one line per machine
// kind: the C library's maths differ in their last bit, so hashes made with one library are never compared with
// another's):
//  1. every factory preset of every built-in plugin that has a knob the rule covers: its parameter values as the
//     app loads it (presetState), byte for byte, and its preset-check render (engine/PresetCheck.h: a phrase for
//     an instrument, a drum/bass/pad source for an effect, 48 kHz);
//  2. two old projects (the pre-K-476 modulation project and the 0.7.7 Terrace project): every channel's and
//     effect slot's parameter values after loading, and their export.
//
// The rows of linux-x64 were made on Ubuntu 24.04. tan, tanh and tanhf give another last bit in some versions of glibc,
// so a few renders do too. The fixture names each kind of library by a fingerprint of the three ("library" rows), and
// a kind has exact rows of its own ("linux-x64@<fingerprint>") for just the renders that differ there. Everything else,
// and everything with a library the fixture does not know, is compared with the shared rows: equal to the bit or red.
// For a red render the test prints the row it would need and how far it is from the shared render, measured with the
// four sums of time_rule_sketch.tsv.
//
//   GL_TIME_RULE_GOLDEN_WRITE=<tsv> gridline_tests_time_rule_invariance   appends this machine's hashes to <tsv>
//   GL_TIME_RULE_SKETCH_WRITE=<tsv> gridline_tests_time_rule_invariance   appends the four sums of each render to <tsv>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/TimeKnob.h"
#include "engine/PresetCheck.h"
#include "engine/Render.h"

using namespace gl;

namespace {

std::string fixturePath(const char* name) {
  for (const std::string pre : {"tests/fixtures/", "../tests/fixtures/", "../../tests/fixtures/"})
    if (std::ifstream(pre + name)) return pre + name;
  return std::string(GL_SOURCE_DIR) + "/tests/fixtures/" + name;
}

std::string readAll(const std::string& path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

struct Fnv {
  uint64_t h = 1469598103934665603ull;
  void bytes(const void* p, size_t n) {
    const auto* c = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h ^= c[i], h *= 1099511628211ull;
  }
  void floats(const std::vector<float>& v) {
    const uint64_t n = v.size();
    bytes(&n, sizeof n);
    if (!v.empty()) bytes(v.data(), v.size() * sizeof(float));
  }
  void text(const std::string& s) { bytes(s.data(), s.size() + 1); }
  std::string hex() const {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
  }
};

std::string machine() {
#if defined(__APPLE__)
  std::string os = "mac";
#elif defined(_WIN32)
  std::string os = "win";
#elif defined(__linux__) && defined(__GLIBC__)
  std::string os = "linux";
#elif defined(__linux__)
  std::string os = "linux-musl";
#else
  std::string os = "other";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
  return os + "-arm64";
#else
  return os + "-x64";
#endif
}

// Which maths this C library has: a hash over many values of tan (new in 2.35 or a little before), tanh (2.36, 2.44) and
// tanhf (2.41, with the other functions in single precision).
std::string mathsFingerprint() {
  Fnv f;
  uint64_t s = 88172645463325252ull;
  auto next = [&](double a, double b) {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return a + (b - a) * static_cast<double>(s >> 11) / 9007199254740992.0;
  };
  for (int i = 0; i < 400000; ++i) {
    const double v[3] = {std::tan(next(0, 1.5)), std::tanh(next(-3, 3)), static_cast<double>(std::tanh(static_cast<float>(next(-3, 3))))};
    f.bytes(v, sizeof v);
  }
  return f.hex();
}

// Four sums of a render, each sample added or taken away by a fixed coin. Two renders' sums are about as far apart as
// the renders themselves (the root of the sum of squares), so a few numbers per render say how large a difference is.
using Sketch = std::array<double, 4>;
Sketch sketchOf(const std::vector<float>& L, const std::vector<float>& R) {
  Sketch k{};
  uint64_t s = 0x9E3779B97F4A7C15ull;
  for (const auto* ch : {&L, &R})
    for (const float v : *ch) {
      s ^= s << 13, s ^= s >> 7, s ^= s << 17;
      for (size_t i = 0; i < k.size(); ++i) k[i] += (s >> (20 + i)) & 1 ? static_cast<double>(v) : -static_cast<double>(v);
    }
  return k;
}
double apartDb(const Sketch& a, const Sketch& b, size_t samples) {
  double e = 0;
  for (size_t i = 0; i < a.size(); ++i) e += (a[i] - b[i]) * (a[i] - b[i]);
  return 10 * std::log10(std::max(e / static_cast<double>(a.size()) / static_cast<double>(std::max<size_t>(samples, 1)), 1e-40));
}

// The knobs the rule covers: a time knob with the log travel in milliseconds or seconds, or a linear one in
// seconds from 0 up that spans at least 0.2 s (the seconds knobs that get the travel with the rule).
bool covered(const ParamDesc& d, const std::optional<timeknob::Spec>& s) {
  if (!s) return false;
  if (s->unit == timeknob::Unit::Ms && s->offset > 0) return true;
  return s->unit == timeknob::Unit::Seconds && d.scale == ParamScale::Linear && d.min >= 0 && d.max - d.min >= 0.2;
}

std::vector<const PluginInfo*> coveredPlugins(int& knobs) {
  std::vector<const PluginInfo*> out;
  knobs = 0;
  for (const PluginInfo& p : pluginCatalog()) {
    int n = 0;
    for (size_t k = 0; k < p.params.size(); ++k) {
      const ParamDesc& d = p.params[k];
      if (covered(d, timeknob::forParam(p.type, static_cast<int>(k), 120.0))) ++n;
    }
    if (n) out.push_back(&p), knobs += n;
  }
  return out;
}

void foldSongParams(Fnv& f, const Song& s) {
  for (const Channel& c : s.channels) {
    f.text(c.plugin.type);
    f.floats(c.plugin.params);
    for (const PluginState& n : c.noteFx) f.text(n.type), f.floats(n.params);
  }
  for (const MixerTrack& m : s.mixer)
    for (const auto& sl : m.slots) f.text(sl.plugin.type), f.floats(sl.plugin.params);
}

}  // namespace

int main() {
  const std::string mk = machine();
  const char* w = std::getenv("GL_TIME_RULE_GOLDEN_WRITE");
  std::map<std::string, std::string> have;
  {
    std::ifstream in(fixturePath("time_rule_golden.tsv"));
    std::string line;
    while (std::getline(in, line)) {
      const size_t b = line.rfind('\t');
      if (b != std::string::npos) have[line.substr(0, b)] = line.substr(b + 1);
    }
  }
  const std::string print = mathsFingerprint();
  const auto lib = have.find(mk + "\tlibrary\t" + print);
  std::printf("# maths of this C library: %s, %s\n", print.c_str(), lib != have.end() ? lib->second.c_str() : "not in the fixture (compared with the shared rows)");
  std::map<std::string, Sketch> sketches;
  {
    std::ifstream in(fixturePath("time_rule_sketch.tsv"));
    std::string line;
    while (std::getline(in, line)) {
      const size_t b = line.rfind('\t');
      Sketch k{};
      if (b != std::string::npos && std::sscanf(line.c_str() + b + 1, "%lf %lf %lf %lf", &k[0], &k[1], &k[2], &k[3]) == 4) sketches[line.substr(0, b)] = k;
    }
  }
  std::ofstream out, sketchOut;
  if (w) out.open(w, std::ios::app);
  if (const char* sw = std::getenv("GL_TIME_RULE_SKETCH_WRITE")) sketchOut.open(sw, std::ios::app);
  int checked = 0, differ = 0, missing = 0;
  auto check = [&](const std::string& name, const std::string& h, const std::string& apart = {}) {
    const std::string key = mk + "\t" + name;
    if (w) {
      out << key << "\t" << h << "\n";
      return;
    }
    const std::string ownKey = mk + "@" + print + "\t" + name;
    auto f = have.find(ownKey);
    if (f == have.end()) f = have.find(key);
    if (f == have.end()) {
      ++missing;
      std::printf("# no golden hash for %s on %s (this run: %s)\n", name.c_str(), mk.c_str(), h.c_str());
      return;
    }
    ++checked;
    if (f->second != h) ++differ, std::printf("# differs: %s (golden %s)%s; its row: %s\t%s\n", name.c_str(), f->second.c_str(), apart.c_str(), ownKey.c_str(), h.c_str());
  };

  // 1. factory presets
  int knobs = 0, presets = 0, renders = 0;
  const std::vector<const PluginInfo*> plugins = coveredPlugins(knobs);
  std::printf("# %d knobs the rule covers, on %d plugins\n", knobs, static_cast<int>(plugins.size()));
  expect(knobs >= 270, "the rule covers the seconds and milliseconds knobs of the audit (275)");
  for (const PluginInfo* p : plugins) {
    for (size_t i = 0; i < p->presets.size(); ++i) {
      Fnv f;
      const PluginState st = presetState(*p, i);
      f.text(st.type), f.floats(st.params), f.text(st.data);
      check(p->type + "\tpreset " + std::to_string(i) + " values", f.hex());
      ++presets;
    }
    presetcheck::checkPlugin(*p, [&](const presetcheck::Result& r, const std::vector<float>& L, const std::vector<float>& R) {
      Fnv f;
      f.floats(L), f.floats(R);
      const std::string name = p->type + "\tpreset " + std::to_string(r.index) + " render";
      const Sketch k = sketchOf(L, R);
      if (sketchOut.is_open()) {
        char b[128];
        std::snprintf(b, sizeof b, "%.17g %.17g %.17g %.17g", k[0], k[1], k[2], k[3]);
        sketchOut << name << "\t" << b << "\n";
      }
      std::string apart;
      if (const auto s = sketches.find(name); s != sketches.end()) {
        char b[96];
        std::snprintf(b, sizeof b, ", about %.0f dB full scale RMS from the shared render", apartDb(k, s->second, L.size() + R.size()));
        apart = b;
      }
      check(name, f.hex(), apart);
      ++renders;
    });
  }
  std::printf("# %d presets, %d renders\n", presets, renders);
  expect(presets > 100 && renders > 100, "the presets are there and render");

  // 2. old projects
  for (const char* name : {"k476_mod_baseline.gridline.json", "terrace_v077.gridline.json"}) {
    Song s;
    const std::string text = readAll(fixturePath(name));
    const bool ok = !text.empty() && loadProjectText(text, "", s);
    expect(ok, (std::string("the old project opens: ") + name).c_str());
    if (!ok) continue;
    Fnv f;
    foldSongParams(f, s);
    check(std::string(name) + "\tvalues", f.hex());
    RenderOptions o;
    o.sampleRate = 48000;
    o.blockSize = 512;
    o.tail = 96;
    const AudioBuffer b = renderSong(s, o);
    Fnv g;
    g.floats(b.data);
    check(std::string(name) + "\texport", g.hex());
  }

  if (w) {
    std::printf("# wrote the hashes for %s to %s\n", mk.c_str(), w);
    return finish();
  }
  std::printf("# %d hashes checked on %s, %d differ, %d without a golden\n", checked, mk.c_str(), differ, missing);
  expect(differ == 0, "every preset's values and render and both old projects' values and export are as before the rule");
  expect(mk != "linux-x64" || (checked > 0 && missing == 0), "the linux-x64 golden hashes are all there");
  return finish();
}
