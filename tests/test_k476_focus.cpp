// Gridline - K-476 M3: touch to link's keyboard rule (app/ModLearnRule.h), as a table: after a plugin's own
// window had the keyboard, only Gridline's main window taking it back ends touch to link; another program
// (or a sandboxed plugin's window, or nothing) does not; nothing ends it before a plugin window had it.
#include <cstdio>
#include <vector>
#include "Check.h"
#include "app/ModLearnRule.h"

using namespace gl::modlearn;

namespace {

struct Case {
  const char* name;
  std::vector<int> frames;  // which window had the keyboard, frame by frame
  bool ends;                // touch to link ends on the last frame
};

}  // namespace

int main() {
  const Case cases[] = {
      {"plugin -> another program keeps it", {kKeysMain, kKeysPlugin, kKeysOther}, false},
      {"plugin -> another program -> plugin keeps it", {kKeysPlugin, kKeysOther, kKeysPlugin}, false},
      {"plugin -> main window ends it", {kKeysMain, kKeysPlugin, kKeysMain}, true},
      {"plugin -> another program -> main window ends it", {kKeysPlugin, kKeysOther, kKeysMain}, true},
      {"main -> another program starts nothing", {kKeysMain, kKeysOther}, false},
      {"main -> another program -> main starts nothing", {kKeysMain, kKeysOther, kKeysMain}, false},
      {"main all along: nothing ends", {kKeysMain, kKeysMain, kKeysMain}, false},
      {"plugin all along: nothing ends", {kKeysPlugin, kKeysPlugin}, false},
  };
  for (const Case& c : cases) {
    bool had = false, ended = false, early = false;
    for (size_t i = 0; i < c.frames.size(); ++i) {
      const bool e = focusEnds(c.frames[i], had);
      if (e && i + 1 < c.frames.size()) early = true;
      ended = e;
    }
    expect(ended == c.ends && !early, c.name);
  }
  return finish();
}
