// Gridline — K-482 H1: live paths, see GsfLive.h.
#include "A11yTree.h"
#include "GsfLive.h"
#include "../core/I18n.h"
#include "Keys.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

#include "core/Crash.h"
#include "core/GsfHelp.h"
#include "core/GsfPath.h"
#include "core/GsfRegistry.h"
#include "core/I18n.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "imgui_internal.h"

namespace gl::gsf::live {
namespace {

std::vector<std::string> gStack;  // formatted segments of the open scopes
std::vector<Rec> gCur, gPrev;
std::unordered_map<ImGuiID, size_t> gCurAt;  // ImGui id -> index in gCur (one record per item)
int gCurFrame = -1;
std::set<std::string> gInvalid;

// Coverage: every item of the frame (hooks), then matched against the named records by ImGui id.
struct Seen {
  ImGuiID id;
  ImVec2 min, max;
  std::string window;
};
std::vector<Seen> gSeenCur, gSeenPrev;
bool gCoverage = false;
int gMenuAbs = 0;    // MenuScopes open (a menu bar's menu): its rows need no "menu/" prefix
int gMenuDepth = 0;  // menus opened by BeginMenu inside the current scope (their segments are on gStack)
std::vector<size_t> gMenuMarks;  // gStack sizes before each opened menu's segment
struct PopupName {
  std::string seg;        // "rowMenu" (reviewed, namePopup) or "menu[addch]" (its string id)
  bool reviewed = false;  // a namePopup() name wins over the string id
};
std::unordered_map<ImGuiID, PopupName> gPopupNames;  // popup window id -> its segment (a few dozen popups)
std::set<std::string> gDuplicates;  // paths shared by two items in the latest coverage() frame  // count every item (scripted runs); off: only the item hook's implicit names
std::unordered_map<ImGuiID, std::string> gLabelsCur, gLabelsPrev;

std::string stableName(const char* name);

// The current window's path when no scope is open: its registry path, else its stable name in camelCase
// (a dialog the registry does not list yet: "render"). Popups and menus keep no path of their own here.
std::string windowFallback() {
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !g->CurrentWindow) return "";
  ImGuiWindow* root = g->CurrentWindow->RootWindow ? g->CurrentWindow->RootWindow : g->CurrentWindow;
  if (root->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) return "";
  if (std::strncmp(root->Name, "Debug##", 7) == 0) return "";
  const std::string st = stableName(root->Name);
  std::string p = windowPath(st);
  if (p.empty()) p = camel(st);
  return p;
}

bool gAbsolute = false;  // itemAbs: the path is absolute (no window fallback)

std::string joined() {
  std::string s;
  for (size_t i = 0; i < gStack.size(); ++i) s += (i ? "/" : "") + gStack[i];
  if (s.empty() && !gAbsolute) s = windowFallback();
  return s;
}

// GRIDLINE_GSF_OFF=1 (dev, K-482 cost measurement): every entry point returns at once and no hook is set
bool gDevOff = false;  // devCycleMode(2): off for this frame (cost measurement in one process)
bool gsfOff() {
  static const bool off = [] { const char* e = std::getenv("GRIDLINE_GSF_OFF"); return e && *e && *e != '0'; }();
  return off || gDevOff;
}

bool on();  // (below: the frame's switch, needs ensureHooks())
bool gAlwaysOn = false;  // dev-input sessions (tests, sweeps): every frame
int gRequest = 0;        // frames still asked for (the help pointer, F1)
int gLatchFrame = -1;
bool gActive = false;
bool gHelpCov = false;                                    // H2: keep paths and hints across frames
std::map<std::string, std::string> gHintByTpl;            // path template -> English hint
std::unordered_map<ImGuiID, std::string> gPendingHint;    // hints given before their item was named (this frame)
std::unordered_map<ImGuiID, const char*> gPendingType;    // H7: types given before their item was named (this frame)
std::set<std::string> gSeenTpl;                           // every template named while gHelpCov
std::map<std::string, const char*> gTypeByTpl;            // H7: the control type per template (while gHelpCov)
std::set<std::string> gContainerTpl;                      // templates whose element is a child window (a scroll area, a toolbar strip)
std::map<std::string, bool> gHovered;                     // every element hovered while gHelpCov (a sweep): did it show a hint
std::map<std::string, std::string> gShown;               // H4: per hovered path, the status-line text it showed (the before/after hint diff)

void roll() {
  const int f = ImGui::GetFrameCount();
  if (f == gCurFrame) return;
  // a frame that drew nothing named still rolls (its items are the coverage's)
  const bool adjacent = gCurFrame == f - 1;
  if (gHelpCov)
    for (const Rec& r : gCur) {
      gSeenTpl.insert(templateOf(r.path));
      if (r.type) gTypeByTpl[templateOf(r.path)] = r.type;
    }
  gPendingHint.clear();
  gPendingType.clear();
  gPrev.swap(gCur);
  gSeenPrev.swap(gSeenCur);
  gLabelsPrev.swap(gLabelsCur);
  gCur.clear();
  gCurAt.clear();
  gSeenCur.clear();
  gLabelsCur.clear();
  if (!adjacent) gPrev.clear(), gSeenPrev.clear(), gLabelsPrev.clear();
  gCurFrame = f;
}

std::string stableName(const char* name) {
  const char* h = std::strstr(name, "###");
  return h ? std::string(h + 3) : std::string(name);
}

}  // namespace
std::string idKey(ImGuiID id);
namespace {

void onItem(ImGuiID id, ImVec2 mn, ImVec2 mx) {
  if (!gCoverage) return;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || id == 0 || !g->CurrentWindow) return;
  ImGuiWindow* w = g->CurrentWindow;
  if (w->Hidden || w->SkipItems) return;
  // visible: inside the window's clip rectangle (the pointer can reach it)
  const ImRect clip = w->ClipRect;
  if (mx.x <= clip.Min.x || mn.x >= clip.Max.x || mx.y <= clip.Min.y || mn.y >= clip.Max.y) return;
  // ImGui's own items are not elements: a (child) window's frame and its scrollbars
  if (ImGui::FindWindowByID(id) || id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) || id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y)) return;
  for (ImGuiWindow* c : w->DC.ChildWindows)
    if (c->ChildId == id) return;
  if (ImGui::DockBuilderGetNode(id)) return;  // a dock space's own item
  ImGuiWindow* root = w->RootWindow ? w->RootWindow : w;
  if (std::strncmp(root->Name, "Debug##", 7) == 0 || std::strncmp(root->Name, "Dear ImGui", 10) == 0) return;
  roll();
  // ImGui's chrome of a window: its dock tab and its title bar (move id) are the window's own "tab" and
  // "title" elements.
  // The dock area's own chrome: a node's window-menu and close buttons, the splitters between nodes.
  for (int ni = 0; ni < g->DockContext.Nodes.Data.Size; ++ni) {
    auto* node = static_cast<ImGuiDockNode*>(g->DockContext.Nodes.Data[ni].val_p);
    if (!node) continue;
    std::string piece;
    if (ImHashStr("#COLLAPSE", 0, node->ID) == id || ImGui::DockNodeGetWindowMenuButtonId(node) == id) piece = "nodeMenu";
    else if (node->TabBar && node->TabBar->ID == id) piece = "tabBar";
    else if (ImHashStr("#TITLEBAR", 0, node->ID) == id) piece = "titleBar";  // the node's tab strip drag area
    else if (ImHashStr("#CLOSE", 0, node->ID) == id) piece = "nodeClose";
    else if (node->HostWindow) {
      const ImGuiID seed = ImHashData(&node->ID, sizeof(node->ID), node->HostWindow->ID);
      if (ImHashStr("##Splitter", 0, seed) == id) piece = "splitter";
    }
    if (!piece.empty()) {
      Rec r;
      r.path = "dockHost/" + piece + "[#node:" + idKey(node->ID) + "]";
      r.min = mn, r.max = mx, r.id = id;
      r.hovered = g->HoveredId == id || g->HoveredIdPreviousFrame == id;  // (recorded at ItemAdd, before this frame sets HoveredId)
      r.automatic = true;
      gCurAt[r.id] = gCur.size(), gCur.push_back(std::move(r));
      return;
    }
  }
  for (ImGuiWindow* t : g->Windows) {
    // which piece of this window's chrome the item is ("" when none)
    std::string piece;
    if (t->TabId == id) piece = "tab";
    else if (t->MoveId == id) piece = "title";
    else if (ImHashStr("#CLOSE", 0, t->ID) == id) piece = "close";
    else if (ImHashStr("#COLLAPSE", 0, t->ID) == id) piece = "collapse";
    else if (ImHashStr("#GLPOPOUT", 0, t->ID) == id) piece = "popOut";  // Viewports.cpp: a floating window's pop-out button
    else
      for (int n = 0; n < 4 && piece.empty(); ++n) {
        if (ImGui::GetWindowResizeCornerID(t, n) == id) piece = "resize[#corner:" + std::to_string(n) + "]";
        else if (ImGui::GetWindowResizeBorderID(t, static_cast<ImGuiDir>(n)) == id) piece = "resize[#edge:" + std::to_string(n) + "]";
      }
    if (!piece.empty()) {
      std::string wp = windowPath(stableName(t->Name));
      if (wp.empty() && std::strncmp(t->Name, "##pane ", 7) == 0) wp = std::string("dockHost/pane[#region:") + (t->Name + 7) + "]";
      if (wp.empty() && !(t->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) && std::strncmp(t->Name, "Debug##", 7) != 0 && std::strncmp(t->Name, "Dear ImGui", 10) != 0) wp = camel(stableName(t->Name));  // K-482 H1: a window the registry does not list yet ("Audio clip"): its chrome under the path its items take (windowFallback)
      if (!wp.empty()) {
        Rec r;
        r.path = wp + "/" + piece;
        r.min = mn, r.max = mx, r.id = id;
        r.hovered = g->HoveredId == id || g->HoveredIdPreviousFrame == id;  // (recorded at ItemAdd, before this frame sets HoveredId)
        r.automatic = true;
        gCurAt[r.id] = gCur.size(), gCur.push_back(std::move(r));
      }
      break;
    }
  }
  gSeenCur.push_back(Seen{id, mn, mx, stableName(root->Name)});
}

void implicitName(ImGuiID id, const char* label, bool placeholder);  // (below: needs record())
void nameMenuSelf(ImGuiID id);  // (below: needs record())
void nameChildSelf();             // (below: needs record())
struct ChildSelf {
  ImGuiID id = 0;
  ImGuiWindow* window = nullptr;
};
ChildSelf gChildSelf;  // a submenu window's own item, named once its row's segment is on the stack
bool reviewedAlias(const char* label);
std::string autoSegment(const char* id);
bool codeId(const std::string& s);
// True when the current item is in a popup / menu window and no menu scope names it (a context menu).
// The segment of the popup the current window belongs to: its name, else "menu".
std::string popupSegment() {
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !g->CurrentWindow) return "menu";
  ImGuiWindow* root = g->CurrentWindow->RootWindow ? g->CurrentWindow->RootWindow : g->CurrentWindow;
  // a submenu's window (unnamed) belongs to the popup that opened it
  while ((root->Flags & ImGuiWindowFlags_ChildMenu) && root->ParentWindow)
    root = root->ParentWindow->RootWindow ? root->ParentWindow->RootWindow : root->ParentWindow;
  const auto it = gPopupNames.find(root->ID);
  return it != gPopupNames.end() ? it->second.seg : std::string("menu");
}

void onPopupBegun(const char* strId) {
  if (!on()) return;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !g->CurrentWindow || !strId) return;
  PopupName& n = gPopupNames[g->CurrentWindow->ID];
  if (n.reviewed) return;
  const char* h = std::strstr(strId, "##");
  const std::string raw = h ? h + 2 : strId;
  const std::string key = codeId(raw) || i18n::interfaceText(raw.c_str()) ? camel(raw) : std::string();
  const bool ok = !key.empty() && ((key[0] >= 'a' && key[0] <= 'z') || (key[0] >= 'A' && key[0] <= 'Z'));
  const std::string seg = ok ? "menu[" + key + "]" : std::string("menu");
  if (n.seg != seg) n.seg = seg;
}

bool inLoosePopup() {
  if (gMenuAbs > 0 || gMenuDepth > 0) return false;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !g->CurrentWindow) return false;
  ImGuiWindow* root = g->CurrentWindow->RootWindow ? g->CurrentWindow->RootWindow : g->CurrentWindow;
  return (root->Flags & ImGuiWindowFlags_Popup) && !(root->Flags & ImGuiWindowFlags_Tooltip) && !gStack.empty();
}

void onInfo(ImGuiID id, const char* label, int) {
  if (!on()) return;
  if (!label || !*label || !ImGui::GetCurrentContext()) return;
  label = i18n::contextFree(label);  // K-545b: a sense (C_) is named by its English
  roll();
  const char* end = std::strstr(label, "##");
  if (gCoverage) gLabelsCur[id].assign(label, end ? static_cast<size_t>(end - label) : std::strlen(label));
  if (!id || (gStack.empty() && windowFallback().empty())) return;
  // A tooltip reports itself while the control it belongs to is still the last item: naming it here gave that control the
  // tooltip's name ("tooltip00") for as long as it showed, and a screen reader lost the control. Nothing in one is a control.
  if (ImGuiWindow* cw = ImGui::GetCurrentContext()->CurrentWindow; cw && ((cw->RootWindow ? cw->RootWindow : cw)->Flags & ImGuiWindowFlags_Tooltip)) return;
  // A docked window's tab reports its label before ImGui adds the tab as an item, so the last item is still the one
  // drawn before it (the previous tab, a node button): naming it here put the Piano roll's name on the Playlist's tab.
  // onItem names the tab itself, <window>/tab, once it is added.
  for (ImGuiWindow* t : ImGui::GetCurrentContext()->Windows)
    if (t->TabId == id) return;
  // A tooltip's window reports its own name while the last item is still the element it is about: that element keeps
  // its name (F1 over a button whose tooltip was up opened a general card, not the button's own).
  if (const ImGuiWindow* tip = ImGui::FindWindowByID(id); tip && (tip->Flags & ImGuiWindowFlags_Tooltip)) return;
  if (inLoosePopup()) {
    // a row of a context menu or popup: under the element it belongs to, apart from its controls
    std::string english = end ? std::string() : std::string(i18n::interfaceText(label) ? i18n::source(label) : "");
    ImGuiWindow* cw = ImGui::GetCurrentContext()->CurrentWindow;
    ImGuiWindow* root = cw && cw->RootWindow ? cw->RootWindow : cw;
    if (root && (id == root->MoveId || id == root->ID || std::strcmp(label, root->Name) == 0)) {  // the popup's own item (its name as label): the menu itself, <owner>/<menu segment>
      if (root->Flags & ImGuiWindowFlags_ChildMenu) {  // a submenu's body: <menu>/<row>/list, once onMenuOpened pushed <row>
        gChildSelf = ChildSelf{id, root};
        return;
      }
      nameMenuSelf(id);
      return;
    }
    if (end) implicitName(id, (std::string("##menu/") + autoSegment(label)).c_str(), !reviewedAlias(label));  // (menu/ -> the popup's segment)
    else if (!english.empty()) implicitName(id, ("##menu/" + camel(english)).c_str(), false);
    return;
  }
  if (end) {
    implicitName(id, label, true);  // "Label##id": the code id (a placeholder until the window names it)
  } else if (i18n::interfaceText(label)) {
    // a plain label that is one of the interface's texts: its English source names it in every language
    implicitName(id, (std::string("##") + i18n::source(label)).c_str(), false);  // a stable name: counted as named
  }
}

void onMenuOpened(const char* label) {
  if (!on()) return;
  if (!label || (gStack.empty() && windowFallback().empty())) return;
  // Named by an interface text, else by its code id. Never by any other text: a marker's, a track's or a folder's name is the user's own, and paths go
  // into crash reports.
  const char* end = std::strstr(label, "##");
  const std::string text(label, end ? static_cast<size_t>(end - label) : std::strlen(label));
  std::string seg = i18n::interfaceText(text.c_str()) ? camel(i18n::source(text.c_str())) : end ? autoSegment(label) : std::string("submenu");
  if (seg.empty()) seg = "menu";
  const bool loose = gMenuAbs == 0 && gMenuDepth == 0;
  if (gStack.empty()) gStack.push_back(windowFallback());
  gMenuMarks.push_back(gStack.size());
  gStack.push_back(loose ? popupSegment() + "/" + seg : seg);
  ++gMenuDepth;
  if (gChildSelf.id && gChildSelf.window == ImGui::GetCurrentContext()->CurrentWindow) nameChildSelf();
  gChildSelf = ChildSelf{};
}
void onMenuEnded() {
  if (!on()) return;
  if (gMenuMarks.empty()) return;
  if (gStack.size() > gMenuMarks.back()) gStack.resize(gMenuMarks.back());
  gMenuMarks.pop_back();
  --gMenuDepth;
}

void ensureHooks() {
  static bool on = false;
  if (gsfOff()) return;
  if (on || !ImGui::GetCurrentContext()) return;
  imhook::setGsfHooks(&onItem, &onInfo);
  GImGuiGridlineMenuOpened = &onMenuOpened;
  GImGuiGridlineMenuEnded = &onMenuEnded;
  GImGuiGridlinePopupBegun = &onPopupBegun;
  on = true;
}

// Naming runs only in frames something reads it (K-482 cost): dev-input sessions and the coverage report
// every frame, else the frames a consumer asked for (request()). Latched once per ImGui frame, so scopes
// opened in a frame always close in the same state.
bool on() {
  if (gsfOff()) return false;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g) return false;
  if (g->FrameCount != gLatchFrame) {
    gLatchFrame = g->FrameCount;
    gActive = gAlwaysOn || gCoverage || gRequest > 0;
    if (gRequest > 0) --gRequest;
    if (gActive) ensureHooks();
  }
  return gActive;
}

}  // namespace

Scope::Scope(const char* segment, const std::string& key) : depth_(gStack.size()) {
  if (!on()) return;
  ensureHooks();
  std::string s = segment;
  if (!key.empty()) s += "[" + key + "]";
  gStack.push_back(std::move(s));
}

MenuScope::MenuScope(const std::string& path) {
  if (!on()) return;
  ensureHooks();
  saved_.swap(gStack);
  gStack.push_back(path);
  ++gMenuAbs;
}

MenuScope::~MenuScope() {
  if (!on()) return;
  gStack.swap(saved_);
  --gMenuAbs;
}

Scope::~Scope() {
  if (gStack.size() > depth_) gStack.resize(depth_);
}

std::string current() { return joined(); }

namespace {
std::vector<size_t> gWindowDepth;
}  // namespace

void pushWindow(const char* stableName) {
  if (!on()) return;
  ensureHooks();
  gWindowDepth.push_back(gStack.size());
  const std::string stable = stableName ? gl::gsf::live::stableName(stableName) : std::string();  // "Pads###Live pads" -> "Live pads"
  std::string p = windowPath(stable);
  if (p.empty()) p = camel(stable);
  gStack.push_back(p.empty() ? std::string("window") : p);
}

void popWindow() {
  if (!on()) return;
  if (gWindowDepth.empty()) return;
  if (gStack.size() > gWindowDepth.back()) gStack.resize(gWindowDepth.back());
  gWindowDepth.pop_back();
}

namespace {
struct ItemAt {
  ImGuiID id;
  ImVec2 min, max;
};
void record(std::string segment, ParamId pid, bool automatic, const ItemAt* at = nullptr) {
  if (!on()) return;
  if (!ImGui::GetCurrentContext() || imhook::menuWalker()) return;  // K-482 H1: a menu-tree walk (command palette, system menu bar) runs the menus' providers in an unseen window: nothing there is on screen to name
  roll();
  ImGuiContext& g = *ImGui::GetCurrentContext();
  Rec r;
  r.path = joined();
  r.path += (r.path.empty() ? "" : "/") + segment;
  r.min = at ? at->min : g.LastItemData.Rect.Min;
  r.max = at ? at->max : g.LastItemData.Rect.Max;
  r.id = at ? at->id : g.LastItemData.ID;
  r.pid = pid;
  r.automatic = automatic;
  r.window = g.CurrentWindow && g.CurrentWindow->RootWindow ? g.CurrentWindow->RootWindow->ID : 0;
  r.hovered = at ? (g.HoveredId == at->id || g.HoveredIdPreviousFrame == at->id) : ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  std::string err;
#ifdef NDEBUG
  const bool check = gAlwaysOn || gCoverage;  // tests and sweeps check the grammar; normal frames do not
#else
  const bool check = true;
#endif
  if (check && !valid(r.path, &err) && gInvalid.insert(r.path).second)
    std::fprintf(stderr, "gsf: invalid path '%s': %s\n", r.path.c_str(), err.c_str());
  // one record per ImGui item: the window's own name replaces the widget layer's default
  if (r.id) {
    if (gHelpCov) {  // H2: a child window's own item is a container (its children carry the hints)
      for (ImGuiWindow* cw : g.Windows)
        if (cw && (cw->Flags & ImGuiWindowFlags_ChildWindow) && cw->ChildId == r.id) { gContainerTpl.insert(templateOf(r.path)); break; }
    }
    if (auto at = gCurAt.find(r.id); at != gCurAt.end()) {
      Rec& o = gCur[at->second];
      if (o.automatic || !automatic) {
        if (!pid.owner && o.pid.owner) r.pid = o.pid;
        if (!r.type) r.type = o.type;  // H7: the widget's type stays when the window names the item
        o = std::move(r);
      }
      return;
    }
    gCurAt[r.id] = gCur.size();
    if (!gPendingType.empty())
      if (auto pt = gPendingType.find(r.id); pt != gPendingType.end()) r.type = pt->second, gPendingType.erase(pt);
    if (!gPendingHint.empty())
      if (auto ph = gPendingHint.find(r.id); ph != gPendingHint.end()) gHintByTpl[templateOf(r.path)] = ph->second, gPendingHint.erase(ph);
  }
  crash::setUiPath(crash::UiRole::Drawing, r.path.c_str());  // #37: what a crash in this frame was drawing near
  gCur.push_back(std::move(r));
}
}  // namespace

namespace {
std::string autoSegment(const char* id);
bool reviewedAlias(const char* label);
void nameMenuSelf(ImGuiID id) {
  if (gCurAt.count(id)) return;
  ImGuiWindow* w = ImGui::GetCurrentWindowRead();  // the popup's own place: the last item is still the button that opened it
  const ItemAt at{id, w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y)};
  record(popupSegment(), {}, true, &at);
}
void nameChildSelf() {
  if (gCurAt.count(gChildSelf.id)) return;
  ImGuiWindow* w = gChildSelf.window;  // the submenu's body: its window's rectangle
  const ItemAt at{gChildSelf.id, w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y)};
  record("list", {}, true, &at);
}
void implicitName(ImGuiID id, const char* label, bool placeholder) {
  if (gCurAt.count(id)) return;  // named already (the widget layer or the window)
  if (placeholder && reviewedAlias(label)) placeholder = false;  // a code id in the reviewed list: a real name
  std::string seg = autoSegment(label);
  if (seg.empty()) return;
  if (gHelpCov)  // H2: a child window's own item (its Begin) is a container; its children carry the hints
    if (ImGuiWindow* w = ImGui::FindWindowByID(id); w && (w->Flags & ImGuiWindowFlags_ChildWindow)) {
      const std::string base = joined();
      gContainerTpl.insert(templateOf(base + (base.empty() ? "" : "/") + seg));
    }
  record(std::move(seg), {}, true);
  if (placeholder && !gCur.empty() && gCur.back().id == id) gCur.back().implicit = true;
}
}  // namespace

void item(const char* segment, ParamId pid) {
  if (!on()) return;
  // a row of a context menu or popup sits under the popup's segment, as its implicit rows do
  if (segment && inLoosePopup() && std::strncmp(segment, "menu", 4) != 0) {
    const std::string seg = popupSegment();
    if (std::strncmp(segment, seg.c_str(), seg.size()) != 0) {
      record((seg + "/" + segment).c_str(), pid, false);
      return;
    }
  }
  record(segment, pid, false);
}

void namePopup(const char* name) {
  if (!on()) return;
  ensureHooks();
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !g->CurrentWindow || !name) return;
  PopupName& n = gPopupNames[g->CurrentWindow->ID];
  n.reviewed = true;
  if (n.seg != name) n.seg = name;
}

void itemAbs(const std::string& path, ParamId pid) {
  if (!on()) return;
  std::vector<std::string> saved;
  saved.swap(gStack);
  gAbsolute = true;
  record(path, pid, false);
  gAbsolute = false;
  gStack.swap(saved);
}

namespace {
// Code ids whose camelCase is not a good element name, and the name the element takes (one reviewed list,
// so the drawing code keeps its ids). Keys are the id after "##"; values are path segments.
const std::unordered_map<std::string, const char*>& aliases() {
  static const std::unordered_map<std::string, const char*> m = {
      // top bar
      {"newpat", "newPattern"}, {"mvol", "masterVolume"}, {"mpitch", "masterPitch"}, {"metro", "metronome"},
      // Playlist
      {"plfollow", "follow"}, {"plsnapon", "snap"}, {"plzout", "zoomOut"}, {"plzin", "zoomIn"},
      {"pltoolmenu", "tool"}, {"pltoolmenu2", "secondTool"}, {"crArr", "arrangement"}, {"crSrc", "source"}, {"crPl", "title"},
      {"plcalm1", "editMenu"}, {"plcalm2", "functionsMenu"}, {"plcalm3", "viewMenu"},
      // Browser
      {"showhidden", "showHidden"},
      // shared: a window's name field and colour swatch
      {"name", "name"}, {"col", "color"},
      // launcher, export
      {"new", "new"}, {"open", "open"}, {"demo", "demo"}, {"vrecent", "recentView"}, {"vtpl", "templatesView"},
      {"vcollab", "collabView"}, {"layout", "layout"}, {"settings", "settings"}, {"launcherSearch", "search"},
      {"ringcap", "ringCap"}, {"fixedtail", "fixedTail"}, {"loops", "loops"}, {"folderfield", "folder"}, {"piece", "piece"},
      // reviewed names for code ids in the plugin editors and windows (K-482 H1, naming review 2026-12-11)
      {"cesmp", "sampleView"},  // app/ClipEditor.cpp:1026
      {"pdc", "delayCompensation"},  // app/Dialogs.cpp:341
      {"kbd", "keyboard"},  // app/InstrumentSkin.cpp:533
      {"ntkind", "textStyle"},  // app/NoteEdit.cpp:1365
      {"ntb", "bold"},  // app/NoteEdit.cpp:1386
      {"nti", "italic"},  // app/NoteEdit.cpp:1387
      {"nts", "strikethrough"},  // app/NoteEdit.cpp:1388
      {"ntbl", "bulletList"},  // app/NoteEdit.cpp:1390
      {"ntnl", "numberedList"},  // app/NoteEdit.cpp:1391
      {"ntcl", "checklist"},  // app/NoteEdit.cpp:1392
      {"nthl", "highlight"},  // app/NoteEdit.cpp:1396
      {"nthlc", "highlightColor"},  // app/NoteEdit.cpp:1401
      {"ntlk", "link"},  // app/NoteEdit.cpp:1426
      {"ntat", "mention"},  // app/NoteEdit.cpp:1427
      {"nttm", "timeStamp"},  // app/NoteEdit.cpp:1428
      {"ntins", "insert"},  // app/NoteEdit.cpp:1433
      {"trecho", "echoView"},  // app/PluginEditorsDelayRef.cpp:242
      {"trtime", "timeReadout"},  // app/PluginEditorsDelayRef.cpp:291
      {"trfb", "feedbackReadout"},  // app/PluginEditorsDelayRef.cpp:377
      {"mx_ceilhist", "ceilingHistory"},  // app/PluginEditorsDyn.cpp:391
      {"mx_xover", "crossoverGraph"},  // app/PluginEditorsDyn.cpp:574
      {"limopt", "options"},  // app/PluginEditorsDynFl.cpp:101
      {"comp_hist", "gainHistory"},  // app/PluginEditorsDynFl.cpp:440
      {"comp_xfer", "transferCurve"},  // app/PluginEditorsDynFl.cpp:481
      {"clp_xfer", "transferCurve"},  // app/PluginEditorsDynFl.cpp:811
      {"mb_spec", "bandSpectrum"},  // app/PluginEditorsDynFl.cpp:1606
      {"mb_grhist", "gainHistory"},  // app/PluginEditorsDynFl.cpp:1696
      {"tr_scope", "scope"},  // app/PluginEditorsDynFl.cpp:2339
      {"tr_splitbode", "splitGraph"},  // app/PluginEditorsDynFl.cpp:2452
      {"eqgraph", "responseGraph"},  // app/PluginEditorsEqRef.cpp:347
      {"eqopt", "options"},  // app/PluginEditorsEqRef.cpp:828
      {"cstore", "compareStore"},  // app/PluginEditorsEqRef.cpp:852
      {"cflip", "compareFlip"},  // app/PluginEditorsEqRef.cpp:857
      {"flg_comb_vis", "combView"},  // app/PluginEditorsFl.cpp:400
      {"flg_tap_vis", "tapView"},  // app/PluginEditorsFl.cpp:482
      {"phs_bode_vis", "responseView"},  // app/PluginEditorsFl.cpp:891
      {"phs_lfo_vis", "lfoView"},  // app/PluginEditorsFl.cpp:966
      {"flt_bode", "responseGraph"},  // app/PluginEditorsFl.cpp:1410
      {"gt_hist", "history"},  // app/PluginEditorsFl.cpp:4063
      {"gt_xfer", "transferCurve"},  // app/PluginEditorsFl.cpp:4174
      {"gt_keybode", "keyFilterGraph"},  // app/PluginEditorsFl.cpp:4434
      {"bc_xfer", "transferCurve"},  // app/PluginEditorsFl.cpp:5028
      {"bc_wave", "waveView"},  // app/PluginEditorsFl.cpp:5154
      {"bc_bode", "filterGraph"},  // app/PluginEditorsFl.cpp:5279
      {"llsp", "spectrum"},  // app/PluginEditorsFl.cpp:5753
      {"drum_keys", "keyboard"},  // app/PluginEditorsFlSynth.cpp:138
      {"kick_pitch_vis", "pitchView"},  // app/PluginEditorsFlSynth.cpp:485
      {"kick_wave_vis", "waveView"},  // app/PluginEditorsFlSynth.cpp:580
      {"kick_drv_vis", "driveView"},  // app/PluginEditorsFlSynth.cpp:626
      {"kick_tone_vis", "toneView"},  // app/PluginEditorsFlSynth.cpp:690
      {"kick_env_vis", "envelopeView"},  // app/PluginEditorsFlSynth.cpp:755
      {"kick_zoom_vis", "zoomView"},  // app/PluginEditorsFlSynth.cpp:838
      {"snare_env_vis", "envelopeView"},  // app/PluginEditorsFlSynth.cpp:1000
      {"snare_spec_vis", "spectrumView"},  // app/PluginEditorsFlSynth.cpp:1126
      {"plk_pick_drag", "pickZone"},  // app/PluginEditorsFlSynth.cpp:2508
      {"pluck_kbd", "keyboard"},  // app/PluginEditorsFlSynth.cpp:2778
      {"acid_bode", "filterGraph"},  // app/PluginEditorsFlSynth.cpp:3114
      {"acclr", "clearSequence"},  // app/PluginEditorsFlSynth.cpp:3347
      {"acrnd", "randomizeSequence"},  // app/PluginEditorsFlSynth.cpp:3356
      {"gsmp_field", "sampleField"},  // app/PluginEditorsFlSynth2.cpp:923
      {"gurl", "importUrl"},  // app/PluginEditorsFlSynth2.cpp:956
      {"gwave_cloud", "grainCloud"},  // app/PluginEditorsFlSynth2.cpp:1002
      {"pgn", "nextPage"},  // app/PluginEditorsFlSynth2.cpp:1412
      {"pgp", "previousPage"},  // app/PluginEditorsFlSynth2.cpp:1417
      {"ping", "ping"},  // app/PluginEditorsFlSynth2.cpp:1504
      {"cwave_btn", "customWave"},  // app/PluginEditorsInstr.cpp:211
      {"cwurl", "importUrl"},  // app/PluginEditorsInstr.cpp:231
      {"tercet_flt", "filterGraph"},  // app/PluginEditorsInstr.cpp:362
      {"tercet_env", "envelopeView"},  // app/PluginEditorsInstr.cpp:398
      {"kinfo", "info"},  // app/PluginEditorsInstr.cpp:606
      {"keys_eq", "toneGraph"},  // app/PluginEditorsInstr.cpp:744
      {"keys_kbd", "keyboard"},  // app/PluginEditorsInstr.cpp:1072
      {"ab_wave", "waveform"},  // app/PluginEditorsInstrPads.cpp:473
      {"ab_load", "loadSample"},  // app/PluginEditorsInstrPads.cpp:522
      {"ab_url", "importUrl"},  // app/PluginEditorsInstrPads.cpp:526
      {"env_vol", "volumeEnvelope"},  // app/PluginEditorsInstrPads.cpp:573
      {"env_pan", "panEnvelope"},  // app/PluginEditorsInstrPads.cpp:574
      {"env_mp", "multiPointEnvelope"},  // app/PluginEditorsInstrPads.cpp:591
      {"lcreate", "createLayer"},  // app/PluginEditorsInstrPads.cpp:819
      {"ldelete", "deleteLayer"},  // app/PluginEditorsInstrPads.cpp:829
      {"lup", "layerUp"},  // app/PluginEditorsInstrPads.cpp:836
      {"ldown", "layerDown"},  // app/PluginEditorsInstrPads.cpp:847
      {"lspread", "spreadLayers"},  // app/PluginEditorsInstrPads.cpp:858
      {"llock", "lockLayers"},  // app/PluginEditorsInstrPads.cpp:867
      {"ab_vtest", "velocityTest"},  // app/PluginEditorsInstrPads.cpp:896
      {"bankA", "bank[#option:0]"},  // app/PluginEditorsInstrPads.cpp:1229
      {"bankB", "bank[#option:1]"},  // app/PluginEditorsInstrPads.cpp:1230
      {"kbbtn", "keyboardToggle"},  // app/PluginEditorsInstrSlicer.cpp:1294
      {"loopname", "loopFile"},  // app/PluginEditorsInstrSlicer.cpp:1305
      {"loadbig", "loadLoop"},  // app/PluginEditorsInstrSlicer.cpp:1481
      {"urlbig", "importUrl"},  // app/PluginEditorsInstrSlicer.cpp:1484
      {"snapbtn", "snap"},  // app/PluginEditorsInstrSlicer.cpp:1894
      {"zout", "zoomOut"},  // app/PluginEditorsInstrSlicer.cpp:1918
      {"zin", "zoomIn"},  // app/PluginEditorsInstrSlicer.cpp:1919
      {"zall", "zoomAll"},  // app/PluginEditorsInstrSlicer.cpp:1920
      {"zreg", "zoomRegion"},  // app/PluginEditorsInstrSlicer.cpp:1921
      {"rpv", "previousRegion"},  // app/PluginEditorsInstrSlicer.cpp:1928
      {"rsel", "region"},  // app/PluginEditorsInstrSlicer.cpp:1934
      {"rnx", "nextRegion"},  // app/PluginEditorsInstrSlicer.cpp:1961
      {"rplay", "playRegion"},  // app/PluginEditorsInstrSlicer.cpp:1963
      {"rreset", "resetRegion"},  // app/PluginEditorsInstrSlicer.cpp:2024
      {"rauto", "autoKey"},  // app/PluginEditorsInstrSlicer.cpp:2025
      {"namefld", "regionName"},  // app/PluginEditorsInstrSlicer.cpp:2052
      {"posfld", "regionPosition"},  // app/PluginEditorsInstrSlicer.cpp:2058
      {"kpads", "keyPads"},  // app/PluginEditorsInstrSlicer.cpp:2470
      {"kwavesplit", "waveSplitter"},  // app/PluginEditorsInstrSlicer.cpp:2575
      {"gridfield", "gridSize"},  // app/PluginEditorsInstrSlicer.cpp:2616
      {"cho_gonio", "phaseScope"},  // app/PluginEditorsK3.cpp:1691
      {"cho_comb", "crossoverGraph"},  // app/PluginEditorsK3.cpp:1881
      {"paste", "pastePattern"},  // app/PluginEditorsMisc.cpp:215
      {"motion", "motionPage"},  // packs/chater/chater_ui.cpp:776
      {"resp", "response"},  // packs/creative/creative_ui.cpp:313
      {"folnow", "followerLevel"},  // packs/creative/creative_ui.cpp:442
      {"ofslide", "slide"},  // packs/creative/creative_ui.cpp:468
      {"ofsnap", "snap"},  // packs/creative/creative_ui.cpp:469
      {"ofstep", "step"},  // packs/creative/creative_ui.cpp:470
      {"offreeze", "freeze"},  // packs/creative/creative_ui.cpp:471
      {"ofenvm", "envelopeMenu"},  // packs/creative/creative_ui.cpp:472
      {"maxcurve", "bandCurve"},  // packs/dynamics/masterfl_ui.cpp:327
      {"maxmon", "monitor"},  // packs/dynamics/masterfl_ui.cpp:643
      {"mxopt", "options"},  // packs/dynamics/masterfl_ui.cpp:996
      {"mxmon", "view[#option:monitor]"},  // packs/dynamics/masterfl_ui.cpp:1066
      {"mxbands", "view[#option:bands]"},  // packs/dynamics/masterfl_ui.cpp:1067
      {"mxpause", "pause"},  // packs/dynamics/masterfl_ui.cpp:1068
      {"mxstore", "compareStore"},  // packs/dynamics/masterfl_ui.cpp:1070
      {"mxflip", "compareFlip"},  // packs/dynamics/masterfl_ui.cpp:1071
      {"maxsolo", "soloBand"},  // packs/dynamics/masterfl_ui.cpp:1100
      {"resetcurve", "resetCurve"},  // packs/dynamics/masterfl_ui.cpp:1217
      {"efpad", "xyPad"},  // packs/dynamics/multifx_ui.cpp:118
      {"loupescale", "editorSize"},  // packs/edison/edison_form_ui.cpp:429
      {"chans", "channels"},  // packs/edison/edison_form_ui.cpp:667
      {"autoscroll", "autoScroll"},  // packs/edison/edison_form_ui.cpp:702
      {"emptyload", "loadFile"},  // packs/edison/edison_wave_ui.cpp:343
      {"emptyrec", "record"},  // packs/edison/edison_wave_ui.cpp:348
      {"specDrag", "spectrumGraph"},  // packs/models/additive_ui.cpp:219
      {"tgtPrev", "previousCurve"},  // packs/models/alloy_ui.cpp:280
      {"tgtPick", "curveTarget"},  // packs/models/alloy_ui.cpp:284
      {"tgtNext", "nextCurve"},  // packs/models/alloy_ui.cpp:311
      {"curveOn", "curveEnable"},  // packs/models/alloy_ui.cpp:330
      {"curveReset", "resetCurve"},  // packs/models/alloy_ui.cpp:335
      {"alcurve", "curveEditor"},  // packs/models/alloy_ui.cpp:364
      {"xyDrag", "xyPad"},  // packs/models/alloy_ui.cpp:439
      {"bank1", "bank[#option:0]"},  // packs/models/drumkit_ui.cpp:209
      {"bank2", "bank[#option:1]"},  // packs/models/drumkit_ui.cpp:209
      {"sample", "sampleView"},  // packs/models/grainscan_ui.cpp:147
      {"susPt", "sustainPoint"},  // packs/models/harmor_ui.cpp:498
      {"hmcurve", "curveEditor"},  // packs/models/harmor_ui.cpp:529
      {"t1", "timbre1"},  // packs/models/harmor_ui.cpp:842
      {"t2", "timbre2"},  // packs/models/harmor_ui.cpp:844
      {"imgOpen", "imageLayer"},  // packs/models/harmor_ui.cpp:870
      {"image", "imageCanvas"},  // packs/models/imagesynth_ui.cpp:81
      {"kick", "waveView"},  // packs/models/kicksculpt_ui.cpp:99
      {"playkick", "audition"},  // packs/models/kicksculpt_ui.cpp:180
      {"b1", "bank[#option:0]"},  // packs/models/membranekit_ui.cpp:163
      {"b2", "bank[#option:1]"},  // packs/models/membranekit_ui.cpp:163
      {"keydn", "keyDown"},  // packs/models/membranekit_ui.cpp:196
      {"keyup", "keyUp"},  // packs/models/membranekit_ui.cpp:204
      {"lendn", "lengthDown"},  // packs/models/membranekit_ui.cpp:211
      {"lenup", "lengthUp"},  // packs/models/membranekit_ui.cpp:219
      {"strike", "strike"},  // packs/models/membranepad_ui.cpp:41
      {"progname", "programs"},  // packs/models/spectramorph_ui.cpp:67
      {"frames", "frameView"},  // packs/models/spectramorph_ui.cpp:267
      {"spl", "splineEditor"},  // packs/models/splinescratch_ui.cpp:55
      {"octdn", "octaveDown"},  // packs/models/splinescratch_ui.cpp:236
      {"octup", "octaveUp"},  // packs/models/splinescratch_ui.cpp:237
      {"lenm", "lengthDown"},  // packs/models/stepbass_ui.cpp:271
      {"lenp", "lengthUp"},  // packs/models/stepbass_ui.cpp:277
      {"stringDrag", "stringView"},  // packs/models/string_ui.cpp:98
      {"sweep", "sweepView"},  // packs/models/sweepkick_ui.cpp:118
      {"fn", "noteCables"},  // packs/modulation/junction_stage.inc:483
      {"playinto", "targetChannel"},  // packs/modulation/modulation_cvin_ui.cpp:493
      {"cal", "calibrate"},  // packs/modulation/modulation_cvin_ui.cpp:509
      {"cvin gate", "gateGraph"},  // packs/modulation/modulation_cvin_ui.cpp:621
      {"addkey", "addSidechain"},  // packs/modulation/modulation_duck_ui.cpp:204
      {"pts", "curveEditor"},  // packs/modulation/modulation_envctl_ui.cpp:159
      {"pol", "combineMode"},  // packs/modulation/modulation_envctl_ui.cpp:507
      {"fhelpbtn", "formulaHelp"},  // packs/modulation/modulation_g2ctl_ui.cpp:639
      {"ctlname", "controlName"},  // packs/modulation/modulation_g2ctl_ui.cpp:912
      {"vals", "valueBars"},  // packs/modulation/modulation_keyctl_ui.cpp:128
      {"keyctl keys", "keyboard"},  // packs/modulation/modulation_keyctl_ui.cpp:175
      {"jmap", "patchMap"},  // packs/modulation/modulation_patcher_ui.cpp:446
      {"ampkeys", "ampOptions"},  // packs/plasma/plasma_blocks_ui.cpp:456
      {"ampenv", "envelopes/envelope[#envelope:1]/graph"},  // packs/plasma/plasma_blocks_ui.cpp:471
      {"et", "envelopes/envelope[#envelope:2]/title"},  // packs/plasma/plasma_blocks_ui.cpp:547
      {"eg2", "envelopes/envelope[#envelope:2]/graph"},  // packs/plasma/plasma_blocks_ui.cpp:560
      {"mm", "moreModulators"},  // packs/plasma/plasma_blocks_ui.cpp:651
      {"busout", "busOutput"},  // packs/plasma/plasma_blocks_ui.cpp:801
      {"stagevp", "stageView"},  // packs/plasma/plasma_blocks_ui.cpp:874
      {"edtbl", "editTable"},  // packs/plasma/plasma_blocks_ui.cpp:890
      {"ns", "noiseType"},  // packs/plasma/plasma_blocks_ui.cpp:1124
      {"soundname", "soundName"},  // packs/plasma/plasma_frame_ui.cpp:167
      {"theme", "themeToggle"},  // packs/plasma/plasma_frame_ui.cpp:262
      {"ks", "keyScale"},  // packs/plasma/plasma_frame_ui.cpp:450
      {"pctl", "controllerChip"},  // packs/platter/platter_console_ui.cpp:185
      {"pmap", "mapping"},  // packs/platter/platter_console_ui.cpp:214
      {"parm", "arm"},  // packs/platter/platter_console_ui.cpp:226
      {"pdevb", "device"},  // packs/platter/platter_console_ui.cpp:1184
      {"pnone", "noController"},  // packs/platter/platter_console_ui.cpp:1290
      {"puse", "useController"},  // packs/platter/platter_console_ui.cpp:1293
      {"zlist", "zoneList"},  // packs/samplers/dwave_ui.cpp:153
      {"zmap", "zoneMap"},  // packs/samplers/dwave_ui.cpp:215
      {"fkeys", "zoneKeys"},  // packs/samplers/dwave_ui.cpp:258
      {"glauto", "autoGlide"},  // packs/samplers/dwave_ui.cpp:490
      {"hq", "highQuality"},  // packs/samplers/dwave_ui.cpp:493
      {"drva", "driveA"},  // packs/samplers/dwave_ui.cpp:514
      {"drvb", "driveB"},  // packs/samplers/dwave_ui.cpp:516
      {"zonemap", "zoneMap"},  // packs/samplers/multisampler_ui.h:196
      {"fltgraph", "filterGraph"},  // packs/samplers/multisampler_ui.h:676
      {"sf2", "loadSoundFont"},  // packs/samplers/multisampler_ui.h:843
      {"sfz", "loadSfz"},  // packs/samplers/multisampler_ui.h:855
      {"drum", "mapAsDrums"},  // packs/samplers/multisampler_ui.h:867
      {"fact", "factory"},  // packs/samplers/multisampler_ui.h:873
      {"ppkeys", "keyboard"},  // packs/samplers/patchplayer_ui.cpp:310
      {"starred", "starred"},  // packs/samplers/patchplayer_ui.cpp:346
      {"recent", "recent"},  // packs/samplers/patchplayer_ui.cpp:349
      {"other", "otherFiles"},  // packs/samplers/patchplayer_ui.cpp:352
      {"ppfind", "search"},  // packs/samplers/patchplayer_ui.cpp:406
      {"ppfile", "soundFontFile"},  // packs/samplers/patchplayer_ui.cpp:936
      {"ppprev", "previousPatch"},  // packs/samplers/patchplayer_ui.cpp:960
      {"ppfield", "patch"},  // packs/samplers/patchplayer_ui.cpp:966
      {"ppnext", "nextPatch"},  // packs/samplers/patchplayer_ui.cpp:969
      {"ppstar", "star"},  // packs/samplers/patchplayer_ui.cpp:973
      {"mutes", "muteLane"},  // packs/samplers/samplers_ui.cpp:511
      {"scaxis", "timeAxis"},  // packs/samplers/samplers_ui.cpp:536
      {"scurl", "importUrl"},  // packs/samplers/samplers_ui.cpp:641
      {"scwave", "waveform"},  // packs/samplers/samplers_ui.cpp:668
      {"scedit", "editMenu"},  // packs/samplers/samplers_ui.cpp:737
      {"movekeys", "moveKeys"},  // packs/samplers/samplers_ui.cpp:776
      {"timesnap", "timeSnap"},  // packs/scribe/scribe_canvas_ui.cpp:1187
      {"inspfold", "foldInspector"},  // packs/scribe/scribe_canvas_ui.cpp:1921
      {"sctakedrag", "dragTake"},  // packs/scribe/scribe_ui.cpp:918
      {"scfile", "take"},  // packs/scribe/scribe_ui.cpp:940
      {"sload2", "loadAudio"},  // packs/seltmann/seltmann_ui.cpp:792
      {"surl2", "importUrl"},  // packs/seltmann/seltmann_ui.cpp:795
      {"srec2", "record"},  // packs/seltmann/seltmann_ui.cpp:799
      {"voices", "voiceGraph"},  // packs/spacefx/ensemble_ui.cpp:186
      {"echoes", "echoGraph"},  // packs/spacefx/multidelay_ui.cpp:169
      {"irplot", "impulseView"},  // packs/spacefx/spacefx_ui.cpp:451
      {"eqplot", "eqCurve"},  // packs/spacefx/spacefx_ui.cpp:724
      {"curvemode", "curveMode"},  // packs/spacefx/spacefx_ui.cpp:897
      {"irdb", "impulseScale"},  // packs/spacefx/spacefx_ui.cpp:999
      {"tabeq", "eqTab"},  // packs/spacefx/spacefx_ui.cpp:1018
      {"loadir", "loadImpulse"},  // packs/spacefx/spacefx_ui.cpp:1038
      {"urlir", "importUrl"},  // packs/spacefx/spacefx_ui.cpp:1041
      {"irdrop", "dropZone"},  // packs/spacefx/spacefx_ui.cpp:1047
      {"halldecay", "decayGraph"},  // packs/spacefx/spacefx_ui.cpp:1274
      {"hallrt", "reverbTimeGraph"},  // packs/spacefx/spacefx_ui.cpp:1286
      {"vxcurve", "bandCurve"},  // packs/spectral/spectral_ui.cpp:109
      {"vxpf", "pitchFollow"},  // packs/spectral/spectral_ui.cpp:526
      {"vxpts", "pointsTool"},  // packs/spectral/spectral_ui.cpp:533
      {"vxdraw", "drawTool"},  // packs/spectral/spectral_ui.cpp:534
      {"vxreset", "resetCurve"},  // packs/spectral/spectral_ui.cpp:535
      {"vxflip", "flipCurve"},  // packs/spectral/spectral_ui.cpp:542
      {"vockeys", "keyboard"},  // packs/spectral/spectral_ui.cpp:701
      {"patgraph", "patternGraph"},  // packs/spectral/spectral_ui.cpp:1306
      {"fadergraph", "faderGraph"},  // packs/spectral/spectral_ui.cpp:1346
      {"recorded", "recordedInput"},  // packs/spectral/spectral_ui.cpp:1419
      {"ttscope", "scope"},  // packs/spectral/turntable_ui.cpp:398
      {"ttload", "loadSample"},  // packs/spectral/turntable_ui.cpp:420
      {"tturl", "importUrl"},  // packs/spectral/turntable_ui.cpp:424
      {"ttname", "sampleName"},  // packs/spectral/turntable_ui.cpp:438
      {"tless", "turnsDown"},  // packs/spectral/turntable_ui.cpp:488
      {"tmore", "turnsUp"},  // packs/spectral/turntable_ui.cpp:490
      {"an_flt_bode", "filterGraph"},  // packs/synths/analog_ui.cpp:412
      {"hbass", "bassHandle"},  // packs/synths/fingerbass_ui.cpp:102
      {"hmid", "midHandle"},  // packs/synths/fingerbass_ui.cpp:102
      {"htreble", "trebleHandle"},  // packs/synths/fingerbass_ui.cpp:102
      {"ladder", "filterGraph"},  // packs/synths/gms_ui.cpp:366
      {"ampgraph", "ampEnvelopeGraph"},  // packs/synths/hex_ui.cpp:236
      {"modxy", "xyPad"},  // packs/synths/matrixfm_ui.cpp:841
      {"sw_flt_bode", "filterGraph"},  // packs/synths/sawswarm_ui.cpp:317
      {"svfgraph", "filterGraph"},  // packs/synths/warmsynth_ui.cpp:361
      {"fol", "followerSource"},  // packs/terrace/terrace_columns.inc:780
      {"scsrc", "sidechainSource"},  // packs/terrace/terrace_columns.inc:982
      {"loopidle", "loopIndicator"},  // packs/tideline/tideline_ui.cpp:341
      {"sh0", "shiftEarlier"},  // packs/tideline/tideline_ui.cpp:378
      {"sh1", "nudgeEarlier"},  // packs/tideline/tideline_ui.cpp:379
      {"sh2", "nudgeLater"},  // packs/tideline/tideline_ui.cpp:380
      {"sh3", "shiftLater"},  // packs/tideline/tideline_ui.cpp:381
      {"bwstretch", "stretchGraph"},  // packs/tideline/tideline_ui.cpp:603
      {"bwreset", "resetCurve"},  // packs/tideline/tideline_ui.cpp:639
      {"tsinsname", "instrumentName"},  // packs/tracker/tracker_rail.inc:432
      {"tssname", "sampleName"},  // packs/tracker/tracker_rail.inc:726
      {"tsup", "moveUp"},  // packs/tracker/tracker_rail.inc:736
      {"tsdown", "moveDown"},  // packs/tracker/tracker_rail.inc:740
      {"tsdup", "duplicate"},  // packs/tracker/tracker_rail.inc:745
      {"tsdel", "remove"},  // packs/tracker/tracker_rail.inc:749
      {"tszout", "zoomOut"},  // packs/tracker/tracker_rail.inc:980
      {"tszin", "zoomIn"},  // packs/tracker/tracker_rail.inc:981
      {"tszall", "zoomAll"},  // packs/tracker/tracker_rail.inc:982
      {"tszrange", "zoomRange"},  // packs/tracker/tracker_rail.inc:984
      {"tswellempty", "loadWell"},  // packs/tracker/tracker_rail.inc:1022
      {"bqopt", "options"},  // packs/utility/utility_bankeq_ui.cpp:141
      {"bqana", "analyse"},  // packs/utility/utility_bankeq_ui.cpp:155
      {"bqmodes", "bandModes"},  // packs/utility/utility_bankeq_ui.cpp:193
      {"bqcanvas", "bandBars"},  // packs/utility/utility_bankeq_ui.cpp:226
      {"cetools", "curveTools"},  // packs/utility/utility_curveeq_ui.cpp:172
      {"cegraph", "curveGraph"},  // packs/utility/utility_curveeq_ui.cpp:234
      {"ceout", "outputReadout"},  // packs/utility/utility_curveeq_ui.cpp:410
      {"todosbtn", "todos"},  // packs/utility/utility_notes_ui.cpp:351
      {"spectro", "spectrogram"},  // packs/utility/utility_view_ui.cpp:705
      {"grdisplay", "display"},  // packs/utility/utility_view_ui.cpp:1530
      {"slmode", "sliceMode"},  // app/PluginEditorsInstrSlicer.cpp:1322
      {"rulerunit", "rulerUnit"},  // app/PluginEditorsInstrSlicer.cpp:1884
      {"envset", "envelopeSet"},  // app/PluginEditorsInstrSlicer.cpp:2321
      {"envkind", "envelopeKind"},  // app/PluginEditorsInstrSlicer.cpp:2324
      {"gbenv_t", "timeEnvelope"},  // app/PluginEditorsK3Gb.cpp:902
      {"gbenv_v", "volumeEnvelope"},  // app/PluginEditorsK3Gb.cpp:965
      {"wsenv", "envelope"},  // app/PluginEditorsK3.cpp:2427
      {"ofenv", "envelope"},  // packs/creative/creative_ui.cpp:564
      {"ws_snap", "snap"},  // app/PluginEditorsK3.cpp:2487
      {"ws_step", "step"},  // app/PluginEditorsK3.cpp:2488
      {"ws_frz", "freeze"},  // app/PluginEditorsK3.cpp:2489
      {"ws_rst", "reset"},  // app/PluginEditorsK3.cpp:2490
      {"ws_flip", "flip"},  // app/PluginEditorsK3.cpp:2497
      {"sl_link", "slotLink"},  // app/PluginEditorsK3Gb.cpp:1064
      {"sl_keyh", "keyHeld"},  // app/PluginEditorsK3Gb.cpp:1069
      {"sl_1sh", "oneShot"},  // app/PluginEditorsK3Gb.cpp:1073
      {"sl_force", "forceHold"},  // app/PluginEditorsK3Gb.cpp:1079
      {"sl_pos", "positionSync"},  // app/PluginEditorsK3Gb.cpp:1092
      {"sl_trig", "slotTrigger"},  // app/PluginEditorsK3Gb.cpp:1127
      {"tg_kerf", "followChannel"},  // app/PluginEditorsK3Gb.cpp:1283
      {"tg_kerfpick", "followedChannel"},  // app/PluginEditorsK3Gb.cpp:1290
      {"tg_snap", "snap"},  // app/PluginEditorsK3Gb.cpp:708
      {"tg_step", "step"},  // app/PluginEditorsK3Gb.cpp:723
      {"tg_slide", "slide"},  // app/PluginEditorsK3Gb.cpp:726
      {"tg_freeze", "freeze"},  // app/PluginEditorsK3Gb.cpp:729
      {"tg_len", "length"},  // app/PluginEditorsK3Gb.cpp:740
      {"tg_editm", "editMode"},  // app/PluginEditorsK3Gb.cpp:759
      {"mxspeed", "monitorSpeed"},  // packs/dynamics/masterfl_ui.cpp:1064
      {"mvm", "inputPeaks"},  // packs/dynamics/masterfl_ui.cpp:1049
      {"mvi", "inputLevel"},  // packs/dynamics/masterfl_ui.cpp:1050
      {"mvo", "bandOutputPeaks"},  // packs/dynamics/masterfl_ui.cpp:1051
      {"mva", "curveLevel"},  // packs/dynamics/masterfl_ui.cpp:1052
      {"mvg", "bandGain"},  // packs/dynamics/masterfl_ui.cpp:1053
      {"mve", "totalGain"},  // packs/dynamics/masterfl_ui.cpp:1054
      {"mvk", "levelMarkers"},  // packs/dynamics/masterfl_ui.cpp:1055
      {"mvh", "heatmap"},  // packs/dynamics/masterfl_ui.cpp:1056
      {"mvs", "outputSpectrum"},  // packs/dynamics/masterfl_ui.cpp:1059
      {"append", "appendRecording"},  // packs/edison/edison_form_ui.cpp:644
      {"drawn", "partials"},  // packs/models/additive_ui.cpp:365
      {"mask", "mask"},  // packs/models/additive_ui.cpp:366
      {"drawnBig", "partials"},  // packs/models/additive_ui.cpp:543
      {"maskBig", "mask"},  // packs/models/additive_ui.cpp:544
      {"pmode", "playMode"},  // packs/samplers/dwave_ui.cpp:497
      {"xfade", "loopCrossfade"},  // packs/samplers/multisampler_ui.h:504
      {"kt", "keyTracking"},  // packs/samplers/multisampler_ui.h:507
      {"zfc", "zoneCutoff"},  // packs/samplers/multisampler_ui.h:542
      {"tgt", "target"},  // packs/spacefx/banddelay_ui.cpp:344
      {"rtgt", "target"},  // packs/spacefx/banddelay_ui.cpp:381
      {"rbank", "bank"},  // packs/spacefx/banddelay_ui.cpp:385
      {"aetb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"brtb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"racktb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"lgmixbar", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"lfotools", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"mastertb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"mixtb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"prtb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"pltb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"stagetb", "toolbar"},  // ui::BeginToolbar child (K-482: was named with its window hash)
      {"rkhidden", "hiddenChannels"},  // app/ContextMenus.cpp: the rack menu's Hidden channels (n) submenu
      {"cemain", "cards"},  // app/ClipEditor.cpp: the clip editor's scrolling card area
      {"chdel", "delete"},  // app/ContextMenus.cpp: the channel menu's Delete row (###chdel)
      {"edzoomgrip", "zoomGrip"},  // app/EditorZoomUi.cpp: the editor window's zoom grip (its corner)
      {"hdrpages", "page"}, {"notespage", "noteText"},  /* K-482 H1 naming review 2: app/PluginUI.cpp pageTabs, app/NoteEdit.cpp page */ {"t_undo", "tools/undo"}, {"t_redo", "tools/redo"}, {"t_copy", "tools/copy"}, {"t_loop", "tools/loopFromSelection"}, {"t_marker", "tools/marker"}, {"t_trim", "tools/trimSilence"}, {"t_slice", "tools/detectBeats"}, {"t_save", "tools/saveAs"}, {"t_fadein", "tools/fadeIn"}, {"t_fadeout", "tools/fadeOut"}, {"t_norm", "tools/normalize"}, {"t_reverb", "tools/convolutionReverb"}, {"t_blur", "tools/blur"}, {"t_eq", "tools/drawnEq"}, {"t_env", "tools/drawnEnvelope"}, {"t_stretch", "tools/timeStretch"}, {"t_denoise", "tools/denoise"}, {"t_send", "tools/sendToPlaylist"}, {"t_drag", "tools/dragOut"}, {"v_brush", "spectralBrush"}, {"v_apply", "applyBrush"}, {"z_out", "zoomOut"}, {"z_in", "zoomIn"}, {"z_sel", "zoomToSelection"}, {"z_all", "zoomAll"},  // packs/edison/edison_form_ui.cpp kTools, view and zoom buttons (edison_wave_ui.cpp bar too)
      {"precas", "recordAs"}, {"psongas", "recordInto"}, {"playout", "deckLayout"}, {"slay", "setupDeckLayout"}, {"sside", "setupSide"},  /* packs/platter/platter_console_ui.cpp (mseg) */ {"tslstart", "loopStart"}, {"tslen", "loopLength"},  /* packs/tracker/tracker_rail.inc (stepper) */ {"buf", "bufferSize"}, {"outch", "outputChannels"}, {"inch", "inputChannels"}, {"jackbuf", "jackBufferSize"}, {"jackin", "jackInputs"}, {"jackoutpairs", "jackOutputPairs"}, {"vmin", "versionInterval"}, {"newchcol", "newChannelColors"}, {"newptcol", "newPatternColors"},  // ui::OptionRow ids
      {"plugsearch", "search"},  // K-482 H1 menus review: app/PluginFavsUi.cpp searchField (the instrument / effect pickers' search field)
  };
  return m;
}

bool reviewedAlias(const char* label) {
  const char* h = std::strstr(label, "##");
  std::string src = h ? h + 2 : label;
  while (!src.empty() && src[0] == '#') src.erase(0, 1);
  return aliases().count(src) > 0;
}

// An id the code wrote itself ("strips", "gl.eq"). An id can also be a file's path or a "category/name" key: those hold the user's own words, and paths
// go into crash reports.
bool codeId(const std::string& s) {
  if (s.size() > 48) return false;
  for (const char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("_-.#+[]", c))) return false;
  return true;
}

std::string autoSegment(const char* id) {
  if (std::strncmp(id, "##menu/", 7) == 0) return popupSegment() + "/" + autoSegment((std::string("##") + (id + 7)).c_str());
  std::string src = i18n::contextFree(id);  // K-545b: a sense (C_) names the item by its English
  const size_t h = src.rfind("##");
  if (h != std::string::npos) src = src.substr(h + 2);
  while (!src.empty() && src[0] == '#') src.erase(0, 1);
  // an ImGui child window's name ("Mixer/strips_5B3EA7E8"): the child's own id, without the parent and the hash
  if (src.size() > 9 && src[src.size() - 9] == '_' &&
      src.find_first_not_of("0123456789ABCDEF", src.size() - 8) == std::string::npos) {
    src.resize(src.size() - 9);
    if (const size_t sl = src.rfind('/'); sl != std::string::npos) src.erase(0, sl + 1);
    while (!src.empty() && src[0] == '#') src.erase(0, 1);
  }
  if (auto it = aliases().find(src); it != aliases().end()) return it->second;
  if (std::strstr(id, "##") && !codeId(src) && !i18n::interfaceText(src.c_str())) return "item";
  return camel(src);
}
}  // namespace

void autoItemAt(const char* id, ImGuiID imId, ImVec2 min, ImVec2 max) {
  if (!on()) return;
  if (!id || (gStack.empty() && windowFallback().empty())) return;
  std::string seg = autoSegment(id);
  if (seg.empty()) return;
  const ItemAt at{imId, min, max};
  record(std::move(seg), {}, true, &at);
}

void autoItem(const char* id, ParamId pid, const std::string& key) {
  if (!on()) return;
  if (!id || (gStack.empty() && windowFallback().empty())) return;
  std::string seg = autoSegment(id);
  if (seg.empty()) return;
  if (!key.empty()) seg += "[" + key + "]";
  record(std::move(seg), pid, true);
}

const std::vector<Rec>& frame() {
  static const std::vector<Rec> kNone;
  if (!ImGui::GetCurrentContext()) return kNone;
  // Between frames (the dev input) the frame just drawn is gCur; once a newer frame drew nothing named,
  // there is nothing on screen to name.
  if (gCurFrame == ImGui::GetFrameCount()) return gCur;
  return gCurFrame == ImGui::GetFrameCount() - 1 ? gCur : kNone;
}

const Rec* find(const std::string& path) {
  for (const Rec& r : frame())
    if (r.path == path) return &r;
  return nullptr;
}

const std::vector<Rec>& lastNamed() {
  // once a frame has begun (ImGui::NewFrame reports its fallback window, which rolls), the last one is gPrev
  if (ImGui::GetCurrentContext() && gCurFrame == ImGui::GetFrameCount() && !gPrev.empty()) return gPrev;
  return gCur;
}

bool lastNamedWhole() { return !(ImGui::GetCurrentContext() && gCurFrame == ImGui::GetFrameCount() && gPrev.empty()); }

std::string hovered() {
  for (const Rec& r : frame())
    if (r.hovered) return r.path;
  return "";
}

void hintLast(const char* englishText) {
  if (!englishText || !*englishText || !on()) return;
  englishText = i18n::contextFree(englishText);  // K-545b: a sense (C_) is kept as its English
  const ImGuiID id = ImGui::GetCurrentContext()->LastItemData.ID;
  if (!id) return;
  if (auto at = gCurAt.find(id); at != gCurAt.end()) gHintByTpl[templateOf(gCur[at->second].path)] = englishText;
  else gPendingHint[id] = englishText;
}

void typeLast(const char* type, ImGuiID item) {
  a11ytree::typeLast(type, item);  // K-475 A6: the accessibility tree's roles
  if (!type || !on()) return;
  const ImGuiID id = item ? item : ImGui::GetCurrentContext()->LastItemData.ID;
  if (!id) return;
  if (auto at = gCurAt.find(id); at != gCurAt.end()) gCur[at->second].type = type;
  else gPendingType[id] = type;
}

void noteHoverHint(const std::string& text) {
  if (!gHelpCov) return;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g) return;
  for (ImGuiID id : {g->HoveredId, g->HoveredIdPreviousFrame})
    if (auto at = gCurAt.find(id); id && at != gCurAt.end()) {
      const std::string& path = gCur[at->second].path;
      gHovered[path] = gHovered[path] || !text.empty();
      if (!text.empty()) gShown.emplace(path, text);
      if (!text.empty()) gHintByTpl.emplace(templateOf(path), text);  // a hint given in code wins over the status line's
      return;
    }
}
const std::map<std::string, std::string>& shownHints() { return gShown; }
std::pair<int, int> hoveredCounts() {
  int hinted = 0;
  for (const auto& kv : gHovered) hinted += kv.second ? 1 : 0;
  return {static_cast<int>(gHovered.size()), hinted};
}

void setHelpCoverage(bool helpOn) { gHelpCov = helpOn; }
void helpCoverageReset() { gHintByTpl.clear(), gSeenTpl.clear(), gTypeByTpl.clear(), gPendingHint.clear(), gHovered.clear(), gContainerTpl.clear(), gShown.clear(); }
std::string hintOf(const std::string& pathTemplate) {
  const auto it = gHintByTpl.find(pathTemplate);
  return it == gHintByTpl.end() ? std::string() : it->second;
}
// containers: child windows, and docked panes (the dock's pieces that act, splitter / tab bar / title bar / node menu, are not)
bool isContainer(const std::string& t) {
  if (gContainerTpl.count(t)) return true;
  if (t.compare(0, 9, "dockHost/") != 0) return false;
  for (const char* act : {"splitter", "tabBar", "titleBar", "nodeMenu", "nodeClose"})
    if (t.find(act) != std::string::npos) return false;
  return true;
}

std::vector<HelpTemplate> helpTemplates() {
  std::set<std::string> seen = gSeenTpl;
  std::map<std::string, const char*> types = gTypeByTpl;
  for (const Rec& r : gCur) {
    seen.insert(templateOf(r.path));
    if (r.type) types[templateOf(r.path)] = r.type;
  }
  std::vector<HelpTemplate> out;
  for (const std::string& t : seen) {
    HelpTemplate h;
    h.tpl = t, h.hint = hintOf(t);
    h.container = isContainer(t);
    if (auto ty = types.find(t); ty != types.end()) h.type = ty->second;
    out.push_back(std::move(h));
  }
  return out;
}

std::vector<HelpCoverage> helpCoverage() {
  std::set<std::string> seen = gSeenTpl;
  for (const Rec& r : gCur) seen.insert(templateOf(r.path));
  std::map<std::string, HelpCoverage> byWin;
  for (const std::string& t : seen) {
    size_t cut = 0;  // the first segment, a key kept whole (fxEditor[#mixer:*/slot:*])
    for (int depth = 0; cut < t.size() && (t[cut] != '/' || depth > 0); ++cut) depth += t[cut] == '[' ? 1 : t[cut] == ']' ? -1 : 0;
    HelpCoverage& c = byWin[t.substr(0, cut)];
    c.window = t.substr(0, cut);
    if (isContainer(t)) {
      ++c.containers;
      continue;
    }
    ++c.items;
    if (gHintByTpl.count(t)) ++c.hinted;
    else c.gaps.push_back(t);
  }
  std::vector<HelpCoverage> out;
  for (auto& kv : byWin) out.push_back(std::move(kv.second));
  return out;
}

void setAlwaysOn(bool always) { gAlwaysOn = always; gLatchFrame = -1; }
void devCycleMode(int mode) {  // 0 on, 1 idle, 2 off (call between frames)
  gAlwaysOn = mode == 0;
  gDevOff = mode == 2;
  gLatchFrame = -1;
}
void request(int frames) { gRequest = std::max(gRequest, frames); }

namespace {
struct WindowLog {
  std::vector<Rec> cur, prev;
  std::unordered_map<ImGuiID, size_t> curAt;
  int curFrame = -1, latchFrame = -1, request = 0;
  bool active = false;
  std::vector<Seen> seenCur, seenPrev;
  std::unordered_map<ImGuiID, std::string> labelsCur, labelsPrev;
};
std::unordered_map<const ImGuiContext*, WindowLog> gWindowLogs;  // the windows whose frame it is not
const ImGuiContext* gLogOf = nullptr;                            // the window the log above is of
void swapLog(WindowLog& w) {
  gCur.swap(w.cur), gPrev.swap(w.prev), gCurAt.swap(w.curAt);
  std::swap(gCurFrame, w.curFrame), std::swap(gLatchFrame, w.latchFrame), std::swap(gRequest, w.request), std::swap(gActive, w.active);
  gSeenCur.swap(w.seenCur), gSeenPrev.swap(w.seenPrev);
  gLabelsCur.swap(w.labelsCur), gLabelsPrev.swap(w.labelsPrev);
}
}  // namespace

void useWindow() {
  const ImGuiContext* now = ImGui::GetCurrentContext();
  if (!now || now == gLogOf) return;
  if (gLogOf) swapLog(gWindowLogs[gLogOf]);  // (its entry is empty while its log is the one above)
  else swapLog(gWindowLogs[now]);
  gLogOf = now;
  swapLog(gWindowLogs[now]);
}

void windowGone() {
  const ImGuiContext* now = ImGui::GetCurrentContext();
  gWindowLogs.erase(now);
  if (gLogOf != now) return;
  WindowLog none;
  swapLog(none);
  gLogOf = nullptr;
}

void noteForCrash() {
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || gsfOff()) return;
  // the window under the pointer (its registry path, else its stable name: windowFallback's rule)
  static const ImGuiWindow* lastWindow = nullptr;
  ImGuiWindow* w = g->HoveredWindow ? (g->HoveredWindow->RootWindow ? g->HoveredWindow->RootWindow : g->HoveredWindow) : nullptr;
  static std::string windowP;
  if (w != lastWindow) {
    lastWindow = w;
    windowP.clear();
    if (w && !(w->Flags & ImGuiWindowFlags_Tooltip) && std::strncmp(w->Name, "Debug##", 7) != 0) {
      const std::string st = stableName(w->Name);
      windowP = windowPath(st);
      if (windowP.empty()) windowP = camel(st);
    }
    crash::setUiPath(crash::UiRole::Window, windowP.c_str());
  }
  // the element held, and the last one pressed
  static ImGuiID lastActive = 0;
  static bool heldNamed = false;
  if (g->ActiveId != lastActive) {
    lastActive = g->ActiveId;
    heldNamed = false;
    crash::setUiPath(crash::UiRole::Held, nullptr);
    if (lastActive) {
      request(2);  // (its path: the next frames are named)
      crash::setUiPath(crash::UiRole::LastPressed, windowP.c_str());  // its window, until its path is known
    }
  }
  if (lastActive && !heldNamed && gCurFrame == g->FrameCount)
    for (const Rec& r : gCur)
      if (r.id == lastActive) {
        crash::setUiPath(crash::UiRole::Held, r.path.c_str());
        crash::setUiPath(crash::UiRole::LastPressed, r.path.c_str());
        heldNamed = true;
        break;
      }
  crash::setUiPath(crash::UiRole::Drawing, nullptr);  // the frame is drawn
}

namespace {
std::string gHelpFile;
bool gHelpLoaded = false;
help::TopicSet gTopics;
struct TopicHint {
  std::string text;
  bool has = false, done = false;
  int tries = 0;
};
std::unordered_map<ImGuiID, TopicHint> gTopicHints;  // H4: hovered items' topic summaries, by ImGui id
const help::TopicSet& helpTopics() {
  if (!gHelpLoaded) {  // once, on the first hovered hint (UI thread)
    gHelpLoaded = true;
    std::ifstream f(gHelpFile, std::ios::binary);
    std::stringstream ss;
    if (f) ss << f.rdbuf(), gTopics.loadJson(ss.str());
  }
  return gTopics;
}
}  // namespace

void setHelpFile(const std::string& helpJsonPath) {
  gHelpFile = helpJsonPath;
  gHelpLoaded = false;
  gTopics = help::TopicSet{};
  gTopicHints.clear();
}

namespace {
std::string gLastTooltip;
}
void noteTooltip(const char* text) {
  if (text) gLastTooltip = text;  // only while a tooltip shows (dev: the `tooltip` command)
}
const std::string& lastTooltip() { return gLastTooltip; }
const help::TopicSet& topics() { return gHelpFile.empty() ? gTopics : helpTopics(); }
void setTopics(help::TopicSet ts) {
  gTopics = std::move(ts);
  gHelpLoaded = true;  // (setHelpFile's json is not read over them)
  gTopicHints.clear();
}

// H7 wave 3: the status line a topic gives (ui::Hint): its statusline format, or "{summary} ({actions})", with
// the first command's key as bound now. One format string per topic (help.pot), so a translation orders it freely.
std::string statusLine(const help::Topic& t) {
  if (t.statusLine.empty() && t.actions.empty()) return i18n::trHelp(t.id, t.summary);
  static const char* const kDefaultLine = i18n::N_("{summary} ({actions})");
  std::string out = t.statusLine.empty() ? i18n::tr(kDefaultLine) : i18n::trHelp(t.id, t.statusLine);  // H10: a topic's own format, per topic
  const char* key = t.commands.empty() ? nullptr : keys::label(t.commands[0].c_str());
  const std::string k = key ? key : "";
  if (k.empty()) {  // (an unbound command: its key and the separator around it go)
    for (const char* gone : {" ({key})", "{key}, ", "{key}"})
      for (size_t p; (p = out.find(gone)) != std::string::npos;) out.erase(p, std::strlen(gone));
  }
  auto put = [&](const char* ph, const std::string& v) {
    for (size_t p; (p = out.find(ph)) != std::string::npos;) out.replace(p, std::strlen(ph), v);
  };
  put("{summary}", i18n::trHelp(t.id, t.summary));
  put("{actions}", i18n::trHelp(t.id, t.actions));
  put("{key}", k);
  return out;
}

const std::string* topicHint(ImGuiID id) {
  if (!id || gHelpFile.empty() || gsfOff() || !ImGui::GetCurrentContext()) return nullptr;
  const help::TopicSet& ts = helpTopics();
  if (ts.size() == 0) return nullptr;
  static uint32_t keysAt = 0;  // (a rebound key changes the composed lines)
  static std::string langAt;   // H10: and so does another language
  if (gTopicHints.size() > 8192 || keys::keymap().version() != keysAt || i18n::language() != langAt)
    gTopicHints.clear(), keysAt = keys::keymap().version(), langAt = i18n::language();
  TopicHint& h = gTopicHints[id];
  if (h.done) return h.has ? &h.text : nullptr;
  if (auto at = gCurAt.find(id); at != gCurAt.end()) {  // named this frame, or in the last named frame
    h.done = true;
    if (const help::Topic* t = ts.own(gCur[at->second].path); t && !t->summary.empty() && !t->runtimeHint()) h.has = true, h.text = statusLine(*t);  // (H7: a run-time hint stays the code's)
    return h.has ? &h.text : nullptr;
  }
  if (++h.tries > 4) {  // never named (an unnamed item): the code's text
    h.done = true;
    return nullptr;
  }
  request(2);
  return nullptr;
}
bool active() { return on(); }

void setCoverage(bool on) {
  ensureHooks();
  gCoverage = on;
}

std::vector<WindowCoverage> coverage() {
  std::vector<WindowCoverage> out;
  gDuplicates.clear();
  if (!ImGui::GetCurrentContext()) return out;
  const bool cur = gCurFrame == ImGui::GetFrameCount() || gCurFrame == ImGui::GetFrameCount() - 1;
  if (!cur) return out;
  std::unordered_map<ImGuiID, const Rec*> named;
  for (const Rec& r : gCur)
    if (r.id) named[r.id] = &r;
  std::map<std::string, size_t> at;
  std::set<ImGuiID> counted;
  std::unordered_map<std::string, ImGuiID> byPath;  // a path two different items share: a naming error
  for (const Rec& r : gCur) {
    auto [it, fresh] = byPath.emplace(r.path, r.id);
    if (!fresh && it->second != r.id) gDuplicates.insert(r.path);
  }
  for (const Seen& s : gSeenCur) {
    if (!counted.insert(s.id).second) continue;  // an item added twice in a frame counts once
    auto it = at.find(s.window);
    if (it == at.end()) {
      it = at.emplace(s.window, out.size()).first;
      out.push_back(WindowCoverage{s.window, windowPath(s.window), 0, 0, 0, {}, {}});
    }
    WindowCoverage& c = out[it->second];
    ++c.items;
    if (auto nr = named.find(s.id); nr != named.end()) {
      if (nr->second->implicit) ++c.implicit, c.implicitPaths.push_back(nr->second->path);
      else ++c.named;
    } else {
      auto l = gLabelsCur.find(s.id);
      c.unnamed.push_back(Unnamed{l == gLabelsCur.end() ? std::string() : l->second, s.min, s.max, s.id});
    }
  }
  return out;
}

std::string idKey(ImGuiID id) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(id));
  return b;
}

std::vector<std::string> duplicates() { return {gDuplicates.begin(), gDuplicates.end()}; }

int invalidCount() { return static_cast<int>(gInvalid.size()); }

}  // namespace gl::gsf::live
