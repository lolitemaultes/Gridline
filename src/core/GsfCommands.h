// Gridline - GSF G3 (K-530): commands and undo groups. A GSF command is an action named by a GSF path
// ("furrow[#ch:3]/notches/randomise"), with an English label and hint. It runs as ONE undo step whatever it edits
// (parameters, plugin data, links), and a command that fails leaves nothing behind (its edits are reverted). The
// palette and MCP reach every registered command by its path (AppBridge id "gsf:<path>"). Core only: no ImGui.
//   gsf::UndoGroup g(doc, "Randomise");   // edits in this scope are one step; g.cancel() reverts them
//   gsf::registerCommand({path, label, hint, run, enabled});
//   gsf::runCommand(doc, path, &err);       // one step, or none and err
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace gl {
class Document;
namespace gsf {

// Edits between construction and destruction are one undo step (Document::beginGroup/endGroup; groups nest, the
// outermost label wins, an empty group records nothing). cancel(): the edits so far are reverted and nothing is
// recorded (the group closes).
class UndoGroup {
 public:
  UndoGroup(Document& doc, const std::string& label);
  ~UndoGroup();
  void cancel();
  UndoGroup(const UndoGroup&) = delete;
  UndoGroup& operator=(const UndoGroup&) = delete;

 private:
  Document& doc_;
  bool open_ = true;
};

struct Command {
  std::string path;   // GSF path, unique among registered commands
  std::string label;  // English, sentence case ("Randomise the notches")
  std::string hint;   // English, one sentence ("" for none)
  // The action: returns false when it could not do it (its edits are then reverted, no undo step).
  std::function<bool(Document&)> run;
  // Whether it can run now (nullptr: always); a disabled command is listed but refused.
  std::function<bool(const Document&)> enabled;
};

// Adds or replaces the command at its path. false: the path is empty or the command has no action.
bool registerCommand(Command c);
// Removes every command whose path is `prefix` or starts with `prefix` + '/' (an editor closing: its own). Returns
// how many were removed.
size_t unregisterCommands(const std::string& prefix);
// The registered commands under `prefix` ("" = all), ordered by path.
std::vector<const Command*> listCommands(const std::string& prefix = {});
const Command* findCommand(const std::string& path);
bool commandEnabled(const Command& c, const Document& doc);
// Runs the command at `path` as one undo step labelled with its label. false (and `err`) when it is unknown,
// disabled, or failed; a failure reverts its edits.
bool runCommand(Document& doc, const std::string& path, std::string* err = nullptr);

}  // namespace gsf
}  // namespace gl
