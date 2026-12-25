// Gridline - K-482 H9 (HELP_PLAN 5.7): the help writers' tools in the Help window, for developer runs only
// (GRIDLINE_DEV_HELP=1, read once): the Coverage page (how every named path finds its help, per area, with the same
// numbers as tools/help/check_help.py --coverage, and the list of gaps) and the topic editor. Both read the help
// sources of the tree the app runs from (help/ beside assets/): never the user's files.
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
namespace helpdev {

bool enabled();  // GRIDLINE_DEV_HELP set (non-empty, not "0")
// The help/ folder of the source tree ("" when the app does not run from one).
std::string helpDir(const App& a);

extern const char* const kEditorPage;  // "page:editor"
void coveragePage(App& a);  // the Help window's "page:coverage"
// The topic editor ("page:editor"): a topic's fields beside its card, status line, the topics F1 shows and the checks
// (core topicChecks and the file's rules); Save writes the topic into its .gsfhelp file in help/ (formatTopic +
// putTopic: the file's other topics stay byte for byte) and the app uses it at once. openEditor: an existing topic by id
// (or the topic a path finds), else a new draft topic for the path's template, in the file beside its nearest topic.
void editorPage(App& a);
void openEditor(App& a, const std::string& idOrPath);
// Dev (tests): set a field (title, summary, actions, kind, type, keywords, tags, related, hint, statusline, body, file),
// save, and "editor <id> | new|existing | <file> | checks N [| Saved to …]" or "editor closed".
bool setField(const std::string& field, const std::string& value);
bool save(App& a, std::string* message);
std::vector<std::string> editorChecks();
std::string describeEditor();
// Dev (tests): "coverage paths P own O template T type only Y missing M areas A gaps G" or "coverage not loaded".
std::string describeCoverage();

}  // namespace helpdev
}  // namespace gl
