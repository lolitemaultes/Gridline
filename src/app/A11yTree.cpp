// Gridline - K-475 A6: the accessibility tree from what each frame draws (see A11yTree.h).
#include <cmath>
#include <limits>
#include "A11yTree.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <unordered_map>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/A11yFocus.h"
#include "../core/GsfPath.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/MenuTree.h"
#include "A11yKeys.h"
#include "EditorZoomUi.h"
#include "GsfLive.h"
#include "LayoutPresets.h"
#include "DialogLayout.h"
#include "App.h"
#include "MenuTreeUi.h"
#include "Widgets.h"
#include "imgui_hooks/ImGuiItemHook.h"

extern void (*GImGuiGridlineInputHint)(ImGuiID id, const char* hint, const char* text);  // imgui_widgets.cpp (GRIDLINE PATCH)
extern void (*GImGuiGridlineScalar)(ImGuiID id, ImGuiDataType data_type, const void* p_data, const void* p_min, const void* p_max,
                                    const char* shown);  // imgui_widgets.cpp (GRIDLINE PATCH, K-475)

namespace gl::a11ytree {

namespace {

using a11y::Role;

struct Rec {
  int layer = 0;  // its part of the page (a11ykeys::part)
  ImGuiID id = 0;
  ImRect bb;
  ImGuiID root = 0;       // the top-level window it is drawn in
  ImGuiID window = 0;     // K-475 A7b: the window it is drawn in (a child of root, or root)
  ImGuiID in = 0;         // that window, for a canvas that is no item too
  ImRect laid;            // its place in that window's own coordinates (bb: where it shows, showPlaces())
  bool unseen = false;    // in a scaled plugin editor, outside the part that shows
  std::string label;      // ImGui's label as read (before ##)
  int status = 0;         // ImGuiItemStatusFlags (the item info hook)
  bool info = false, disabled = false, inMenuBar = false, inMenu = false, tab = false;
  Role role = Role::Unknown;  // what the widget said (node())
  const char* type = nullptr; // the library widget's help type
  std::string name, value, hint;
  std::string barMenu;        // a menu bar's menu: its stable id (menuBar/<name>)
  std::string formLabel;      // the form label drawn just before it (formLabel())
  uint16_t states = 0;
  bool hasRange = false;
  double mn = 0, mx = 0, st = 0;
  double now = 0;  // K-475 A7: the value on that range (hasNow)
  bool hasNow = false;
  bool adjustable = false;  // K-475 A7b (adjustable())
  bool scalar = false;      // K-475: an ImGui drag or slider (onScalar)
};

struct PendingInfo {  // ImGui reports some items' info before adding them (tabs)
  std::string label;
  int status = 0;
  bool tab = false;
};

bool gOn = false;            // this frame is collected
bool gDev = false;           // "a11y tree on"
bool gClient = false;        // an MCP client is connected
bool gReader = false;        // K-475 A7: a screen reader listens
bool gBuildingMenus = false; // the menu tree is being read: its hints are no item's
double gRecentUntil = 0;     // ui_tree was called: every frame until then
std::string gDump;
bool gDumped = false;
std::vector<Rec> gRecs;
struct Place {
  ImGuiID window = 0, root = 0;
  ImRect bb;
};
std::unordered_map<ImGuiID, Place> gPlaces;  // K-475 A7b: the last built tree's controls (kept until the next build)
std::unordered_map<ImGuiID, size_t> gAt;
std::unordered_map<ImGuiID, PendingInfo> gPending;
std::string gFormLabel;       // a form label waiting for its field
ImGuiID gFormLabelWindow = 0;
// The dock area's own chrome, by id (the help paths' rules, GsfLive.cpp): 0 = no control (a node's tab strip
// drag area, a splitter), 1 = its close button, 2 = its window menu.
std::unordered_map<ImGuiID, int> gDockChrome;

void dockChrome() {
  gDockChrome.clear();
  ImGuiContext& g = *GImGui;
  for (int ni = 0; ni < g.DockContext.Nodes.Data.Size; ++ni) {
    auto* node = static_cast<ImGuiDockNode*>(g.DockContext.Nodes.Data[ni].val_p);
    if (!node) continue;
    gDockChrome[ImHashStr("#TITLEBAR", 0, node->ID)] = 0;
    gDockChrome[ImHashStr("#CLOSE", 0, node->ID)] = 1;
    gDockChrome[ImHashStr("#COLLAPSE", 0, node->ID)] = 2;
    gDockChrome[ImGui::DockNodeGetWindowMenuButtonId(node)] = 2;
    if (node->HostWindow) gDockChrome[ImHashStr("##Splitter", 0, ImHashData(&node->ID, sizeof(node->ID), node->HostWindow->ID))] = 0;
  }
}
a11y::Tree gTree;
int gTreeFrame = -1;
menutree::Tree gMenus;
double gMenusAt = -1e9;
bool gReadMenus = true;
double gBuildMs = 0, gBuildMsMax = 0;  // the last and the slowest build (dev "a11y tree count")

// a11y::pathKind's words, for the translation catalogue (the tree translates them when it names an element)
[[maybe_unused]] const char* const kKindWords[] = {i18n::N_("Graph"),   i18n::N_("Curve"),    i18n::N_("Display"),
                                                   i18n::N_("Scope"),   i18n::N_("Spectrum"), i18n::N_("History"),
                                                   i18n::N_("Readout"), i18n::N_("Waveform"), i18n::N_("Keyboard")};

std::vector<std::pair<ImGuiID, std::string>> gTitles;  // windowTitle(), this frame

Rec* recOf(ImGuiID id) {
  if (!id) return nullptr;
  if (!gRecs.empty() && gRecs.back().id == id) return &gRecs.back();
  const auto it = gAt.find(id);
  return it == gAt.end() ? nullptr : &gRecs[it->second];
}

void onItem(ImGuiID id, ImVec2 mn, ImVec2 mx) {
  if (!id || gRecs.size() >= 20000) return;
  ImGuiContext& g = *GImGui;
  ImGuiWindow* w = g.CurrentWindow;
  if (!w) return;
  // Child-window frames, resize grips and borders, the title bar's move handle and hairlines are no controls
  // (the same rules as the keyboard model's, A11yKeys.cpp).
  for (ImGuiWindow* c : w->DC.ChildWindows)  // a child window's frame (navigable or not) is its window, no control
    if (c && c->ChildId == id) return;
  if (g.LastItemData.ID == id && (g.LastItemData.ItemFlags & ImGuiItemFlags_NoNav)) {
    for (int n = 0; n < 4; ++n)
      if (id == ImGui::GetWindowResizeCornerID(w, n) || id == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(n))) return;
  }
  if (id == w->ID) return;  // a child window reports itself: it read as a button called after its window ("Mixer")
  if (id == w->MoveId || id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) || id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y)) return;
  if (mx.x - mn.x < 2.0f || mx.y - mn.y < 2.0f) return;
  if (g.TabBars.GetByKey(id)) return;  // a tab bar's strip: no control
  const auto chrome = gDockChrome.find(id);
  if (chrome != gDockChrome.end() && chrome->second == 0) return;  // a dock node's drag area or splitter
  const ImRect clip = w->ClipRect;
  if (mx.x <= clip.Min.x || mn.x >= clip.Max.x || mx.y <= clip.Min.y || mn.y >= clip.Max.y) return;  // scrolled away
  Rec r;
  r.id = id;
  r.bb = ImRect(mn, mx);
  r.root = w->RootWindow ? w->RootWindow->ID : w->ID;
  r.window = r.in = w->ID;
  r.layer = a11ykeys::partLayer();
  r.disabled = g.LastItemData.ID == id && (g.LastItemData.ItemFlags & ImGuiItemFlags_Disabled);
  r.inMenuBar = w->DC.NavLayerCurrent == ImGuiNavLayer_Menu;
  r.inMenu = (w->Flags & ImGuiWindowFlags_Popup) && !(w->Flags & ImGuiWindowFlags_Modal);
  // ImGui's own title-bar and dock-node buttons
  const int kind = chrome != gDockChrome.end() ? chrome->second
                   : id == w->GetID("#CLOSE")      ? 1
                   : id == w->GetID("#COLLAPSE")   ? 2
                   : id == w->GetID("#UNHIDE")     ? 3
                                                   : 0;
  if (kind == 1) r.role = Role::Button, r.name = i18n::tr("Close");
  else if (kind == 2) r.role = Role::Button, r.name = i18n::tr("Window menu");
  else if (kind == 3) r.role = Role::Button, r.name = i18n::tr("Show the tab bar");  // a docked pane's corner triangle
  if (!gFormLabel.empty() && w->ID == gFormLabelWindow) {  // the field after a form label
    r.formLabel = std::move(gFormLabel);
    gFormLabel.clear();
  }
  if (const auto pi = gPending.find(id); pi != gPending.end()) {
    r.info = true, r.label = pi->second.label, r.status = pi->second.status, r.tab = pi->second.tab;
    gPending.erase(pi);
  }
  gAt[id] = gRecs.size();
  gRecs.push_back(std::move(r));
}

// A text field's placeholder (its name when nothing else names it) and its text (the value; never a password's).
void onInputHint(ImGuiID id, const char* hint, const char* text) {
  Rec* r = recOf(id);
  if (!r) return;
  if (hint && *hint && r->hint.empty()) r->hint = hint;
  if (text && r->value.empty()) r->value = std::string(text).substr(0, 200);
}

double scalarValue(ImGuiDataType t, const void* p) {
  switch (t) {
    case ImGuiDataType_S8: return *static_cast<const ImS8*>(p);
    case ImGuiDataType_U8: return *static_cast<const ImU8*>(p);
    case ImGuiDataType_S16: return *static_cast<const ImS16*>(p);
    case ImGuiDataType_U16: return *static_cast<const ImU16*>(p);
    case ImGuiDataType_S32: return *static_cast<const ImS32*>(p);
    case ImGuiDataType_U32: return *static_cast<const ImU32*>(p);
    case ImGuiDataType_S64: return static_cast<double>(*static_cast<const ImS64*>(p));
    case ImGuiDataType_U64: return static_cast<double>(*static_cast<const ImU64*>(p));
    case ImGuiDataType_Float: return *static_cast<const float*>(p);
    case ImGuiDataType_Double: return *static_cast<const double*>(p);
    default: return std::numeric_limits<double>::quiet_NaN();
  }
}

// K-475: an ImGui drag or slider tells its text as shown ("+0.0 dB"), its value and range (GRIDLINE PATCH): it is a
// slider with that value. What a widget of Gridline's own says after it (node(), range()) still counts first.
void onScalar(ImGuiID id, ImGuiDataType type, const void* data, const void* mn, const void* mx, const char* shown) {
  Rec* r = recOf(id);
  if (!r || !data) return;
  r->scalar = true;
  if (r->role == Role::Unknown) r->role = Role::Slider;
  if (shown && r->value.empty()) {
    std::string v = shown;
    while (!v.empty() && v.front() == ' ') v.erase(v.begin());
    while (!v.empty() && v.back() == ' ') v.pop_back();
    r->value = v.substr(0, 200);
  }
  const double now = scalarValue(type, data);
  if (!r->hasNow && std::isfinite(now)) r->now = now, r->hasNow = true;
  if (!r->hasRange && mn && mx) {
    const double a = scalarValue(type, mn), b = scalarValue(type, mx);
    if (std::isfinite(a) && std::isfinite(b) && a < b) r->hasRange = true, r->mn = a, r->mx = b, r->st = 0;
  }
}

void onInfo(ImGuiID id, const char* label, int flags) {
  ImGuiContext& g = *GImGui;
  const bool tab = g.CurrentTabBar && ImGui::TabBarFindTabByID(g.CurrentTabBar, id);
  Rec* r = recOf(id);
  if (!r) {  // added right after (a tab): keep it until then
    if (id && gPending.size() < 256) gPending[id] = {a11y::labelText(label), flags, tab};
    return;
  }
  r->info = true;
  r->label = a11y::labelText(label);
  r->status = flags;
  r->tab = tab;
}

int rankOf(const ImGuiWindow* w) {
  const std::string stable = ui::stableWindowName(w->Name);
  const layout::Preset p = layoutui::active();
  const layout::Home h = layout::windowHome(stable, p);
  return a11y::paneRank(p == layout::Preset::Tracker, stable, h.region ? h.region : "");
}

// The menu tree's rows under each menu-bar menu, ready to append (read again at most every 2 s: providers walk
// plugin lists). Parents are relative: -1 is the menu itself, else an index into its own rows.
std::unordered_map<std::string, std::vector<a11y::Node>> gMenuRows;  // by the menu's shown name
// The frame's tree holds the closed menus; their rows are spliced in only when the tree is read (latest()).
std::vector<int> gSplices;  // the frame tree's closed menu-bar menus
a11y::Tree gFull;           // the frame tree with the rows (made on the first read after a build)
int gFullFrame = -1;

// K-475 sweep: each menu-tree row's entry (its place in the menu bar), so a screen reader can press it (run()).
struct MenuRef {
  int root = -1;
  std::vector<std::string> rawPath;
  std::string raw;
  int occ = 0;
};
std::vector<MenuRef> gMenuRefs;
MenuRef gPressMenu;  // a row a screen reader pressed (copied: the table is read again every 2 s): run at the next frame start

void menuRows(std::vector<a11y::Node>& out, int parent, const std::string& parentId, const std::vector<menutree::Node>& rows, int root,
              const std::vector<std::string>& rawPath) {
  std::unordered_map<std::string, int> seen;
  for (const menutree::Node& m : rows) {
    if (m.shown.empty()) continue;
    a11y::Node n;
    n.role = m.submenu ? Role::Menu : Role::MenuItem;
    n.id = parentId + "/" + gsf::camel(m.en.empty() ? m.shown : m.en);
    if (const int c = ++seen[n.id]; c > 1) n.id += "~" + std::to_string(c);
    a11y::resolveName(n, m.shown, "", m.hint.empty() ? "" : i18n::tr(m.hint.c_str()));
    n.shortcut = m.shortcut;
    if (!m.enabled) n.states |= a11y::state::Disabled;
    if (m.checked) n.states |= a11y::state::Checked;
    if (m.submenu) n.states |= a11y::state::Collapsed;
    n.parent = parent;
    if (!m.submenu) {
      n.menuRef = static_cast<int>(gMenuRefs.size());
      gMenuRefs.push_back(MenuRef{root, rawPath, m.raw, m.occ});
    }
    const std::string id = n.id;
    out.push_back(std::move(n));
    if (m.submenu) {
      std::vector<std::string> deeper = rawPath;
      deeper.push_back(m.raw);
      menuRows(out, static_cast<int>(out.size()) - 1, id, m.children, root, deeper);
    }
  }
}

void readMenus(App& a) {
  ImGuiContext& g = *GImGui;
  if (g.Time - gMenusAt <= 2.0 && !gMenuRows.empty()) return;
  gBuildingMenus = true;
  const menutree::Tree tree = menutreeui::build(a);
  gBuildingMenus = false;
  gMenusAt = g.Time;
  gMenuRows.clear();
  gMenuRefs.clear();
  for (size_t r = 0; r < tree.roots.size(); ++r) {
    const menutree::Node& m = tree.roots[r];
    std::vector<a11y::Node>& rows = gMenuRows[m.shown];
    menuRows(rows, -1, "menuBar/" + gsf::camel(m.en.empty() ? m.shown : m.en), m.children, static_cast<int>(r), {});
  }
}

// A plugin editor drawn at another size than its own (a small window, a Device chain card) is laid out at its full size: its
// controls are listed where the picture shows them, cut to the part that shows, and left out beside it (as what is scrolled
// away is), so that no listed place belongs to something else.
void showPlaces() {
  for (Rec& r : gRecs) {
    r.laid = r.bb;
    edzoomui::Shown at;
    if (!edzoomui::shownAt(ImGui::FindWindowByID(r.in), at)) continue;
    r.bb = ImRect(edzoomui::toScreen(at, r.bb.Min), edzoomui::toScreen(at, r.bb.Max));
    if (!at.clipped) continue;
    r.bb.ClipWith(ImRect(at.clipMin, at.clipMax));
    r.unseen = r.bb.GetWidth() < 1.0f || r.bb.GetHeight() < 1.0f;
  }
}

void build(App& a) {
  ImGuiContext& g = *GImGui;
  // help paths by ImGui id (the frame's named elements)
  std::unordered_map<ImGuiID, const gsf::live::Rec*> paths;
  for (const gsf::live::Rec& r : gsf::live::frame())
    if (r.id && !r.path.empty()) paths[r.id] = &r;

  gPlaces.clear();
  showPlaces();
  a11y::Tree t;
  a11y::Node app;
  app.id = "app";
  app.role = Role::App;
  app.name = "Gridline";
  app.x1 = g.IO.DisplaySize.x, app.y1 = g.IO.DisplaySize.y;
  const int root = t.add(app);
  {  // K-475 A9: the live region: what was said last (the platform adapter reads the queue itself)
    a11y::Node live;
    live.id = "announcements";
    live.role = Role::Status;
    live.name = i18n::tr("Announcements");
    if (const a11y::Announcement* l = a11y::announcer().last()) live.value = l->text;
    live.parent = root;
    t.add(std::move(live));
  }

  struct Win {
    ImGuiWindow* w;
    int rank;
    bool popup;
    std::string stable;
  };
  std::vector<Win> wins;
  for (ImGuiWindow* w : g.Windows) {
    if (!w || !w->WasActive || w->Hidden || w->RootWindow != w) continue;
    if (w->Flags & ImGuiWindowFlags_Tooltip) continue;
    const std::string stable = ui::stableWindowName(w->Name);
    if (stable.rfind("Debug##", 0) == 0 || stable.rfind("Dear ImGui", 0) == 0) continue;
    const bool popup = (w->Flags & ImGuiWindowFlags_Popup) != 0;
    wins.push_back({w, popup ? 1000 : rankOf(w), popup, stable});
  }
  std::stable_sort(wins.begin(), wins.end(), [](const Win& x, const Win& y) { return x.rank < y.rank; });

  bool barMenus = false;
  for (const Rec& r : gRecs) barMenus = barMenus || !r.barMenu.empty();
  if (barMenus && gReadMenus) readMenus(a);

  gSplices.clear();
  const ImGuiID focused = a11ykeys::focusedItem();
  for (const Win& win : wins) {
    ImGuiWindow* w = win.w;
    std::vector<size_t> mine;
    for (size_t i = 0; i < gRecs.size(); ++i)
      if (gRecs[i].root == w->ID && !gRecs[i].unseen) mine.push_back(i);
    if (mine.empty() && (w->DockNodeAsHost || win.stable.rfind("##", 0) == 0)) continue;  // hosts and bare backdrops
    a11y::Node wn;
    wn.id = win.stable;
    wn.role = win.popup ? ((w->Flags & ImGuiWindowFlags_ChildMenu) ? Role::Menu : Role::Window)
                        : (w->DockIsActive || w->DockNode) ? Role::Pane : Role::Window;
    wn.name = a11y::labelText(w->Name);
    for (const auto& [id, title] : gTitles)
      if (id == w->ID) wn.name = title;
    if (wn.role == Role::Menu) wn.states |= a11y::state::Expanded;
    // one focus: while control focus is on, the keyboard model's pane (ImGui's nav window may be another, left behind)
    if (a11ykeys::controlFocus() ? a11ykeys::focusedPane() == w->ID : g.NavWindow && g.NavWindow->RootWindow == w)
      wn.states |= a11y::state::Focused;
    ImRect shows(w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y));
    if (edzoomui::Shown at; edzoomui::shownAt(w, at)) shows = ImRect(edzoomui::toScreen(at, shows.Min), edzoomui::toScreen(at, shows.Max));  // (a list of a scaled editor)
    wn.x0 = shows.Min.x, wn.y0 = shows.Min.y, wn.x1 = shows.Max.x, wn.y1 = shows.Max.y;
    wn.viewport = w->Viewport ? w->Viewport->ID : 0;  // K-475 A7d: its OS window
    wn.parent = root;
    const int wi = t.add(std::move(wn));
    // reading order: rows top to bottom, left to right (the keyboard model's own order)
    // (K-630: what is left out goes before the order is made: an area as tall as the page would make one row of it all)
    const float area = shows.GetArea();
    const std::string paneLabel = a11y::labelText(w->Name);
    mine.erase(std::remove_if(mine.begin(), mine.end(), [&](size_t i) {
      const Rec& r = gRecs[i];
      if (area <= 0 || r.bb.GetWidth() * r.bb.GetHeight() <= area * 0.5f || !r.name.empty() || !r.hint.empty()) return false;
      // a child area as big as its pane, labelled with the pane's own name, repeats the pane; a background catcher
      // (half its window or more) that no widget, label or hint describes is no control
      return r.label == paneLabel || (r.role == Role::Unknown && !r.type && r.label.empty());
    }), mine.end());
    std::vector<a11y::FocusItem> fi;
    fi.reserve(mine.size());
    for (size_t i : mine) {
      const Rec& r = gRecs[i];
      fi.push_back({static_cast<uint32_t>(i), r.bb.Min.x, r.bb.Min.y, r.bb.Max.x, r.bb.Max.y, false, r.layer});
    }
    for (size_t k : a11y::focusOrder(fi)) {
      const Rec& r = gRecs[mine[k]];
      Role role = r.role;
      if (role == Role::Unknown && r.type) role = a11y::roleFromType(r.type);
      if (role == Role::Unknown && r.info) {
        a11y::ItemStatus s;
        s.checkable = r.status & ImGuiItemStatusFlags_Checkable;
        s.checked = r.status & ImGuiItemStatusFlags_Checked;
        s.openable = r.status & ImGuiItemStatusFlags_Openable;
        s.opened = r.status & ImGuiItemStatusFlags_Opened;
        s.inputable = r.status & ImGuiItemStatusFlags_Inputable;
        s.inMenu = r.inMenu, s.inMenuBar = r.inMenuBar, s.tab = r.tab;
        role = a11y::roleFromStatus(s);
      }
      a11y::Node n;
      n.imId = r.id;
      n.role = role;
      a11y::resolveName(n, !r.name.empty() || !r.label.empty() ? r.name : r.formLabel, r.label, r.hint);
      n.value = r.value;
      n.states = r.states;
      if (r.disabled) n.states |= a11y::state::Disabled;
      if ((r.status & ImGuiItemStatusFlags_Checked) && (r.status & ImGuiItemStatusFlags_Checkable))
        n.states |= role == Role::Toggle ? a11y::state::Pressed : a11y::state::Checked;
      if (r.status & ImGuiItemStatusFlags_Openable)
        n.states |= (r.status & ImGuiItemStatusFlags_Opened) ? a11y::state::Expanded : a11y::state::Collapsed;
      if (a11ykeys::controlFocus() ? r.id == focused : g.NavId == r.id && g.NavCursorVisible) n.states |= a11y::state::Focused;
      if (r.hasRange) n.hasRange = true, n.min = r.mn, n.max = r.mx, n.step = r.st, n.now = r.now, n.hasNow = r.hasNow;
      n.adjustable = r.adjustable && r.hasNow;
      n.scalar = r.scalar;
      n.labelHidden = (r.status & ImGuiItemStatusFlags_LabelNotShown) != 0;
      gPlaces[r.id] = Place{r.window, r.root, r.laid};  // K-475 A7b: where a screen reader's request goes
      const auto p = paths.find(r.id);
      if (n.name.empty() && p != paths.end())  // A8b: a graph, scope, display or keyboard nothing names: its kind
        if (const a11y::PathKind k = a11y::pathKind(p->second->path); k.role != Role::Unknown) {
          n.role = k.role;
          n.name = i18n::tr(k.word);
          n.nameFrom = a11y::NameFrom::Path;
        }
      n.id = !r.barMenu.empty() ? r.barMenu : a11y::stableId(win.stable, p == paths.end() ? std::string() : p->second->path, r.id);
      n.x0 = r.bb.Min.x, n.y0 = r.bb.Min.y, n.x1 = r.bb.Max.x, n.y1 = r.bb.Max.y;
      n.parent = wi;
      const bool grid = role == Role::Grid && (n.states & a11y::state::Focused);
      const bool barMenu = !r.barMenu.empty() && !(n.states & a11y::state::Expanded);  // closed: its rows from the menu tree
      if (barMenu && gMenuRows.count(n.name)) n.states |= a11y::state::Collapsed;
      const int at = t.add(std::move(n));
      if (barMenu && gMenuRows.count(t.nodes[static_cast<size_t>(at)].name)) gSplices.push_back(at);
      if (grid && !a11ykeys::gridSummary().empty()) {  // the cursor's cell, as the grid's focused child
        a11y::Node& gn = t.nodes[static_cast<size_t>(at)];
        gn.value = a11ykeys::gridSummary();
        a11y::Node c;
        c.id = gn.id + "/cursor";
        c.role = Role::GridCell;
        c.name = gn.value;
        c.states = a11y::state::Focused;
        c.x0 = gn.x0, c.y0 = gn.y0, c.x1 = gn.x1, c.y1 = gn.y1;
        c.parent = at;
        t.nodes[static_cast<size_t>(at)].states &= static_cast<uint16_t>(~a11y::state::Focused);
        t.add(std::move(c));
      }
    }
  }

  a11y::uniqueIds(t);
  gTree = std::move(t);
  gTreeFrame = ImGui::GetFrameCount();
}

struct Watched {
  bool init = false, playing = false, recording = false;
  size_t pos = 0, size = 0;
  std::string redoLabel;
} gW;
uint64_t gSaid = 0;  // the dev command's "say": printed up to here

bool writeDump(const std::string& path) {
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;
  f << a11y::toTsv(latest());
  return static_cast<bool>(f);
}

}  // namespace

bool collecting() { return gOn; }

void beginFrame(App& a) {
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g) return;
  if (gPressMenu.root >= 0) {  // K-475 sweep: a menu row a screen reader pressed runs as the palette runs it
    const MenuRef m = gPressMenu;
    gPressMenu = MenuRef{};
    menutreeui::run(a, layoutui::menuStyle(a), m.root, m.rawPath, m.raw, m.occ);
    gMenusAt = -1e9;  // read the menus again this frame: the row's new state (a check, a name) reaches the reader at once
  }
  const bool recent = g->Time < gRecentUntil;
  gOn = !gDump.empty() || gDev || recent || gReader || (gClient && ImGui::GetFrameCount() % 10 == 0);
  gRecs.clear();
  gAt.clear();
  gTitles.clear();
  gPending.clear();
  gFormLabel.clear();
  if (gOn) {
    dockChrome();
    imhook::setA11yTreeHooks(onItem, onInfo);
    GImGuiGridlineInputHint = onInputHint;
    GImGuiGridlineScalar = onScalar;
    ui::setFormLabelHook(&formLabel);
    gsf::live::request(2);  // the help paths are the stable ids
  } else {
    imhook::setA11yTreeHooks(nullptr, nullptr);
    GImGuiGridlineInputHint = nullptr;
    GImGuiGridlineScalar = nullptr;
    ui::setFormLabelHook(nullptr);
  }
}

void endFrame(App& a, bool last) {
  if (!gOn) return;
  const auto t0 = std::chrono::steady_clock::now();
  GImGuiGridlineInputHint = nullptr;
  build(a);
  gBuildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  gBuildMsMax = std::max(gBuildMsMax, gBuildMs);
  imhook::setA11yTreeHooks(nullptr, nullptr);
  if (last && !gDump.empty() && !gDumped) {
    gDumped = true;
    if (!writeDump(gDump)) std::fprintf(stderr, "a11y: cannot write %s\n", gDump.c_str());
  }
}

void node(Role role, const std::string& name, const std::string& value) {
  if (!gOn) return;
  nodeFor(GImGui->LastItemData.ID, role, name, value);
}

void nodeFor(ImGuiID item, Role role, const std::string& name, const std::string& value) {
  if (!gOn) return;
  Rec* r = recOf(item);
  if (!r) return;
  if (role != Role::Unknown) r->role = role;
  if (!name.empty()) r->name = name;
  if (!value.empty()) r->value = value;
}

void nodeAt(ImGuiID item, ImVec2 mn, ImVec2 mx, Role role, const std::string& name, const std::string& value) {
  if (!gOn || !item) return;
  if (!recOf(item)) {  // a canvas that is no ImGui item of its own
    ImGuiWindow* w = GImGui->CurrentWindow;
    if (!w) return;
    Rec r;
    r.id = item;
    r.bb = ImRect(mn, mx);
    r.root = w->RootWindow ? w->RootWindow->ID : w->ID;
    r.in = w->ID;
    gAt[item] = gRecs.size();
    gRecs.push_back(std::move(r));
  }
  nodeFor(item, role, name, value);
}

void menuBarMenu(const char* english, bool open) {
  if (!gOn || !english) return;
  if (Rec* r = recOf(GImGui->LastItemData.ID)) {
    r->role = Role::Menu;
    r->name = i18n::tr(english);
    r->barMenu = "menuBar/" + gsf::camel(english);
    if (open) r->states |= a11y::state::Expanded;
  }
}

void fallback(Role role, const std::string& name, const std::string& value, uint16_t s, bool hasRange, double min, double max, double now) {
  if (!gOn) return;
  Rec* r = recOf(GImGui->LastItemData.ID);
  if (!r) return;
  if (r->role == Role::Unknown && !r->type) r->role = role;
  if (r->name.empty()) r->name = name;
  if (r->value.empty()) r->value = value;
  if (!r->hasRange && hasRange) r->hasRange = true, r->mn = min, r->mx = max, r->st = 0, r->now = now, r->hasNow = std::isfinite(now);
  r->states |= s;
}

void mouseOnly() {
  const ImGuiID id = GImGui->LastItemData.ID;
  a11ykeys::drop(id);
  if (!gRecs.empty() && gRecs.back().id == id) gRecs.pop_back(), gAt.erase(id);
}

void adjustable() {
  if (!gOn) return;
  if (Rec* r = recOf(GImGui->LastItemData.ID)) r->adjustable = true;
}

void pressMenuRow(int menuRef) {
  if (menuRef >= 0 && static_cast<size_t>(menuRef) < gMenuRefs.size()) gPressMenu = gMenuRefs[static_cast<size_t>(menuRef)];
}

bool itemPlace(ImGuiID item, ImGuiID* window, ImGuiID* root, ImVec2* mn, ImVec2* mx) {
  const auto it = gPlaces.find(item);
  if (it == gPlaces.end()) return false;
  if (window) *window = it->second.window;
  if (root) *root = it->second.root;
  if (mn) *mn = it->second.bb.Min;
  if (mx) *mx = it->second.bb.Max;
  return true;
}

void range(double min, double max, double step, double now) {
  if (!gOn) return;
  if (Rec* r = recOf(GImGui->LastItemData.ID)) r->hasRange = true, r->mn = min, r->mx = max, r->st = step, r->now = now, r->hasNow = std::isfinite(now);
}

void states(uint16_t s) {
  if (!gOn) return;
  statesFor(GImGui->LastItemData.ID, s);
}

void statesFor(ImGuiID item, uint16_t s) {
  if (!gOn) return;
  if (Rec* r = recOf(item)) r->states |= s;
}

void formLabel(const char* text) {
  if (!gOn || !text || !*text || !GImGui->CurrentWindow) return;
  gFormLabel = a11y::labelText(text);
  gFormLabelWindow = GImGui->CurrentWindow->ID;
}

void hint(const char* englishText) {
  if (!gOn || gBuildingMenus || !englishText || !*englishText) return;
  if (Rec* r = recOf(GImGui->LastItemData.ID))
    if (r->hint.empty()) r->hint = i18n::tr(englishText);
}

void windowTitle(const char* shown) {
  if (gOn && shown && GImGui->CurrentWindow) gTitles.emplace_back(GImGui->CurrentWindow->RootWindow->ID, a11y::labelText(shown));
}

void typeLast(const char* type, ImGuiID item) {
  if (!gOn || !type) return;
  if (Rec* r = recOf(item ? item : GImGui->LastItemData.ID)) r->type = type;
}

void watch(App& a) {
  const bool playing = a.engine.playing(), recording = playing && a.recordArmed;
  const auto& h = a.doc.history();
  const size_t pos = h.position(), size = h.size();
  if (gW.init) {
    switch (a11y::transportChange(gW.playing, gW.recording, playing, recording)) {
      case a11y::TransportSay::Playing: a11y::announcer().push(i18n::tr("Playing"), a.now); break;
      case a11y::TransportSay::Recording: a11y::announcer().push(i18n::tr("Recording"), a.now); break;
      case a11y::TransportSay::Stopped: a11y::announcer().push(i18n::tr("Stopped"), a.now); break;
      case a11y::TransportSay::None: break;
    }
    if (pos + 1 == gW.pos && size == gW.size)  // one step back: undone
      a11y::announcer().push(std::string(i18n::tr("Undo")) + ": " + i18n::trMessage(h.labelAt(pos)), a.now);
    else if (pos == gW.pos + 1 && size == gW.size && h.labelAt(pos - 1) == gW.redoLabel)  // the step undone, again: redone
      a11y::announcer().push(std::string(i18n::tr("Redo")) + ": " + i18n::trMessage(h.labelAt(pos - 1)), a.now);
  }
  gW.init = true, gW.playing = playing, gW.recording = recording, gW.pos = pos, gW.size = size, gW.redoLabel = h.redoLabel();
}

void setDump(const std::string& path) { gDump = path; }
void setReadMenus(bool on) { gReadMenus = on; }
void setClientConnected(bool connected) { gClient = connected; }
void setScreenReader(bool listening) { gReader = listening; }
int treeFrame() { return gTreeFrame; }
const a11y::Tree& latest() {
  if (gFullFrame == gTreeFrame) return gFull;
  gFullFrame = gTreeFrame;
  gFull.nodes.clear();
  gFull.nodes.reserve(gTree.nodes.size() + 600);
  std::vector<int> map(gTree.nodes.size(), -1);
  size_t next = 0;
  for (size_t i = 0; i < gTree.nodes.size(); ++i) {
    a11y::Node n = gTree.nodes[i];
    n.parent = n.parent >= 0 ? map[static_cast<size_t>(n.parent)] : -1;
    const int at = gFull.add(std::move(n));
    map[i] = at;
    if (next < gSplices.size() && gSplices[next] == static_cast<int>(i)) {
      ++next;
      const auto rows = gMenuRows.find(gFull.nodes[static_cast<size_t>(at)].name);
      if (rows == gMenuRows.end()) continue;
      const a11y::Node& mn = gFull.nodes[static_cast<size_t>(at)];
      const float x0 = mn.x0, y0 = mn.y0, x1 = mn.x1, y1 = mn.y1;
      for (const a11y::Node& row : rows->second) {
        a11y::Node c = row;
        c.parent = row.parent < 0 ? at : at + 1 + row.parent;
        c.x0 = x0, c.y0 = y0, c.x1 = x1, c.y1 = y1;
        gFull.add(std::move(c));
      }
    }
  }
  a11y::uniqueIds(gFull);
  return gFull;
}

Json uiTree(const Json& args, std::string& err) {
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (g) gRecentUntil = g->Time + 30.0;  // a client reads the tree: keep it fresh
  if (gTreeFrame < 0) {
    err = "the interface tree is being collected now: call ui_tree again in a moment";
    return Json();
  }
  a11y::Filter f;
  f.window = args.text("window");
  if (const Json* v = args.find("interactive")) f.interactiveOnly = v->boolean;
  if (const Json* v = args.find("unnamed")) f.unnamedOnly = v->boolean;
  f.limit = static_cast<size_t>(std::max(0.0, args.num("limit", 0)));
  a11y::Tree out = a11y::filtered(latest(), f);
  for (a11y::Node& n : out.nodes)  // what is typed into a field (a code, a path, a name) never goes to an assistant
    if (n.role == a11y::Role::TextField) n.value.clear();
  Json j = a11y::toJson(out);
  j.object["frameAge"] = Json::makeNumber(g ? ImGui::GetFrameCount() - gTreeFrame : 0);
  {  // K-475 A9: what was announced (after `since`, else the last 10)
    const auto all = a11y::announcer().since(static_cast<uint64_t>(std::max(0.0, args.num("since", 0))));
    Json said = Json::makeArray();
    for (size_t k = all.size() > 10 && !args.find("since") ? all.size() - 10 : 0; k < all.size(); ++k) {
      Json one = Json::makeObject();
      one.object["seq"] = Json::makeNumber(static_cast<double>(all[k].seq));
      one.object["text"] = Json::makeString(all[k].text);
      if (all[k].assertive) one.object["assertive"] = Json::makeNumber(1);
      said.array.push_back(std::move(one));
    }
    j.object["announcements"] = said;
  }
  return j;
}

bool devCommand(App&, const std::string& args) {
  if (args == "on") gDev = true;
  else if (args == "off") gDev = false;
  else if (args.rfind("dump ", 0) == 0) {
    const bool ok = gTreeFrame >= 0 && writeDump(args.substr(5));
    std::printf("A11Y_TREE dump %s\n", ok ? "ok" : "failed");
  } else if (args == "count") {
    const a11y::Coverage c = a11y::coverage(latest());
    std::printf("A11Y_TREE nodes=%d interactive=%d named=%d unnamed=%d\n", c.nodes, c.interactive, c.named, c.unnamed);
    std::printf("A11Y_TREE build ms=%.3f max=%.3f\n", gBuildMs, gBuildMsMax);
  } else if (args == "say") {
    for (const a11y::Announcement& s : a11y::announcer().since(gSaid))
      std::printf("A11Y_SAY %llu %s %s\n", static_cast<unsigned long long>(s.seq), s.assertive ? "assertive" : "polite", s.text.c_str());
    gSaid = a11y::announcer().lastSeq();
  } else if (args == "scalars") {  // K-475: every ImGui drag or slider in the tree, with its value (empty: unheard)
    int n = 0, unvalued = 0;
    for (const a11y::Node& x : latest().nodes)
      if (x.scalar) {
        ++n;
        unvalued += x.value.empty();
        std::printf("A11Y_SCALAR id=%s role=%s name=%s value=%s\n", x.id.c_str(), a11y::roleName(x.role), x.name.c_str(), x.value.c_str());
      }
    std::printf("A11Y_SCALARS n=%d unvalued=%d\n", n, unvalued);
  } else if (args.rfind("focus ", 0) == 0 || args.rfind("press ", 0) == 0) {  // K-475 A7b: control focus on a node by stable id, as a
    const bool press = args[0] == 'p';                                          // screen reader asks; press: its click (ScreenReader.cpp, action 2)
    const std::string want = args.substr(6);
    bool done = false;
    for (const a11y::Node& n : latest().nodes)
      if (n.id == want && n.imId) {
        ImGuiID window = 0, root = 0;
        ImVec2 mn, mx;
        if (itemPlace(n.imId, &window, &root, &mn, &mx)) a11ykeys::focusRemote(n.imId, window, root, mn, mx), done = true;
        if (done && press) ImGui::ActivateItemByID(n.imId);
        break;
      }
    std::printf("A11Y_TREE %s %s\n", press ? "press" : "focus", done ? "ok" : "not found");
  } else if (args.rfind("set ", 0) == 0) {  // K-612: a value for a slider by stable id, as a screen reader sets it ("set <id> <value>")
    const size_t sp = args.rfind(' ');
    const std::string want = sp > 4 ? args.substr(4, sp - 4) : std::string();
    bool done = false;
    for (const a11y::Node& n : latest().nodes)
      if (!done && n.id == want && n.imId) a11ykeys::queueRemote(n.imId, a11ykeys::Remote::SetValue, std::strtod(args.c_str() + sp, nullptr)), done = true;
    std::printf("A11Y_TREE set %s\n", done ? "ok" : "not found");
  } else if (args.rfind("find ", 0) == 0) {
    const std::string want = args.substr(5);
    for (const a11y::Node& n : latest().nodes)
      if (n.name == want || n.id == want)
        std::printf("A11Y_TREE node id=%s role=%s name=%s value=%s states=%s\n", n.id.c_str(), a11y::roleName(n.role), n.name.c_str(),
                    n.value.c_str(), a11y::stateText(n.states).c_str());
    std::printf("A11Y_TREE find done\n");
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::a11ytree
