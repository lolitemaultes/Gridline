// Gridline - K-475 A7: screen readers (see ScreenReader.h).
#include "ScreenReader.h"

#include <cstdio>
#include <cstdlib>

#ifdef GRIDLINE_A11Y_BRIDGE
#include <SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../app/A11yKeys.h"
#include "../../app/A11yTree.h"
#include "../../app/Viewports.h"
#include "../../core/A11y.h"
#include "../../core/A11yPlatform.h"
#include "GridlineVersion.h"
#include "gl_a11y_bridge.h"
#if defined(_WIN32) || defined(__APPLE__)
#include <SDL_syswm.h>  // (last: the native window; on X11 its headers would clash with ours, and Linux needs none)
#endif
#endif

namespace gl::screenreader {

#ifdef GRIDLINE_A11Y_BRIDGE

// The bridge reads gl::a11y::Role and state as numbers (rust/a11y_bridge/src/lib.rs, mod role and mod state).
static_assert(static_cast<int>(a11y::Role::Unknown) == 0 && static_cast<int>(a11y::Role::App) == 1 &&
                  static_cast<int>(a11y::Role::Button) == 8 && static_cast<int>(a11y::Role::Slider) == 13 &&
                  static_cast<int>(a11y::Role::TabList) == 21 && static_cast<int>(a11y::Role::Status) == 24 &&
                  static_cast<int>(a11y::Role::Image) == 25,
              "the bridge's role numbers (rust/a11y_bridge/src/lib.rs) follow gl::a11y::Role");
static_assert(a11y::state::Focused == 1 && a11y::state::Pressed == 2 && a11y::state::Checked == 4 && a11y::state::Selected == 8 &&
                  a11y::state::Disabled == 16 && a11y::state::Expanded == 32 && a11y::state::Checkable == 64 &&
                  a11y::state::Collapsed == 128,
              "the bridge's state bits follow gl::a11y::state");
// The C node's layout (the bridge's tests pin the same numbers).
static_assert(sizeof(gl_a11y_node) == 128 && offsetof(gl_a11y_node, child_count) == 16 && offsetof(gl_a11y_node, states) == 20 &&
                  offsetof(gl_a11y_node, role) == 22 && offsetof(gl_a11y_node, has_now) == 26 && offsetof(gl_a11y_node, actions) == 27 && offsetof(gl_a11y_node, name) == 32 &&
                  offsetof(gl_a11y_node, min) == 64 && offsetof(gl_a11y_node, x0) == 96,
              "gl_a11y_node's layout");
static_assert(a11y::platform::action::Focus == 1 && a11y::platform::action::Click == 2 && a11y::platform::action::Step == 4 &&
                  a11y::platform::action::SetValue == 8 && a11y::platform::action::Scroll == 16,
              "the bridge's action bits (rust/a11y_bridge/src/lib.rs, mod acts)");

namespace {
// K-475 A7d: one adapter per OS window: [0] the main window, then each detached window (viewports::setScreenReaderHooks).
struct Win {
  gl_a11y_bridge* bridge = nullptr;
  SDL_Window* sdl = nullptr;
  ImGuiID viewport = 0;  // a detached window's viewport (0: the main window: its viewport read each frame)
  int focused = -1;
  int wx = -1, wy = -1, ww = -1, wh = -1;
  a11y::platform::Exporter ex;
  std::vector<gl_a11y_node> out;
  std::string rootId, rootName;
};
std::vector<std::unique_ptr<Win>> gWins;
bool gListening = false;
bool gHiddenRun = false;
int gSentFrame = -1;
long gUpdates = 0, gFull = 0, gActions = 0;
struct Target {
  ImGuiID item = 0;
  uint8_t actions = 0;
  int menuRef = -1;  // a menu-tree row: pressed by running its entry
  bool grid = false;  // a grid editor: pressed as Enter at its keyboard cursor
};
std::unordered_map<uint64_t, Target> gTargets;  // the last sent nodes that take requests (every window's)
size_t gNodes = 0;

// The window's handle as the platform's adapter takes it: Windows the HWND, macOS the NSWindow (its content view is
// subclassed), Linux none. False when there is no adapter for it: on Windows and macOS a window already shown (the
// adapter subclasses it, and the Windows one would stop the program).
bool nativeOf(SDL_Window* w, void** native) {
  *native = nullptr;
#if defined(_WIN32) || defined(__APPLE__)
  if (SDL_GetWindowFlags(w) & SDL_WINDOW_SHOWN) return false;
  SDL_SysWMinfo info;
  SDL_VERSION(&info.version);
  if (!SDL_GetWindowWMInfo(w, &info)) return false;
#if defined(_WIN32)
  if (info.subsystem != SDL_SYSWM_WINDOWS) return false;
  *native = info.info.win.window;
#else
  if (info.subsystem != SDL_SYSWM_COCOA) return false;
  *native = static_cast<void*>(info.info.cocoa.window);
#endif
#else
  (void)w;
#endif
  return true;
}

void windowState(Win& w, bool hasFocus) {
  // a hidden run's windows never have the system's focus: the one with the focused control counts as in front
  const int focused = (gHiddenRun ? hasFocus : (SDL_GetWindowFlags(w.sdl) & SDL_WINDOW_INPUT_FOCUS) != 0) ? 1 : 0;
  if (focused != w.focused) gl_a11y_bridge_window_focus(w.bridge, focused), w.focused = focused;
  int x = 0, y = 0, ww = 0, wh = 0, top = 0, left = 0, bottom = 0, right = 0;
  SDL_GetWindowPosition(w.sdl, &x, &y);
  SDL_GetWindowSize(w.sdl, &ww, &wh);
  if (x == w.wx && y == w.wy && ww == w.ww && wh == w.wh) return;
  w.wx = x, w.wy = y, w.ww = ww, w.wh = wh;
  SDL_GetWindowBordersSize(w.sdl, &top, &left, &bottom, &right);  // 0 where the system cannot say (Wayland)
  gl_a11y_bridge_window_bounds(w.bridge, x - left, y - top, ww + left + right, wh + top + bottom, x, y, ww, wh);
}

void onMade(ImGuiViewport* vp, SDL_Window* sdl) {  // a detached window's OS window, before it is first shown
  if (gWins.empty() || !vp || !sdl) return;
  void* native = nullptr;
  if (!nativeOf(sdl, &native)) return;
  gl_a11y_bridge* b = gl_a11y_bridge_create(native, GRIDLINE_VERSION);
  if (!b) return;
  auto w = std::make_unique<Win>();
  w->bridge = b, w->sdl = sdl, w->viewport = vp->ID;
  gWins.push_back(std::move(w));
  gSentFrame = -1;  // the next tree goes to it as well
}

void onGone(ImGuiViewport* vp) {
  for (size_t i = 1; i < gWins.size(); ++i)
    if (vp && gWins[i]->viewport == vp->ID) {
      gl_a11y_bridge_destroy(gWins[i]->bridge);
      gWins.erase(gWins.begin() + static_cast<std::ptrdiff_t>(i));
      gSentFrame = -1;
      return;
    }
}

void fill(Win& w, const a11y::Tree& t, const a11y::platform::Frame& f) {
  w.out.resize(f.nodes.size());
  for (size_t i = 0; i < f.nodes.size(); ++i) {
    const a11y::platform::FlatNode& fn = f.nodes[i];
    gl_a11y_node& o = w.out[i];
    o = gl_a11y_node{};
    o.id = fn.id;
    o.children = fn.children.empty() ? nullptr : fn.children.data();
    o.child_count = static_cast<uint32_t>(fn.children.size());
    o.changed = fn.changed ? 1 : 0;
    o.live = static_cast<uint8_t>(fn.live);
    o.x0 = fn.x0, o.y0 = fn.y0, o.x1 = fn.x1, o.y1 = fn.y1;
    o.actions = fn.actions;
    if (fn.index < 0) {  // an announcement: a label whose name is what is said
      o.role = static_cast<uint8_t>(a11y::Role::Label);
      o.name = fn.text.c_str();
      continue;
    }
    const a11y::Node& n = t.nodes[static_cast<size_t>(fn.index)];
    o.role = static_cast<uint8_t>(n.role);
    o.states = n.states;
    o.name = fn.index == 0 && !fn.text.empty() ? fn.text.c_str() : n.name.c_str();  // a detached window's root: its name
    o.value = n.value.c_str();  // a field's text too: it is the reader's own (only the MCP ui_tree leaves it out)
    o.description = n.desc.c_str();
    o.shortcut = n.shortcut.c_str();
    o.has_range = n.hasRange ? 1 : 0;
    o.min = n.min, o.max = n.max, o.step = n.step;
    o.has_now = n.hasNow ? 1 : 0;
    o.now = n.now;
  }
  for (const a11y::platform::FlatNode& fn : f.nodes)
    if (fn.actions && (fn.imId || fn.menuRef >= 0))
      gTargets[fn.id] = Target{fn.imId, fn.actions, fn.menuRef, fn.index >= 0 && t.nodes[static_cast<size_t>(fn.index)].role == a11y::Role::Grid};
}
}  // namespace

bool available() { return !gWins.empty(); }
const char* platform() { return gl_a11y_bridge_platform(); }

void start(SDL_Window* mainWindow, bool hiddenRun) {
  if (!gWins.empty() || !mainWindow) return;
  a11y::platform::bridgeBuiltIn = true;
  gHiddenRun = hiddenRun;
  if (const char* no = std::getenv("GRIDLINE_NO_SCREEN_READER"); no && *no && *no != '0') return;
  if (gl_a11y_bridge_abi() != GL_A11Y_BRIDGE_ABI) return;  // a bridge from another build: not used
  void* native = nullptr;
  if (!nativeOf(mainWindow, &native)) return;
  gl_a11y_bridge* b = gl_a11y_bridge_create(native, GRIDLINE_VERSION);
  if (!b) return;
  auto w = std::make_unique<Win>();
  w->bridge = b, w->sdl = mainWindow;
  gWins.push_back(std::move(w));
  viewports::setScreenReaderHooks(&onMade, &onGone);  // K-475 A7d: an adapter for each detached window too
}

void stop() {
  viewports::setScreenReaderHooks(nullptr, nullptr);
  for (auto& w : gWins) gl_a11y_bridge_destroy(w->bridge);
  gWins.clear();
  gListening = false;
  a11ytree::setScreenReader(false);
}

bool listening() { return gListening; }

void beginFrame() {
  namespace A = a11y::platform::action;
  gl_a11y_action req{};
  int taken = 0;
  for (auto& w : gWins)
    while (taken < 16 && gl_a11y_bridge_next_action(w->bridge, &req)) {  // a few a frame
      ++taken;
      const auto it = gTargets.find(req.target);
      if (it == gTargets.end()) continue;  // gone since (or never offered)
      const Target t = it->second;
      ImGuiID window = 0, root = 0;
      ImVec2 mn, mx;
      const bool placed = a11ytree::itemPlace(t.item, &window, &root, &mn, &mx);
      switch (req.kind) {
        case 1:  // focus: control focus on it, as Tab would reach it
          if (!(t.actions & A::Focus) || !placed) continue;
          a11ykeys::focusRemote(t.item, window, root, mn, mx);
          break;
        case 2:  // click: as a keyboard user would, focus on it, then ImGui activates it next frame (the widget's own code
                 // runs; activating it with focus elsewhere moved ImGui's focus and left control focus on another pane)
          if (!(t.actions & A::Click)) continue;
          if (t.menuRef >= 0) {  // K-475 sweep: a menu row read from the menu tree runs its entry (as the command palette does)
            a11ytree::pressMenuRow(t.menuRef);
            break;
          }
          if (placed) a11ykeys::focusRemote(t.item, window, root, mn, mx);
          if (t.grid) {  // K-475 sweep: a grid takes it as Enter at its keyboard cursor once focused (ImGui's activation would
                         // be a mouse press wherever the pointer is)
            a11ykeys::queueRemote(t.item, a11ykeys::Remote::Press, 0);
            break;
          }
          ImGui::ActivateItemByID(t.item);
          break;
        case 3: case 4: case 5:  // a knob or fader takes it when drawn (a11ykeys::takeRemote: as its keys, one undo step)
          if (!(t.actions & (req.kind == 5 ? A::SetValue : A::Step))) continue;
          a11ykeys::queueRemote(t.item, req.kind == 3 ? a11ykeys::Remote::Increment : req.kind == 4 ? a11ykeys::Remote::Decrement
                                                                                         : a11ykeys::Remote::SetValue,
                                req.value);
          break;
        case 6:  // scroll into view
          if (!(t.actions & A::Scroll) || !placed) continue;
          if (ImGuiWindow* win = ImGui::FindWindowByID(window)) ImGui::ScrollToRect(win, ImRect(mn, mx));
          break;
        default:
          continue;
      }
      ++gActions;
    }
}

void frame() {
  if (gWins.empty()) return;
  bool now = false;
  for (auto& w : gWins) now = now || gl_a11y_bridge_active(w->bridge) != 0;
  if (now != gListening) {
    gListening = now;
    a11ytree::setScreenReader(now);  // the tree is collected every frame from the next one
    if (!now)
      for (auto& w : gWins) w->ex.reset();
  }
  if (!gListening) return;
  const int tf = a11ytree::treeFrame();
  if (tf < 0 || tf == gSentFrame) return;  // nothing new collected yet
  gSentFrame = tf;
  const a11y::Tree& t = a11ytree::latest();
  const auto said = a11y::platform::recentAnnouncements(a11y::announcer());
  std::vector<uint32_t> detached;
  for (size_t i = 1; i < gWins.size(); ++i) detached.push_back(gWins[i]->viewport);
  gTargets.clear();
  gNodes = 0;
  std::vector<const a11y::platform::Frame*> frames(gWins.size(), nullptr);
  bool focusElsewhere = false;
  for (size_t i = 0; i < gWins.size(); ++i) {
    Win& w = *gWins[i];
    a11y::platform::Part part;
    const ImGuiViewport* vp = i == 0 ? ImGui::GetMainViewport() : ImGui::FindViewportByID(w.viewport);
    if (!vp) continue;
    if (i == 0) {
      part.detached = detached;
    } else {
      part.main = false, part.viewport = w.viewport;
      const ImGuiWindow* win = static_cast<const ImGuiViewportP*>(vp)->Window;
      part.rootName = win ? a11y::labelText(win->Name) : std::string("Gridline");
      part.rootId = "viewport/" + part.rootName;
    }
    const float sc = i == 0 ? ImGui::GetIO().DisplayFramebufferScale.x : vp->FramebufferScale.x;
    const a11y::platform::Frame& f = w.ex.build(t, i == 0 ? said : std::vector<a11y::Announcement>{}, ImGui::GetTime(), vp->Pos.x, vp->Pos.y,
                                                 sc > 0 ? sc : 1.0f, part);
    frames[i] = &f;
    if (i > 0 && !f.nodes.empty() && f.focus != f.nodes[0].id) focusElsewhere = true;
  }
  for (size_t i = 0; i < gWins.size(); ++i) {
    if (!frames[i]) continue;
    Win& w = *gWins[i];
    const a11y::platform::Frame& f = *frames[i];
    const bool hasFocus = i == 0 ? !focusElsewhere : (!f.nodes.empty() && f.focus != f.nodes[0].id);
    windowState(w, hasFocus);
    fill(w, t, f);
    gNodes += w.out.size();
    const int sent = gl_a11y_bridge_update(w.bridge, w.out.data(), w.out.size(), f.focus);
    if (sent > 0) ++gUpdates;
    if (sent == 2) ++gFull;
  }
}

void printState() {
  std::printf("SCREEN_READER platform=%s listening=%d sent=%ld full=%ld nodes=%zu actions=%ld windows=%zu\n", platform(), gListening ? 1 : 0,
              gUpdates, gFull, gNodes, gActions, gWins.size());
  std::fflush(stdout);
}

#else  // built without the bridge

bool available() { return false; }
const char* platform() { return "none"; }
void start(SDL_Window*, bool) {}
void beginFrame() {}
void frame() {}
void stop() {}
bool listening() { return false; }
void printState() {
  std::printf("SCREEN_READER platform=none listening=0 sent=0 full=0 nodes=0 actions=0 windows=0\n");
  std::fflush(stdout);
}

#endif

}  // namespace gl::screenreader
