// Gridline - K-93 command palette: the rows and how a query ranks them (no UI here).
//
// The app builds the rows from what is already there (app/CommandPaletteUi.cpp): the menus
// as drawn, the central keymap, the windows, the settings pages and the plugin list. This
// file only knows rows, the fuzzy match and the recent list, so the ranking is testable.
//
// Matching: every query word must match the row (its label, English label, path or
// shortcut). A word scores best as the whole label, then as the label's start, the start of
// one of its words, the initials of its words, anywhere in it, and last as letters in order
// with gaps. A word that matches none of these still matches a word of the text within a
// small edit distance (a typo: one letter wrong, missing, extra or two swapped).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::cmdpal {

enum class Kind : uint8_t { Command, Window, Setting, Plugin, Help, Count };  // K-482 H6b: Help = help topics
const char* kindName(Kind k);  // English, translatable: "Commands", "Windows", "Settings", "Plugins", "Help"

struct Entry {
  std::string id;        // stable over runs and languages: "cmd:file.save", "menu:Options/Song mode", "win:Mixer", ...
  Kind kind = Kind::Command;
  std::string label;     // as shown (translated)
  std::string labelEn;   // English (empty: same as label)
  std::string path;      // where it lives, as shown: "Options > Recording options" (empty: top level)
  std::string pathEn;    // English path (empty: same as path)
  std::string alias;     // more words it is found by (the keymap's description, a settings group), shown nowhere
  std::string aliasEn;
  std::string note;      // help topics of the same name and place: what this one is about, shown after the place
  std::string shortcut;  // "Ctrl+S", empty when unbound
  std::string hint;      // what it does; for a disabled row the reason, when the menu gives one
  bool hintIsAbout = false;  // the hint is a menu item's own text (what it does), also while it is disabled
  std::string commandId; // keymap command behind the row ("" when none)
  bool enabled = true;
  bool checkable = false, checked = false;  // on / off items show their state
  int order = 0;         // the order the rows were found in (menus top to bottom): the tie breaker
};

// Score of one query word in `text` (both compared case-insensitively), < 0 when it does not
// match. `hits` (optional) gets the byte offsets of the matched characters in `text`.
int wordScore(const std::string& word, const std::string& text, std::vector<int>* hits = nullptr);

// Score of the whole query for a row (< 0: no match). `labelHits` gets the matched byte
// offsets in the row's shown label (for highlighting).
int entryScore(const Entry& e, const std::string& query, std::vector<int>* labelHits = nullptr);

// The hits worth lighting in the shown name: runs of two or more characters and single ones that start a word. Letters
// matched here and there say nothing (K-563). Drawing only: the ranking uses every hit.
std::vector<int> shownHits(const std::string& label, const std::vector<int>& hits);

// "Settings > Interface" without its first step ("Interface"); "" for a place of one step (K-563: a place too long for
// its row loses whole steps from the left).
std::string shorterPlace(const std::string& place);

struct Ranked {
  int index = 0;            // into the entries
  int score = 0;
  bool recent = false;      // one of the recent rows (the empty query lists them first)
  bool pinned = false;      // K-256: a pinned command (the empty query lists them before the recent ones)
  std::vector<int> hits;    // matched offsets in the label
};

// The rows for `query` in the order to show them. `kind` < 0: every kind, else only rows of
// that Kind. An empty query lists the recent rows first (newest first), then every other row
// in its order. A query lists matches best first; recent rows and enabled rows win ties.
// K-256: `pinned` (row ids, in order) are listed before the recent rows for an empty query and marked.
std::vector<Ranked> rank(const std::vector<Entry>& entries, const std::string& query, const std::vector<std::string>& recent, int kind = -1,
                         const std::vector<std::string>& pinned = {});
// K-256: a row a person can pin: a command, a menu item or a window (not a setting, a plugin, a project's
// own channel or effect window, or a row without an id).
bool pinnableRow(const Entry& e);

// ---- help topics that would read the same (K-563) ----
struct HelpTopic {
  std::string place, longPlace;  // as shown ("Swirl"); its longer form ("Mixer > Inspector > Sends"), or the same
  std::string summary, body;     // English
};
struct HelpRow {
  bool keep = true;       // false: the same text as an earlier topic of the group
  bool useLong = false;   // show the longer place
  int sentence = -1;      // >= 0: show this sentence of the body (its index in sentences())
};
// Topics with one title and place: topics with the same text fold to the first; the others show their longer places
// when those tell them apart, else the sentence of the body the others do not have (the one naming an engine or
// model when there is one). A group no short sentence tells apart is left as it is.
std::vector<HelpRow> tellApart(const std::vector<HelpTopic>& group);
std::vector<std::string> sentences(const std::string& text);  // split after ". ", "! ", "? " and the CJK full stop

// ---- recent rows (a settings value: one id per line, newest first) ----
constexpr size_t kRecentMax = 8;
std::vector<std::string> parseRecent(const std::string& text);
std::string serializeRecent(const std::vector<std::string>& ids);
// Moves `id` to the front (added when new), keeping at most `cap` ids.
void pushRecent(std::vector<std::string>& ids, const std::string& id, size_t cap = kRecentMax);

// Helpers (exposed for tests).
std::string lower(const std::string& s);  // ASCII letters only; UTF-8 bytes are kept
int editDistance(const std::string& a, const std::string& b, int limit);  // adjacent swaps count 1; > limit returns limit + 1
std::string stripId(const std::string& label);  // "Save##x" -> "Save"

}  // namespace gl::cmdpal
