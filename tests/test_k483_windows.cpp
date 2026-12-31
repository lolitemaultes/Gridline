// K-483: every window of the inventory (core/LayoutHomesTable.inc) is one an assistant can open, with the `windows` tool or a
// command, or there is a reason why not. A new window needs a line here: this fails until it has one.
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include "../src/core/Keymap.h"
#include "../src/core/LayoutHomes.h"
#include "Check.h"

using namespace gl;

static std::string read(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}

int main() {
  // Way in: "cmd:<id>" a shortcut command, "menu:<label>" a menu row (its English text), "why:<reason>" not for assistants.
  const std::map<std::string, std::string> ways = {
      {"B10", "cmd:view.audioEditor"},   // Loupe
      {"B11", "menu:AI assistant activity"},
      {"B14", "why:one LFO's own window; the Modulation window shows it, and its values are patch paths"},
      {"B15", "why:the user's own conversation"},
      {"C1", "cmd:view.channelSettings"},
      {"C4", "why:opens with its effect: a command row per effect (kind effect)"},
      {"C5", "why:a picture of the sends, which inspect lists"},
      {"C9", "why:opens on a clip; its points are patch paths"},
      {"C17", "why:opens on a clip; fit_to_chords and the harmony paths do its work"},
      {"D24", "menu:Track Receipt..."},
      {"D26", "why:learning a controller needs the user's hands on it"},
      {"D27", "why:inviting and joining people is the user's to do"},
      {"D29", "why:deciding between two people's changes is the user's to do"},
      {"D31", "why:a developer's window"},
      {"N1", "why:not a window yet: a part planned for other layouts"},
      {"N2", "why:not a window yet"},
      {"N3", "why:not a window yet"},
      {"N4", "why:not a window yet"},
      {"N5", "why:not a window yet"},
      {"N6", "cmd:view.patternEditor"},
      {"N7", "why:always there, at the top of the Tracker"},
      {"N8", "why:always there, at the top of the Tracker"},
      {"N9", "why:always there, the Tracker's status line"},
      {"N10", "cmd:view.files"},
      {"N11", "why:not a window yet"},
      {"N13", "why:opens with its channel"},
      {"N14", "cmd:view.sampleEditor"},  // Chop: the Tracker's sample page of a Seltmann channel
  };
  const std::string palette = read("src/app/CommandPaletteUi.cpp"), menus = read("src/app/Menus.cpp");
  const size_t from = palette.find("const WinDef kWindows[] = {"), to = palette.find("\n};", from);
  expect(from != std::string::npos && to != std::string::npos && menus.size() > 1000, "the window list and the menus are where they were");
  const std::string list = palette.substr(from, to - from);
  std::set<std::string> commands, used;
  for (const keys::Command& c : keys::commands()) commands.insert(c.id);
  int windows = 0;
  for (const layout::Item& i : layout::items()) {
    if (!*i.window || *i.plugin) continue;
    ++windows;
    if (list.find("\"" + std::string(i.window) + "\"") != std::string::npos) continue;  // the `windows` tool
    const auto w = ways.find(i.id);
    if (w == ways.end()) {
      expect(false, ("the window \"" + std::string(i.name) + "\" (" + i.id + ") can be opened by an assistant, or says why not").c_str());
      continue;
    }
    used.insert(w->first);
    const std::string kind = w->second.substr(0, w->second.find(':')), what = w->second.substr(kind.size() + 1);
    const bool there = kind == "cmd" ? commands.count(what) > 0 : kind == "menu" ? menus.find("N_(\"" + what + "\")") != std::string::npos : what.size() > 10;
    expect(there, ("the way to \"" + std::string(i.name) + "\" is there: " + w->second).c_str());
  }
  expect(windows > 40, "the inventory has the windows");
  for (const auto& [id, way] : ways) expect(used.count(id) > 0, ("the line for " + id + " is still needed").c_str());
  return finish();
}
