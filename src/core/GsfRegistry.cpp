// Gridline — K-482 H1: the static path registry, see GsfRegistry.h.
#include "GsfRegistry.h"

#include <array>
#include <cstdio>
#include <map>
#include <unordered_map>

#include "GsfPath.h"
#include "Keymap.h"
#include "LayoutHomes.h"
#include "PluginInfo.h"
#include "Settings.h"

namespace gl::gsf {
namespace {

// Windows whose stable ImGui name is an internal id ("###channelsettings"): their path segment.
const std::map<std::string, std::string>& internalNames() {
  static const std::map<std::string, std::string> m = {
      {"###channelsettings", "channelSettings"}, {"###fxeditor", "fxEditor"},     {"###mixrouting", "mixRouting"},
      {"###autoedit", "autoEdit"},               {"###mcpactivity", "mcpActivity"}, {"###trackreceipt", "trackReceipt"},
  };
  return m;
}

std::string windowSegment(const std::string& stable) {
  auto it = internalNames().find(stable);
  if (it != internalNames().end()) return it->second;
  if (stable.rfind("###", 0) == 0) return camel(stable.substr(3));
  return camel(stable);
}

// A parameter name's numbered-copy template: the one run of digits becomes "{n}" ("Slice 3 Pitch" ->
// "Slice {n} Pitch"), or two runs become "{n}" and "{m}" ("Pad 1 layer 2 on"); names with no digits, or more
// than two runs, have none. Two runs that only a '.' parts are one decimal value ("0.2 dB"): none either.
std::string numberedTemplate(const std::string& name) {
  static const char* kDigits = "0123456789";
  size_t a = name.find_first_of(kDigits);
  if (a == std::string::npos) return "";
  size_t b = name.find_first_not_of(kDigits, a);
  if (b == std::string::npos) return name.substr(0, a) + "\x01";
  size_t c = name.find_first_of(kDigits, b);
  if (c == std::string::npos) return name.substr(0, a) + "\x01" + name.substr(b);
  if (c == b + 1 && name[b] == '.') return "";
  size_t d = name.find_first_not_of(kDigits, c);
  if (d != std::string::npos && name.find_first_of(kDigits, d) != std::string::npos) return "";
  return name.substr(0, a) + "\x01" + name.substr(b, c - b) + "\x02" + (d == std::string::npos ? "" : name.substr(d));
}

// camel() of a template name, with the markers turned into "{n}" (and "{m}"). The two numbers must stay apart
// in the camel name ("Cross mod 1>2" -> "crossMod12" has no template: "{n}{m}" could not be read back).
std::string camelTemplate(const std::string& t) {
  std::string withN;
  for (char ch : t) {
    if (ch == '\x01') withN += " 0 ";
    else if (ch == '\x02') withN += " 1 ";
    else withN += (ch == '(' || ch == ')') ? ' ' : ch;  // a digit word where the number was
  }
  std::string c = camel(withN);
  // camel() produced "...0..." (or "n0" at the start), and "...1..." for a second number: put the markers there
  size_t z = c.find('0');
  if (z == std::string::npos) return "";
  const bool two = t.find('\x02') != std::string::npos;
  size_t o = two ? c.find('1') : std::string::npos;
  if (two && (o == std::string::npos || o <= z + 1)) return "";
  std::string out = (z == 1 && c[0] == 'n') ? "n{n}" : c.substr(0, z) + "{n}";
  if (two) out += c.substr(z + 1, o - z - 1) + "{m}" + c.substr(o + 1);
  else out += c.substr(z + 1);
  return out;
}

struct Built {
  std::vector<Entry> all;
  std::unordered_map<std::string, size_t> byPath;
  std::unordered_map<std::string, std::vector<size_t>> byTmpl;
  std::unordered_map<std::string, std::vector<std::string>> paramPaths;  // plugin type -> path per index
  std::unordered_map<std::string, std::string> windowByStable;
};

void add(Built& b, Entry e) {
  // A clash (two sources that camel() to the same path) keeps both, the later with its source as an id:
  // "…/params/gain" and "…/params/gain[#param:41]" — stable, because the source (index, key) is.
  if (b.byPath.count(e.path)) {
    Path p;
    if (parse(e.path, p) && !p.segs.empty() && p.segs.back().key.empty()) {
      std::string id = e.kind == EntryKind::Param ? std::to_string(e.index) : e.source;
      for (char& c : id)
        if (c == '#' || c == ':' || c == '/') c = '-';
      p.segs.back().key = std::string("#") + (e.kind == EntryKind::Param ? "param:" : "src:") + id;
      e.path = format(p);
    }
  }
  b.byPath[e.path] = b.all.size();
  if (!e.tmpl.empty()) b.byTmpl[e.tmpl].push_back(b.all.size());
  b.all.push_back(std::move(e));
}

Built build() {
  Built b;
  // Windows and bars (the homes table; plugin editor rows are covered by plugin[type]).
  for (const auto& it : layout::items()) {
    std::string window = it.window ? it.window : "", plugin = it.plugin ? it.plugin : "";
    if (!plugin.empty()) continue;
    // the shell's own chrome: its bars, and the dock host (the area the docked windows' tabs live in)
    bool bar = it.home[0].kind == layout::HomeKind::Bar || std::string(it.id) == "A5" || std::string(it.id) == "A4";
    if (window.empty() && !bar) continue;
    Entry e{bar ? EntryKind::Bar : EntryKind::Window, bar && window.empty() ? camel(it.name) : windowSegment(window), "", it.id,
            it.name, -1};
    if (!window.empty()) b.windowByStable[window] = e.path;
    // the shell's ImGui window names for its chrome (LayoutShellUi)
    static const std::map<std::string, std::string> chrome = {{"A1", "##topbar"}, {"A3", "##status"}, {"A4", "##notifications"}, {"A5", "##dockhost"}};
    if (auto c = chrome.find(it.id); c != chrome.end()) b.windowByStable[c->second] = e.path;
    add(b, std::move(e));
  }
  // Windows outside the homes table (first-run and export dialogs): their ImGui name -> path.
  for (const auto& [im, path, label] : std::vector<std::array<const char*, 3>>{{"##launcher", "launcher", "Launcher"},
                                                                              {"##setup_wizard", "setupWizard", "Setup wizard"},
                                                                              {"##guided_tour_card", "guidedTour", "Guided tour"},
                                                                              {"render", "export", "Export"}}) {
    b.windowByStable[im] = path;
    add(b, Entry{EntryKind::Window, path, "", im, label, -1});
  }
  // Commands.
  for (const auto& c : keys::commands()) add(b, Entry{EntryKind::Command, std::string("cmd:") + c.id, "", c.id, c.label, -1});
  // Plugins and their parameters.
  for (const auto& p : pluginCatalog()) {
    std::string base = "plugin[" + p.type + "]";
    add(b, Entry{EntryKind::Plugin, base, "", p.type, p.name, -1});
    // numbered copies: count each template first (three or more share one)
    std::map<std::string, int> copies;
    for (const auto& d : p.params) {
      if (d.hidden) continue;  // K-535: no control, no path
      std::string t = numberedTemplate(d.name);
      if (!t.empty()) ++copies[t];
    }
    auto& paths = b.paramPaths[p.type];
    paths.resize(p.params.size());
    for (size_t i = 0; i < p.params.size(); ++i) {
      if (p.params[i].hidden) continue;  // K-535: a hidden slot has no path ("" in paths)
      const std::string& name = p.params[i].name;
      // a parameter's parenthesised words tell copies apart ("Time (free)" / "Time (ticks)"): kept
      std::string words = name;
      for (char& c : words)
        if (c == '(' || c == ')') c = ' ';
      std::string seg = camel(words);
      if (seg.empty()) seg = "param";
      std::string t = numberedTemplate(name), tmpl;
      if (!t.empty() && copies[t] >= 3) {
        std::string ct = camelTemplate(t);
        if (!ct.empty()) tmpl = base + "/params/" + ct;
      }
      Entry e{EntryKind::Param, base + "/params/" + seg, tmpl, p.type + "#" + std::to_string(i), name, static_cast<int>(i)};
      add(b, std::move(e));
      paths[i] = b.all.back().path;
    }
  }
  // Settings: settings/<group>/<rest> from the store key ("audio.bufferSize" -> settings/audio/bufferSize).
  Settings s;
  for (const auto& k : s.keys()) {
    std::string path = "settings";
    size_t a = 0;
    while (true) {
      size_t d = k.find('.', a);
      std::string part = k.substr(a, d == std::string::npos ? std::string::npos : d - a);
      std::string seg = camel(part);
      // keep the store key's own camelCase ("maxLevels"), only fixing what is not a segment
      bool plain = !part.empty() && part[0] >= 'a' && part[0] <= 'z';
      for (char c : part)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) plain = false;
      path += "/" + (plain ? part : seg);
      if (d == std::string::npos) break;
      a = d + 1;
    }
    add(b, Entry{EntryKind::Setting, path, "", k, k, -1});
  }
  return b;
}

const Built& built() {
  static const Built b = build();
  return b;
}

}  // namespace

const char* kindName(EntryKind k) {
  switch (k) {
    case EntryKind::Window: return "window";
    case EntryKind::Bar: return "bar";
    case EntryKind::Command: return "command";
    case EntryKind::Plugin: return "plugin";
    case EntryKind::Param: return "param";
    case EntryKind::Setting: return "setting";
    case EntryKind::Count: break;
  }
  return "?";
}

const std::vector<Entry>& registry() { return built().all; }

const Entry* find(const std::string& path) {
  const auto& b = built();
  auto it = b.byPath.find(path);
  return it == b.byPath.end() ? nullptr : &b.all[it->second];
}

std::vector<const Entry*> lookup(const std::string& key) {
  const auto& b = built();
  std::vector<const Entry*> v;
  if (const Entry* e = find(key)) v.push_back(e);
  auto it = b.byTmpl.find(key);
  if (it != b.byTmpl.end())
    for (size_t i : it->second)
      if (b.all[i].path != key) v.push_back(&b.all[i]);
  return v;
}

std::string paramPath(const std::string& pluginType, int index) {
  const auto& b = built();
  auto it = b.paramPaths.find(pluginType);
  if (it == b.paramPaths.end() || index < 0 || index >= static_cast<int>(it->second.size())) return "";
  return it->second[static_cast<size_t>(index)];
}

std::string windowPath(const std::string& stableName) {
  const auto& b = built();
  auto it = b.windowByStable.find(stableName);
  if (it == b.windowByStable.end() && !stableName.empty() && stableName[0] != '#') it = b.windowByStable.find("###" + stableName);  // "channelsettings"
  return it == b.windowByStable.end() ? "" : it->second;
}

std::string dumpTsv() {
  std::string s;
  for (const auto& e : registry()) {
    s += kindName(e.kind);
    s += '\t' + e.path + '\t' + e.tmpl + '\t' + e.source + '\t' + e.label + '\n';
  }
  return s;
}

}  // namespace gl::gsf
