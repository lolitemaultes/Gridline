// Gridline — K-484: the FL preset decoders of single-plugin files (FlpSingles.h).
#include "FlpSingles.h"
#include <algorithm>
#include <set>
#include "Flp.h"
#include "FlpEncode.h"
#include "FlpJ22.h"
#include "FlpWrapper.h"

namespace gl::flp {

namespace {
using Reg = void (*)(std::map<std::string, PluginDecoder>&);
struct Family {
  const char* name;
  const char* function;
  Reg reg;
};
// As FlpDecoderTable.cpp registers them (the k484_singles_flp test checks the two agree).
const Family kFamilies[] = {
    {"Effects", "registerEffectDecoders", registerEffectDecoders},
    {"Generators", "registerGeneratorDecoders", registerGeneratorDecoders},
    {"Effects2", "registerEffectDecoders2", registerEffectDecoders2},
    {"Generators2", "registerGeneratorDecoders2", registerGeneratorDecoders2},
    {"Decoders3", "registerDecoders3", registerDecoders3},
    {"Decoders4", "registerDecoders4", registerDecoders4},
    {"J22", "registerDecodersJ22", registerDecodersJ22},
    {"J33", "registerDecodersJ33", registerDecodersJ33},
    {"Wrapper", "registerWrapperDecoder", registerWrapperDecoder},
};
constexpr const char* kWrapper = "Fruity Wrapper";
}  // namespace

const std::vector<std::pair<std::string, std::string>>& decoderFamilies() {
  static const std::vector<std::pair<std::string, std::string>> v = [] {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Family& f : kFamilies) out.emplace_back(f.name, f.function);
    return out;
  }();
  return v;
}

std::map<std::string, std::vector<std::string>> familyNames() {
  std::map<std::string, std::vector<std::string>> out;
  for (const Family& f : kFamilies) {
    std::map<std::string, PluginDecoder> m;
    f.reg(m);
    auto& names = out[f.name];
    for (const auto& kv : m) names.push_back(kv.first);
  }
  return out;
}

const std::map<std::string, std::vector<std::string>>& encoderlessDecoders() {
  // The decoders the export has no encoder for (FL name -> the types they give).
  static const std::map<std::string, std::vector<std::string>> m = {
      {"Bassdrum", {"gl.kick"}},
      {"DrumPad", {"gl.drumkit"}},
      {"Fruit kick", {"gl.kick"}},
      {"Fruity 7 Band Equalizer", {"gl.geq", "gl.transplit"}},
      {"Fruity granulizer", {"gl.granular", "gl.grainscan"}},
      {"Fruity slicer", {"gl.slicer"}},
      {"MIDI out", {"gl.midiout"}},
  };
  return m;
}

const std::map<std::string, std::vector<std::string>>& presetsAlsoRead() {
  static const std::map<std::string, std::vector<std::string>> m = {
      {"gl.vocoder", {"gl.matrixfm"}},  // Cipher's carrier loads FM synth presets (packs/spectral/vxcarrier_dsp.cpp)
  };
  return m;
}

std::vector<std::string> decoderTypes(const std::string& flName) {
  std::set<std::string> t;
  for (const auto& e : enc::encoders())
    if (e.flName == flName && !e.glType.empty()) t.insert(e.glType);
  if (auto it = encoderlessDecoders().find(flName); it != encoderlessDecoders().end()) t.insert(it->second.begin(), it->second.end());
  return {t.begin(), t.end()};
}

using DecoderFn = bool (*)(Context&, const std::vector<Event>&, PluginMapping&);
bool sameDecoder(const PluginDecoder& a, const PluginDecoder& b) {
  if (!a || !b || a.target_type() != b.target_type()) return false;
  const DecoderFn* fa = a.target<DecoderFn>();
  const DecoderFn* fb = b.target<DecoderFn>();
  return !fa || !fb || *fa == *fb;
}

std::map<std::string, PluginDecoder> buildTable(const SingleTable& s) {
  std::map<std::string, PluginDecoder> m;
  for (const Family& f : kFamilies)
    if (s.all || std::find(s.families.begin(), s.families.end(), f.name) != s.families.end()) f.reg(m);
  if (s.all) return m;
  for (auto it = m.begin(); it != m.end();)
    it = std::binary_search(s.names.begin(), s.names.end(), it->first) ? std::next(it) : m.erase(it);
  return m;
}

namespace {
// For each FL name, the families whose registration the full table ends with. Any table built from
// those families (in table order) gives each of these names the full table's decoder: a family that
// set it last overrode every earlier one and no later one overrides it.
std::map<std::string, std::set<std::string>> winners() {
  std::map<std::string, std::set<std::string>> out;
  const auto& full = decoders();
  for (const Family& f : kFamilies) {
    std::map<std::string, PluginDecoder> m;
    f.reg(m);
    for (const auto& [name, dec] : m)
      if (auto it = full.find(name); it != full.end() && sameDecoder(dec, it->second)) out[name].insert(f.name);
  }
  return out;
}
}  // namespace

SingleTable singleTable(const std::string& type, bool all) {
  SingleTable s;
  s.type = type;
  s.all = all;
  if (all) return s;
  std::set<std::string> wanted = {type};
  if (auto it = presetsAlsoRead().find(type); it != presetsAlsoRead().end()) wanted.insert(it->second.begin(), it->second.end());
  const auto fam = familyNames();
  std::set<std::string> keep = {kWrapper};
  for (const auto& [f, names] : fam)
    for (const auto& n : names)
      for (const auto& t : decoderTypes(n))
        if (wanted.count(t)) keep.insert(n);
  const auto win = winners();
  std::set<std::string> needed;
  for (const auto& n : keep)
    if (auto it = win.find(n); it != win.end()) needed.insert(it->second.begin(), it->second.end());
  for (const Family& f : kFamilies)
    if (needed.count(f.name)) s.families.push_back(f.name);
  s.names.assign(keep.begin(), keep.end());
  return s;
}

std::string singlesFlpText(const std::vector<std::pair<std::string, bool>>& types) {
  std::string out =
      "# K-484: the FL preset decoders each single-plugin file keeps (src/core/flp/FlpSingles.h).\n"
      "# type <TAB> decoder families (\"all\": the whole table) <TAB> FL plugin names kept, \"|\" between.\n"
      "# Written with `gridline suite-info --flp src/packs/singles.manifest`; the k484_singles_flp test\n"
      "# checks it. A new FL decoder or a new suite member: write it again.\n";
  for (const auto& [type, all] : types) {
    const SingleTable s = singleTable(type, all);
    std::string fams, names;
    for (const auto& f : s.families) fams += (fams.empty() ? "" : ",") + f;
    for (const auto& n : s.names) names += (names.empty() ? "" : "|") + n;
    out += type + "\t" + (s.all ? std::string("all") : fams) + "\t" + (s.all ? std::string("-") : names) + "\n";
  }
  return out;
}

}  // namespace gl::flp
