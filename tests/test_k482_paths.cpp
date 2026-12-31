// K-482 H1 (GSF step 0): the path grammar and the static registry (windows, bars, commands, plugins,
// parameters, settings). Every element named before the app draws has one valid, unique path.
#include <map>
#include <set>
#include <string>

#include "Check.h"
#include "core/GsfPath.h"
#include "core/GsfRegistry.h"
#include "core/Keymap.h"
#include "core/LayoutHomes.h"
#include "core/PluginInfo.h"
#include "core/Settings.h"

using namespace gl;

namespace {

bool roundTrips(const std::string& s) {
  gsf::Path p;
  return gsf::parse(s, p) && gsf::format(p) == s;
}

void grammar() {
  // CANON's examples, and the help plan's keys.
  for (const char* s : {"mixer/strips/strip[#mixer:3]/pan", "mixer/inspector/sends/row[#mixer:4]/pre", "menuBar/file/save",
                        "channelSettings[#channel:12]/editor/osc1/level", "mixer/strips/strip[#mixer:*]/pan",
                        "slot[#mixer:3/fx:2]", "panel.trackRack/rows/row[#track:41]/volume", "contextMenu.strip/rename",
                        "plugin[gl.plasma]/params/filter1Freq", "plugin[gl.slicer]/params/slice{n}Pitch", "cmd:file.render",
                        "plugin[gl.pads]/params/pad{n}Layer{m}On", "plugin[gl.amprack]/params/module{n}P{m}",
                        "type:knob.bipolar", "block:meterBank/peak", "settings/audio/bufferSize", "mixer"}) {
    expect(roundTrips(s), (std::string("round trip: ") + s).c_str());
    expect(gsf::valid(s), (std::string("valid: ") + s).c_str());
  }
  // Labels, positions and stray syntax are not paths.
  for (const char* s : {"", "Mixer", "mixer/Strip 3/pan", "mixer//pan", "mixer/", "/mixer", "mixer/strip[3]/pan",
                        "mixer/strip[#mixer]/pan", "mixer/strip[#mixer:]/pan", "mixer/strip[#:3]/pan", "mixer/strip[#mixer:3",
                        "mixer/strip[#mixer:3]x/pan", "cmd:", "type:", "block:", "nope:x", "mixer/pan level", "mixer/1pan",
                        "plugin[]/params/x", "mixer/strip[#mixer:3/]/pan",
                        // {m}: a second number, after {n} and apart from it
                        "plugin[gl.x]/params/a{n}B{n}", "plugin[gl.x]/params/a{m}", "plugin[gl.x]/params/a{m}B{n}",
                        "plugin[gl.x]/params/a{n}{m}", "plugin[gl.x]/params/a{n}B{m}C{m}"}) {
    std::string err;
    expect(!gsf::valid(s, &err) && !err.empty(), (std::string("rejected: '") + s + "'").c_str());
  }
  expect(gsf::templateOf("mixer/strips/strip[#mixer:3]/pan") == "mixer/strips/strip[#mixer:*]/pan", "template: one id");
  expect(gsf::templateOf("mixer/slots/slot[#mixer:3/fx:2]/bypass") == "mixer/slots/slot[#mixer:*/fx:*]/bypass", "template: nested ids");
  expect(gsf::templateOf("plugin[gl.plasma]/params/filter1Freq") == "plugin[gl.plasma]/params/filter1Freq", "template: type keys stay");
  expect(gsf::matches("mixer/strips/strip[#mixer:*]/pan", "mixer/strips/strip[#mixer:7]/pan"), "matches: template covers a strip");
  expect(!gsf::matches("mixer/strips/strip[#mixer:*]/pan", "mixer/strips/strip[#track:7]/pan"), "matches: other kind is not covered");
  expect(!gsf::matches("mixer/strips/strip[#mixer:*]/pan", "mixer/strips/strip[#mixer:7]/volume"), "matches: other control");
  expect(gsf::matches("mixer/strips/strip[#mixer:7]/pan", "mixer/strips/strip[#mixer:7]/pan"), "matches: exact");
  expect(!gsf::matches("mixer/strips/strip[#mixer:7]/pan", "mixer/strips/strip[#mixer:8]/pan"), "matches: exact id only");
  expect(gsf::parentOf("mixer/strips/strip[#mixer:3]/pan") == "mixer/strips/strip[#mixer:3]", "parent");
  expect(gsf::parentOf("mixer").empty() && gsf::parentOf("cmd:file.save").empty(), "parent: top and prefixed");
  // Transient keys (B1): valid on screen and in tests, refused in saved data; their template is savable.
  expect(gsf::valid("notifications/card[~toast:12]"), "transient: valid");
  expect(gsf::transient("notifications/card[~toast:12]") && !gsf::transient("mixer/strips/strip[#mixer:3]/pan"), "transient: detected");
  std::string terr;
  expect(!gsf::savable("notifications/card[~toast:12]", &terr) && terr.find("can't be saved") != std::string::npos, "transient: not savable");
  expect(gsf::savable("notifications/card[~toast:*]") && gsf::savable("mixer/strips/strip[#mixer:3]/pan"), "savable: templates and stable ids");
  expect(gsf::templateOf("pianoRoll/notes/note[~note:17]/velocity") == "pianoRoll/notes/note[~note:*]/velocity", "transient: template");
  expect(gsf::matches("pianoRoll/notes/note[~note:*]/velocity", "pianoRoll/notes/note[~note:17]/velocity"), "transient: matched by its template");
  expect(!gsf::matches("pianoRoll/notes/note[#note:*]/velocity", "pianoRoll/notes/note[~note:17]/velocity"), "transient: not a stable id's template");
  expect(!gsf::valid("x/card[~:3]") && !gsf::valid("x/card[~toast:]"), "transient: malformed rejected");
  expect(gsf::camel("Filter 1 Freq") == "filter1Freq", "camel: words and digits");
  expect(gsf::camel("Top bar (menus and transport)") == "topBar", "camel: parentheses dropped");
  expect(gsf::camel("LFO 2 > Rate") == "lfo2Rate", "camel: all-caps word and punctuation");
  expect(gsf::camel("3-band EQ") == "n3BandEq", "camel: a leading digit gets a letter");
}

void registryCovers() {
  const auto& reg = gsf::registry();
  std::set<std::string> seen;
  bool allValid = true, unique = true;
  std::map<gsf::EntryKind, int> counts;
  for (const auto& e : reg) {
    std::string err;
    if (!gsf::valid(e.path, &err)) {
      if (allValid) std::printf("# invalid: %s (%s)\n", e.path.c_str(), err.c_str());
      allValid = false;
    }
    if (!e.tmpl.empty() && !gsf::valid(e.tmpl, &err)) allValid = false;
    if (!seen.insert(e.path).second) {
      if (unique) std::printf("# duplicate: %s\n", e.path.c_str());
      unique = false;
    }
    ++counts[e.kind];
  }
  expect(!reg.empty(), "registry: not empty");
  expect(allValid, "registry: every path and template is valid");
  expect(unique, "registry: every path is unique");

  // Windows and bars: every homes item that names a window, and the bars.
  for (const char* w : {"mixer", "playlist", "pianoRoll", "channelRack", "browser", "undoHistory", "masterChain"})
    expect(gsf::find(w) && gsf::find(w)->kind == gsf::EntryKind::Window, (std::string("window: ") + w).c_str());
  for (const char* b : {"topBar", "statusBar"})
    expect(gsf::find(b) && gsf::find(b)->kind == gsf::EntryKind::Bar, (std::string("bar: ") + b).c_str());
  int namedWindows = 0;
  for (const auto& it : layout::items())
    if (it.window && *it.window && (!it.plugin || !*it.plugin)) ++namedWindows;
  expect(counts[gsf::EntryKind::Window] == namedWindows + 4, "registry: windows cover the homes table (+ launcher, setup wizard, tour, export)");
  expect(gsf::windowPath("Mixer") == "mixer" && gsf::windowPath("Channel rack") == "channelRack", "windowPath");

  // Commands: every keymap id.
  bool allCmds = true;
  for (const auto& c : keys::commands())
    if (!gsf::find(std::string("cmd:") + c.id)) allCmds = false;
  expect(allCmds, "registry: every keymap command has cmd:<id>");
  expect(counts[gsf::EntryKind::Command] == static_cast<int>(keys::commands().size()), "registry: commands counted once");

  // Plugins and their parameters: every one, index for index.
  // K-535 item 3: a hidden slot (ParamDesc::hidden: no control) has no path, and is not counted.
  size_t params = 0, hidden = 0;
  bool allParams = true, hiddenNone = true;
  for (const auto& p : pluginCatalog()) {
    if (!gsf::find("plugin[" + p.type + "]")) allParams = false;
    for (size_t i = 0; i < p.params.size(); ++i) {
      std::string path = gsf::paramPath(p.type, static_cast<int>(i));
      if (p.params[i].hidden) {
        ++hidden;
        if (!path.empty()) hiddenNone = false;
        continue;
      }
      const gsf::Entry* e = gsf::find(path);
      if (!e || e->index != static_cast<int>(i)) allParams = false;
      ++params;
    }
  }
  expect(allParams, "registry: every plugin and every parameter, by index");
  expect(counts[gsf::EntryKind::Param] == static_cast<int>(params), "registry: parameters counted once");
  expect(hidden > 0 && hiddenNone, "registry: hidden parameter slots have no path");
  expect(gsf::paramPath("gl.nope", 0).empty() && gsf::paramPath("gl.plasma", 1 << 20).empty(), "paramPath: unknown is empty");

  // The help plan's example: Plasma's "Filter 1 Freq" (drawn as "Cutoff" in its editor).
  int plasmaFreq = -1;
  for (const auto& p : pluginCatalog())
    if (p.type == "gl.plasma")
      for (size_t i = 0; i < p.params.size(); ++i)
        if (p.params[i].name == "Filter 1 Freq" && plasmaFreq < 0) plasmaFreq = static_cast<int>(i);
  expect(plasmaFreq >= 0 && gsf::paramPath("gl.plasma", plasmaFreq) == "plugin[gl.plasma]/params/filter1Freq",
         "paramPath: Plasma Filter 1 Freq");

  // Numbered copies share one template (three or more copies of a name that differs only in one number).
  size_t templated = 0;
  for (const auto& e : reg)
    if (e.kind == gsf::EntryKind::Param && !e.tmpl.empty()) {
      ++templated;
      if (gsf::lookup(e.tmpl).size() < 3) allParams = false;
    }
  expect(templated > 0 && allParams, "registry: every parameter template covers three or more copies");

  // Two numbers: "Pad 1 layer 1 on" -> pad{n}Layer{m}On. One number stays {n}; numbers inside a value ("0.2 dB"),
  // numbers written together ("Cross mod 1>2" -> crossMod12) and three or more numbers have no template.
  auto tmplOf = [](const char* path) {
    const gsf::Entry* e = gsf::find(path);
    return e ? e->tmpl : std::string("<missing>");
  };
  expect(tmplOf("plugin[gl.pads]/params/pad1Layer1On") == "plugin[gl.pads]/params/pad{n}Layer{m}On", "template: two numbers -> {n}{m}");
  expect(tmplOf("plugin[gl.plasma]/params/fx3Param7") == "plugin[gl.plasma]/params/fx{n}Param{m}", "template: Plasma FX slot parameter");
  expect(tmplOf("plugin[gl.amprack]/params/module1P0") == "plugin[gl.amprack]/params/module{n}P{m}", "template: a letter between the numbers");
  expect(tmplOf("plugin[gl.synth]/params/osc1Level") == "plugin[gl.synth]/params/osc{n}Level", "template: one number unchanged");
  expect(tmplOf("plugin[gl.limiter]/params/n02DbSafety").empty(), "template: a decimal value has none");
  expect(tmplOf("plugin[gl.geq]/params/n25KHz").empty(), "template: a decimal frequency has none");
  expect(tmplOf("plugin[gl.dcosynth]/params/crossMod12").empty(), "template: numbers written together have none");
  expect(tmplOf("plugin[gl.bankeq]/params/bank2Send205KHz").empty(), "template: three numbers have none");

  // Settings: every store key, settings/<group>/<rest>.
  Settings s;
  bool allSettings = true;
  for (const auto& k : s.keys()) {
    bool hit = false;
    for (const auto& e : reg)
      if (e.kind == gsf::EntryKind::Setting && e.source == k) hit = true;
    if (!hit) allSettings = false;
  }
  expect(allSettings, "registry: every settings key");
  expect(counts[gsf::EntryKind::Setting] == static_cast<int>(s.keys().size()), "registry: settings counted once");

  // The dump is stable.
  expect(!gsf::dumpTsv().empty() && gsf::dumpTsv() == gsf::dumpTsv(), "dump: stable");
  std::printf("# registry: %zu entries (windows %d, bars %d, commands %d, plugins %d, params %d (%zu templated), settings %d)\n",
              reg.size(), counts[gsf::EntryKind::Window], counts[gsf::EntryKind::Bar], counts[gsf::EntryKind::Command],
              counts[gsf::EntryKind::Plugin], counts[gsf::EntryKind::Param], templated, counts[gsf::EntryKind::Setting]);
}

}  // namespace

int main() {
  grammar();
  registryCovers();
  return finish();
}
