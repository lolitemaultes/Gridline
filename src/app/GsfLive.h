// Gridline — K-482 H1 (GSF step 0): live paths. Drawing code names the elements it draws in the one path
// grammar (core/GsfPath.h), so help (F1, hints), tests and GSF overrides find them by path, never by label
// or pixel:
//
//   gsf::live::Scope win("mixer");                       // the window (its registry path)
//   gsf::live::Scope strip("strip", "#mixer:" + id);     // a repeated item, by stable id
//   ui::ParamKnob("pan", pid, …);  gsf::live::item("pan", pid);   // names the item just drawn
//
// Nothing is drawn or changed: the records only describe the frame (path, rectangle, ImGui id, bound
// parameter, hovered). UI thread only. Scripted runs read them with the dev commands "paths", "atpath" and
// "hoverpath" (main.cpp).
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/GsfHelp.h"
#include "core/Params.h"
#include "imgui.h"

namespace gl::gsf::live {

class Scope {
 public:
  explicit Scope(const char* segment, const std::string& key = {});
  ~Scope();
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

 private:
  size_t depth_;  // the stack's size before this scope (the destructor goes back to it)
};

// A scope that replaces the current path for what is drawn inside it (a menu bar's menu: menuBar/file,
// wherever the bar sits). Menus opened inside it nest under it; rows are named from their English text.
class MenuScope {
 public:
  explicit MenuScope(const std::string& path);
  ~MenuScope();
  MenuScope(const MenuScope&) = delete;
  MenuScope& operator=(const MenuScope&) = delete;

 private:
  std::vector<std::string> saved_;
};

struct Rec {
  std::string path;
  ImVec2 min, max;
  ImGuiID id = 0;
  ParamId pid;           // the parameter the control edits (owner kNoId when none)
  bool hovered = false;  // ImGui's own hover test for the item, when it was drawn
  ImGuiID window = 0;    // H5: the root window it was drawn in (What's this? picks from the window on top)
  bool automatic = false;  // named by the widget layer (autoItem), not by the window's code
  bool implicit = false;   // named only from its ImGui code id ("##canvas") by the item hook: a placeholder
                           // until the window names it (coverage reports these apart; they may only fall)
  const char* type = nullptr;  // H7: the control type the library widget drew (a gsf::types::kTypes pointer), or none
};

// A window's scope for code that begins and ends it in separate calls (ui::BeginDockWindow /
// EndDockWindow): its registry path from the window's stable name (camelCase of the name when the registry
// has none). Every pushWindow needs its popWindow.
void pushWindow(const char* stableName);
void popWindow();

// Names the last item drawn (ImGui's last item: its rectangle and id) `segment` under the open scopes.
void item(const char* segment, ParamId pid = {});
// The widget layer's default name (ui:: widgets call it): inside an open scope, names the last item from its
// code id: "Label##id" and "##id" -> "id", a plain English source label -> camelCase ("Hold" -> "hold"); `key`
// (e.g. "#option:2") makes it a keyed segment. Outside any scope it does nothing. An item() call for the same
// ImGui item replaces this default.
void autoItem(const char* id, ParamId pid = {}, const std::string& key = {});

// The same for an item whose id and rectangle are known (a combo that opened its popup no longer is ImGui's
// last item); `name` is the segment, `imId` the item's ImGui id.
void autoItemAt(const char* id, ImGuiID imId, ImVec2 min, ImVec2 max);

// Names the last item drawn with an absolute path (scopes ignored): elements addressed independently of where
// they are drawn, e.g. the menu bar's menus ("menuBar/file") wherever the bar sits.
void itemAbs(const std::string& path, ParamId pid = {});

// Names the popup just begun (call right after BeginPopup*/BeginPopupEx returned true): its rows sit under
// <owner>/<name>/... Popups opened by a string id are named menu[<id>] without this (an ImGui hook); a popup with
// neither (BeginPopupEx with a number) is plain menu/.
void namePopup(const char* name);

// Cost (K-482): naming runs only in frames something reads it. Dev-input sessions (tests, sweeps) set
// setAlwaysOn(true); a consumer (the help pointer, F1) calls request(n) and reads frame()/hovered() after the
// next frame drawn. The coverage report turns it on too. Off, every call returns at once.
void setAlwaysOn(bool always);
void request(int frames = 2);
// K-621: a program with several plugin windows names each one's elements on its own (frame counts and ids repeat
// from window to window). useWindow() at the start of a window's frame, windowGone() before its ImGui context goes.
void useWindow();
void windowGone();
// #37: the interface element in play, for crash and error reports (crash::setUiPath), once a frame before Render:
// the window under the pointer; the element held (pressed and not let go) and the last one pressed; while a frame is
// named, the last element named ("ui drawing", cleared when the frame is done). A press asks for two named frames
// to learn the held element's path; until then the last pressed is its window.
void noteForCrash();
// K-482 H4: hints from help topics. setHelpFile names assets/help/help.json (read once, on the first hovered hint).
// topicHint(id): the summary of the hovered item's own topic, or nullptr (none, or not known yet: the item's path is
// asked for with request() and cached by ImGui id, so a hovered item costs one lookup after its first frames).
void setHelpFile(const std::string& helpJsonPath);
const std::string* topicHint(ImGuiID id);
// H5: the loaded help topics (empty until the first use; read on demand).
const help::TopicSet& topics();
// H9 (developer runs): replaces the loaded topics, as the topic editor saves them (the card and hints use them at once).
void setTopics(help::TopicSet ts);
// H7 wave 3: the status line a topic gives (its statusline format, or "{summary} ({actions})", with the bound key).
std::string statusLine(const help::Topic& t);
// Dev (tests): the English text of the last ui::Tooltip shown (the `tooltip` dev command).
void noteTooltip(const char* text);
const std::string& lastTooltip();
bool active();
// Dev (cost measurement): the next frame on (0), idle (1) or off (2); GRIDLINE_DEV_GSF_CYCLE cycles them per frame.
void devCycleMode(int mode);

// H2 (help coverage by path): the hover hint of each named element, by path template (one topic per template).
// ui::Hint / ui::Tooltip call hintLast() for the item just drawn; a hover sweep calls noteHoverHint() with the
// status-line hint of the element hovered in the frame just drawn. While on, every path seen is kept.
void hintLast(const char* englishText);
// H7: the library widgets tag the item just drawn with its control type (a gsf::types constant: the table's own
// pointer). Kept when the window names the item itself; costs one branch in frames naming does not run.
void typeLast(const char* type, ImGuiID item = 0);  // item: when it is not ImGui's last item (an open combo)
void noteHoverHint(const std::string& text);
void setHelpCoverage(bool on);   // on: keep every path seen and every hint (until reset)
void helpCoverageReset();
struct HelpCoverage {
  std::string window;              // the first segment of the template (its window)
  int items = 0, hinted = 0;       // path templates seen, and those with a hint
  int containers = 0;              // child windows and docked panes: never gaps (their children carry the hints)
  std::vector<std::string> gaps;   // templates with no hint
};
std::vector<HelpCoverage> helpCoverage();
struct HelpTemplate {
  std::string tpl, hint;  // hint "" when none
  bool container = false;
  const char* type = nullptr;  // H7: the control type a library widget tagged it with (gsf::types), or none
};
std::vector<HelpTemplate> helpTemplates();  // every template seen, sorted (the audit's raw list)
std::string hintOf(const std::string& pathTemplate);  // "" when none
std::pair<int, int> hoveredCounts();  // a sweep: elements hovered, and those that showed a hint (the audit's count)
// H4: every hovered path of a sweep and the status-line text it showed (first frame shown), sorted by path.
const std::map<std::string, std::string>& shownHints();

// A key from an ImGui id ("3fa2c01b"): for items that have no id of their own in the song (a file row, a
// folder section). ImGui's id is a hash of the window and id stack, so it is the same every session while the
// code and the item's own id (a file path, a title) are; it changes when they do, like any path.
std::string idKey(ImGuiID id);

// The current scope's path ("" outside any scope).
std::string current();

// The records of the latest frame that drew any (the frame in progress while drawing; the one just drawn
// between frames, where the dev input runs).
const std::vector<Rec>& frame();
const Rec* find(const std::string& path);
// The records of the last frame that named anything, however many frames ago (H5: F1 reads it as a frame begins).
const std::vector<Rec>& lastNamed();
bool lastNamedWhole();  // false while lastNamed() is the frame being drawn: a control may still get its own name in it
// The path of the element under the pointer in that frame ("" when none is named).
std::string hovered();
// Coverage (scripted runs): with it on, every ImGui item of a frame is seen (item hooks), so a run can
// list the items that have no path yet, per window. Off by default (one branch per item when on).
void setCoverage(bool on);
struct Unnamed {
  std::string label;  // ImGui label (text before "##"), "" when none
  ImVec2 min, max;
  ImGuiID id = 0;
};
struct WindowCoverage {
  std::string window;  // the root window's stable name (after "###" when it has one)
  std::string path;    // its registry path ("" when the registry has no such window)
  int items = 0, named = 0, implicit = 0;
  std::vector<Unnamed> unnamed;
  std::vector<std::string> implicitPaths;
};
// The latest frame's items by root window (visible items with an id; ImGui's own debug windows left out).
std::vector<WindowCoverage> coverage();
// Paths that two different items shared in the frame coverage() last looked at (each must be keyed apart).
std::vector<std::string> duplicates();

// Paths that broke the grammar since the start (each reported once on stderr); 0 in a correct build.
int invalidCount();

}  // namespace gl::gsf::live
