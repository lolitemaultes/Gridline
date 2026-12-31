// Gridline - GSF G3 (K-530): commands and undo groups (core/GsfCommands.h), headless. A command runs as one undo step
// whatever it edits; a failed or disabled one leaves nothing; commands are found and removed by GSF path.
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/GsfCommands.h"

using namespace gl;

int main() {
  Document doc(makeEmptySong());
  const ObjectId master = doc.song().mixer[0].id, ins1 = doc.song().mixer[1].id;
  const ParamId vol = mixerParam(master, MixerParam::Volume), pan = mixerParam(master, MixerParam::Pan), mute1 = mixerParam(ins1, MixerParam::Mute);

  // ---- UndoGroup
  {
    const size_t s0 = doc.history().position();
    {
      gsf::UndoGroup g(doc, "Three edits");
      doc.setParam(vol, 0.3, false);
      doc.setParam(pan, 0.2, false);
      doc.setParam(mute1, 1, false);
    }
    expect(doc.history().position() == s0 + 1, "three edits in an UndoGroup are one undo step");
    doc.undo();
    expect(*getParam(doc.song(), mute1) == 0.0 && *getParam(doc.song(), pan) == 0.0, "one undo takes all three back");
    {
      gsf::UndoGroup g(doc, "Cancelled");
      doc.setParam(pan, -0.5, false);
      g.cancel();
    }
    expect(*getParam(doc.song(), pan) == 0.0 && doc.history().position() == s0, "a cancelled group reverts its edits and records nothing");
    {
      gsf::UndoGroup outer(doc, "Outer");
      doc.setParam(pan, 0.1, false);
      {
        gsf::UndoGroup inner(doc, "Inner");
        doc.setParam(pan, 0.4, false);
      }
    }
    expect(doc.history().position() == s0 + 1, "nested groups are one step");
    doc.undo();
  }

  // ---- commands
  const size_t c0 = doc.history().position();
  int runs = 0;
  expect(gsf::registerCommand({"test/strip/randomise", "Randomise the strip", "Sets volume, pan and mute at random", [&](Document& d) {
                                 ++runs;
                                 d.setParam(vol, 0.25, false);
                                 d.setParam(pan, -0.25, false);
                                 d.setParam(mute1, 1, false);
                                 return true;
                               }, nullptr}),
         "a command registers");
  expect(!gsf::registerCommand({"", "No path", "", [](Document&) { return true; }, nullptr}) && !gsf::registerCommand({"test/none", "No action", "", nullptr, nullptr}),
         "a command needs a path and an action");
  std::string err;
  expect(gsf::runCommand(doc, "test/strip/randomise", &err) && runs == 1, "runCommand runs it by path");
  expect(doc.history().position() == c0 + 1, "a command is one undo step whatever it edits");
  expect(doc.history().labels().size() >= 1 && doc.history().labels()[doc.history().position() - 1] == "Randomise the strip",
         "the step is labelled with the command's label");
  doc.undo();
  expect(*getParam(doc.song(), mute1) == 0.0 && *getParam(doc.song(), vol) != 0.25, "one undo takes the whole command back");

  // a command that fails halfway leaves nothing
  gsf::registerCommand({"test/strip/half", "Half done", "", [&](Document& d) {
                          d.setParam(pan, 0.9, false);
                          return false;
                        }, nullptr});
  const size_t c1 = doc.history().position();
  err.clear();
  expect(!gsf::runCommand(doc, "test/strip/half", &err) && !err.empty(), "a failing command reports it");
  expect(*getParam(doc.song(), pan) == 0.0 && doc.history().position() == c1, "a failing command's edits are reverted, no step");

  // disabled and unknown
  bool can = false;
  gsf::registerCommand({"test/strip/paste", "Paste the strip", "Copy a strip first", [&](Document& d) { return d.setParam(pan, 0.5, false); },
                        [&](const Document&) { return can; }});
  err.clear();
  expect(!gsf::runCommand(doc, "test/strip/paste", &err) && err.find("Copy a strip first") != std::string::npos, "a disabled command is refused with its hint");
  can = true;
  expect(gsf::runCommand(doc, "test/strip/paste", &err), "it runs once enabled");
  err.clear();
  expect(!gsf::runCommand(doc, "test/strip/nothing", &err) && err.find("no command") != std::string::npos, "an unknown path is refused");

  // listing and removing by path
  gsf::registerCommand({"test/stripe/other", "Not under strip", "", [](Document&) { return true; }, nullptr});
  expect(gsf::listCommands("test/strip").size() == 3, "listCommands lists the commands under a path (not a sibling sharing its letters)");
  expect(gsf::listCommands().size() >= 4 && gsf::findCommand("test/strip/half"), "every command is listed and found");
  gsf::registerCommand({"test/strip/half", "Half done, now whole", "", [](Document&) { return true; }, nullptr});
  expect(gsf::findCommand("test/strip/half")->label == "Half done, now whole" && gsf::listCommands("test/strip").size() == 3,
         "registering a path again replaces its command");
  expect(gsf::unregisterCommands("test/strip") == 3 && gsf::listCommands("test/strip").empty() && gsf::findCommand("test/stripe/other"),
         "unregisterCommands removes the path's commands and keeps its siblings");
  return finish();
}
