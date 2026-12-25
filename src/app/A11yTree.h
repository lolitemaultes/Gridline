// Gridline - K-475 A6: the accessibility tree, collected from what each frame draws (model: core/A11y.h).
//
// Three sources name a control, in order of trust: the shared widgets say what they are (node(): a knob's
// parameter name, value with unit and range), ImGui's item hooks give every item's id, rectangle, label and
// status, and the item's hint (ui::Hint) names it when nothing else does. Help paths (GsfLive) are the stable
// ids. The menu bar's menus carry their whole menu from the menu tree (core/MenuTree.h), so they read the same
// in every menu style. A grid editor is one node whose value is what its keyboard cursor is on.
//
// Collecting is off unless something reads the tree: --a11y-dump, the dev command "a11y tree", or an MCP client
// (connected: every 10th frame; for 30 s after a ui_tree call: every frame). Off, the widget calls cost one
// branch. UI thread only.
#pragma once
#include <limits>
#include <cstdint>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/A11y.h"
#include "../core/Json.h"

namespace gl {
class App;
}

namespace gl::a11ytree {

bool collecting();  // this frame's items are being collected (the widget calls below do nothing otherwise)

// Once per frame: beginFrame right after ImGui::NewFrame, endFrame once every window is drawn (before Render).
// `last`: the run's last frame (--a11y-dump writes the tree then).
void beginFrame(App& a);
void endFrame(App& a, bool last);

// The widgets describe the item just drawn (ImGui's last item). `name` and `value` are shown text (translated).
void node(a11y::Role role, const std::string& name, const std::string& value = {});
// The same for an item that is not ImGui's last item (a canvas whose cursor block ran later).
void nodeFor(ImGuiID item, a11y::Role role, const std::string& name, const std::string& value = {});
// The same for a canvas that may be no ImGui item of its own (its id and rectangle given).
void nodeAt(ImGuiID item, ImVec2 mn, ImVec2 mx, a11y::Role role, const std::string& name, const std::string& value = {});
// A menu of a menu bar (the item just drawn): `english` its source name; its rows come from the menu tree while
// it is closed. Its id is menuBar/<name> in every menu style.
void menuBarMenu(const char* english, bool open);
// of the item just described; `now`, its current value on that range (K-475 A7: a screen reader reads it; NaN: none)
void range(double min, double max, double step, double now = std::numeric_limits<double>::quiet_NaN());
// What a control's parameter says about it (the plugin editors' controls, named by the parameter they edit), for
// the item just drawn: fills only what the widget itself did not say (role, name, value, range), adds `states`.
void fallback(a11y::Role role, const std::string& name, const std::string& value, uint16_t states, bool hasRange, double min,
              double max, double now = std::numeric_limits<double>::quiet_NaN());
// K-475 A7b: the item just described takes a screen reader's steps and values (a11ykeys::takeRemote handles them).
void adjustable();
// The item just drawn only catches the mouse (a background around a button): no control in the tree and no Tab stop.
void mouseOnly();
// K-475 sweep: press a menu row read from the menu tree (a11y::Node::menuRef): it runs at the next frame start, as the
// command palette runs a menu entry.
void pressMenuRow(int menuRef);
// Where the last built tree's control `item` is (its window, top-level window and rectangle): false if not in it.
bool itemPlace(ImGuiID item, ImGuiID* window, ImGuiID* root, ImVec2* mn, ImVec2* mx);
void states(uint16_t s);                          // a11y::state bits to add to the item just drawn
void statesFor(ImGuiID item, uint16_t s);         // the same for an item that is not ImGui's last item
// A form's label drawn beside the field that follows (ui::FormLabelFit): it names the next item of the same window
// that has no name of its own (no widget name, no ImGui label). Shown text.
void formLabel(const char* text);
// ui::Hint / ui::Tooltip: the item's hint (English; translated here when collecting).
void hint(const char* englishText);
// The title of the window being drawn, when its own name is none ("##..."). Shown text.
void windowTitle(const char* shown);
// gsf::live::typeLast: the library widget's control type (core/GsfTypes.h), for the role.
void typeLast(const char* type, ImGuiID item);

// The menu bar's menus carry their rows from the menu tree (on by default). The editor walk (A11yEditors) turns it off:
// it counts editors only, and reading the menus runs their providers (one creates the collaboration identity file).
void setReadMenus(bool on);
// K-475 A9: what the transport and the history did since the last frame, said through a11y::announcer() (playing,
// recording, stopped; "Undo: <step>", "Redo: <step>"). Notifications are said by App::notify. Once a frame.
void watch(App& a);
// --a11y-dump <file>: the tree of the run's last frame as text (a11y::toTsv).
void setDump(const std::string& path);
// An MCP client is connected (McpUi): the tree is kept fresh enough for ui_tree.
void setClientConnected(bool connected);
// K-475 A7: a screen reader listens (host/a11y): the tree is collected every frame.
void setScreenReader(bool listening);
int treeFrame();  // the frame latest() was collected in (-1: none yet)
// The MCP tool ui_tree (AppBridge::uiTree): the latest tree, narrowed by args {window, interactive, unnamed,
// limit}, as a11y::toJson plus frameAge; text fields without their contents (what is typed never goes to an assistant). A null Json and `err` when no tree was collected yet (collecting starts).
Json uiTree(const Json& args, std::string& err);
const a11y::Tree& latest();

// Dev-input "a11y tree on|off|dump <file>|count|find <name>|say" (prints A11Y_TREE lines; say: A11Y_SAY <seq> <polite|assertive>
// <text> for what was announced since the last "say").
bool devCommand(App& a, const std::string& args);

}  // namespace gl::a11ytree
