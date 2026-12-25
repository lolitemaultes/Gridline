// Gridline: K-16: favourite (starred) plugins in the pickers. One list per
// user (host::PluginPrefs favourites, keyed by plugin type), toggled from any
// picker, the browser or the plugin picker (F8) and in sync at once.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/PluginInfo.h"

namespace gl::favui {

// One plugin row of a picker list or menu: the name, a dim detail (format /
// category) and a star at the right end. Hovering the row shows the star, a
// favourite keeps it lit; a click on the star toggles the favourite and keeps
// the list open, a click elsewhere picks the plugin (the popups close).
// Returns true when picked.
// K-630: `about` (one line on what it does, translated) goes under the name. `label`: shown instead of its name.
bool pickerRow(const PluginInfo& p, bool current, const char* detail = nullptr, const char* about = nullptr, const char* label = nullptr);
// What a built-in plugin does in one line (its help topic's summary, translated); "" when it has none.
std::string aboutLine(const PluginInfo& p);

// The "(empty)" row of a slot's list: its word on the plugin names' column. Returns true when picked.
bool emptyRow(bool current);

// The plugins of `kind` a picker lists besides the built-ins: installed
// (hosted) plugins the browser lists (enabled formats, one format per plugin,
// none in a collaborative project), by name.
std::vector<const PluginInfo*> installedOfKind(PluginKind kind);
// The favourites of `kind` (built-in and installed), by name.
std::vector<const PluginInfo*> favouritesOfKind(PluginKind kind);

// K-630: the popup `id` (opened with ImGui::OpenPopup) of an "add" button that stands at b0..b1, with a scrolling
// list of at most `list` px in it for searchField and pickerRow: under or beside its button (pickplace::under), never over it, the rows' icons
// whole, and ending under a whole row while it stands at its top. End it with endAddPopup() when it returned true.
bool beginAddPopup(const char* id, ImVec2 b0, ImVec2 b1, ImVec2 list);
void endAddPopup();
// The width at which every line of that list shows whole, within [least, most].
float addListWidth(PluginKind kind, float least, float most);

// Menu body of a plugin picker (Insert / Replace effect, Add / Replace
// instrument): the favourites first (their own group at the top), then one
// submenu per built-in category, then the installed plugins. Every row has the
// star toggle.
void pluginMenu(PluginKind kind, const std::function<void(const std::string&)>& pick, const std::string& current);
// The search field at the top of a picker (pluginMenu and the mixer's effect list): while it holds
// text it lists the matching plugins of `kind`, built-in and installed, best first (Enter picks the
// first) and returns true; the caller then skips its own rows. Empty when the picker opens.
// `inMenu`: the matches scroll in a list of their own when the window has no room for them all.
bool searchField(PluginKind kind, const std::function<void(const std::string&)>& pick, const std::string& current, bool inMenu = false);
// The width a list of `kind`'s picker rows needs so nothing in it is cut off: the longest row (icon, name, format label,
// star), the group headings and the search field, plus the window padding and its scrollbar. Measured in the current font.
float rowListWidth(PluginKind kind);
// K-551: call after a list's last row, in its window: the window height that ends at the bottom of a row, the largest up
// to `room` (`room` itself when the whole list fits or no row was drawn). For the next frame's size constraint.
float wholeRowsHeight(float room);
// K-551: a popup that is a plain picker list (the Device chain, the braid): as wide as its rows, as tall as the window
// allows and a whole number of rows; a search keeps its height, so the list does not jump. Close with endRowPopup.
bool beginRowPopup(const char* id, PluginKind kind);
bool beginRowPopup(const char* id, PluginKind kind, ImVec2 b0, ImVec2 b1);  // under the button b0..b1, or beside it (pickplace::under), never on it
void endRowPopup();
// K-630, K-631: what is in every "add" list (Device chain, Braid, note effects): the search field where the list is long,
// for effects the Junction, the favourites, the built-in plugins by category (a short list without headings), the
// installed ones; a note effect with a line on what it does. False while a search shows its matches instead.
bool addList(PluginKind kind, const std::function<void(const std::string&)>& pick);
// K-551: a submenu of picker rows: when it is taller than the window it ends at a whole row. Close with endRowMenu.
bool beginRowMenu(const char* label);
void endRowMenu();
// Dev check: the last search field drawn ("plugsearch frame F x0 .. y0 .. x1 .. y1 .. active A rows Y",
// Y the top of the picker's own first row below it), so tests hover real rows, not fixed offsets.
std::string devSearchReport();
// Dev check ("pickrows"): each window that drew picker rows in the last frame: "pickrows window W x0 y0 x1 y1 clip x0 y0 x1 y1
// scroll S of M rows N iconcut C sliced K inset I icon X highlight H" - I px from the popup's left edge to the icons, C rows whose icon reaches outside the clip at its sides, K rows cut by the
// list's bottom edge, X and H where the icons and the highlights begin; and "pickempty highlight H top Y text X".
// Then the row list drawn last (K-630): "pickrows frame .. list .. popup .. button .." and "pickrows shown N of M cut icons C cut
// names C covers button B".
std::string devRowsReport();

// The star glyph of a row at `center` (the in-house five-point star).
void drawRowStar(ImDrawList* dl, ImVec2 center, bool favourite, bool rowHovered, bool starHovered);

}  // namespace gl::favui
