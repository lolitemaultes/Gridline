// Gridline - K-475 A8b: the per-editor walk of the accessibility tree (see A11yEditors.h).
#include "A11yEditors.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/PluginInfo.h"
#include "../packs/modulation/modulation_ui.h"
#include "A11yTree.h"
#include "DisplayConfirm.h"
#include "Theme.h"
#include "App.h"
#include "PluginUI.h"
#include "Widgets.h"

namespace gl::a11yeditors {

namespace {

constexpr const char* kWindow = "##a11yeditors";

struct Walk {
  bool on = false, done = false;
  std::string path, out;
  std::vector<std::string> types;
  size_t idx = 0;
  int phase = 0;          // 0 set up, 1..3 drawn, 4 counted (the tree of frame 3) and torn down
  ObjectId channel = kNoId;
  PluginTarget target{kNoId, -1};
  bool noteFx = false, setup = false;
  bool pages = false;  // --a11y-editor-pages
  Settings settings;   // as they were: a press may change one (Plasma's full view), and every opening starts the same
  bool dark = true;
  size_t slots = 0;    // effect slots used so far
  size_t home = 0, homeOf = SIZE_MAX;  // the slot of the editor `homeOf`
  bool away = false;   // open in another slot than its own
} W;

// The page walk of the current editor.
constexpr int kMaxPresses = 6000;  // per editor, far over what any needs; what is left is reported, not hidden
constexpr size_t kSlots = 8;       // effect slots of a mixer track the walk uses
constexpr int kMaxAlike = 8;       // controls that differ only by a number (steps, pads, slots) under one parent press
constexpr int kSettle = 6;         // frames from the pointer reaching a control to the state its press opened
struct Target {
  std::string id, name;
  std::vector<std::string> path;  // the presses that first showed it, in order
  std::vector<std::string> all;   // every press made since the editor was opened: what showed it may have needed more than one
};
struct Pages {
  std::vector<Target> todo;                  // a stack: what a press showed is pressed before anything older
  std::set<std::string> seen, unnamed;       // node ids
  std::vector<std::string> unnamedText;
  std::string missedText;                    // what was not pressed, and why
  std::string coveredText;                   // what something lay over, or that lay outside the window, at any try
  std::map<std::string, int> alike;
  std::vector<std::string> presses;          // the presses still to make for `cur` (its own last)
  std::vector<std::string> since;            // the presses made since the editor was opened
  Target cur;
  bool busy = false;
  int reopened = 0;  // fresh openings for `cur`: the second makes every press that came before it
  int wait = 0, pressed = 0, unreached = 0;
  int missed = 0;                            // presses that landed on no window or another one
  int settle = 0;                            // frames a scroll takes to be drawn
  bool scrolled = false;                     // the next press has been scrolled into view
  ImVec2 pointer{-FLT_MAX, -FLT_MAX};
  std::string window;                        // the window of the control being pressed
} G;

void setUp(App& a, const PluginInfo& info) {
  W.noteFx = info.kind == PluginKind::NoteFx;
  W.setup = false;
  W.channel = kNoId;
  if (info.kind == PluginKind::Generator) {
    W.channel = a.addInstrument(info.type);
    W.target = PluginTarget{W.channel, -1};
    W.setup = W.channel != kNoId;
  } else if (W.noteFx) {
    W.channel = a.addInstrument("gl.synth");
    W.setup = W.channel != kNoId && a.doc.addNoteFx(W.channel, info.type);
  } else if (a.doc.song().mixer.size() > 1) {
    // Each editor has a slot of its own, for its popups' ids are made from it. The last try for a control takes an unused
    // one: an editor keeps its open panels by its place in the mixer.
    W.away = W.pages && G.reopened == 2;
    if (W.pages && W.homeOf != W.idx) W.homeOf = W.idx, W.home = W.slots++;
    const size_t tracks = a.doc.song().mixer.size() - 1, n = W.away ? W.slots++ : W.home;
    const ObjectId mt = a.doc.song().mixer[1 + n / kSlots % tracks].id;
    W.target = PluginTarget{mt, static_cast<int>(n % kSlots)};
    a.doc.setSlotPlugin(mt, W.target.slot, info.type);
    W.setup = true;
  }
  a.settingsChannel = kNoId;
  a.fxEditor = {kNoId, -1};
  a.syncEngine();
}

void tearDown(App& a) {
  if (W.pages) a.settings = W.settings;
  if (W.channel != kNoId) a.doc.removeChannel(W.channel);
  else if (W.setup) a.doc.setSlotPlugin(W.target.owner, W.target.slot, "");
  W.channel = kNoId;
  W.setup = false;
  a.syncEngine();
}

void count(const std::string& type) {
  const a11y::Tree& t = a11ytree::latest();
  int win = -1, controls = 0, unnamed = 0;
  std::string ids;
  for (size_t i = 0; i < t.nodes.size(); ++i) {
    const a11y::Node& n = t.nodes[i];
    if (n.parent == 0 && n.id == kWindow) win = static_cast<int>(i);
    if (win < 0 || n.parent < 0) continue;
    int p = static_cast<int>(i);  // the node's window: its ancestor under the root
    while (p >= 0 && t.nodes[static_cast<size_t>(p)].parent > 0) p = t.nodes[static_cast<size_t>(p)].parent;
    if (p != win || static_cast<int>(i) == win || !a11y::interactive(n.role)) continue;
    ++controls;
    if (a11y::unnamed(n)) {
      ++unnamed;
      if (ids.size() < 2000) ids += (ids.empty() ? "" : " ") + n.id.substr(n.id.find('/') == std::string::npos ? 0 : n.id.find('/') + 1);
    }
  }
  W.out += type + "\t" + std::to_string(controls) + "\t" + std::to_string(unnamed) + "\t" + ids + "\n";
}

bool traceOn() {  // dev: what each press showed
  static const bool on = std::getenv("GRIDLINE_A11Y_PAGES_TRACE") != nullptr;
  return on;
}

void closePopups() {
  if (!ImGui::GetCurrentContext()->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, false);
}

// Is this window the editor's, or a popup it opened?
bool editorWindow(const std::string& id) {
  if (id == "##filedialog") return false;  // the app's own, and it lists this computer's folders
  if (id == kWindow) return true;
  for (const ImGuiPopupData& p : ImGui::GetCurrentContext()->OpenPopupStack)
    if (p.Window && id == ui::stableWindowName(p.Window->Name)) return true;
  return false;
}

struct Seen {
  std::string id, name, window;
  ImGuiID item;
  a11y::Role role;
  bool unnamed, disabled;
  ImVec2 mn, mx;
};
std::vector<Seen> seenNow() {
  const a11y::Tree& t = a11ytree::latest();
  std::vector<Seen> v;
  for (size_t i = 0; i < t.nodes.size(); ++i) {
    const a11y::Node& n = t.nodes[i];
    if (n.parent < 0 || !a11y::interactive(n.role)) continue;
    size_t p = i;
    while (t.nodes[p].parent > 0) p = static_cast<size_t>(t.nodes[p].parent);
    if (p == i || !editorWindow(t.nodes[p].id)) continue;
    v.push_back({n.id, n.name, t.nodes[p].id, n.imId, n.role, a11y::unnamed(n), (n.states & a11y::state::Disabled) != 0, ImVec2(n.x0, n.y0), ImVec2(n.x1, n.y1)});
  }
  return v;
}

bool pressable(a11y::Role r) {
  using a11y::Role;
  return r != Role::Slider && r != Role::TextField && r != Role::Grid && r != Role::GridCell;
}

// What this state shows: new controls are counted, and the ones to press put on the stack.
void takeState(const std::vector<std::string>& path) {
  std::vector<Target> fresh;
  for (const Seen& s : seenNow()) {
    const bool first = G.seen.insert(s.id).second;
    if (s.unnamed && G.unnamed.insert(s.id).second) {  // in any state: one named on a page may have no name on another
      G.unnamedText.push_back(s.id + (s.name.empty() ? "" : " reads \"" + s.name + "\"") + (path.empty() ? "" : " (after " + path.back() + ")"));
    }
    if (!first || s.disabled || !pressable(s.role)) continue;
    std::string fam = (path.empty() ? std::string() : path.back()) + "|" + a11y::roleName(s.role) + "|";
    for (char c : s.name)
      if (c < '0' || c > '9') fam += c;
    if (++G.alike[fam] > kMaxAlike) continue;
    fresh.push_back({s.id, s.name, path, G.since});
  }
  if (traceOn()) std::fprintf(stderr, "a11y pages: %s: %zu controls, %zu new to press\n", path.empty() ? "(opened)" : path.back().c_str(), seenNow().size(), fresh.size());
  for (size_t i = fresh.size(); i-- > 0;) G.todo.push_back(std::move(fresh[i]));
}

void finishPages(App& a, const std::string& type) {
  std::string ids;
  for (const std::string& u : G.unnamedText) ids += (ids.empty() ? "" : "; ") + u;
  W.out += type + "\t" + std::to_string(G.seen.size()) + "\t" + std::to_string(G.unnamed.size()) + "\t" + std::to_string(G.pressed) + "\t" +
           std::to_string(G.unreached + G.missed) + "\t" + std::to_string(G.pressed >= kMaxPresses ? G.todo.size() : 0) + "\t" + ids + "\t" + G.missedText + "\t" + G.coveredText + "\n";
  std::ofstream(W.path, std::ios::binary) << W.out;  // as it goes: a run that ends early keeps what it counted
  G = Pages{};
  closePopups();
  tearDown(a);
  W.phase = 0;
  ++W.idx;
}

void note(std::string& to, const std::string& why) {
  to += (to.empty() ? "" : "; ") + G.cur.id + (G.cur.name.empty() ? "" : " \"" + G.cur.name + "\"") + ": " + why + (G.cur.path.empty() ? "" : " (after " + G.cur.path.back() + ")");
}

// The pointer is past the edge of the window the control is in: a list's row scrolled out of view, half of it at most.
bool scrolledOut() {
  for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
    if (w->WasActive && ui::stableWindowName(w->Name) == G.window && w->OuterRectClipped.Contains(G.pointer)) return false;
  return true;
}

// A control whose middle is past the edge of the list it is in: the list scrolls it into view, as the wheel would.
// False when it is in view already.
bool scrollTo(const Seen& s, ImVec2 at) {
  ImGuiID window = 0, root = 0;
  ImVec2 mn, mx;
  if (!s.item || !a11ytree::itemPlace(s.item, &window, &root, &mn, &mx)) return false;
  ImGuiWindow* w = ImGui::FindWindowByID(window);
  if (!w || w->InnerClipRect.Contains(at)) return false;
  ImGui::ScrollToRect(w, ImRect(mn, mx));
  return true;
}

// One frame of the page walk (the editor is open and drawn). True: the editor was closed, draw nothing this frame.
bool pageStep(App& a, const std::string& type) {
  a.fileDialog.open = false;  // a "Load..." button: no dialogs in this run
  for (const ImGuiPopupData& pop : ImGui::GetCurrentContext()->OpenPopupStack)
    if (pop.Window && std::string(ui::stableWindowName(pop.Window->Name)) == "##filedialog") {
      closePopups();
      break;
    }
  if (dispconf::confirm().pending()) dispconf::confirm().revert();  // a theme button asks "Keep this theme?" over the editor
  if (theme::isDark() != W.dark) theme::apply(W.dark);
  auto openAfresh = [&] {  // the editor as it first was: its whole path is pressed again
    closePopups();
    tearDown(a);
    ++G.reopened;
    G.presses.clear();
    G.since.clear();
    W.phase = 0;
    return true;
  };
  if (G.settle > 0 && --G.settle > 0) return false;
  if (G.wait > 0) {  // input() moves the pointer and presses; then what it opened
    if (G.wait == kSettle - 1) {  // the press must land on the window the control is in: anything over it is a fault of this walk
      const ImGuiWindow* hw = ImGui::GetCurrentContext()->HoveredWindow;
      if (!hw || !hw->RootWindow || ui::stableWindowName(hw->RootWindow->Name) != G.window) {
        const bool out = scrolledOut(), own = G.presses.empty();  // (own: the control's, not one that leads to it)
        const std::string why = out ? std::string("scrolled out of its list") : "covered by " + (hw && hw->RootWindow ? ui::stableWindowName(hw->RootWindow->Name) : std::string("nothing"));
        // Covered is a fault at the first try already, but for a menu or a window of its own that an earlier press opened:
        // those are gone on a fresh editor, where being covered is a fault whatever does it.
        const ImGuiWindowFlags f = hw && hw->RootWindow ? hw->RootWindow->Flags : ImGuiWindowFlags_NoMove;
        const bool opened = (f & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) != 0 || !(f & (ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar));
        if (!out && own && (!opened || G.reopened == 1)) note(G.coveredText, why);
        if (!G.reopened && !out) {  // something stayed open over it: once more on a fresh editor
          G.wait = 0;
          return openAfresh();
        }
        if (own) {
          ++G.missed;
          note(G.missedText, why);
        }
      }
    }
    if (--G.wait > 0) return false;
    if (G.busy && G.presses.empty()) {  // the target's own press has settled
      std::vector<std::string> path = G.cur.path;
      path.push_back(G.cur.id);
      takeState(path);
      G.busy = false;
    }
  }
  const std::vector<Seen> now = seenNow();
  auto find = [&](const std::string& id) -> const Seen* {
    for (const Seen& s : now)
      if (s.id == id) return &s;
    return nullptr;
  };
  if (!G.busy) {
    if (G.todo.empty() || G.pressed >= kMaxPresses) {
      finishPages(a, type);
      return true;
    }
    G.cur = std::move(G.todo.back());
    G.todo.pop_back();
    G.busy = true;
    G.reopened = 0;
    G.presses.clear();
    if (W.away) {  // back to its own slot, where its popups have the ids they were found by
      closePopups();
      tearDown(a);
      G.since.clear();
      W.phase = 0;
      return true;
    }
  }
  if (G.presses.empty()) {  // the way to it: from the nearest press of its path that is in view, or the target itself
    std::vector<std::string> all = G.cur.path;
    all.push_back(G.cur.id);
    size_t from = all.size();
    while (from > 0 && !find(all[from - 1])) --from;
    if (from == 0 && G.reopened < 2) return openAfresh();
    if (G.reopened == 2) {
      G.presses = G.cur.all;
      G.presses.push_back(G.cur.id);
    } else if (from > 0) G.presses.assign(all.begin() + static_cast<std::ptrdiff_t>(from - 1), all.end());
  }
  const Seen* s = G.presses.empty() ? nullptr : find(G.presses.front());
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 at = s ? ImVec2((s->mn.x + s->mx.x) * 0.5f, (s->mn.y + s->mx.y) * 0.5f) : ImVec2();
  if (!s && G.reopened == 2 && G.presses.size() > 1) {  // (one of the presses before it that this opening does not have)
    G.presses.erase(G.presses.begin());
    return false;
  }
  if (!s && G.reopened < 2) return openAfresh();  // an earlier press changed what its path leads to
  if (!s || at.x < vp->Pos.x || at.y < vp->Pos.y || at.x >= vp->Pos.x + vp->Size.x || at.y >= vp->Pos.y + vp->Size.y) {
    ++G.unreached;
    note(G.missedText, s ? "outside the window" : "gone");
    if (s) note(G.coveredText, "outside the window");
    G.busy = false;
    G.presses.clear();
    return false;
  }
  if (!G.scrolled) {
    G.scrolled = true;  // once: what is still out of view after it is listed
    if (scrollTo(*s, at)) {
      G.settle = 3;  // the scroll, the list drawn at its new place, its tree
      return false;
    }
  }
  G.scrolled = false;
  // An open popup would take the press of a control behind it.
  if (s->window == kWindow) closePopups();
  G.pointer = at;
  G.window = s->window;
  if (G.presses.size() == 1) ++G.pressed;
  G.since.push_back(G.presses.front());
  G.presses.erase(G.presses.begin());
  G.wait = kSettle;
  return false;
}

}  // namespace

void start(App& a, const std::string& tsvPath, bool pages) {
  W = Walk{};
  W.on = true;
  W.pages = pages;
  W.path = tsvPath;
  W.settings = a.settings;
  W.dark = theme::isDark();
  const char* only = std::getenv("GRIDLINE_A11Y_EDITORS_ONLY");
  const std::string list = only ? std::string(",") + only + "," : std::string();
  for (const PluginInfo& p : pluginCatalog())
    if (list.empty() || list.find("," + p.type + ",") != std::string::npos) W.types.push_back(p.type);
  W.out = "# K-475 A8b: each built-in editor drawn alone; its controls and unnamed controls in the accessibility tree\n"
          "# type\tcontrols\tunnamed\tunnamed ids\n";
  if (pages)
    W.out = "# K-475: each built-in editor with its other pages, tabs, modes and lists opened; each control counted once\n"
            "# type\tcontrols\tunnamed\tpressed\tunreached or missed\tover the limit\tunnamed ids (what was pressed to show it)\tnot pressed: why\tcovered or outside: why\n";
  a.showBrowser = a.showRack = a.showPiano = a.showPlaylist = a.showMixer = false;
  a11ytree::setReadMenus(false);  // editors only: no menu provider runs (nothing written but the TSV)
  a11ytree::devCommand(a, "on");
}

bool active() { return W.on; }
bool pages() { return W.on && W.pages; }

void input() {
  ImGuiIO& io = ImGui::GetIO();
  io.AddMousePosEvent(G.pointer.x, G.pointer.y);
  if (G.wait == kSettle - 1) io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  if (G.wait == kSettle - 2) io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
}

bool frame(App& a) {
  if (!W.on) return false;
  if (W.done) return true;
  if (W.idx >= W.types.size()) {
    std::ofstream f(W.path, std::ios::binary);
    f << W.out;
    if (!f) std::fprintf(stderr, "a11y editors: cannot write %s\n", W.path.c_str());
    W.done = true;
    return true;
  }
  const std::string& type = W.types[W.idx];
  const PluginInfo* info = findPlugin(type);
  if (!info) {
    ++W.idx;
    return false;
  }
  if (W.phase == 0) setUp(a, *info);
  if (W.phase >= 4 && W.pages) {
    if (W.phase == 4) takeState(G.busy ? G.cur.path : std::vector<std::string>{});  // (opened again: nothing new, or a page of its own)
    if (pageStep(a, type)) return false;
  } else if (W.phase == 4) {  // the tree of the last frame drawn (phase 3) is the editor's
    count(type);
    tearDown(a);
    W.phase = 0;
    ++W.idx;
    return false;
  }
  if (W.setup) {
    const float width = info->editorWidth > 0 ? info->editorWidth : (type == "gl.eq" ? 780.0f : W.noteFx ? 648.0f : 600.0f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSizeConstraints(ImVec2(width + 16, 0), ImVec2(width + 16, vp->Size.y));
    if (ImGui::Begin(kWindow, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoDocking)) {
      if (W.noteFx) packs::modulation::drawChannelNoteFx(a, W.channel, width);
      else drawPluginBody(a, W.target, width);
    }
    ImGui::End();
  }
  ++W.phase;
  return false;
}

}  // namespace gl::a11yeditors
