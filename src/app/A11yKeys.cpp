// Gridline - K-475 A4: the keyboard model in the interface (see A11yKeys.h).
#include "A11yKeys.h"
#include "LfoUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/A11yFocus.h"
#include "../core/LayoutHomes.h"
#include "App.h"
#include "../core/I18n.h"
#include "EditorZoomUi.h"
#include "Keys.h"
#include "KnobKinds.h"
#include "LayoutPresets.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl::a11ykeys {

namespace {

struct Rec {
  ImGuiID id = 0;
  bool knob = false;   // a knob, fader or slider (noteKnob)
  bool grid = false;   // a grid editor's canvas (gridKeys)
  bool graph = false;  // a graph of points (graphKeys): its own outline and a ring on its point
  bool list = false;   // a row of a list that moves its choice with the arrows itself (noteRow)
  bool noNav = true;   // ImGui's own arrow navigation cannot leave it (an InvisibleButton): ours moves
  ImGuiID window = 0;  // the window the item is in (a child window, possibly)
  ImGuiID root = 0;    // the place it is in (placeOf): its pane, or the list, menu or dialog on top
  ImRect bb;
  bool off = false;    // switched off (greyed): a stop that is read as unavailable, and no key works it
  bool input = false;  // a field one types in
  bool last = false;   // pinned over its panel's rows (afterRows): the panel's last stop, and no reason to scroll it
  bool out = false;    // scrolled out of its panel
  bool away = false;   // and in no dialog: no stop until Tab or an arrow comes to it from beside it
  int layer = 0;       // part(): the card it is in
  ImGuiID page = 0;    // part(): the window that moves its content itself; ImGui scrolls no further out than the panels in it
  bool reach = false;  // and nothing of ImGui's scrolls between them: a stop also out of view, the page brings it in
  float face = 0;      // a knob's drawn radius, value ring and all (noteFace)
  ImVec2 c{};              // a flat knob's face (noteFlatKnob); radius 0: none
  float radius = 0.0f, norm = 0.0f;
  const char* icon = nullptr;
  theme::KnobSeat seat{};
};
int gPart = 0;
ImGuiID gPage = 0;  // part(n, true)'s window

struct Start {  // startHere()
  ImGuiID window = 0, item = 0;
  bool ask = false;
} gStart;

constexpr ImGuiID kOwner = 0x4A11E475u;  // key owner while control focus has Tab

bool gOn = false;
ImGuiID gPane = 0;      // root window id of the focused pane
std::string gPaneName;  // its stable name
ImGuiID gItem = 0;      // the focused control
bool gPickFirst = false;  // a pane was just chosen: focus its first control once its items are known
ImGuiID gPendingItem = 0;  // K-475 A7b: a screen reader chose this control: focus it once its pane's items are known
ImGuiID gStartAt = 0;  // K-637: the field Tab left as control focus began: its neighbour is next
int gOpenedAt = 0;        // the frame it did
bool gOpened = false;     // it is a dialog that has just opened
int gPickDir = 1;         // the direction it was chosen in (an empty pane passes on that way)
int gEmptySkips = 0;      // panes passed over in a row (stops after one round)
bool gDevLog = false;     // dev-input: print each key step
bool gGridNow = false, gGridPrev = false;  // a grid canvas has focus this frame / had it last frame
bool gSpaceNow = false, gSpacePrev = false;
std::string gGridSummary;
struct PointShown {
  int frame = -1;  // the frame it was said for
  std::string words;
  ImVec2 at;
  bool ring = false, moving = false;
  int points = 0;        // how many the graph has
  bool resizes = false;  // points can be added and removed
} gPoint;
float gRingGap = 0, gRingOff = 0;  // the clear px between the ring and the outline, and from its middle to the point it shows (dev command "a11y ring")
std::vector<Rec> gCur, gPrev;
float gFocusW = 2.0f;  // K-475 A9: the outlines' width in design px (a11y.focusWidth)
bool gMouseMoved = false;  // K-475 A9: the mouse moved since control focus began (its hover hints keep the bar)
// Key steps: the item whose keys moved it last, so a release ends one undo step.
ImGuiID gStepItem = 0;

bool openDialog(const ImGuiWindow* w);
// The place a window belongs to: the menu, list or dialog it is in (a submenu is one of its own), else its top-level window.
const ImGuiWindow* placeOf(const ImGuiWindow* w) {
  for (const ImGuiWindow* p = w; p && p != p->RootWindow; p = p->ParentWindow)
    if (p->Flags & ImGuiWindowFlags_Popup) return p;
  return w && w->RootWindow ? w->RootWindow : w;
}
bool hasStop(const ImGuiWindow* child) {  // is a control drawn this frame in this child window, or in one of its own?
  for (size_t i = gCur.size(); i-- > 0;)
    for (const ImGuiWindow* p = gCur[i].away ? nullptr : ImGui::FindWindowByID(gCur[i].window); p && p != p->RootWindow; p = p->ParentWindow)
      if (p == child) return true;
  return false;
}
// Is `w` in the page of part()? `free`: and no panel with ImGui's own scrolling is between them.
bool inPage(const ImGuiWindow* w, bool* free) {
  *free = true;
  for (const ImGuiWindow* p = gPage ? w : nullptr; p; p = p->ParentWindow) {
    if (p->ID == gPage) return true;
    if (!(p->Flags & ImGuiWindowFlags_ChildWindow) || (p->Flags & ImGuiWindowFlags_Popup)) break;
    if (p->ScrollMax.x > 0 || p->ScrollMax.y > 0) *free = false;
  }
  return *free = false;
}
bool switchedOff() { return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0; }  // the control being drawn

void onItem(ImGuiID id, ImVec2 mn, ImVec2 mx) {
  if (!id) return;
  ImGuiContext& g = *GImGui;
  ImGuiWindow* w = g.CurrentWindow;
  if (!w || id == w->ID) return;  // (ImGui adds each window as a whole with an empty id stack, which no id below may be made from)
  // Child-window frames, resize grips and resize borders are items too (ImGui marks them NoNav; so is every
  // InvisibleButton, which is a control: those stay).
  const bool marked = g.LastItemData.ID == id && (g.LastItemData.ItemFlags & ImGuiItemFlags_NoNav);
  for (ImGuiWindow* c : w->DC.ChildWindows)  // (a panel or toolbar with ImGui's own buttons in it has no such mark: its controls are the stops)
    if (c && c->ChildId == id && (marked || hasStop(c))) return;
  if (marked) {
    for (int n = 0; n < 4; ++n)
      if (id == ImGui::GetWindowResizeCornerID(w, n) || id == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(n))) return;
  }
  if (id == w->MoveId || mx.x - mn.x < 2.0f || mx.y - mn.y < 2.0f) return;  // the title bar's move handle, hairlines
  // K-630: a scroll bar is no stop either (as in the tree), and as tall as its page it made one "row" of all beside it
  // (ImGui adds each window as a whole with an empty id stack, which no id may be made from)
  if (w->IDStack.Size > 0 && (id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) || id == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y))) return;
  const ImRect clip = w->ClipRect;
  bool out = false, away = false, free = false;
  const bool paged = inPage(w, &free);
  if (free) {  // (K-631: the page brings it into view itself)
  } else if (mx.x <= clip.Min.x || mn.x >= clip.Max.x || mx.y <= clip.Min.y || mn.y >= clip.Max.y) {  // scrolled away
    if ((w->ScrollMax.y <= 0 && w->ScrollMax.x <= 0) || !w->RootWindow || w->RootWindow->ID != gPane) return;
    out = true;
    away = w->ScrollMax.y <= 0 || !openDialog(w->RootWindow);  // (K-637: a dialog's page scrolls to it)
    ImRect near = clip;  // (the next page only: a long list would fill the room below)
    near.Expand(clip.GetSize());
    if (away && !near.Overlaps(ImRect(mn, mx))) return;
  }
  if (gCur.size() >= 4096) return;
  if (const ImGuiWindow* root = w->RootWindow; root && ((root->Flags & ImGuiWindowFlags_Modal) || !(root->Flags & ImGuiWindowFlags_Popup))) {  // a background catcher as big as its window is no control
    const float wa = root->Size.x * root->Size.y, ia = (mx.x - mn.x) * (mx.y - mn.y);
    if (wa > 0 && ia > wa * 0.5f) return;
  }
  const bool noNav = !(g.LastItemData.ID == id && !(g.LastItemData.ItemFlags & ImGuiItemFlags_NoNav));
  gCur.push_back({id, false, false, false, false, noNav, w->ID, placeOf(w)->ID, ImRect(mn, mx), switchedOff(),
                  g.LastItemData.ID == id && (g.LastItemData.ItemFlags & ImGuiItemFlags_Inputable) != 0, false, out, away, partLayer(), paged ? gPage : 0, free});
  if (gStart.ask && gStart.window == gCur.back().root && !gCur.back().off) gStart.item = id, gStart.ask = false;
}

bool isPaneWindow(const ImGuiWindow* w) {
  if (!w || !w->WasActive || w->Hidden) return false;
  if (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs)) return false;
  if ((w->Flags & ImGuiWindowFlags_ChildWindow) && !w->DockIsActive) return false;  // a docked window is a pane; other children are parts
  if (w->DockNodeAsHost) return false;  // a dock host draws no controls of its own
  return true;
}

// K-630, K-637: what opens over the focused pane - a list, menu or pop-up a control opened, a dialog - is a place of its own:
// it becomes `gPane`, so the keys, Tab, the ring, the hint line and the tree are all its own while it is open.
// `gHeld` is where the focus was when each of them took it (nowhere: `on` false), given back when that one closes.
struct Held {
  ImGuiID place = 0;
  bool on = false;
  ImGuiID pane = 0, item = 0;
};
std::vector<Held> gHeld;
std::vector<ImGuiID> gDialogsSeen;  // the dialog windows on screen last frame (a new one takes the focus)

// The windows that are places without being dialogs of ImGui's (overlay()).
struct Overlay {
  ImGuiID window = 0;
  bool locks = false;
  ImGuiID leads = 0, first = 0;
  int frame = 0;
};
std::vector<Overlay> gOverlays;
int gHoldOverlay = 0;  // until this frame the open one keeps the keys (holdOverlay)
const Overlay* overlayOf(const ImGuiWindow* w) {
  if (w && w->WasActive)
    for (const Overlay& o : gOverlays)
      if (o.window == w->ID && o.frame >= ImGui::GetFrameCount() - 1) return &o;
  return nullptr;
}
ImGuiWindow* openOverlay(bool locks) {
  for (const Overlay& o : gOverlays)
    if (ImGuiWindow* w = o.locks == locks ? ImGui::FindWindowByID(o.window) : nullptr; overlayOf(w)) return w;
  return nullptr;
}

ImGuiWindow* topModal() {
  const ImGuiContext& g = *GImGui;
  for (int i = g.OpenPopupStack.Size - 1; i >= 0; --i)
    if (ImGuiWindow* w = g.OpenPopupStack[i].Window; w && (w->Flags & ImGuiWindowFlags_Modal) && w->WasActive && !w->Hidden) return w;
  return openOverlay(true);
}

bool openDialog(const ImGuiWindow* w) {
  if (!w || !w->WasActive || w->Hidden) return false;
  if (overlayOf(w)) return true;
  if (!(w->Flags & ImGuiWindowFlags_Modal)) return isPaneWindow(w) && isDialogWindow(w);
  for (const ImGuiPopupData& p : GImGui->OpenPopupStack)
    if (p.Window == w) return true;
  return false;
}

bool isList(const ImGuiWindow* w) { return w && (w->Flags & ImGuiWindowFlags_Popup) && !(w->Flags & ImGuiWindowFlags_Modal); }

// An open list, menu or pop-up that has the keys, itself or through a submenu (one that leaves them in the pane's field is none).
bool openList(const ImGuiWindow* w) {
  if (!isList(w) || !w->WasActive) return false;  // (hidden too: the first frame, while it measures itself)
  bool open = false, keys = false;
  for (const ImGuiPopupData& p : GImGui->OpenPopupStack) open = open || p.Window == w;
  for (const ImGuiWindow* n = GImGui->NavWindow; n && !keys; n = n->ParentWindow) keys = n == w;
  return open && keys;
}

// What is on top of the panes and has the keys: a list or a modal dialog (nullptr: nothing).
ImGuiWindow* topPlace() {
  const ImGuiContext& g = *GImGui;
  for (int i = g.OpenPopupStack.Size - 1; i >= 0; --i)
    if (ImGuiWindow* w = g.OpenPopupStack[i].Window; openList(w) || (w && !isList(w) && openDialog(w))) return w;
  return openOverlay(true);
}

bool isPlace(const ImGuiWindow* w) { return isPaneWindow(w) || openList(w) || (w && (w->Flags & ImGuiWindowFlags_Modal) && openDialog(w)); }

// The pane or dialog under the open lists: the focused place itself when it is no list.
ImGuiID basePane() {
  ImGuiID id = gPane;
  for (size_t i = gHeld.size(); i-- > 0;)
    if (gHeld[i].place == id && isList(ImGui::FindWindowByID(id))) id = gHeld[i].pane;
  return id;
}

void enter(ImGuiWindow* w, int dir) {
  gOn = true;
  gPane = w->ID;
  gPaneName = ui::stableWindowName(w->Name);
  gItem = 0;
  gPendingItem = 0;
  gPickFirst = true;
  gPickDir = dir;
  ImGui::FocusWindow(w);
  imhook::setA11yItemHook(&onItem);
}

// The text field being typed in (0: none), and whether it wants Tab itself (a path's completion).
ImGuiID typingIn(bool* takesTab = nullptr) {
  const ImGuiContext& g = *GImGui;
  if (!g.ActiveId || g.InputTextState.ID != g.ActiveId) return 0;
  if (takesTab) *takesTab = (g.InputTextState.Flags & (ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_AllowTabInput)) != 0;
  return g.ActiveId;
}

void enterDialog(ImGuiWindow* w, int dir) {
  gHeld.push_back({w->ID, gOn, gPane, gItem});
  const ImGuiID field = typingIn();
  if (field && GImGui->ActiveIdWindow && GImGui->ActiveIdWindow->RootWindow == w) {  // it opened with a field to type in: that has the focus
    gOn = true, gPane = w->ID, gPaneName = ui::stableWindowName(w->Name), gItem = field, gPendingItem = 0, gPickFirst = false;
    imhook::setA11yItemHook(&onItem);
    return;
  }
  enter(w, dir);
}

// A list takes the focus where ImGui put it: on its chosen row, or in its field. (gPaneName stays the pane's it belongs to.)
void enterList(ImGuiWindow* w) {
  gHeld.push_back({w->ID, gOn, gPane, gItem});
  gPane = w->ID, gItem = 0, gPendingItem = 0, gPickFirst = false;
}

int rankOf(const ImGuiWindow* w) {
  const std::string stable = ui::stableWindowName(w->Name);
  const layout::Preset p = layoutui::active();
  const layout::Home h = layout::windowHome(stable, p);
  return a11y::paneRank(p == layout::Preset::Tracker, stable, h.region ? h.region : "");
}

void leave() {
  gOn = false;
  gGridSummary.clear();
  gGridNow = gGridPrev = gSpaceNow = gSpacePrev = false;
  gPane = 0;
  gPaneName.clear();
  gItem = 0;
  gPickFirst = false;
  gOpened = false;
  gPendingItem = 0;
  imhook::setA11yItemHook(nullptr);
  ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
  ImGui::GetStyle().Colors[ImGuiCol_NavCursor].w = 1.0f;
}

bool gPopupUp = false;  // a list was open when the last frame ended: the Esc that closed it closes only that
bool gDevTop = false;  // (--dev-input "a11y top")
constexpr ImGuiKey kKnobKeys[] = {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_PageUp,
                                  ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Delete, ImGuiKey_Backspace};
constexpr ImGuiKey kPressKeys[] = {ImGuiKey_Enter, ImGuiKey_KeypadEnter};
constexpr ImGuiKey kGraphKeys[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_KeypadEnter,
                                   ImGuiKey_Space, ImGuiKey_Insert, ImGuiKey_Delete, ImGuiKey_Backspace, ImGuiKey_Home, ImGuiKey_End};
// The keys are `item`'s for this frame; a plain "is it pressed?" elsewhere says no.
template <size_t N>
void ownKeys(ImGuiID item, const ImGuiKey (&keys)[N]) {
  const ImGuiIO& io = ImGui::GetIO();
  const bool alone = !io.KeyCtrl && !io.KeyAlt && !io.KeySuper;
  for (ImGuiKey k : keys) ImGui::SetKeyOwner(k, item, alone ? static_cast<int>(ImGuiInputFlags_LockThisFrame) : 0);
}

// K-841: the arrow that moves the focus onto a knob, a grid or a graph has done its work: it turned the knob one step as well,
// and went on turning it while held. A key that is down when `item` gets the focus is not the item's until that key is up;
// every other key works at once. (Asked for the focused item only. The same item back after a frame or two, its editor drawn
// anew, is no arrival.) The key itself is asked: to IsKeyDown() a key locked by ownKeys() is up.
struct Arrival {
  ImGuiID item = 0;
  int frame = -100;
  ImGuiKey keys[24] = {};
  int n = 0;
} gArrival;

void arriveAt(ImGuiID item) {
  Arrival& a = gArrival;
  const int now = ImGui::GetFrameCount();
  const bool came = item != a.item || now > a.frame + 5;
  a.item = item, a.frame = now;
  auto up = [](ImGuiKey k) { return !ImGui::GetKeyData(k)->Down; };
  if (!came) {
    a.n = static_cast<int>(std::remove_if(a.keys, a.keys + a.n, up) - a.keys);
    return;
  }
  a.n = 0;
  auto note = [&](ImGuiKey k) {
    if (!up(k) && std::find(a.keys, a.keys + a.n, k) == a.keys + a.n) a.keys[a.n++] = k;
  };
  static_assert(std::size(kKnobKeys) + std::size(kGraphKeys) <= std::size(Arrival{}.keys));
  for (ImGuiKey k : kKnobKeys) note(k);
  for (ImGuiKey k : kGraphKeys) note(k);
}
bool arrivedWith(ImGuiKey k) { return std::find(gArrival.keys, gArrival.keys + gArrival.n, k) != gArrival.keys + gArrival.n; }

float outlineWidth();

// ImGui::ScrollToRect(); from a plugin editor drawn at another size it goes on in the window that holds the picture, by where
// the picture shows the control (the editor's own coordinates are those of its full size).
// `page` (part()): only the panels inside that window scroll.
void scrollInside(ImGuiWindow* w, ImRect bb, ImGuiID page) {
  for (ImGuiWindow* p = w; p && p->ID != page; p = p->ParentWindow) {
    const ImVec2 by = ImGui::ScrollToRectEx(p, bb, ImGuiScrollFlags_NoScrollParent);
    bb.Translate(ImVec2(-by.x, -by.y));
    if (!(p->Flags & ImGuiWindowFlags_ChildWindow)) return;
  }
}

void scrollShown(ImGuiWindow* w, ImRect bb, ImGuiID page = 0) {
  edzoomui::Shown at;
  if (!edzoomui::shownAt(w, at, true)) {
    if (page) scrollInside(w, bb, page);
    else ImGui::ScrollToRect(w, bb);
    return;
  }
  for (ImGuiWindow* p = w; p && p != at.region; p = p->ParentWindow) {
    const ImVec2 by = ImGui::ScrollToRectEx(p, bb, ImGuiScrollFlags_NoScrollParent);
    bb.Translate(ImVec2(-by.x, -by.y));
    if (!(p->Flags & ImGuiWindowFlags_ChildWindow)) return;  // (a pop-up of the editor)
  }
  const ImRect shows(edzoomui::toScreen(at, bb.Min), edzoomui::toScreen(at, bb.Max));
  if (page) scrollInside(static_cast<ImGuiWindow*>(at.host), shows, page);
  else ImGui::ScrollToRect(static_cast<ImGuiWindow*>(at.host), shows);
}

// K-637: scrolls a control's page so that 8 design px stay free round its ring; in a dialog the page's first and last
// controls show its real start and end. (A grid scrolls itself; what is taller than its page only comes into view.)
void scrollTo(const Rec& r, ImGuiWindow* w) {
  if (r.last || r.reach) return;
  const float air = 2.0f + outlineWidth() * 0.5f + std::ceil(8.0f * ImGui::GetFontSize() / theme::kFontBody);
  ImRect bb = r.bb;
  if (!r.grid && bb.GetHeight() + 2 * air <= w->InnerRect.GetHeight()) bb.Min.y -= air, bb.Max.y += air;
  if (!r.grid && bb.GetWidth() + 2 * air <= w->InnerRect.GetWidth()) bb.Min.x -= air, bb.Max.x += air;
  scrollShown(w, bb, r.page);
  if (r.grid || w->ScrollMax.y <= 0 || !openDialog(w->RootWindow)) return;
  bool first = true, last = true;
  for (const Rec& o : gPrev)
    if (o.window == r.window) first = first && o.bb.Min.y >= r.bb.Min.y - 1, last = last && o.bb.Max.y <= r.bb.Max.y + 1;
  const float top = r.bb.Min.y - air + w->Scroll.y, bottom = r.bb.Max.y + air + w->Scroll.y;  // (as if the page were at its start)
  if (first && bottom <= w->InnerRect.Max.y) ImGui::SetScrollY(w, 0);
  else if (last && top - w->ScrollMax.y >= w->InnerRect.Min.y) ImGui::SetScrollY(w, w->ScrollMax.y);
}

void focusItem(ImGuiID id) {
  for (const Rec& r : gPrev)
    if (r.id == id) {
      if (ImGuiWindow* w = ImGui::FindWindowByID(r.window)) {
        ImGui::SetFocusID(id, w);
        ImGui::SetNavCursorVisible(true);
        GImGui->NavHighlightItemUnderNav = true;
        gItem = id;
        scrollTo(r, w);
      }
      return;
    }
}

// A control's place as an item of its window's order: where it shows. (A plugin editor drawn at another size has its own
// coordinates: the window's rows above it and its size grip stood among its controls.)
a11y::FocusItem itemOf(ImGuiID id, ImGuiID window, ImRect bb, int layer) {
  edzoomui::Shown at;
  if (edzoomui::shownAt(ImGui::FindWindowByID(window), at, true)) bb = ImRect(edzoomui::toScreen(at, bb.Min), edzoomui::toScreen(at, bb.Max));
  return {id, bb.Min.x, bb.Min.y, bb.Max.x, bb.Max.y, false, layer};
}

// `beside`: with what is scrolled away in the panel (child window) of that control.
std::vector<a11y::FocusItem> paneItems(ImGuiID beside = 0) {
  std::vector<a11y::FocusItem> out;
  ImGuiID panel = 0;
  for (const Rec& r : gPrev)
    if (beside && r.id == beside) panel = r.window;
  for (const Rec& r : gPrev)
    if (r.root == gPane && (!r.away || r.window == panel)) out.push_back(itemOf(r.id, r.window, r.bb, r.layer));
  return out;
}

// The order Tab walks: the rows of the place, top to bottom. A panel (child window) with controls scrolled away is one item
// in it, where its first control stands, and is walked whole, those included (what is pinned over its rows last): by the
// rows of the place alone, what is below a list's edge stood between the buttons under it. `panel` 0: the whole place.
std::vector<ImGuiID> tabOrder(ImGuiID panel = 0) {
  std::vector<ImGuiID> scrolling, out, pinned;
  for (const Rec& r : gPrev)
    if (r.root == gPane && r.out && std::find(scrolling.begin(), scrolling.end(), r.window) == scrolling.end()) scrolling.push_back(r.window);
  std::vector<a11y::FocusItem> items;  // controls, and the panels in this one by their window's id
  std::vector<ImGuiID> inner;
  for (const Rec& r : gPrev) {
    if (r.root != gPane) continue;
    const ImGuiWindow* under = nullptr;  // the outermost scrolling panel round it inside `panel`
    bool here = panel == 0;
    for (const ImGuiWindow* p = ImGui::FindWindowByID(r.window); p; p = p == p->RootWindow ? nullptr : p->ParentWindow) {
      if (panel && p->ID == panel) {
        here = true;
        break;
      }
      if (std::find(scrolling.begin(), scrolling.end(), p->ID) != scrolling.end()) under = p;
    }
    if (!here) continue;
    if (!under) {
      if (r.last) pinned.push_back(r.id);
      else if (std::none_of(items.begin(), items.end(), [&](const a11y::FocusItem& f) { return f.id == r.id; }))  // (a field of several lines is two items with one id: one stop)
        items.push_back(itemOf(r.id, r.window, r.bb, r.layer));
      continue;
    }
    const float x = std::max(r.bb.Min.x, under->InnerRect.Min.x), y = std::max(r.bb.Min.y, under->InnerRect.Min.y);
    const a11y::FocusItem at = itemOf(under->ID, under->ID, ImRect(x, y, x + r.bb.GetWidth(), y + r.bb.GetHeight()), r.layer);  // (a panel in a card: read with that card)
    const auto known = std::find(inner.begin(), inner.end(), under->ID);
    if (known == inner.end()) inner.push_back(under->ID), items.push_back(at);
    else
      for (a11y::FocusItem& f : items)
        if (f.id == under->ID && (at.y0 < f.y0 || (at.y0 == f.y0 && at.x0 < f.x0))) f = at;
  }
  for (size_t k : a11y::focusOrder(items)) {
    if (std::find(inner.begin(), inner.end(), items[k].id) == inner.end()) out.push_back(items[k].id);
    else
      for (ImGuiID id : tabOrder(items[k].id)) out.push_back(id);
  }
  out.insert(out.end(), pinned.begin(), pinned.end());
  return out;
}

// Tab came to a scrolled panel: it goes to its start (Shift+Tab: its end) first, and to the control there once it is drawn.
struct PanelEntry {
  ImGuiID panel = 0;
  int dir = 1, frames = 0;
} gPanelEntry;

bool enterPanel(ImGuiID from, ImGuiID to, int dir) {
  const ImGuiWindow* a = nullptr;
  ImGuiWindow* b = nullptr;
  for (const Rec& r : gPrev) {
    if (r.id == from) a = ImGui::FindWindowByID(r.window);
    if (r.id == to) b = ImGui::FindWindowByID(r.window);
  }
  gPanelEntry = {};
  for (; b && b != b->RootWindow; b = b->ParentWindow) {  // (a panel in a panel: both)
    bool holds = false, scrolls = false;
    for (const ImGuiWindow* p = a; p && !holds; p = p == p->RootWindow ? nullptr : p->ParentWindow) holds = p == b;
    if (holds) break;
    for (const Rec& r : gPrev) scrolls = scrolls || (r.window == b->ID && r.away);
    if (!scrolls || (dir > 0 ? b->Scroll.x <= 0 && b->Scroll.y <= 0 : b->Scroll.x >= b->ScrollMax.x && b->Scroll.y >= b->ScrollMax.y)) continue;
    ImGui::SetScrollX(b, dir > 0 ? 0 : b->ScrollMax.x);
    ImGui::SetScrollY(b, dir > 0 ? 0 : b->ScrollMax.y);
    gPanelEntry = {b->ID, dir, 2};
  }
  return gPanelEntry.frames > 0;
}

void tab(int dir) {
  if (typingIn()) ImGui::ClearActiveID();  // K-637: Tab ends the typing and goes on from the field
  const std::vector<ImGuiID> order = tabOrder();
  if (order.empty()) return;
  const ImGuiID cur = GImGui->NavId ? GImGui->NavId : gItem;
  const auto at = std::find(order.begin(), order.end(), cur);
  const size_t n = order.size(), k = static_cast<size_t>(at - order.begin());
  const ImGuiID to = at == order.end() ? (dir < 0 ? order.back() : order.front()) : order[dir < 0 ? (k + n - 1) % n : (k + 1) % n];
  if (!enterPanel(cur, to, dir)) focusItem(to);
}

void cyclePane(int dir) {
  if (ImGuiWindow* m = topModal()) {  // K-637: a modal dialog keeps the focus
    if (basePane() != m->ID || !gOn) enterDialog(m, dir);
    return;
  }
  if (!gOn && GImGui->NavWindow && openDialog(GImGui->NavWindow->RootWindow)) {  // the dialog in front first
    enterDialog(GImGui->NavWindow->RootWindow, dir);
    return;
  }
  if (ImGuiWindow* o = gOn ? nullptr : openOverlay(false)) {
    enterDialog(o, dir);
    return;
  }
  ImGuiContext& g = *GImGui;
  std::vector<ImGuiWindow*> wins;
  std::vector<int> ranks;
  int current = -1;
  const ImGuiID from = basePane();
  for (ImGuiWindow* w : g.Windows) {
    if (!isPaneWindow(w)) continue;
    const Overlay* o = overlayOf(w);
    const ImGuiWindow* leads = o ? ImGui::FindWindowByID(o->leads) : nullptr;
    const int r = !o ? 2 * rankOf(w) + 1 : isPaneWindow(leads) && rankOf(leads) >= 0 ? 2 * rankOf(leads) : 1 << 20;  // (just before the window it points at)
    if (r < 0) continue;
    if (w->ID == from) current = static_cast<int>(wins.size());
    wins.push_back(w);
    ranks.push_back(r);
  }
  const int next = a11y::nextPane(ranks, gOn ? current : -1, dir);
  if (next < 0) return;
  ImGuiWindow* w = wins[static_cast<size_t>(next)];
  enter(w, dir);
}

// K-630, K-637: at the start of a frame, before the keys: a list or dialog that closed gives the focus back, one that opened takes it.
void followPlaces() {
  std::vector<ImGuiID> now;
  ImGuiWindow* opened = nullptr;
  for (ImGuiWindow* w : GImGui->Windows)
    if (!(w->Flags & ImGuiWindowFlags_Popup) && openDialog(w)) {
      now.push_back(w->ID);
      if (std::find(gDialogsSeen.begin(), gDialogsSeen.end(), w->ID) == gDialogsSeen.end() && (overlayOf(w) || (GImGui->NavWindow && GImGui->NavWindow->RootWindow == w))) opened = w;
    }
  gDialogsSeen.swap(now);
  const bool had = gOn;  // (the wizard's last page opens the tour: it goes on there)
  while (!gHeld.empty()) {
    const Held h = gHeld.back();
    const ImGuiWindow* was = ImGui::FindWindowByID(h.place);
    if (openDialog(was) || openList(was)) break;
    gHeld.pop_back();
    if (!gOn || gPane != h.place) continue;  // (a click ended it, or the focus is elsewhere)
    ImGuiWindow* back = h.on ? ImGui::FindWindowByID(h.pane) : nullptr;
    if (!isPlace(back) && !isList(back)) {  // (a list under it closed too: the next round gives back what that one held)
      leave();
      continue;
    }
    const ImGuiWindow* nav = GImGui->NavWindow ? placeOf(GImGui->NavWindow) : nullptr;
    if (isList(was) && nav && nav != back && nav != was && nav->WasActive) {  // its row opened another window: that one stays in front
      gPane = back->ID, gItem = h.item;
      continue;
    }
    if (isList(back)) gPane = back->ID;
    else enter(back, +1);
    if (h.item) gItem = gPendingItem = h.item, gPickFirst = false;
  }
  ImGuiWindow* top = topPlace();
  if (opened && overlayOf(opened) && !gOn && !had && !typingIn()) ImGui::FocusWindow(opened);  // (the first Tab starts there)
  if (!gOn && !(had && opened && overlayOf(opened))) return;
  if (top && gPane != top->ID) isList(top) ? enterList(top) : enterDialog(top, +1), gOpened = true, gOpenedAt = ImGui::GetFrameCount();
  else if (!top && opened && gPane != opened->ID) enterDialog(opened, +1), gOpened = true, gOpenedAt = ImGui::GetFrameCount();
}

// The focus in an overlay() window stays there while the page changes: a control that is gone hands it to the one in its
// place (Next, on the last page Done), else to the first stop; and a window it brought up itself does not take the keys.
void keepOverlay() {
  ImGuiWindow* pane = gOn ? ImGui::FindWindowByID(gPane) : nullptr;
  if (ImGuiWindow* o = openOverlay(false); o && ImGui::GetFrameCount() <= gHoldOverlay && GImGui->NavWindow && placeOf(GImGui->NavWindow) != o &&
                                           !(GImGui->NavWindow->Flags & ImGuiWindowFlags_Popup)) {
    ImGui::FocusWindow(o);
    if (pane == o && gItem && !gPickFirst) focusItem(gItem);
  }
  if (!overlayOf(pane)) return;
  if (gItem && !gPickFirst && !gPendingItem && !gPrev.empty()) {
    static ImVec2 at;  // its middle, while it was there
    ImGuiID here = 0;
    bool there = false;
    for (const Rec& r : gPrev) {
      if (r.id == gItem) at = r.bb.GetCenter(), there = true;
      else if (r.root == gPane && r.bb.Contains(at)) here = r.id;
    }
    if (!there && here) focusItem(here);
    else if (!there) gPickFirst = true, gPickDir = +1, gStartAt = 0;
  }
}

}  // namespace

bool controlFocus() { return gOn; }

void overlay(bool locks, const ImGuiWindow* leads) {
  const ImGuiID id = ImGui::GetCurrentWindow()->RootWindow->ID;
  auto o = std::find_if(gOverlays.begin(), gOverlays.end(), [&](const Overlay& x) { return x.window == id; });
  if (o == gOverlays.end()) o = gOverlays.insert(o, Overlay{});
  *o = {id, locks, leads && leads->RootWindow ? leads->RootWindow->ID : 0, o->first, ImGui::GetFrameCount()};
}

void holdOverlay() { gHoldOverlay = ImGui::GetFrameCount() + 4; }

void startHere() { gStart = {ImGui::GetCurrentWindow()->RootWindow->ID, 0, true}; }

void firstStop() {
  for (Overlay& o : gOverlays)
    if (o.window == ImGui::GetCurrentWindow()->RootWindow->ID) o.first = ImGui::GetItemID();
}

namespace {
struct Queued {
  ImGuiID item = 0;
  Remote kind = Remote::None;
  double value = 0;
  int frame = 0;
};
Queued gRemote[8];  // a fixed few: a screen reader sends one request at a time
}  // namespace

void focusRemote(ImGuiID item, ImGuiID window, ImGuiID root, ImVec2 mn, ImVec2 mx) {
  ImGuiWindow* w = ImGui::FindWindowByID(window);
  ImGuiWindow* top = ImGui::FindWindowByID(root);
  if (!item || !w || !top) return;
  gOn = true;
  gPane = top->ID;
  gPaneName = ui::stableWindowName(top->Name);
  gPickFirst = false;
  gItem = item;
  gPendingItem = item;  // as Ctrl+F6 then Tab: the pane's window first, the control once the pane's items are recorded
  ImGui::FocusWindow(top);
  bool free = false;
  const bool paged = inPage(w, &free);
  if (!free) scrollShown(w, ImRect(mn, mx), paged ? gPage : 0);
  imhook::setA11yItemHook(&onItem);
}

void queueRemote(ImGuiID item, Remote kind, double value) {
  if (!item || kind == Remote::None) return;
  const int now = ImGui::GetFrameCount();
  Queued* slot = &gRemote[0];
  for (Queued& q : gRemote) {
    if (q.item == item || q.kind == Remote::None || now - q.frame > 3) {
      slot = &q;
      break;
    }
    if (q.frame < slot->frame) slot = &q;  // all busy: the oldest goes
  }
  *slot = Queued{item, kind, value, now};
}

RemoteRequest takeRemote(ImGuiID item) {
  RemoteRequest out;
  if (switchedOff()) return out;  // K-637: (its request runs out)
  const int now = ImGui::GetFrameCount();
  for (Queued& q : gRemote) {
    if (q.kind == Remote::None) continue;
    if (now - q.frame > 3) {  // nothing took it (the control is not drawn now)
      q = Queued{};
      continue;
    }
    if (q.item == item) {
      out.kind = q.kind, out.value = q.value;
      q = Queued{};
      break;
    }
  }
  return out;
}

void afterRows(ImGuiID item) {
  if (gOn && !gCur.empty() && gCur.back().id == item) gCur.back().last = true;
}

bool menuAsked() {
  const ImGuiContext& g = *GImGui;
  const ImGuiID item = g.LastItemData.ID;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) return true;
  if (!item || g.NavOpenContextMenuItemId != item || !ImGui::IsItemFocused()) return false;
  // The menu opened now hangs at the control (ImGui::OpenPopup asks the focused window where that is).
  if (ImGuiWindow* w = g.NavWindow) w->NavRectRel[g.NavLayer] = ImGui::WindowRectAbsToRel(w, g.LastItemData.Rect);
  return true;
}

void drop(ImGuiID item) {
  if (!gCur.empty() && gCur.back().id == item) gCur.pop_back();
}

void noteKnob(ImGuiID item) {
  if (!gOn || gCur.empty() || gCur.back().id != item) return;
  gCur.back().knob = true;
}
void noteFace(ImVec2 centre, float radius) {
  if (!gOn || !gItem) return;
  for (auto r = gCur.rbegin(); r != gCur.rend(); ++r)
    if (r->knob) {  // (a face is drawn right after its own item)
      const ImVec2 c = r->bb.GetCenter();
      if (r->id == gItem && std::fabs(c.x - centre.x) < 1.5f && std::fabs(c.y - centre.y) < 1.5f) r->face = radius;
      return;
    }
}
bool noteRow(ImGuiID item) {
  if (!gOn) return false;
  if (!gCur.empty() && gCur.back().id == item) gCur.back().list = true;
  return gItem == item;
}

void noteFlatKnob(ImGuiID item, ImVec2 c, float radius, float norm, const char* icon, const theme::KnobSeat& seat) {
  if (!gOn || gCur.empty() || gCur.back().id != item) return;
  Rec& r = gCur.back();
  r.c = c, r.radius = radius, r.norm = norm, r.icon = icon, r.seat = seat, r.face = radius;
}
const char* paneName() { return gOn ? gPaneName.c_str() : ""; }
ImGuiID focusedItem() { return gOn ? gItem : 0; }

void part(int n, bool reach) {
  gPart = n;
  gPage = reach ? ImGui::GetCurrentWindow()->ID : 0;
}
int partLayer() { return -gPart; }  // (a higher layer is read first)

bool focusedRect(ImVec2* mn, ImVec2* mx, ImGuiID* window, int* partOf) {
  if (gOn && gItem)
    for (const Rec& r : gPrev)
      if (r.id == gItem) {
        const a11y::FocusItem at = itemOf(r.id, r.window, r.bb, 0);
        *mn = ImVec2(at.x0, at.y0), *mx = ImVec2(at.x1, at.y1), *window = r.window;
        if (partOf) *partOf = -r.layer;
        return true;
      }
  return false;
}
ImGuiID focusedPane() {  // (its window in the tree: a submenu's rows are under its first menu's)
  const ImGuiWindow* w = gOn ? ImGui::FindWindowByID(gPane) : nullptr;
  return w && w->RootWindow ? w->RootWindow->ID : gOn ? gPane : 0;
}

bool takes(const keys::Chord& c) {
  using keys::Key;
  // K-476 M9(5): while Pick on screen waits, Tab, Enter and Esc are the pick's (no command runs on them).
  if (lfoui::picking() && !(c.mods & (keys::kCtrl | keys::kAlt | keys::kCmd)) && (c.key == Key::Tab || c.key == Key::Enter || c.key == Key::Escape)) return true;
  if (!gOn) return false;
  const bool grid = gGridNow || gGridPrev;
  if (c.key == Key::Space && (gSpaceNow || gSpacePrev)) return false;  // a grid that plays on Space (piano roll, playlist)
  if (grid && (c.key == Key::Up || c.key == Key::Down || c.key == Key::Left || c.key == Key::Right || c.key == Key::Enter ||
               c.key == Key::Delete || c.key == Key::Backspace || (c.key == Key::Insert && gPoint.frame >= ImGui::GetFrameCount() - 1)))
    return true;  // the grid's cursor takes its keys with any modifier (the editor's own arrow commands wait)
  if (c.mods & (keys::kCtrl | keys::kAlt | keys::kCmd)) return false;  // Ctrl / Cmd / Alt chords keep their commands
  switch (c.key) {
    case Key::Tab: case Key::Space: case Key::Enter: case Key::Escape: case Key::Up: case Key::Down: case Key::Left:
    case Key::Right: case Key::Home: case Key::End: case Key::PageUp: case Key::PageDown: case Key::Delete: case Key::Backspace:
      return true;
    default:
      return false;
  }
}

namespace {

// A tap of Alt alone: Alt went down and up with no other key or button in between.
bool altTapped() {
#if defined(__APPLE__)
  return false;  // macOS: the system menu bar has its own keys
#else
  static bool armed = false, wasDown = false;
  ImGuiIO& io = ImGui::GetIO();
  const bool altDown = io.KeyAlt;
  bool other = io.KeyCtrl || io.KeyShift || io.KeySuper || io.WantTextInput || io.MouseWheel != 0 || io.MouseWheelH != 0;
  for (int b = 0; b < 5 && !other; ++b) other = io.MouseDown[b];
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !other; ++k) {
    const ImGuiKey key = static_cast<ImGuiKey>(k);
    if (key == ImGuiKey_LeftAlt || key == ImGuiKey_RightAlt || key == ImGuiKey_ReservedForModCtrl || key == ImGuiKey_ReservedForModShift ||
        key == ImGuiKey_ReservedForModAlt || key == ImGuiKey_ReservedForModSuper)
      continue;
    other = ImGui::IsKeyDown(key);
  }
  bool tapped = false;
  if (altDown && !wasDown) armed = !other;      // Alt went down on its own
  else if (altDown && other) armed = false;     // something else joined it
  else if (!altDown && wasDown) tapped = armed && !other;  // let go: a tap when nothing else was used
  if (!altDown) armed = false;
  wasDown = altDown;
  return tapped;
#endif
}

void focusMenuBar() {
  ImGuiWindow* bar = ImGui::FindWindowByName("##topbar");
  if (!bar || !isPaneWindow(bar)) return;
  gOn = true;
  gPane = bar->ID;
  gPaneName = ui::stableWindowName(bar->Name);
  gItem = 0;
  gPickFirst = true;
  gPickDir = 1;
  ImGui::FocusWindow(bar);
  imhook::setA11yItemHook(&onItem);
}

}  // namespace

// K-475 A9 (a11y.keyHints): while control focus is on, the hint bar names the keys of what has focus (unless the mouse
// moved since: then what it points at keeps the bar).
static int gProbe = 0;  // the control probe (below; it reads as a dialog's): 1 switched on, 2 off
static void keyHint(App& a) {
  if (!gOn || gMouseMoved || !a.settings.getBool("a11y.keyHints")) return;
  const Rec* r = nullptr;
  for (const Rec& x : gPrev)
    if (x.id == gItem) r = &x;
  if (isList(ImGui::FindWindowByID(gPane))) {  // a list or menu the control opened: Esc closes it (a field or a dial in one: no keys to name)
    if (!typingIn() && !(r && (r->input || r->knob))) a.setHint(i18n::tr(i18n::N_("Up / Down: choose, Enter: take it, Esc: close the list")));
    return;
  }
  if (!r) {  // (one literal call: tests/test_keycaps_texts.cpp reads every sentence with its keys)
    a.setHint(keys::withKeys(i18n::N_("Tab: the pane's first control, %s: next pane, Esc: leave"), {keys::cmdKey("a11y.nextPane", "Ctrl+F6")}));
    return;
  }
  if ((openDialog(ImGui::FindWindowByID(gPane)) || gProbe) && !r->graph && !r->grid) {  // K-637: Esc closes a dialog
    a.setHint(i18n::tr(r->off  ? i18n::N_("Not available now, Tab: next control, Esc: close the window")
                       : r->knob ? i18n::N_("Arrows: adjust (Shift: finer), Page Up / Page Down: coarse, Home / End: the limits, Tab: next control, Esc: close the window")
                                  : i18n::N_("Space or Enter: press, Tab: next control, Esc: close the window")));
    return;
  }
  if (r->graph && gPoint.frame >= ImGui::GetFrameCount() - 1) {
    a.setHint(gPoint.words + "   (" + i18n::tr(gPoint.moving ? i18n::N_("Arrows: move the point (Shift: finer), Enter: keep, Esc: put it back")
                                               : !gPoint.points ? i18n::N_("Insert: add a point, Tab: next control, Esc: leave")
                                               : gPoint.resizes ? i18n::N_("Left / Right: choose a point, Enter: move it, Insert: add, Delete: remove, Tab: next control")
                                               : gPoint.points > 1 ? i18n::N_("Left / Right: choose a point, Enter: move it, Tab: next control, Esc: leave")
                                                              : i18n::N_("Enter: move the point, Tab: next control, Esc: leave")) + ")");
    return;
  }
  a.setHint(i18n::tr(r->knob ? i18n::N_("Arrows: adjust (Shift: finer), Page Up / Page Down: coarse, Home / End: the limits, Tab: next control, Esc: leave")
                     : r->grid ? i18n::N_("Arrows: move the cursor, Enter: place or select, Delete: remove, Tab: next control, Esc: leave")
                               : i18n::N_("Space or Enter: press, Shift+F10: its menu, Tab: next control, Esc: leave")));
}

static int gHintFrame = -1;  // the last frame the hint line had the focused control's keys

// Dev commands "a11y probeon", "a11y probeoff": the shared controls in a small window, switched on or off (tests/k637_dialog_focus_app.py:
// what the keys and a screen reader change there). Any change is one edit of the song too, so an undo step would show.
static struct { double knob = 0.5; float slider = 0.5f, drag = 0.5f; int choice = 1, number = 5; bool check = false; } gProbed;
static void drawProbe(App& a) {
  if (!gProbe) return;
  ImGui::SetNextWindowSize(ImVec2(300, 260), ImGuiCond_Appearing);
  if (ImGui::Begin("###a11yprobe", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
    if (gProbe == 2) ImGui::BeginDisabled();
    ParamDesc d;
    d.name = "Probe", d.min = 0, d.max = 1, d.def = 0.25;
    bool changed = ui::Knob("##probeknob", &gProbed.knob, d, 16, nullptr, false);
    changed |= ImGui::SliderFloat("##probeslider", &gProbed.slider, 0, 1);
    changed |= ImGui::DragFloat("##probedrag", &gProbed.drag, 0.01f, 0, 1);
    if (ui::BeginCombo("##probelist", gProbed.choice == 0 ? "A" : gProbed.choice == 1 ? "B" : "C", 120)) {
      for (int i = 0; i < 3; ++i)
        if (ImGui::Selectable(i == 0 ? "A" : i == 1 ? "B" : "C", i == gProbed.choice)) gProbed.choice = i, changed = true;
      ImGui::EndCombo();
    }
    changed |= ImGui::InputInt("##probenumber", &gProbed.number, 0, 0);
    changed |= ImGui::Checkbox("##probecheck", &gProbed.check);
    if (gProbe == 2) ImGui::EndDisabled();
    if (changed) {
      SongInfo info = a.doc.song().info;
      info.title += ".";
      a.doc.setInfo(info);
      a.doc.endGesture();
    }
  }
  ImGui::End();
}

void hintBar(App& a) {
  drawProbe(a);
  const std::string before = a.hint;
  keyHint(a);
  if (gOn && !gMouseMoved && a.hint != before) gHintFrame = ImGui::GetFrameCount();
}

static bool gHintDev = false;
bool hintDev() { return std::exchange(gHintDev, false); }

bool hintIsKeys(const ImGuiWindow** modal) {
  const ImGuiWindow* m = topModal();
  if (modal) *modal = m && basePane() == m->ID ? m : nullptr;
  return gHintFrame == ImGui::GetFrameCount();
}

// K-869: ImGui decides at the start of a frame which control a press (Space, Enter) goes to, before the focus moves here. On a slow
// computer Tab and Space, or two Enters, come in one frame: the press went to the control before (Don't save for Cancel).
namespace {
enum class Press { None, First, After };  // this frame's press: none, before any other key, after a key that may have moved the focus

Press pressOfFrame() {
  bool other = false;
  for (const ImGuiInputEvent& e : GImGui->InputEventsTrail) {
    if (e.Type != ImGuiInputEventType_Key || !e.Key.Down || (e.Key.Key >= ImGuiKey_LeftCtrl && e.Key.Key <= ImGuiKey_RightSuper) || (e.Key.Key & ImGuiMod_Mask_)) continue;
    if (e.Key.Key == ImGuiKey_Space || e.Key.Key == ImGuiKey_Enter || e.Key.Key == ImGuiKey_KeypadEnter) return other ? Press::After : Press::First;
    other = true;
  }
  return Press::None;
}

void dropPress() {
  ImGuiContext& g = *GImGui;
  g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = g.NavNextActivateId = 0;
}

struct { ImGuiID pane = 0; int until = 0; ImGuiActivateFlags flags = 0; } gLater;  // a press that waits for the focus to arrive

void pressNow() {
  ImGuiContext& g = *GImGui;
  if (!gLater.pane) return;
  if (!gOn || gPane != gLater.pane || g.FrameCount > gLater.until) gLater.pane = 0;
  else if (!gPickFirst && !g.ActiveId && !g.NavActivateId && g.NavId && g.NavWindow && placeOf(g.NavWindow)->ID == gPane)
    g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = g.NavId, g.NavActivateFlags = gLater.flags, gLater.pane = 0;
}

void placePress(ImGuiID was, bool opening) {
  ImGuiContext& g = *GImGui;
  const Press press = gOn ? pressOfFrame() : Press::None;
  if (press == Press::None) return;
  const ImGuiWindow* modal = g.OpenPopupStack.Size ? g.OpenPopupStack.back().Window : nullptr;
  if (modal && !(modal->Flags & ImGuiWindowFlags_Modal)) modal = nullptr;
  const bool dialog = openDialog(ImGui::FindWindowByID(gPane));
  if ((modal && gPane != modal->ID) || (dialog && (opening || (gPickFirst && gOpened)))) {  // a question that does not show its focus yet takes none
    dropPress();
    if (!g.IO.WantTextInput) ownKeys(kOwner, kPressKeys);
    return;
  }
  const bool moved = g.NavId != was || g.NavMoveSubmitted, starts = dialog && gPickFirst;
  if (press == Press::After && (starts || (moved && (g.NavActivateId || g.NavNextActivateId)))) {
    gLater = {gPane, g.FrameCount + 4, g.NavActivateFlags};
    dropPress();
    if (starts && !g.IO.WantTextInput) ownKeys(kOwner, kPressKeys);
  } else if (press == Press::First && g.NavId != was && g.NavNextActivateId) {
    g.NavNextActivateId = g.NavActivateId ? 0 : was;
  }
}
}  // namespace

static void moveFocus(App& a);

void beginFrame(App& a) {
  pressNow();
  const ImGuiID was = GImGui->NavId;
  const bool opening = gPickFirst && gOpened;
  moveFocus(a);
  placePress(was, opening);
}

static void moveFocus(App& a) {
  part(0);
  gFocusW = std::clamp(static_cast<float>(a.settings.getNumber("a11y.focusWidth")), 2.0f, 4.0f);  // K-475 A9
  if (!gOn) gMouseMoved = false;
  else if (ImGui::GetIO().MouseDelta.x != 0.0f || ImGui::GetIO().MouseDelta.y != 0.0f) gMouseMoved = true;
  gPrev.swap(gCur);
  if (gPanelEntry.frames > 0 && --gPanelEntry.frames == 0) {
    const std::vector<ImGuiID> own = tabOrder(gPanelEntry.panel);
    if (gOn && !own.empty()) focusItem(gPanelEntry.dir > 0 ? own.front() : own.back());
  }
  gCur.clear();
  gGridPrev = gGridNow, gSpacePrev = gSpaceNow;
  gGridNow = gSpaceNow = false;
  ImGuiIO& io = ImGui::GetIO();
  if (gDevTop) {
    gDevTop = false;
    for (int i = GImGui->Windows.Size - 1; i >= 0; --i)
      if (ImGuiWindow* w = GImGui->Windows[i]; isPaneWindow(w) && rankOf(w) > 0) {
        gOn = true, gPane = w->ID, gPaneName = ui::stableWindowName(w->Name), gItem = 0, gPickFirst = true, gPickDir = 1;
        ImGui::FocusWindow(w);
        imhook::setA11yItemHook(&onItem);
        break;
      }
  }
  followPlaces();
  keepOverlay();
  ImGuiWindow* modal = topModal();
  auto paneKey = [&](const char* id) { return modal ? keys::pressedInText(id) : keys::pressed(id); };  // (a dialog often opens with a field to type in)
  if (paneKey("a11y.nextPane")) cyclePane(+1);
  else if (paneKey("a11y.previousPane")) cyclePane(-1);
  else if (keys::pressed("a11y.menuBar") || altTapped()) {
    if (!modal) focusMenuBar();
  } else if (!gOn && !lfoui::picking() && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper) {
    // K-637: Tab alone starts control focus in a dialog (in the panes it keeps its other jobs).
    ImGuiWindow* front = modal ? modal : GImGui->NavWindow ? GImGui->NavWindow->RootWindow : nullptr;
    bool fieldTakes = false;
    const ImGuiID field = typingIn(&fieldTakes);
    if (!fieldTakes && openDialog(front)) {
      ImGui::SetKeyOwner(ImGuiKey_Tab, kOwner);  // (ImGui's own Tab, from field to field, steps aside)
      if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        enterDialog(front, io.KeyShift ? -1 : +1);
        if (field) ImGui::ClearActiveID(), gItem = gStartAt = field, gPickFirst = true, gPickDir = io.KeyShift ? -1 : +1;
        return;
      }
    }
  }
  if (!gOn) return;
  ImGuiWindow* pane = ImGui::FindWindowByID(gPane);
  if (!isPlace(pane)) {  // the pane closed
    leave();
    return;
  }
  // A click anywhere, or Esc with nothing else open, ends control focus.
  for (int b = 0; b < 3; ++b)
    if (ImGui::IsMouseClicked(b)) {
      leave();
      return;
    }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !gPopupUp && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
      !ImGui::GetActiveID() && !openDialog(pane) /* (K-637: it closes the dialog) */ && !(gPoint.moving && gPoint.frame >= ImGui::GetFrameCount() - 1)) {  // (a point picked up: Esc puts it back)
    leave();
    return;
  }
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  // ImGui's own navigation frame (around a focused child region, and in the accent) steps aside: endFrame()
  // draws the one pane outline and the one control outline. Restored by applyImGuiStyle on the next theme apply
  // and by leave().
  ImGui::GetStyle().Colors[ImGuiCol_NavCursor].w = 0.0f;
  bool fieldTakesTab = false;
  typingIn(&fieldTakesTab);
  // ImGui's own tabbing (drawing order) steps aside: ours reads. Locked: a plugin editor or view with a Tab of its own asks for
  // the key without an owner (Plasma went to its other view under the focus, which was lost).
  if (!fieldTakesTab) ImGui::SetKeyOwner(ImGuiKey_Tab, kOwner, ImGuiInputFlags_LockThisFrame);
  {  // K-475 A7b: ImGui's own navigation holds nothing outside the focused pane (its activation keys would press a control
     // left behind in another pane: the keyboard model's control is the one that has focus)
    ImGuiContext& gc = *GImGui;
    if (gc.NavId && gc.NavWindow && placeOf(gc.NavWindow)->ID != gPane) gc.NavId = 0;
  }
  if (gPendingItem) {  // K-475 A7b
    bool known = false;
    for (const Rec& r : gPrev) known = known || r.id == gPendingItem;
    if (known) focusItem(gPendingItem), gPendingItem = 0;
  }
  // K-475: some dialogs put the keys on a field a frame or two after they opened (the name of a file to save): that stays so.
  const bool settling = gPickFirst && gOpened && !isList(pane) && ImGui::GetFrameCount() < gOpenedAt + 4;
  // A Tab pressed that early waits for the dialog's first focus and goes on from there.
  static struct { int dir = 0; ImGuiID pane = 0; } early;
  if (settling && ImGui::IsKeyPressed(ImGuiKey_Tab, false, kOwner)) early = {io.KeyShift ? -1 : +1, gPane};
  if (const ImGuiID field = settling ? typingIn() : 0; field && GImGui->ActiveIdWindow && GImGui->ActiveIdWindow->RootWindow == pane)
    gItem = field, gPickFirst = gOpened = false;
  if (gPickFirst && !settling && !gPrev.empty()) {
    const bool said = gOpened && !gStartAt && gPickDir > 0 && openDialog(pane) && gStart.window == pane->ID &&  // K-475: startHere
                      std::any_of(gPrev.begin(), gPrev.end(), [](const Rec& r) { return r.id == gStart.item && !r.off; });
    gPickFirst = gOpened = false;
    if (paneItems().empty() && gEmptySkips < 16 && !openDialog(pane)) {  // nothing to focus here (yet): the next pane that way
      ++gEmptySkips;
      cyclePane(gPickDir);
      return;
    }
    gEmptySkips = 0;
    const Overlay* over = gPickDir > 0 && !gStartAt ? overlayOf(pane) : nullptr;
    if (gStartAt) focusItem(gStartAt), gStartAt = 0;  // K-637: on from the field that was typed in
    else GImGui->NavId = openDialog(pane) ? 0 : GImGui->NavId;  // (a dialog's own first choice is not where Tab starts)
    if (over && std::any_of(gPrev.begin(), gPrev.end(), [&](const Rec& r) { return r.id == over->first; })) focusItem(over->first);
    else if (said) focusItem(gStart.item);
    else tab(openDialog(pane) ? gPickDir : +1);
  } else if (!early.dir && (!io.WantTextInput || (typingIn() && !fieldTakesTab)) && !lfoui::picking() && ImGui::IsKeyPressed(ImGuiKey_Tab, ImGuiInputFlags_Repeat, kOwner)) {  // (K-476: a pick's Tab)
    tab(io.KeyShift ? -1 : +1);
  }
  if (early.dir && !gPickFirst) {
    if (early.pane == gPane && !fieldTakesTab) tab(early.dir);
    early = {};
  }
  const bool list = isList(pane);
  if (list && !typingIn() && openDialog(ImGui::FindWindowByID(basePane()))) {
    // K-637: Enter is the list's alone; the dialog under it pressed its default button as well. (Esc: keys::escapeFrameBegin.)
    const bool press = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    ownKeys(gPane, kPressKeys);
    ImGui::SetKeyOwner(ImGuiKey_Escape, gPane);  // (else ImGui closes the list before escapeFrameBegin sees it)
    if (press && GImGui->NavId) ImGui::ActivateItemByID(GImGui->NavId);
  }
  ImGuiContext& g = *GImGui;
  if (g.NavId && g.NavWindow && placeOf(g.NavWindow)->ID == gPane) {  // arrows moved it
    if (g.NavId != gItem && openDialog(pane))
      for (const Rec& r : gPrev)
        if (ImGuiWindow* w = r.id == g.NavId ? ImGui::FindWindowByID(r.window) : nullptr) scrollTo(r, w);
    gItem = g.NavId;
  }
  // K-475 A5: arrows between controls ImGui's own navigation cannot leave (InvisibleButtons: rack steps, pads,
  // strip buttons); knobs and grids take their arrows themselves.
  const Rec* focused = nullptr;
  for (const Rec& r : gPrev)
    if (r.id == gItem) focused = &r;
  // ImGui calls an item the keys are on "hovered": a graph would read out the place of a pointer that is elsewhere.
  if (focused && focused->graph) g.NavHighlightItemUnderNav = false;
  // A focused knob or graph has its keys to itself from here on, whatever window looks at them first or last (Delete in an
  // open Braid card reset the knob and removed the device). With Ctrl, Alt or Super they stay everybody's.
  if (focused && focused->off) {  // K-637: switched off: Enter and Space went into a greyed field and typed there
    ownKeys(gItem, kPressKeys);
    ImGui::SetKeyOwner(ImGuiKey_Space, gItem);
    g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = g.NavNextActivateId = 0;  // (a press asked for it by code)
  } else if (focused && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper) {
    // K-637: in a dialog Enter is the focused control's alone (many dialogs press their default button on any Enter).
    if (!focused->knob && !focused->grid && !focused->graph && openDialog(pane) && !typingIn() &&
        GImGui->NavId == gItem) {
      const bool press = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
      ownKeys(gItem, kPressKeys);
      if (press) ImGui::ActivateItemByID(gItem);
    }
    if (focused->knob) ownKeys(gItem, kKnobKeys);
    if (focused->graph) {
      ownKeys(gItem, kGraphKeys);
      if (gPoint.moving) ImGui::SetKeyOwner(ImGuiKey_Escape, gItem, ImGuiInputFlags_LockThisFrame);
    }
  }
  if (focused && focused->list) {  // its list moves the choice, and the focus with it
    for (ImGuiKey k : {ImGuiKey_UpArrow, ImGuiKey_DownArrow}) ImGui::SetKeyOwner(k, kOwner);
  } else if (focused && focused->noNav && !focused->knob && !focused->grid && !focused->graph && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper) {
    static const std::pair<ImGuiKey, a11y::Dir> kArrows[] = {{ImGuiKey_LeftArrow, a11y::Dir::Left}, {ImGuiKey_RightArrow, a11y::Dir::Right},
                                                             {ImGuiKey_UpArrow, a11y::Dir::Up}, {ImGuiKey_DownArrow, a11y::Dir::Down}};
    for (const auto& [key, dir] : kArrows) {
      ImGui::SetKeyOwner(key, kOwner);
      if (ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, kOwner))
        if (const uint32_t next = a11y::nearestInDirection(paneItems(gItem), gItem, dir)) focusItem(next);
    }
  }
}

void claimPress() {
  // K-475: the Enter that is about to press the focused control has done its one thing: no dialog that control opens sees it.
  const ImGuiContext& g = *GImGui;
  const ImGuiID item = g.NavActivateId;
  if (!gOn || !item || g.ActiveId == item || g.IO.WantTextInput) return;  // (Enter that ends typing stays the dialog's too)
  if (std::none_of(gPrev.begin(), gPrev.end(), [&](const Rec& r) { return r.id == item && !r.off; })) return;  // it is gone: nothing is pressed
  for (ImGuiKey k : kPressKeys)
    if (ImGui::IsKeyPressed(k, ImGuiInputFlags_None, item)) ImGui::SetKeyOwner(k, item, ImGuiInputFlags_LockThisFrame);
}

// The outlines' stroke in pixels: a11y.focusWidth design px at the interface size (at least that many).
namespace {
float outlineWidth() { return std::max(gFocusW, std::round(gFocusW * ImGui::GetFontSize() / theme::kFontBody)); }

// The outline round the focused pane. K-637: none round a list or a modal dialog, which has the keys anyway: its control's ring is enough.
bool paneFrame(const ImGuiWindow* pane) { return pane && !(pane->Flags & ImGuiWindowFlags_Popup) && !overlayOf(pane); }
}  // namespace

void endFrame() {
  gPopupUp = GImGui->OpenPopupStack.Size > 0;
  if (!gOn) return;
  const auto& P = theme::pal();
  ImGuiWindow* pane = ImGui::FindWindowByID(gPane);
  if (!pane) return;
  ImDrawList* fg = ImGui::GetForegroundDrawList(pane->Viewport);
  const float t2 = outlineWidth();  // a11y.focusWidth logical px
  constexpr int kRound = 64;  // a ring's segments (ImGui's own count shows corners at 200 %)
  if (!topPlace() && paneFrame(pane))  // (it would cross a list that hangs over the pane's edge)
    fg->AddRect(ImVec2(pane->Pos.x + 1, pane->Pos.y + 1), ImVec2(pane->Pos.x + pane->Size.x - 1, pane->Pos.y + pane->Size.y - 1), P.focus, 0, 0, t2);
  // In a plugin editor drawn at another size the ring stands where the picture shows the control, as wide as anywhere, inside
  // the part that shows. (Only the item's own window: its neighbours, for the ring's room.)
  static std::vector<Rec> shown;  // (kept: no allocation while the focus stays)
  ImGuiID in = 0;
  for (const Rec& r : gCur)
    if (r.id == gItem) in = r.window;
  edzoomui::Shown at;
  const bool scaled = edzoomui::shownAt(ImGui::FindWindowByID(in), at);
  auto place = [&](ImVec2 p) { return scaled ? edzoomui::toScreen(at, p) : p; };
  shown.clear();
  for (const Rec& r : gCur)
    if (r.window == in) {
      shown.push_back(r);
      shown.back().bb = ImRect(place(r.bb.Min), place(r.bb.Max));
    }
  const bool cut = scaled && at.clipped;
  if (cut) fg->PushClipRect(at.clipMin, at.clipMax);
  for (const Rec& r : shown)
    if (r.id == gItem && !r.away) {
      if (r.grid) break;  // a grid editor marks its own cursor cell (one outline: the pane's)
      const float w = r.bb.GetWidth(), h = r.bb.GetHeight();
      if (r.knob && std::fabs(w - h) < std::max(w, h) * 0.25f) {  // a round knob: a ring just outside its arc
        // 2 design px clear of every neighbouring control and of its region's edge (a11y::focusRingRadius,
        // test_k475_keys).
        const float s = ImGui::GetFontSize() / theme::kFontBody, half = std::max(w, h) * 0.5f;
        std::vector<a11y::FocusItem> near;
        const ImVec2 c = r.bb.GetCenter();
        for (const Rec& o : shown)
          if (o.id != r.id && o.window == r.window && std::fabs(o.bb.GetCenter().x - c.x) < half * 6 && std::fabs(o.bb.GetCenter().y - c.y) < half * 6)
            near.push_back({o.id, o.bb.Min.x, o.bb.Min.y, o.bb.Max.x, o.bb.Max.y, false});
        a11y::FocusItem clip{};
        if (ImGuiWindow* iw = ImGui::FindWindowByID(r.window)) {
          ImRect edge(place(iw->ClipRect.Min), place(iw->ClipRect.Max));
          if (cut) edge.ClipWith(ImRect(at.clipMin, at.clipMax));
          clip = {0, edge.Min.x, edge.Min.y, edge.Max.x, edge.Max.y, false};
        }
        // Where the full ring has no room, an inset ring on the face (a ring squeezed between would cross the knob's
        // own value arc, which reaches past its item).
        // its outer edge one 2 px stroke past the knob (labels sit ItemInnerSpacing away); K-475 A9: a wider stroke
        // (a11y.focusWidth) grows inward over the knob's rim, so the label keeps its clearance
        // Its inner edge stays off the value ring by 1 px and their soft edges, where the neighbours leave the room.
        const float reach = std::min(t2, std::max(2.0f, std::round(2.0f * s))) - t2 * 0.5f, tight = half + reach;
        const float px = 1.0f / std::max(1.0f, ImGui::GetMainViewport()->FramebufferScale.x);
        const float face = r.face > 0 ? r.face * (scaled ? at.z : 1.0f) : half;  // (most fill their item)
        const float want = std::max(half, face + std::max(1.0f, 1.5f * px)) + reach;
        const float inset = half - t2 * 0.5f - s, rad = a11y::focusRingRadius(c.x, c.y, want, tight, inset, t2, 2.0f * s, near, clip);
        // A small flat knob has no room on its face either (the value ring, then the cap with its symbol): its cap shows
        // the focus, whatever the outline's width.
        const float flat = r.radius * (scaled ? at.z : 1.0f);
        if (rad == inset && flat > 0 && flat < 12.0f * s) ui::DrawFocusedCap(fg, place(r.c), flat, r.norm, r.icon, r.seat);
        else fg->AddCircle(c, rad, P.focus, kRound, t2);
      } else {
        bool row = false;  // a list's rows touch: the ring stays inside its row's height, clear of the words above and below
        if (isList(pane))
          for (const Rec& o : shown)
            row = row || (o.id != r.id && o.window == r.window && o.bb.Min.x < r.bb.Max.x && o.bb.Max.x > r.bb.Min.x &&
                          (std::fabs(o.bb.Min.y - r.bb.Max.y) < 1.5f || std::fabs(o.bb.Max.y - r.bb.Min.y) < 1.5f));
        const float out = row ? -t2 * 0.5f : 2.0f;
        const float side = row ? std::round(2.0f * ImGui::GetFontSize() / theme::kFontBody) : 2.0f;  // (and beside the row's first letter)
        fg->AddRect(ImVec2(r.bb.Min.x - side, r.bb.Min.y - out), ImVec2(r.bb.Max.x + side, r.bb.Max.y + out), P.focus, theme::radius(), 0, t2);
      }
      if (r.graph && gPoint.ring && gPoint.frame == ImGui::GetFrameCount()) {  // the chosen point; a second ring while it is picked up
        const float s = ImGui::GetFontSize() / theme::kFontBody * (scaled ? at.z : 1.0f);  // (as large as the point it stands round)
        const ImVec2 dot = place(gPoint.at);
        ImVec2 lo = r.bb.Min, hi = r.bb.Max;
        if (const ImGuiWindow* iw = ImGui::FindWindowByID(r.window)) lo = ImMax(lo, place(iw->ClipRect.Min)), hi = ImMin(hi, place(iw->ClipRect.Max));
        if (ImRect(lo, hi).Contains(dot) || (dot.x >= lo.x - 1 && dot.x <= hi.x + 1 && dot.y >= lo.y - 1 && dot.y <= hi.y + 1)) {
          const float outer = (gPoint.moving ? 13.0f : 9.0f) * s + t2 * 0.5f;
          const ImVec2 in0(r.bb.Min.x - 2 + t2 * 0.5f, r.bb.Min.y - 2 + t2 * 0.5f), in1(r.bb.Max.x + 2 - t2 * 0.5f, r.bb.Max.y + 2 - t2 * 0.5f);  // inside the outline's stroke
          const ImVec2 c(a11y::ringCentre(dot.x, outer + s, in0.x, in1.x), a11y::ringCentre(dot.y, outer + s, in0.y, in1.y));
          gRingGap = std::min(std::min(c.x - in0.x, in1.x - c.x), std::min(c.y - in0.y, in1.y - c.y)) - outer;
          gRingOff = std::hypot(dot.x - c.x, dot.y - c.y);
          if (gRingOff > 0.5f) {
            // The ring had to move in: it shows the point itself, whole, in its middle, in place of the cut one behind it.
            // K-619 (8 px of air inside graph frames): no point lies this near an outline then; remove this and ringCentre.
            fg->AddCircleFilled(c, outer + s, P.well, kRound);  // (up to the outline: nothing of the cut one shows)
            fg->AddCircleFilled(c, 4.0f * s, P.text, kRound);
            gRingOff = 0;
          }
          fg->AddCircle(c, 9.0f * s, P.focus, kRound, t2);
          if (gPoint.moving) fg->AddCircle(c, 13.0f * s, P.focus, kRound, t2);
        }
      }
      break;
    }
  if (cut) fg->PopClipRect();
}

GridInput gridKeys(ImGuiID item, ImVec2 mn, ImVec2 mx, bool spacePlays) {
  GridInput in;
  if (!gOn || !item) return in;
  // A canvas fills its pane, so the item hook left it out: it is a focus stop all the same.
  bool known = false;
  for (Rec& r : gCur)
    if (r.id == item) r.grid = true, known = true;
  if (!known)
    if (ImGuiWindow* w = GImGui->CurrentWindow)
      gCur.push_back({item, false, true, false, false, true, w->ID, placeOf(w)->ID, ImRect(mn, mx), switchedOff()});
  if (GImGui->NavId != item || switchedOff()) return in;
  in.focused = true;
  gGridNow = true, gSpaceNow = spacePlays;  // this grid leaves Space to play / stop
  static const ImGuiKey kKeys[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter,
                                   ImGuiKey_KeypadEnter, ImGuiKey_Delete, ImGuiKey_Backspace};
  for (ImGuiKey k : kKeys) ImGui::SetKeyOwner(k, item);  // ImGui's own navigation and activation step aside
  if (!spacePlays) ImGui::SetKeyOwner(ImGuiKey_Space, item);
  const ImGuiIO& io = ImGui::GetIO();
  const bool ctrl = io.KeyCtrl || io.KeySuper, shift = io.KeyShift;
  arriveAt(item);
  auto hit = [&](ImGuiKey k) { return !arrivedWith(k) && ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, item); };
  using K = a11y::GridKey;
  auto set = [&](K k) { in.has = true, in.key = k; };
  if (takeRemote(item).kind == Remote::Press) set(K::Enter);  // K-475 sweep: a screen reader pressed the grid: Enter at the cursor
  else if (hit(ImGuiKey_LeftArrow)) set(ctrl ? K::MoveLeft : shift ? K::Shorter : K::Left);
  else if (hit(ImGuiKey_RightArrow)) set(ctrl ? K::MoveRight : shift ? K::Longer : K::Right);
  else if (hit(ImGuiKey_UpArrow)) set(ctrl ? (shift ? K::OctaveUp : K::MoveUp) : K::Up);
  else if (hit(ImGuiKey_DownArrow)) set(ctrl ? (shift ? K::OctaveDown : K::MoveDown) : K::Down);
  else if (hit(ImGuiKey_Enter) || hit(ImGuiKey_KeypadEnter) || (!spacePlays && !arrivedWith(ImGuiKey_Space) && ImGui::IsKeyPressed(ImGuiKey_Space, ImGuiInputFlags_None, item))) set(K::Enter);
  else if (hit(ImGuiKey_Delete) || hit(ImGuiKey_Backspace)) set(K::Delete);
  return in;
}

GraphInput graphKeys(ImGuiID item, ImVec2 mn, ImVec2 mx, bool moving) {
  GraphInput in;
  if (!gOn || !item) return in;
  bool known = false;
  for (Rec& r : gCur)
    if (r.id == item) r.graph = true, known = true;
  if (!known)
    if (ImGuiWindow* w = GImGui->CurrentWindow) {
      Rec r{item, false, false, false, false, true, w->ID, placeOf(w)->ID, ImRect(mn, mx), switchedOff()};
      r.graph = true;
      gCur.push_back(r);
    }
  if (GImGui->NavId != item || switchedOff()) return in;
  in.focused = true;
  gGridNow = true;
  ownKeys(item, kGraphKeys);
  if (moving) ImGui::SetKeyOwner(ImGuiKey_Escape, item, ImGuiInputFlags_LockThisFrame);
  arriveAt(item);
  auto hit = [&](ImGuiKey k, bool repeat) { return !arrivedWith(k) && ImGui::IsKeyPressed(k, repeat ? ImGuiInputFlags_Repeat : ImGuiInputFlags_None, item); };
  using K = a11y::PointKey;
  auto set = [&](K k) { in.has = true, in.key = k; };
  in.fine = ImGui::GetIO().KeyShift;
  for (int k = 0; k < 4; ++k) in.held = in.held || (!arrivedWith(kGraphKeys[k]) && ImGui::IsKeyDown(kGraphKeys[k], item));
  if (takeRemote(item).kind == Remote::Press) set(K::Enter);  // a screen reader pressed the graph: pick up, or put down
  else if (hit(ImGuiKey_LeftArrow, true)) set(K::Left);
  else if (hit(ImGuiKey_RightArrow, true)) set(K::Right);
  else if (hit(ImGuiKey_UpArrow, true)) set(K::Up);
  else if (hit(ImGuiKey_DownArrow, true)) set(K::Down);
  else if (hit(ImGuiKey_Enter, false) || hit(ImGuiKey_KeypadEnter, false) || hit(ImGuiKey_Space, false)) set(K::Enter);
  else if (moving && hit(ImGuiKey_Escape, false)) set(K::Escape);
  else if (hit(ImGuiKey_Insert, false)) set(K::Insert);
  else if (hit(ImGuiKey_Delete, false) || hit(ImGuiKey_Backspace, false)) set(K::Delete);
  else if (hit(ImGuiKey_Home, false)) set(K::First);
  else if (hit(ImGuiKey_End, false)) set(K::Last);
  return in;
}

void showPoint(const std::string& words, ImVec2 at, bool ring, bool moving, int points, bool resizes) { gPoint = {ImGui::GetFrameCount(), words, at, ring, moving, points, resizes}; }
void keepPoint(bool moving) { gPoint.frame = ImGui::GetFrameCount(), gPoint.moving = moving; }

void setGridSummary(const std::string& s) {
  if (s != gGridSummary) {
    gGridSummary = s;
    if (gDevLog && !s.empty()) {
      std::printf("A11Y_GRID %s\n", s.c_str());
      std::fflush(stdout);
    }
  }
}
const std::string& gridSummary() { return gGridSummary; }

bool stepKeys(ImGuiID item, double norm, double fine, double defNorm, double* out, bool* commit) {
  if (!gOn || !item || GImGui->NavId != item || switchedOff()) {
    if (gStepItem == item && item) {  // focus moved on: the gesture ends
      gStepItem = 0;
      if (commit) *commit = true;
    }
    return false;
  }
  ownKeys(item, kKnobKeys);  // ImGui's arrow navigation leaves the focused knob's keys alone
  arriveAt(item);
  const bool shift = ImGui::GetIO().KeyShift;
  auto hit = [&](ImGuiKey k) { return !arrivedWith(k) && ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, item); };
  bool moved = true;
  double v = norm;
  if (hit(ImGuiKey_UpArrow) || hit(ImGuiKey_RightArrow)) v = a11y::stepValue(norm, a11y::StepKey::Up, fine, shift, defNorm);
  else if (hit(ImGuiKey_DownArrow) || hit(ImGuiKey_LeftArrow)) v = a11y::stepValue(norm, a11y::StepKey::Down, fine, shift, defNorm);
  else if (hit(ImGuiKey_PageUp)) v = a11y::stepValue(norm, a11y::StepKey::PageUp, fine, shift, defNorm);
  else if (hit(ImGuiKey_PageDown)) v = a11y::stepValue(norm, a11y::StepKey::PageDown, fine, shift, defNorm);
  else if (hit(ImGuiKey_Home)) v = a11y::stepValue(norm, a11y::StepKey::Home, fine, shift, defNorm);
  else if (hit(ImGuiKey_End)) v = a11y::stepValue(norm, a11y::StepKey::End, fine, shift, defNorm);
  else if (hit(ImGuiKey_Delete) || hit(ImGuiKey_Backspace)) v = a11y::stepValue(norm, a11y::StepKey::Reset, fine, shift, defNorm);
  else moved = false;
  bool anyDown = false;
  for (ImGuiKey k : kKnobKeys) anyDown = anyDown || ImGui::IsKeyDown(k, item);
  if (moved) gStepItem = item;
  if (gStepItem == item && !anyDown && !moved) {  // the keys are up: one undo step for the presses (held keys merged)
    gStepItem = 0;
    if (commit) *commit = true;
  }
  if (!moved || v == norm) return false;
  *out = v;
  if (gDevLog) {
    std::printf("A11Y_STEP item=%u from=%.4f to=%.4f\n", item, norm, v);
    std::fflush(stdout);
  }
  return true;
}

bool devCommand(App& a, const char* arg, int n) {
  (void)a;
  const std::string s = arg ? arg : "";
  if (s == "next") cyclePane(+1);
  else if (s == "prev") cyclePane(-1);
  else if (s == "tab") gOn ? tab(+1) : void();
  else if (s == "backtab") gOn ? tab(-1) : void();
  else if (s == "esc") leave();
  else if (s == "top") gDevTop = true;  // the pane in front (an editor just opened), as the next frame starts
  else if (s == "log") gDevLog = true;
  else if (s == "hintline") gHintDev = true;
  else if (s == "probe") {  // what the probe's controls hold
    std::printf("A11Y_PROBE knob=%.3f slider=%.3f drag=%.3f choice=%d number=%d check=%d undo=%zu item=%u\n", gProbed.knob, static_cast<double>(gProbed.slider),
                static_cast<double>(gProbed.drag), gProbed.choice, gProbed.number, gProbed.check ? 1 : 0, a.doc.history().position(), gItem);
    std::fflush(stdout);
  } else if (s == "probeoff") gProbe = 2;
  else if (s == "probeon") gProbe = 1;
  else if (s == "tabto") {  // the focused pane's n-th control in reading order
    const auto items = paneItems();
    const auto order = a11y::focusOrder(items);
    if (n >= 0 && static_cast<size_t>(n) < order.size() && gItem != items[order[static_cast<size_t>(n)]].id) focusItem(items[order[static_cast<size_t>(n)]].id);
  }
  else if (s == "remote") {  // K-637: every action a screen reader has, on the focused control: up, down, a value, a press
    const double v[] = {0, 0, 0.9};
    const Remote k[] = {Remote::Increment, Remote::Decrement, Remote::SetValue};
    static int step = 0;
    if (step < 3) queueRemote(gItem, k[step], v[step]);
    else ImGui::ActivateItemByID(gItem);
    step = (step + 1) % 4;
  } else if (s == "focushover") {  // the focused pane's smallest control under the (scripted) pointer
    const ImVec2 m = ImGui::GetIO().MousePos;
    const Rec* best = nullptr;
    for (const Rec& r : gPrev)
      if (r.root == gPane && !r.away && r.bb.Contains(m) && (!best || r.bb.GetArea() < best->bb.GetArea())) best = &r;
    if (best) focusItem(best->id);
  } else if (s == "tabgrid") {  // Tab on to the pane's grid canvas
    for (const Rec& r : gPrev)
      if (r.root == gPane && !r.away && r.grid) {
        focusItem(r.id);
        break;
      }
  } else if (s == "tabgraph") {  // Tab on to the pane's next graph of points
    const Rec* first = nullptr;
    const Rec* to = nullptr;
    bool past = false;
    for (const Rec& r : gPrev) {
      if (r.root == gPane && !r.away && r.graph) {
        if (!first) first = &r;
        if (past && !to) to = &r;
      }
      past = past || r.id == gItem;
    }
    if (!to) to = first;
    if (to) focusItem(to->id);
    else
      for (const Rec& r : gPrev)  // none in this pane: the first one of another
        if (r.graph) {
          focusRemote(r.id, r.window, r.root, r.bb.Min, r.bb.Max);
          break;
        }
  } else if (s == "point") {
    std::printf("A11Y_POINT %s\n", gPoint.words.c_str());
    std::fflush(stdout);
  } else if (s == "ring") {
    std::printf("A11Y_RING %.1f off %.1f\n", gRingGap, gRingOff);
    std::fflush(stdout);
  } else if (s == "grid") {
    std::printf("A11Y_GRIDNOW %s\n", gGridSummary.c_str());
    std::fflush(stdout);
  } else if (s == "tabknob") {  // Tab on until a knob or fader has the focus (at most one round)
    const auto items = paneItems();
    const auto order = a11y::focusOrder(items);
    ImGuiID cur = GImGui->NavId ? GImGui->NavId : gItem;
    for (size_t k = 0; k < order.size(); ++k) {
      cur = a11y::nextInOrder(items, order, cur, +1);
      bool knob = false;
      for (const Rec& r : gPrev)
        if (r.id == cur) knob = r.knob;
      if (knob) {
        focusItem(cur);
        break;
      }
    }
  }
  else if (s == "windows") {  // every top-level window with its pane rank (-1: not a pane)
    for (ImGuiWindow* w : GImGui->Windows)
      std::printf("A11Y_WINDOW %s active=%d hidden=%d child=%d dockhost=%d docked=%d rank=%d at %.0f,%.0f %.0fx%.0f\n", w->Name, w->WasActive ? 1 : 0,
                  w->Hidden ? 1 : 0, (w->Flags & ImGuiWindowFlags_ChildWindow) ? 1 : 0, w->DockNodeAsHost ? 1 : 0, w->DockIsActive ? 1 : 0,
                  isPaneWindow(w) ? rankOf(w) : -1, static_cast<double>(w->Pos.x), static_cast<double>(w->Pos.y), static_cast<double>(w->Size.x),
                  static_cast<double>(w->Size.y));
    std::fflush(stdout);
  } else if (s == "items") {  // the focused pane's controls in reading order
    const auto items = paneItems();
    int knobs = 0;
    for (const Rec& r : gPrev) knobs += r.root == gPane && !r.away && r.knob;
    std::printf("A11Y_ITEMS %zu knobs=%d\n", items.size(), knobs);
    for (size_t i : a11y::focusOrder(items))
      std::printf("A11Y_ITEM %u %.0f,%.0f %.0fx%.0f\n", items[i].id, static_cast<double>(items[i].x0), static_cast<double>(items[i].y0),
                  static_cast<double>(items[i].x1 - items[i].x0), static_cast<double>(items[i].y1 - items[i].y0));
    std::fflush(stdout);
  } else if (s == "clear") {  // K-637: the px free between the focused control's ring and its page's edges, and the page's scroll
    for (const Rec& r : gPrev)
      if (const ImGuiWindow* w = r.id == gItem ? ImGui::FindWindowByID(r.window) : nullptr) {
        const float out = 2.0f + outlineWidth() * 0.5f;
        const bool frame = !topPlace() && paneFrame(ImGui::FindWindowByID(gPane));
        std::printf("A11Y_CLEAR above=%.0f below=%.0f scroll=%.0f of=%.0f frame=%d\n", static_cast<double>(r.bb.Min.y - out - w->InnerRect.Min.y),
                    static_cast<double>(w->InnerRect.Max.y - r.bb.Max.y - out), static_cast<double>(w->Scroll.y), static_cast<double>(w->ScrollMax.y), frame ? 1 : 0);
        break;
      }
    std::fflush(stdout);
  } else if (s == "state") {
    std::printf("A11Y_STATE on=%d pane=%s item=%u nav=%u\n", gOn ? 1 : 0, gOn ? gPaneName.c_str() : "", gOn ? gItem : 0u, GImGui->NavId);
    std::printf("A11Y_OUTLINE %.0f\n", static_cast<double>(outlineWidth()));  // K-475 A9: the outlines' stroke in px
    std::fflush(stdout);
  } else {
    return false;
  }
  return true;
}

}  // namespace gl::a11ykeys
