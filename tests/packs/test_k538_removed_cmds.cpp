// Gridline - K-538: the Tracks layout's pane commands (view.library, view.inspector, view.lists, view.notes) had no
// handler and no pane since K-534 retired the layout; they are off the Shortcuts list. A saved shortcut map that
// still binds one loads cleanly: that binding is skipped, with no error, and every other binding is kept.
#include <string>
#include "../Check.h"
#include "core/Keymap.h"

using namespace gl;
using namespace gl::keys;

int main() {
  const char* gone[4] = {"view.library", "view.inspector", "view.lists", "view.notes"};
  for (const char* id : gone) {
    expect(findCommand(id) == nullptr, (std::string(id) + ": off the Shortcuts list").c_str());
    bool listed = false;
    for (const Command& c : commands()) listed = listed || std::string(c.id) == id;
    expect(!listed, (std::string(id) + ": not among the commands").c_str());
  }
  for (Profile p : {Profile::Studio, Profile::Tracker})  // the profiles K-534 kept
    for (bool sep : {false, true}) {
      Keymap km;
      km.setProfile(p, sep);
      for (const char* id : gone) expect(km.bindings(id).empty(), (std::string(profileId(p)) + ": " + id + " has no key").c_str());
    }
  // A map saved before: two of the gone commands bound, next to two live ones.
  Keymap km;
  std::string err;
  const std::string saved =
      R"({"view.library":["Ctrl+Alt+B"],"transport.tapTempo":["J"],"view.notes":["Ctrl+Alt+P"],"view.mixer":["Ctrl+Alt+X"]})";
  expect(km.load(saved, &err), "a saved map binding the gone commands loads");
  expect(err.empty(), "no error for the gone commands");
  expect(km.bindings("transport.tapTempo").size() == 1 && format(km.bindings("transport.tapTempo")[0]) == "J", "tap tempo keeps J");
  bool mixer = false;
  for (const Chord& c : km.bindings("view.mixer")) mixer = mixer || format(c) == "Ctrl+Alt+X";
  expect(mixer, "the mixer keeps Ctrl+Alt+X");
  expect(km.bindings("view.library").empty() && km.bindings("view.notes").empty(), "the gone commands bind nothing");
  const std::string again = km.serialize();
  expect(again.find("view.library") == std::string::npos && again.find("view.notes") == std::string::npos && again.find("tapTempo") != std::string::npos,
         "saving again keeps the live bindings and drops the gone ones");
  return finish();
}
