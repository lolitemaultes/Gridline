// Gridline - K-475: accessibility, the parts with no interface code (tested in test_k475, test_k475_tree).
//
// A6: the accessibility tree's model. The interface (app/A11yTree.h) fills a Tree from what each frame draws;
// --a11y-dump writes it, the MCP tool ui_tree returns it, and the platform adapter (A7) hands it to the screen
// reader. Nothing here knows ImGui, so tests and the MCP layer use it directly.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include "Json.h"

namespace gl::a11y {

// K-475 A3: when the desktop asks for high contrast (`systemHigh`) Gridline offers its high-contrast
// theme once, in a notice, and never switches on its own. Not when the theme is already high
// contrast, not after it was offered once (a11y.highContrastOffered), not in automated runs.
inline bool shouldOfferHighContrast(bool systemHigh, bool themeIsHigh, bool offeredBefore, bool automated) {
  return systemHigh && !themeIsHigh && !offeredBefore && !automated;
}

// ---- A6: the tree ---------------------------------------------------------------------------------------------

enum class Role : uint8_t {
  Unknown,  // an item nothing describes yet (still a node: something is there)
  App, Window, Pane, MenuBar, Menu, MenuItem, Group,
  Button, Toggle, Checkbox, Radio, ComboBox, Slider, TextField,
  List, ListItem, TreeItem, Grid, GridCell, Tab, TabList,
  Label, Progress, Status,
  Image,  // A8b: a graph, curve, scope or display that shows something (no control)
};
const char* roleName(Role r);  // "button", "slider", ... (the dump's and ui_tree's spelling)
// A control the user operates (the coverage counts these): not a container, label, meter or status.
bool interactive(Role r);

namespace state {
enum : uint16_t {
  Focused = 1u << 0,
  Pressed = 1u << 1,   // a toggle that is on
  Checked = 1u << 2,
  Selected = 1u << 3,
  Disabled = 1u << 4,
  Expanded = 1u << 5,  // an open menu, tree row or combo
  Checkable = 1u << 6,
  Collapsed = 1u << 7, // can expand and is closed
};
}
std::string stateText(uint16_t s);  // "focused checked" ("" when none)

// Where a node's name came from, in order of trust (plan 3.1): the widget said it, the item's label, its hint.
enum class NameFrom : uint8_t { None, Explicit, Label, Hint, Path };  // Path: A8b's kind word (pathKind)
const char* nameFromText(NameFrom f);

struct Node {
  std::string id;          // stable across runs: the element's help path, else "<window>/#<imgui id>"
  uint32_t imId = 0;       // ImGui's id (0 for windows and menu-tree rows)
  Role role = Role::Unknown;
  std::string name, value, desc, shortcut;
  NameFrom nameFrom = NameFrom::None;
  uint16_t states = 0;
  bool hasRange = false;
  double min = 0, max = 0, step = 0;
  double now = 0;    // K-475 A7: the current value on that range (with hasNow; a screen reader reads and sets it)
  bool hasNow = false;
  int menuRef = -1;  // K-475 sweep: a menu row read from the menu tree: its entry (a11ytree's table), run when pressed
  bool labelHidden = false;  // K-475: its label is an id no one sees (an invisible or arrow button), not shown text
  bool scalar = false;  // K-475: an ImGui drag or slider (its text as shown came from ImGui's own drawing)
  bool adjustable = false;  // K-475 A7b: takes a screen reader's steps and values (a knob or fader of Gridline's own)
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  uint32_t viewport = 0;  // K-475 A7d: a window's ImGui viewport (its OS window; set on window nodes)
  int parent = -1;  // index into Tree::nodes (-1: the root)
};

// A control a screen reader has nothing to say for: no name, or a code id read out as one ("t_blur"). A shown label is a
// name however it is spelled ("4096", "off").
bool unnamed(const Node& n);

struct Tree {
  std::vector<Node> nodes;  // parents before their children
  int add(Node n) {
    nodes.push_back(std::move(n));
    return static_cast<int>(nodes.size()) - 1;
  }
  int depth(int i) const;
};

// An invisible button's code id ("t_blur"): ImGui reports it as if it were a shown label. Lower-case letters, digits and
// _ alone (a shown label can look the same: Node::labelHidden tells them apart). resolveName prefers the hint over such a label.
bool isCodeId(const std::string& label);
// An ImGui label as read: "Play##x" -> "Play", "Save###menu" -> "Save", "##vol" -> "". Trimmed.
std::string labelText(const char* label);
// The first sentence of a hint, as a name: "Mutes the track. Ctrl-click: solo" -> "Mutes the track"
// (up to ". ", "; " or a line break; no trailing full stop).
std::string firstSentence(const std::string& hint);
// One step of a value whose digits after the point stay (the tempo): no step where it would leave the range, so
// 521.5 stays 521.5 rather than turning into 522 (as dragging its whole number does).
double stepWithin(double v, double step, double lo, double hi);
// A person's button: their name, `nobody` ("(no name)") when it is empty, and `you` after it in brackets when given.
std::string personName(const std::string& name, const std::string& nobody, const std::string& you);
// What a push button is called: its shown label, or its hint's first sentence when the label is a sign or an
// abbreviation ("<", "II", "S", "A/B", "< Move": an arrow, or fewer than three letters). Shown text, both.
std::string buttonName(const char* label, const char* hint);
// Names a node from its three sources in order of trust: the widget's own name, the item's label, then the
// first sentence of its hint. The hint becomes the description when it did not give the name (and says more).
void resolveName(Node& n, const std::string& explicitName, const std::string& label, const std::string& hint);

// The role of a library widget's help type (core/GsfTypes.h: "knob.bipolar" -> slider, "row.menu" -> menu
// item); Unknown for no type or one with no role of its own.
Role roleFromType(const char* gsfType);
// The role ImGui's own status says, for items no widget typed: in a menu (open popup) or the menu bar, a
// checkable item, one that opens, one you type into, a tab; else a button.
struct ItemStatus {
  bool checkable = false, checked = false, openable = false, opened = false, inputable = false;
  bool inMenu = false, inMenuBar = false, tab = false;
};
Role roleFromStatus(const ItemStatus& s);

// A8b: what an element nothing names is, from its help path's last segment (repeats "~2" and keys "[...]" aside):
// a ...Graph, ...Curve, ...View, ...Scope, ...Spectrum, ...History, ...Readout, ...Display or ...Wave(form) is an
// image named by its kind ("Graph", "Curve", "Display", ...; a verb before Curve or Wave makes it a button: reset,
// next, previous, flip, custom), "keyboard" a group named "Keyboard". `word` is English (the caller translates it);
// Unknown / nullptr when the segment says nothing.
struct PathKind {
  Role role = Role::Unknown;
  const char* word = nullptr;
};
PathKind pathKind(const std::string& path);

// The stable id: the element's help path when it has one, else its window's stable name and the ImGui id
// ("Mixer/#3fa2c01b"). Then uniqueIds() keys repeats apart ("…~2").
std::string stableId(const std::string& window, const std::string& path, uint32_t imId);
void uniqueIds(Tree& t);

struct Coverage {
  int nodes = 0, interactive = 0, named = 0, unnamed = 0;
};
Coverage coverage(const Tree& t);

// What ui_tree may narrow the tree to: one window (its stable name, as the dump spells it; "" = all), only
// controls, only unnamed controls, at most `limit` nodes (0 = all). Ancestors of a kept node are kept.
struct Filter {
  std::string window;
  bool interactiveOnly = false, unnamedOnly = false;
  size_t limit = 0;
};
Tree filtered(const Tree& t, const Filter& f);

// The dump (--a11y-dump): a header "# a11y nodes=N interactive=N named=N unnamed=N", then one line per node,
// tab separated: depth, id, role, name, value, states, description, x0,y0,x1,y1 (tabs and line breaks in text
// become spaces).
std::string toTsv(const Tree& t);
// The same nodes as JSON (ui_tree): {coverage, nodes: [{id, role, name, value?, description?, shortcut?, states?,
// range?, rect, parent}]}.
Json toJson(const Tree& t);

// ---- A9: announcements (the screen reader's live region) -------------------------------------------------------

struct Announcement {
  uint64_t seq = 0;        // 1, 2, ... in the order said
  std::string text;        // shown words (translated)
  bool assertive = false;  // an error or warning: said at once; the rest waits for the reader (polite)
  double time = 0;
};

// A small queue of what to say. The same words again within `repeatGap` seconds are dropped (a key held down, a
// state set twice); empty words are never queued; the oldest go when it is full. UI thread only.
class Announcer {
 public:
  explicit Announcer(size_t capacity = 32) : cap_(capacity ? capacity : 1) {}
  bool push(const std::string& text, double now, bool assertive = false, double repeatGap = 1.0);
  std::vector<Announcement> since(uint64_t seq) const;  // what came after `seq` (0: everything kept)
  const Announcement* last() const { return q_.empty() ? nullptr : &q_.back(); }
  uint64_t lastSeq() const { return seq_; }

 private:
  std::deque<Announcement> q_;
  uint64_t seq_ = 0;
  size_t cap_;
};

// The app's one queue (UI thread): notifications, the transport, undo and redo say what happened here; the tree's
// live region (app/A11yTree.h), MCP ui_tree and the platform adapter (A7) read it.
Announcer& announcer();

// What the transport's change says: playing started, recording started, stopped, or nothing.
enum class TransportSay { None, Playing, Recording, Stopped };
TransportSay transportChange(bool wasPlaying, bool wasRecording, bool playing, bool recording);

}  // namespace gl::a11y
