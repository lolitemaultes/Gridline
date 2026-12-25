// K-483: every row of the context menus has a way for an assistant, or a reason why not (tests/k483/context_rows.tsv). The rows
// are the ones the app shows: the lists of tests/k112, which k112_ctxmenus compares with the app row for row. A new row changes
// them, and this fails until the row has its line.
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../src/core/Keymap.h"
#include "../src/core/Mcp.h"
#include "Check.h"

using namespace gl;

static void failed(const std::string& what) { expect(false, what.c_str()); }

static std::string read(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
static bool matches(const std::string& rule, const std::string& row) {
  const size_t star = rule.find('*');
  if (star == std::string::npos) return rule == row;
  const std::string head = rule.substr(0, star), tail = rule.substr(star + 1);
  return row.size() >= head.size() + tail.size() && row.compare(0, head.size(), head) == 0 && row.compare(row.size() - tail.size(), tail.size(), tail) == 0;
}

int main() {
  struct Line {
    std::string menu, row, kind, what;
    int used = 0;
  };
  std::vector<Line> lines;
  std::istringstream table(read("tests/k483/context_rows.tsv"));
  for (std::string t; std::getline(table, t);) {
    if (t.empty() || t[0] == '#') continue;
    const size_t a = t.find('\t'), b = t.find('\t', a + 1), c = t.find(':', b == std::string::npos ? 0 : b);
    if (a == std::string::npos || b == std::string::npos || c == std::string::npos) {
      failed("a line of three parts: " + t);
      continue;
    }
    lines.push_back({t.substr(0, a), t.substr(a + 1, b - a - 1), t.substr(b + 1, c - b - 1), t.substr(c + 1)});
  }

  std::set<std::string> tools, commands;
  for (const mcp::Tool& t : mcp::tools()) tools.insert(t.name);
  for (const keys::Command& c : keys::commands()) commands.insert(std::string(c.id));
  const std::string fields = read("src/core/McpMore.cpp"), menus = read("src/app/Menus.cpp");
  const auto patchable = [&](const std::string& what) {  // "clip.muted": the field is in the object's list, and not read only
    const size_t dot = what.find('.');
    const size_t from = fields.find("      {\"" + what.substr(0, dot) + "\", \""), to = fields.find("\n      }", from);
    if (dot == std::string::npos || from == std::string::npos) return false;
    const std::string object = fields.substr(from, to - from), key = what.substr(dot + 1);
    if (key == "name") return true;  // (every object's, not in the lists)
    const size_t at = object.find("{\"" + key + "\", \"");
    return at != std::string::npos && object.substr(at, object.find('\n', at) - at).find("read only") == std::string::npos;
  };
  for (const Line& l : lines) {
    const bool there = l.kind == "tool"    ? tools.count(l.what) > 0
                       : l.kind == "cmd"   ? commands.count(l.what) > 0 && !mcp::refusedCommand("cmd:" + l.what)
                       : l.kind == "menu"  ? menus.find("N_(\"" + l.what + "\")") != std::string::npos
                       : l.kind == "patch" ? patchable(l.what)
                                           : (l.kind == "part" || l.kind == "not") && l.what.size() > 6;
    if (!there) failed(l.menu + ": \"" + l.row + "\": there is no " + l.kind + " " + l.what);
  }

  int rows = 0;
  for (const char* list : {"clip", "patclip", "track", "mixer", "knob"}) {
    const std::string menu = std::string(list) == "patclip" ? "clip" : list;
    std::istringstream in(read(std::string("tests/k112/ctxmenu_studio_") + list + ".txt"));
    bool tree = false;
    for (std::string row; std::getline(in, row);) {
      if (row.rfind("==== tree", 0) == 0) {
        tree = true;
        continue;
      }
      if (!tree || row.empty()) continue;
      ++rows;
      Line* best = nullptr;  // the row's own line goes before one with a *
      for (Line& l : lines)
        if (l.menu == menu && matches(l.row, row) && (!best || l.row == row)) best = &l;
      if (best) ++best->used;
      else failed(menu + ": \"" + row + "\" has a way for an assistant, or a reason why not");
    }
  }
  std::printf("# %d rows of five menus, %zu lines\n", rows, lines.size());
  expect(rows > 200 && lines.size() > 100, "the menus and the table were read");
  for (const Line& l : lines)
    if (!l.used) failed(l.menu + ": the line \"" + l.row + "\" is still needed");
  return finish();
}
