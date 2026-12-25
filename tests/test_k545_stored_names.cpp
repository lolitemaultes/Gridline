// Gridline - K-545k: a translated interface changes what is shown, never what is stored. The built-in plugins' names,
// parameter names, choices, units and presets, and a project holding every one of them, are byte for byte the same in
// every interface language. Each language runs in a process of its own, so nothing was built under another one first.
// Gridline's own plugin files never set a language, so the names and value texts a host reads are the English ones too.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "Check.h"
#include "../src/core/I18n.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/Project.h"
#include "../src/core/Song.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define popen _popen
#define pclose _pclose
#endif

using namespace gl;

namespace {

// Everything that leaves the interface, as one text.
std::string stored(bool values) {
  std::string out;
  Song song = makeEmptySong();
  for (const PluginInfo& p : pluginCatalog()) {
    out += p.type + "\t" + p.name + "\t" + p.category + "\n";
    for (const ParamDesc& d : p.params) {
      out += "  " + d.name + "\t" + d.unit;
      for (const std::string& c : d.choices) out += "\t" + c;
      out += "\n";
      if (values)
        for (double v : {d.min, d.def, d.max}) out += "    " + d.format(v) + "\n";
    }
    for (const PluginInfo::Preset& r : p.presets) out += "  preset " + r.name + "\n";
    MixerTrack t;
    t.name = p.name;
    EffectSlot slot;
    slot.plugin = defaultPluginState(p.type);
    t.slots.push_back(slot);
    song.mixer.push_back(t);
  }
  return out + projectToText(song);
}

#ifdef _WIN32
constexpr const char* kRead = "rb";
#else
constexpr const char* kRead = "r";
#endif

std::string runIn(const std::string& self, const std::string& lang) {
  std::string text;
  FILE* f = popen(("\"" + self + "\" --stored " + lang).c_str(), kRead);
  if (!f) return text;
  std::array<char, 65536> buf{};
  for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), f)) > 0;) text.append(buf.data(), n);
  return pclose(f) == 0 ? text : std::string();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--stored") {
    const std::string lang = argv[2];
    const bool host = lang == "unset", values = host || lang == "en+values";
    if (!host && !i18n::setLanguage(values ? "en" : lang, "assets/i18n")) return 2;
    // the language is really on: a Tracer parameter reads differently when it is shown
    if (!values && lang != "en" && std::string(i18n::tr("Tempo sync")) == "Tempo sync") return 3;
    const std::string s = stored(values);
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    return std::fwrite(s.data(), 1, s.size(), stdout) == s.size() ? 0 : 4;
  }
  if (argc == 2 && std::string(argv[1]) == "--shown") {  // a numbered parameter's name as the interface shows it
    const std::string name = "Tap 2 input pan";
    const auto shownIn = [](const char* lang, const std::string& n) { return i18n::setLanguage(lang, "assets/i18n") ? std::string(i18n::trParam(n)) : std::string("no language"); };
    expect(shownIn("en", name) == name, "English shows a numbered name as it is stored");
    expect(shownIn("de", name) == "Tap 2 \xC2\xB7 Eingangs-Pan", "German puts a numbered name together from its two parts");
    expect(shownIn("de", "Tap 12 time") == "Tap 12 \xC2\xB7 Zeit", "a number of two digits stays whole");
    expect(shownIn("de", "Tap 2 not a setting") == "Tap 2 not a setting", "an unknown setting leaves the whole name in English");
    expect(shownIn("de", "Feedback scale") != "Feedback scale", "a name without a number is an entry of its own");
    expect(shownIn("en", name) == name, "back in English nothing of the German name is left");
    return finish();
  }
  expect(std::system(("\"" + std::string(argv[0]) + "\" --shown").c_str()) == 0, "numbered names are shown translated");
  const std::string en = runIn(argv[0], "en");
  expect(en.size() > 200000 && en.find("Feedback") != std::string::npos, "the English names and project are read");
  for (const char* lang : {"de", "es", "fr", "ja", "pt_BR"}) {
    const std::string s = runIn(argv[0], lang);
    size_t at = 0;
    while (at < s.size() && at < en.size() && s[at] == en[at]) ++at;
    const bool same = !s.empty() && s == en;
    if (!same) std::printf("  %s (%zu bytes, English %zu) differs at: %.80s\n", lang, s.size(), en.size(), s.c_str() + at);
    expect(same, (std::string(lang) + ": names, choices and the saved project are the English ones").c_str());
  }
  const std::string shown = runIn(argv[0], "en+values");
  expect(shown.size() > en.size() && runIn(argv[0], "unset") == shown, "no language set (a plugin in a host): the value texts are the English ones");
  int files = 0, setters = 0;
  for (const auto& f : std::filesystem::directory_iterator("src/plugin")) {
    std::ifstream is(f.path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    files += text.empty() ? 0 : 1;
    setters += text.find("i18n::setLanguage") != std::string::npos ? 1 : 0;
  }
  expect(files > 5 && setters == 0, "the plugin files never set an interface language");
  return finish();
}
