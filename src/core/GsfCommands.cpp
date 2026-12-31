// Gridline - GSF G3 (K-530): see GsfCommands.h.
#include "GsfCommands.h"
#include <algorithm>
#include <map>
#include <memory>
#include "Document.h"

namespace gl::gsf {

UndoGroup::UndoGroup(Document& doc, const std::string& label) : doc_(doc) { doc_.beginGroup(label); }
UndoGroup::~UndoGroup() {
  if (open_) doc_.endGroup();
}
void UndoGroup::cancel() {
  if (!open_) return;
  open_ = false;
  doc_.cancelGroup();
}

namespace {
// Commands by path (UI thread). unique_ptr: the pointers listCommands hands out stay valid while a command is registered.
std::map<std::string, std::unique_ptr<Command>>& table() {
  static std::map<std::string, std::unique_ptr<Command>> t;
  return t;
}
}  // namespace

bool registerCommand(Command c) {
  if (c.path.empty() || !c.run) return false;
  std::string key = c.path;
  table()[key] = std::make_unique<Command>(std::move(c));
  return true;
}

size_t unregisterCommands(const std::string& prefix) {
  size_t n = 0;
  auto& t = table();
  for (auto it = t.begin(); it != t.end();) {
    const std::string& p = it->first;
    const bool under = p == prefix || (p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0 && p[prefix.size()] == '/');
    if (under) {
      it = t.erase(it);
      ++n;
    } else {
      ++it;
    }
  }
  return n;
}

std::vector<const Command*> listCommands(const std::string& prefix) {
  std::vector<const Command*> v;
  for (const auto& [p, c] : table())
    if (prefix.empty() || p == prefix || (p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0 && p[prefix.size()] == '/'))
      v.push_back(c.get());
  return v;
}

const Command* findCommand(const std::string& path) {
  const auto it = table().find(path);
  return it == table().end() ? nullptr : it->second.get();
}

bool commandEnabled(const Command& c, const Document& doc) { return !c.enabled || c.enabled(doc); }

bool runCommand(Document& doc, const std::string& path, std::string* err) {
  const Command* c = findCommand(path);
  if (!c) {
    if (err) *err = "no command \"" + path + "\"";
    return false;
  }
  if (!commandEnabled(*c, doc)) {
    if (err) *err = "\"" + c->label + "\" cannot run now" + (c->hint.empty() ? "" : ": " + c->hint);
    return false;
  }
  // (a copy: the action may register or unregister commands, this one included)
  const std::function<bool(Document&)> run = c->run;
  const std::string label = c->label;
  UndoGroup g(doc, label);
  if (!run(doc)) {
    g.cancel();
    if (err) *err = "\"" + label + "\" did not complete";
    return false;
  }
  return true;
}

}  // namespace gl::gsf
