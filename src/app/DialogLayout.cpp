#include "DialogLayout.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/WindowPlacement.h"
#include "../core/WindowRubber.h"
#include "CommandPaletteUi.h"
#include "Theme.h"
#include "../core/ClampSafe.h"

namespace gl::ui {

float DialogFooterHeight(int rows) {
  rows = std::max(1, rows);
  const float sp = ImGui::GetStyle().ItemSpacing.y;
  return static_cast<float>(rows) * ImGui::GetFrameHeight() + 2 * theme::kS1 + static_cast<float>(rows + 2) * sp;
}

namespace {
ImGuiID gFooterWindow = 0;
float gFooterY = 0.0f;
int gFooterFrame = -1;
}  // namespace

namespace {
struct Tracked {
  ImGuiID id;
  int frame;  // last frame the window called TrackWindowInViewport
};
// J-117: the elastic boundary. Per window: where it was last put, unrounded (ImGui truncates
// window positions: a spring stepping from the truncated one could stall a pixel short), its size
// then, and the last frame it was looked at (not seen the frame before: it just opened and is
// placed at once).
struct Elastic {
  float x = 0, y = 0, w = 0, h = 0;
  int seen = -100;
};
// A docked window's floating size and place (floatSizeBack below).
struct DockSeen {
  bool docked = false;
  ImVec2 floatSize{0, 0}, floatPos{0, 0};
  ImVec2 lastSize{0, 0};
  int stable = 0;  // frames its floating size has not changed
  int seen = -100;  // the last frame it was shown
};
// What is remembered about the windows of one ImGui context. K-621: a host can hold several plugin windows, each a
// context of its own that draws in turn; the program has one. Gone with its context.
struct Placing {
  std::unordered_map<ImGuiID, int> dialogs;  // 0.7.8: dialog windows (root id) -> frame last drawn
  ImVector<Tracked> tracked;
  std::unordered_map<ImGuiID, Elastic> elastic;
  int elasticFrame = -1;
  std::unordered_map<ImGuiID, DockSeen> dockSeen;
};
std::unordered_map<const ImGuiContext*, Placing>& placings() {
  static std::unordered_map<const ImGuiContext*, Placing> all;
  return all;
}
Placing& placing() {
  ImGuiContext* ctx = GImGui;
  const auto [it, fresh] = placings().try_emplace(ctx);
  if (fresh) {
    ImGuiContextHook hk;
    hk.Type = ImGuiContextHookType_Shutdown;
    hk.Callback = [](ImGuiContext* c, ImGuiContextHook*) { placings().erase(c); };
    ImGui::AddContextHook(ctx, &hk);
  }
  return it->second;
}
void markDialog() {
  if (const ImGuiWindow* w = ImGui::GetCurrentWindow()) placing().dialogs[w->RootWindow->ID] = ImGui::GetFrameCount();
}
}  // namespace

bool IsDialogWindow(const ImGuiWindow* w) {
  if (!w) return false;
  const auto& dialogs = placing().dialogs;
  const auto it = dialogs.find(w->RootWindow->ID);
  return it != dialogs.end() && ImGui::GetFrameCount() - it->second <= 2;
}

bool InDialogFooter() {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  return gFooterFrame == ImGui::GetFrameCount() && w && w->ID == gFooterWindow && ImGui::GetCursorScreenPos().y >= gFooterY;
}

void DialogFooter(float buttonsWidth) {
  const auto& P = theme::pal();
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  gFooterWindow = w->ID;
  gFooterFrame = ImGui::GetFrameCount();
  markDialog();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  const ImVec2 p = ImGui::GetCursorScreenPos();
  // An auto-sizing dialog aligns to its content's right edge: aligning to the
  // window edge would keep the window as wide as it ever was (it never shrinks).
  const float right = (w->Flags & ImGuiWindowFlags_AlwaysAutoResize) ? std::max(w->DC.CursorMaxPos.x, p.x + buttonsWidth)
                                                                    : p.x + ImGui::GetContentRegionAvail().x;
  w->DrawList->AddLine(ImVec2(p.x, p.y), ImVec2(right, p.y), P.line);
  ImGui::Dummy(ImVec2(0, theme::kS1));
  gFooterY = ImGui::GetCursorScreenPos().y - 0.5f;
  if (buttonsWidth > 0) ImGui::SetCursorScreenPos(ImVec2(std::max(p.x, right - buttonsWidth), ImGui::GetCursorScreenPos().y));
}

float ButtonRowWidth(int count, float width) {
  return count <= 0 ? 0.0f : static_cast<float>(count) * width + static_cast<float>(count - 1) * theme::kS2;
}

ImVec2 ClampWindowPos(ImVec2 pos, ImVec2 size, ImVec2 a0, ImVec2 a1, bool dragging) {
  ImVec2 p = pos;
  if (dragging) {  // while dragged: the title bar stays reachable
    p.x = gl::clampSafe(p.x, a0.x - size.x + 80.0f, std::max(a0.x - size.x + 80.0f, a1.x - 80.0f));
    p.y = gl::clampSafe(p.y, a0.y, std::max(a0.y, a1.y - 32.0f));
  } else {  // at rest: inside (a window larger than the area keeps its top-left corner in)
    p.x = std::max(a0.x, std::min(p.x, a1.x - size.x));
    p.y = std::max(a0.y, std::min(p.y, a1.y - size.y));
  }
  return p;
}

namespace {
// K-297: the main window's bars as drawn. A layout's control bar can be taller than Studio's top
// bar (Smooth 88 px, Clips 70 px) or shorter (Tracker's menu row), and some layouts have no status
// bar: a window kept below Studio's 48 px covered Smooth's control bar. Before the bars are drawn
// (and on the home screen) Studio's sizes.
void mainBars(const ImGuiViewport* m, float& top, float& bottom) {
  top = m->WorkPos.y + theme::kTopBarH;
  bottom = m->WorkPos.y + m->WorkSize.y - theme::kStatusBarH;
  const ImGuiWindow* tb = ImGui::FindWindowByName("##topbar");
  if (!tb || !(tb->Active || tb->WasActive) || tb->Hidden) return;
  top = gl::clampSafe(tb->Pos.y + tb->Size.y, m->WorkPos.y, m->WorkPos.y + m->WorkSize.y * 0.5f);
  const ImGuiWindow* sb = ImGui::FindWindowByName("##status");
  bottom = sb && (sb->Active || sb->WasActive) && !sb->Hidden ? gl::clampSafe(sb->Pos.y, top + 1.0f, m->WorkPos.y + m->WorkSize.y)
                                                              : m->WorkPos.y + m->WorkSize.y;
}
}  // namespace

void WorkArea(ImVec2& a0, ImVec2& a1) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  float top = 0, bottom = 0;
  mainBars(vp, top, bottom);
  a0 = ImVec2(vp->WorkPos.x, top);
  a1 = ImVec2(vp->WorkPos.x + vp->WorkSize.x, bottom);
}

namespace {
// Moved by its title bar, or resized / dragged inside with the mouse (as 0.6.0: a resize past the edge is not pushed back mid-drag).
bool beingDragged(const ImGuiWindow* w) {
  const ImGuiContext& g = *GImGui;
  if (g.MovingWindow && (g.MovingWindow == w || g.MovingWindow->RootWindowDockTree == w)) return true;
  return g.ActiveIdWindow && g.ActiveIdWindow->RootWindow == w && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
}

// J-113: windows may be outside the main window (their own OS windows) this frame.
bool viewportsOn() { return (GImGui->ConfigFlagsCurrFrame & ImGuiConfigFlags_ViewportsEnable) != 0; }
bool outsideMain(const ImGuiWindow* w) {
  // J-114: also a window marked detached that gets its own OS window when it is next begun.
  return (w->Viewport && w->Viewport != ImGui::GetMainViewport()) || (w->WindowClass.ViewportFlagsOverrideSet & ImGuiViewportFlags_NoAutoMerge) != 0;
}

// Dragged out, or resting outside the main window: its title bar kept on a monitor.
void keepOnMonitors(ImGuiWindow* w, bool current) {
  std::vector<place::Rect> mons;
  for (const ImGuiPlatformMonitor& m : GImGui->PlatformIO.Monitors) mons.push_back({m.WorkPos.x, m.WorkPos.y, m.WorkSize.x, m.WorkSize.y});
  const place::Rect r = place::keepTitleOnMonitors({w->Pos.x, w->Pos.y, w->Size.x, w->Size.y}, mons);
  if (r.x == w->Pos.x && r.y == w->Pos.y) return;
  if (current) ImGui::SetWindowPos(ImVec2(r.x, r.y));
  else ImGui::SetWindowPos(w, ImVec2(r.x, r.y), ImGuiCond_Always);
}

// Where a dialog opens: over the main window's work area (between the top bar and the
// status bar) or, J-113, over the detached window it was opened from, within its monitor.
struct Anchor {
  ImVec2 centre, a0, a1;
};
Anchor dialogAnchor() {
  const ImGuiViewport* m = ImGui::GetMainViewport();
  const ImGuiViewport* vp = m;
  if (viewportsOn()) {
    ImGuiWindow* w = GImGui->NavWindow;
    while (w && (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Tooltip)) && w->ParentWindow) w = w->ParentWindow;
    if (w && w->RootWindowDockTree->Viewport) vp = w->RootWindowDockTree->Viewport;
  }
  const ImVector<ImGuiPlatformMonitor>& mons = GImGui->PlatformIO.Monitors;
  const int mi = static_cast<const ImGuiViewportP*>(vp)->PlatformMonitor;
  Anchor a;
  if (vp == m || mi < 0 || mi >= mons.Size) {
    WorkArea(a.a0, a.a1);  // K-297: between the bars as drawn
    a.centre = ImVec2(m->WorkPos.x + m->WorkSize.x * 0.5f, (a.a0.y + a.a1.y) * 0.5f);
    return a;
  }
  a.a0 = mons[mi].WorkPos;
  a.a1 = ImVec2(mons[mi].WorkPos.x + mons[mi].WorkSize.x, mons[mi].WorkPos.y + mons[mi].WorkSize.y);
  a.centre = ImVec2(gl::clampSafe(vp->Pos.x + vp->Size.x * 0.5f, a.a0.x, std::max(a.a0.x, a.a1.x)),
                    gl::clampSafe(vp->Pos.y + vp->Size.y * 0.5f, a.a0.y, std::max(a.a0.y, a.a1.y)));
  return a;
}
}  // namespace

namespace {
ImGuiStorage gDetachable;  // J-114: windows that pop out although they never dock (editors)
}
void MarkDetachable() {
  if (ImGuiWindow* w = GImGui->CurrentWindow) gDetachable.SetBool(w->ID, true);
}
bool IsMarkedDetachable(const ImGuiWindow* w) { return w && gDetachable.GetBool(w->ID, false); }

void TrackWindowInViewport() {
  ImGuiContext& g = *GImGui;
  ImGuiWindow* w = g.CurrentWindow;
  if (!w) return;
  ImVector<Tracked>& tracked = placing().tracked;
  bool found = false;
  for (Tracked& t : tracked)
    if (t.id == w->ID) t.frame = g.FrameCount, found = true;
  if (!found) tracked.push_back({w->ID, g.FrameCount});
  // The frame a window appears its size is new: placed at once (one frame
  // of content offset at most, never while the user drags it).
  // K-314 (C-03): not while a pivot placement waits for the window's size (an auto-sizing dialog
  // centred by PlaceNextDialog): moving it now would cancel the centring and leave it at ImGui's
  // default corner. It is checked again once placed.
  if (ImGui::IsWindowAppearing() && !beingDragged(w) && w->SetWindowPosVal.x == FLT_MAX) {
    if (viewportsOn() && outsideMain(w)) {
      keepOnMonitors(w, true);
      return;
    }
    ImVec2 a0, a1;
    WorkArea(a0, a1);
    const ImVec2 p = ClampWindowPos(w->Pos, w->Size, a0, a1, false);
    if (p.x != w->Pos.x || p.y != w->Pos.y) ImGui::SetWindowPos(p);
  }
}

namespace {
rubber::Params gRubber;

bool isTracked(ImGuiID id) {
  for (const Tracked& t : placing().tracked)
    if (t.id == id) return true;
  return false;
}

// A window the boundary holds: a tracked one (dialogs, channel settings, ...), a floating panel
// or editor (anything that docks or pops out: the channel rack, the mixer, the piano roll, plugin
// editors) or a floating dock node holding several. Never a popup, menu, tooltip or combo list
// (unless tracked: modal dialogs), a docked window (its node moves it), a fixed (NoMove) window
// or Gridline's own chrome (##topbar, ##status, the dock space host).
bool elasticWindow(const ImGuiWindow* w, bool tracked) {
  if (!w->WasActive || w->Hidden || w->IsFallbackWindow || w != w->RootWindowDockTree || w->DockIsActive) return false;
  if (tracked) return true;
  if (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildMenu |
                  ImGuiWindowFlags_Modal | ImGuiWindowFlags_NoMove))
    return false;
  if (w->Flags & ImGuiWindowFlags_DockNodeHost) return true;
  if (w->Name[0] == '#' && w->Name[1] == '#') return false;
  return !(w->Flags & ImGuiWindowFlags_NoDocking) || IsMarkedDetachable(w);
}

// K-297: a window that opens where another one already is (ImGui puts every window that has no
// place of its own at the same spot, 60,60: Undo history, Performance and Master chain opened
// exactly over each other) moves down and right by a title bar's height, as far as the work area
// lets it.
ImVec2 cascaded(const ImGuiContext& g, const ImGuiWindow* w, ImVec2 p, ImVec2 a1) {
  const float step = std::max(16.0f, std::round(w->TitleBarHeight > 0 ? w->TitleBarHeight : g.FontSize + 2 * g.Style.FramePadding.y));
  for (int k = 0; k < 16; ++k) {
    bool taken = false;
    for (const ImGuiWindow* o : g.Windows)
      if (o != w && elasticWindow(o, isTracked(o->ID)) && std::fabs(o->Pos.x - p.x) < 4.0f && std::fabs(o->Pos.y - p.y) < 4.0f) {
        taken = true;
        break;
      }
    if (!taken) return p;
    const ImVec2 n(p.x + step, p.y + step);
    if (n.x + w->Size.x > a1.x || n.y + w->Size.y > a1.y) return p;  // it would be pushed back (kept inside)
    p = n;
  }
  return p;
}

// K-297 (round 4): a window a layout docks (Settings and Keyboard shortcuts are pages of the
// Tracker, Keyboard shortcuts is Clips' side panel) floats again in a layout that does not. ImGui
// left it with its region's size: after a round of switches Settings floated at 1424 x 810 over the
// whole window, and Keyboard shortcuts on top of it. Each such window gets back the size it last had
// floating and where it had it; one only ever seen docked, page-sized, keeps at most two thirds
// of the work area, centred. A tab the
// user drags out of its region keeps ImGui's behaviour (the region's size), as before.
bool traceFloat() {
  static const bool on = std::getenv("GRIDLINE_TRACE_FLOATBACK") != nullptr;  // (dev: where a docked window floats back)
  return on;
}
void floatSizeBack(ImGuiContext& g, ImVec2 a0, ImVec2 a1) {
  const ImGuiWindow* moving = g.MovingWindow ? g.MovingWindow->RootWindowDockTree : nullptr;
  std::unordered_map<ImGuiID, DockSeen>& seen = placing().dockSeen;
  for (ImGuiWindow* w : g.Windows) {
    if (w->IsFallbackWindow || w != w->RootWindow || (w->Name[0] == '#' && w->Name[1] == '#')) continue;
    if (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_DockNodeHost)) continue;
    // Docked: in a tab or region (a docked window counts as a child of its host; a hidden tab still
    // runs). A window alone in a floating node is not: it is its node's host.
    // (A closed window keeps the dock it had; reopened in a layout that floats it, it comes back.)
    DockSeen& d = seen[w->ID];
    if (w->DockIsActive || (!w->WasActive && w->DockId != 0)) {
      d.docked = true;
      continue;
    }
    if (!w->WasActive || (w->Flags & ImGuiWindowFlags_ChildWindow)) continue;
    if (!d.docked) {
      // Its floating place, once it has settled (a window's first frames show ImGui's default size
      // before the window or its layout sizes it).
      const bool still = std::fabs(d.lastSize.x - w->SizeFull.x) < 0.5f && std::fabs(d.lastSize.y - w->SizeFull.y) < 0.5f;
      d.stable = still ? std::min(d.stable + 1, 100) : 0;
      d.lastSize = w->SizeFull;
      if (d.stable >= 3 && !(w->Flags & ImGuiWindowFlags_AlwaysAutoResize)) {
        if (traceFloat() && (d.floatPos.x != w->Pos.x || d.floatPos.y != w->Pos.y))
          std::fprintf(stderr, "[floatback] frame %d %s floats at %.0f,%.0f %.0fx%.0f (dock %08X active %d hidden %d)\n", g.FrameCount, w->Name,
                       static_cast<double>(w->Pos.x), static_cast<double>(w->Pos.y), static_cast<double>(w->SizeFull.x),
                       static_cast<double>(w->SizeFull.y), w->DockId, w->DockIsActive ? 1 : 0, w->Hidden ? 1 : 0);
        d.floatSize = w->SizeFull, d.floatPos = w->Pos;
      }
      continue;
    }
    d.stable = 0;
    d.docked = false;
    if (w == moving || (w->Flags & ImGuiWindowFlags_AlwaysAutoResize) || (viewportsOn() && outsideMain(w))) continue;  // (dragged out by the user)
    const ImVec2 room(std::max(240.0f, (a1.x - a0.x) * (2.0f / 3.0f)), std::max(200.0f, (a1.y - a0.y) * (2.0f / 3.0f)));
    const bool known = d.floatSize.x > 0 && d.floatSize.y > 0;
    // Never seen floating: only a page-sized one (a whole region in both directions) is cut down; a
    // band (Studio's master chain, 1436 x 150) is a layout's own floating size and stays.
    if (!known && (w->SizeFull.x <= room.x || w->SizeFull.y <= room.y)) continue;
    const ImVec2 size = known ? ImVec2(std::min(d.floatSize.x, a1.x - a0.x), std::min(d.floatSize.y, a1.y - a0.y))
                              : ImVec2(std::min(w->SizeFull.x, room.x), std::min(w->SizeFull.y, room.y));
    if (std::fabs(size.x - w->SizeFull.x) < 1.0f && std::fabs(size.y - w->SizeFull.y) < 1.0f) continue;
    // Where it floated last (kept inside the work area afterwards), else centred.
    const ImVec2 pos = known ? d.floatPos : ImVec2(std::round((a0.x + a1.x - size.x) * 0.5f), std::round((a0.y + a1.y - size.y) * 0.5f));
    if (traceFloat())
      std::fprintf(stderr, "[floatback] frame %d %s back from %.0f,%.0f %.0fx%.0f to %.0f,%.0f %.0fx%.0f\n", g.FrameCount, w->Name,
                   static_cast<double>(w->Pos.x), static_cast<double>(w->Pos.y), static_cast<double>(w->SizeFull.x), static_cast<double>(w->SizeFull.y),
                   static_cast<double>(pos.x), static_cast<double>(pos.y), static_cast<double>(size.x), static_cast<double>(size.y));
    ImGui::SetWindowSize(w, size, ImGuiCond_Always);
    // K-297 (round 5): the size it is drawn at changes too. ImGui only takes the new size at its next
    // Begin; the work area check below (this same frame) measured the old, page-sized one, and pushed
    // the window into the work area's top-left corner (Settings back from the Tracker at 16,64, not
    // where it had floated).
    w->Size = w->SizeFull;
    ImGui::SetWindowPos(w, pos, ImGuiCond_Always);
    if (ImGuiDockNode* n = w->DockNode; n && n->HostWindow == w) n->Pos = pos, n->Size = size;  // (alone in a floating node: its host)
  }
  if (seen.size() > 512)  // (windows gone for good)
    for (auto it = seen.begin(); it != seen.end();) it = ImGui::FindWindowByID(it->first) ? std::next(it) : seen.erase(it);
}

// Once a frame, inside NewFrame() right after ImGui moved the window dragged with the mouse
// (GRIDLINE PATCH (J-117) WindowsMovedHook): before anything is laid out, floating dock node
// hosts included (NewFrame lays those out itself; moved after that, their tab bar was drawn
// where the window no longer was). The first frame of a context, before the hook is installed,
// it runs from ClampTrackedWindows() after NewFrame().
void keepInWorkArea(ImGuiContext* ctx) {
  ImGuiContext& g = *ctx;
  Placing& here = placing();  // (ctx is the current context: NewFrame's hook, or ClampTrackedWindows)
  if (here.elasticFrame == g.FrameCount) return;
  here.elasticFrame = g.FrameCount;
  std::unordered_map<ImGuiID, Elastic>& elastic = here.elastic;
  for (auto it = elastic.begin(); it != elastic.end();) it = g.FrameCount - it->second.seen > 120 ? elastic.erase(it) : std::next(it);
  ImVec2 a0, a1;
  WorkArea(a0, a1);
  floatSizeBack(g, a0, a1);
  const double dt = static_cast<double>(g.IO.DeltaTime);
  const ImGuiWindow* moving = g.MovingWindow ? g.MovingWindow->RootWindowDockTree : nullptr;
  for (ImGuiWindow* w : g.Windows) {
    if (!elasticWindow(w, isTracked(w->ID))) continue;
    if (viewportsOn() && outsideMain(w)) continue;  // J-114: detached, moved and sized by the OS
    Elastic& e = elastic[w->ID];
    const bool fresh = e.seen < g.FrameCount - 1;  // just opened (an editor, a layout loaded): placed at once
    e.seen = g.FrameCount;
    const bool resized = std::fabs(e.w - w->Size.x) >= 1.0f || std::fabs(e.h - w->Size.y) >= 1.0f;  // by code (the user's resize is held below)
    e.w = w->Size.x, e.h = w->Size.y;
    const rubber::Range rx = rubber::range(a0.x, a1.x, w->Size.x), ry = rubber::range(a0.y, a1.y, w->Size.y);
    ImVec2 p;
    if (w == moving) {
      // Dragged by its title bar or tab: ImGui put it under the pointer (NewFrame); the part past
      // an edge is damped. Recomputed from the pointer every frame, the stretch never accumulates.
      p = ImVec2(rubber::drag(w->Pos.x, rx, gRubber), rubber::drag(w->Pos.y, ry, gRubber));
    } else {
      if (g.ActiveIdWindow && g.ActiveIdWindow->RootWindowDockTree == w && g.IO.MouseDown[0]) {  // resized (or a control held): after
        e.x = w->Pos.x, e.y = w->Pos.y;
        continue;
      }
      ImVec2 target(rubber::rest(w->Pos.x, rx), rubber::rest(w->Pos.y, ry));
      if (fresh) target = cascaded(g, w, target, a1);  // K-297: never exactly over another window
      if (target.x == w->Pos.x && target.y == w->Pos.y) {
        e.x = w->Pos.x, e.y = w->Pos.y;
        continue;
      }
      // Put outside (moved or grown) by someone else since: code, a layout applied, a dialog
      // sizing itself; rather than let go there or left there by a shrinking work area: placed
      // at once, like a window that just opened.
      const bool placed = resized || std::fabs(e.x - w->Pos.x) >= 1.0f || std::fabs(e.y - w->Pos.y) >= 1.0f;
      if (fresh || placed || !gRubber.elastic) p = target;
      else p = ImVec2(rubber::spring(e.x, target.x, dt, gRubber), rubber::spring(e.y, target.y, dt, gRubber));
    }
    e.x = p.x, e.y = p.y;
    if (p.x != w->Pos.x || p.y != w->Pos.y) {
      if (traceFloat())
        std::fprintf(stderr, "[floatback] frame %d %s kept in from %.0f,%.0f to %.0f,%.0f (fresh %d, area %.0f,%.0f %.0f,%.0f)\n", g.FrameCount, w->Name,
                     static_cast<double>(w->Pos.x), static_cast<double>(w->Pos.y), static_cast<double>(p.x), static_cast<double>(p.y), fresh ? 1 : 0,
                     static_cast<double>(a0.x), static_cast<double>(a0.y), static_cast<double>(a1.x), static_cast<double>(a1.y));
      ImGui::SetWindowPos(w, p, ImGuiCond_Always);
      if (ImGuiDockNode* n = w->DockNodeAsHost) n->Pos = w->Pos;
    }
  }
}
}  // namespace

void SetWindowRubber(bool elastic) { gRubber.elastic = elastic; }
void ClampTrackedWindows() {
  ImGuiContext& g = *GImGui;
  ImVector<Tracked>& tracked = placing().tracked;
  for (int i = 0; i < tracked.Size;) {
    ImGuiWindow* w = ImGui::FindWindowByID(tracked[i].id);
    if (!w || g.FrameCount - tracked[i].frame > 2) {  // closed
      tracked.erase(tracked.Data + i);
      continue;
    }
    ++i;
  }
  keepInWorkArea(&g);  // (done already this frame once the hook is in)
  g.WindowsMovedHook = keepInWorkArea;
}

// K-442 / K-440: the largest size Dear ImGui lets a window that sizes itself to its content take
// (CalcWindowAutoFitSize): the work size of the monitor the window may extend over (detachable
// windows on), less the safe area padding; otherwise the main viewport's. A dialog laid out for the
// work area between the bars was cut to this instead where the monitor is the smaller of the two
// (the window larger than its monitor's usable area at a large interface scale, a monitor that
// reports less than the window covers): the body did not scroll far enough and the footer, Cancel
// and Start with it, fell below the window's edge. Inside a dialog window this follows ImGui's own
// rule for that window; before its Begin (placing it), the monitor of the focused window's viewport.
ImVec2 DialogFitSize() {
  const ImGuiContext& g = *GImGui;
  const ImVec2 pad = g.Style.DisplaySafeAreaPadding;
  auto less = [&](ImVec2 size) { return ImVec2(size.x - 2 * pad.x, size.y - 2 * pad.y); };
  const auto monitor = [&](int mi, ImVec2& cap) {
    if (mi < 0 || mi >= g.PlatformIO.Monitors.Size) return false;
    cap = less(g.PlatformIO.Monitors[mi].WorkSize);
    return true;
  };
  ImVec2 cap = less(ImGui::GetMainViewport()->WorkSize);
  if (const ImGuiWindow* w = g.CurrentWindow ? g.CurrentWindow->RootWindow : nullptr; w && !(w->Flags & ImGuiWindowFlags_ChildWindow))
    if (monitor(w->ViewportAllowPlatformMonitorExtend, cap)) return cap;
  if (!viewportsOn()) return cap;
  const ImGuiWindow* w = g.NavWindow;
  while (w && (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Tooltip)) && w->ParentWindow) w = w->ParentWindow;
  const ImGuiViewport* vp = w && w->RootWindowDockTree->Viewport ? w->RootWindowDockTree->Viewport : ImGui::GetMainViewport();
  monitor(static_cast<const ImGuiViewportP*>(vp)->PlatformMonitor, cap);
  return cap;
}

float DialogMaxHeight() {
  const Anchor a = dialogAnchor();
  return std::max(200.0f, std::min(a.a1.y - a.a0.y, DialogFitSize().y));
}

ImVec2 DialogArea() {
  const Anchor a = dialogAnchor();
  const ImVec2 cap = DialogFitSize();
  return ImVec2(std::max(240.0f, std::min(a.a1.x - a.a0.x - 2 * theme::kS2, cap.x)),
                std::max(200.0f, std::min(std::max(200.0f, a.a1.y - a.a0.y) - 2 * theme::kS2, cap.y)));
}

ImVec2 FitDialogSize(ImVec2 want) {
  const ImVec2 area = DialogArea();
  return ImVec2(want.x > 0 ? std::min(want.x, area.x) : want.x, want.y > 0 ? std::min(want.y, area.y) : want.y);
}

// K-849: the sizes the user gave the dialogs, by window name (what follows "###"), and their stored text.
namespace {
std::map<std::string, ImVec2> gDialogSizes;
std::string gDialogSizesText;

void writeDialogSizes() {
  gDialogSizesText.clear();
  for (const auto& [name, s] : gDialogSizes)
    gDialogSizesText += name + "=" + std::to_string(static_cast<int>(s.x)) + "x" + std::to_string(static_cast<int>(s.y)) + "\n";
}

std::string dialogKey(const ImGuiWindow* w) {
  const char* id = std::strstr(w->Name, "###");
  return id ? id + 3 : w->Name;
}

void noteDialogSize(const ImGuiWindow* w, ImVec2 from, ImVec2 to) {
  const bool x = std::fabs(to.x - from.x) >= 1.0f, y = std::fabs(to.y - from.y) >= 1.0f;
  if (!x && !y) return;
  const auto [it, fresh] = gDialogSizes.try_emplace(dialogKey(w), to);
  // Only the side that was dragged: the other may be cut to a small screen just now.
  if (!fresh && x) it->second.x = to.x;
  if (!fresh && y) it->second.y = to.y;
  writeDialogSizes();
}

// Is the user resizing `w`: its grip or edge held, double-clicked (fitted), or with the keyboard?
bool userResizes(const ImGuiContext& g, ImGuiWindow* w) {
  if (g.NavWindowingTarget && g.NavWindowingTarget->RootWindowDockTree == w) return true;
  if (g.IO.MouseClickedCount[0] >= 2 || (g.IO.MouseDown[0] && g.IO.MouseClickedLastCount[0] >= 2)) return true;
  if (!g.ActiveId || g.ActiveIdWindow != w) return false;
  for (int i = 0; i < 4; ++i)
    if (g.ActiveId == ImGui::GetWindowResizeCornerID(w, i) || g.ActiveId == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(i))) return true;
  return false;
}

}  // namespace

// Dear ImGui asks for the size of a window with constraints several times a frame, in its Begin (also only
// to measure). The first time in a frame CurrentSize is what the last frame left: another size than that
// frame began with, while the user resizes, is the user's.
void KeepUserSize(ImGuiSizeCallbackData* data) {
  const ImGuiContext& g = *GImGui;
  ImGuiWindow* w = g.CurrentWindow;
  if (!w || w->DockIsActive) return;
  if (w->Flags & (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildWindow)) return;
  const bool forced = g.NextWindowData.SizeCond == ImGuiCond_Always;
  const ImRect& fit = g.NextWindowData.SizeConstraintRect;
  if (w->Appearing) {
    const auto it = gDialogSizes.find(dialogKey(w));
    if (!forced && it != gDialogSizes.end()) data->DesiredSize = ImClamp(it->second, fit.Min, fit.Max);
    return;
  }
  struct Last {
    int frame = -1;
    ImVec2 size;            // as the frame began
    bool desktop = false;  // a window of its own (detached) that the desktop resized in that frame
  };
  static std::map<const ImGuiWindow*, Last> last;  // (by window: a host can hold several Gridlines)
  Last& l = last[w];
  if (l.frame == g.FrameCount) return;
  if (l.frame == g.FrameCount - 1 && !forced && (l.desktop || userResizes(g, w))) noteDialogSize(w, l.size, data->CurrentSize);
  l.frame = g.FrameCount;
  l.size = ImClamp(data->CurrentSize, fit.Min, fit.Max);
  l.desktop = w->ViewportOwned && w->Viewport && w->Viewport->PlatformRequestResize;
}

const std::string& DialogSizes() { return gDialogSizesText; }

void SetDialogSizes(const std::string& text) {
  gDialogSizes.clear();
  for (size_t at = 0; at < text.size();) {
    const size_t end = std::min(text.find('\n', at), text.size());
    const std::string line = text.substr(at, end - at);
    at = end + 1;
    const size_t eq = line.rfind('=');
    int w = 0, h = 0;
    if (eq == std::string::npos || eq == 0 || std::sscanf(line.c_str() + eq + 1, "%dx%d", &w, &h) != 2) continue;
    if (w < 1 || h < 1 || w > 20000 || h > 20000) continue;
    gDialogSizes[line.substr(0, eq)] = ImVec2(static_cast<float>(w), static_cast<float>(h));
  }
  gDialogSizesText = text;  // (as stored: compared with the setting each frame)
}

bool SyncDialogSizes(const std::string& stored, std::string& seen) {
  if (stored != seen) {
    SetDialogSizes(seen = stored);
    return false;
  }
  if (gDialogSizesText == seen || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return false;
  seen = gDialogSizesText;
  return true;
}

void PlaceNextDialog(ImVec2 want, ImGuiCond cond, ImVec2 minSize) {
  const ImVec2 area = DialogArea();
  ImGui::SetNextWindowPos(dialogAnchor().centre, cond, ImVec2(0.5f, 0.5f));
  const ImVec2 size = FitDialogSize(want);
  if (size.x > 0 || size.y > 0) ImGui::SetNextWindowSize(size, cond);
  const bool keeps = want.x > 0 && want.y > 0 && cond == ImGuiCond_Appearing;
  ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(minSize.x, area.x), std::min(minSize.y, area.y)), area, keeps ? KeepUserSize : nullptr);
}

namespace {
// An auto-sizing dialog only knows its final size a few frames after it
// appears (its body measures itself first): keep it centred in the work area
// until then, as PlaceNextDialog placed it.
void settleCentred() {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const ImGuiID key = ImGui::GetID("##j54settle");
  if (w->Appearing) w->StateStorage.SetInt(key, 4);
  const int n = w->StateStorage.GetInt(key, 0);
  if (n <= 0) return;
  w->StateStorage.SetInt(key, n - 1);
  const Anchor a = dialogAnchor();
  ImGui::SetWindowPos(ImVec2(std::round(a.centre.x - w->Size.x * 0.5f), std::round(std::max(a.a0.y, a.centre.y - w->Size.y * 0.5f))));
}
}  // namespace

void SettleDialogCentred() {  // K-325
  markDialog();
  settleCentred();
}

void BeginDialogBody(const char* id, int footerRows) {
  markDialog();
  settleCentred();
  const float padY = ImGui::GetCurrentWindow()->WindowPadding.y;  // the dialog's own padding (often pushed only around Begin)
  // ImGui never auto-fits a window past its screen's work size (less the safe-area padding), and
  // DialogArea() is capped to it (DialogFitSize): past it the footer would fall outside the window.
  const ImVec2 area = DialogArea();
  const float maxH = std::max(120.0f, area.y - ImGui::GetCursorPosY() - padY - DialogFooterHeight(footerRows));
  // Never wider than the screen either (a last resort: dialogs reflow first); past it the body scrolls sideways.
  const float padX = ImGui::GetCurrentWindow()->WindowPadding.x;
  const float maxW = std::max(240.0f, area.x - 2.0f * padX);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(maxW, maxH));
  ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize,
                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_HorizontalScrollbar);
}

float DialogListHeight(float want, float after, int footerRows, float minH) {
  const float padY = ImGui::GetCurrentWindow()->WindowPadding.y;
  const float room = DialogArea().y - ImGui::GetCursorPosY() - padY - DialogFooterHeight(footerRows) - after;
  return std::max(std::min(minH, want), std::min(want, std::floor(room)));
}

void HoldContentWidth(float width) {
  const ImVec2 at = ImGui::GetCursorPos();
  ImGui::Dummy(ImVec2(width, 0));
  ImGui::SetCursorPos(at);
}

void EndDialogBody() { ImGui::EndChild(); }  // the auto-fit width already makes room for the scrollbar

float FormColumn(const char* const* labels, int count, float minX, float maxX, float gap) {
  float w = 0;
  for (int i = 0; i < count; ++i)
    if (labels[i]) w = std::max(w, ImGui::CalcTextSize(labels[i]).x);
  return std::max(minX, std::min(maxX, w + gap));
}

namespace {
void fullTextTooltip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}
}  // namespace

bool TextFit(const char* text, float maxW, ImU32 col, bool framed) {
  if (framed) ImGui::AlignTextToFramePadding();
  const char* shown = theme::fitText(text, std::max(0.0f, maxW));
  const bool cut = std::strcmp(shown, text) != 0;
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::TextUnformatted(shown);
  ImGui::PopStyleColor();
  if (cut) fullTextTooltip(text);
  return cut;
}

std::string FitPath(const std::string& text, float maxW) {
  auto fits = [&](const std::string& s) { return ImGui::CalcTextSize(s.c_str(), s.c_str() + s.size()).x <= maxW; };
  if (fits(text)) return text;
  const char sep = text.find('/') != std::string::npos ? '/' : '\\';
  const size_t site = text.find("://");
  std::vector<std::string> part(1);  // the names, the first with what stands before the path ("Saved in ", "https://site")
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == sep && (site == std::string::npos || i >= site + 3)) part.emplace_back();
    else part.back() += text[i];
  }
  if (part.size() > 1 && part.back().empty()) {  // (a closing separator belongs to the last folder)
    part.pop_back();
    part.back() += sep;
  }
  const size_t n = part.size();
  if (n < 3) return theme::fitTextMiddle(text.c_str(), maxW);
  auto shown = [&](size_t head, size_t tail) {
    std::string s;
    for (size_t i = 0; i < head; ++i) s += part[i] + sep;
    s += "\xE2\x80\xA6";
    for (size_t i = n - tail; i < n; ++i) s += sep + part[i];
    return s;
  };
  size_t head = 1, tail = 1;
  if (!fits(shown(head, tail))) {
    if (fits(shown(0, 1))) return shown(0, 1);
    const std::string lead = std::string("\xE2\x80\xA6") + sep;
    return lead + theme::fitTextMiddle(part.back().c_str(), std::max(0.0f, maxW - ImGui::CalcTextSize(lead.c_str()).x));
  }
  // where it starts (an empty first part is only the root: the folder after it comes first), then what it is called
  if (n > 3 && fits(shown(2, 1))) head = 2;
  for (bool grew = true; grew && head + tail + 1 < n;) {
    grew = false;
    if (fits(shown(head, tail + 1))) ++tail, grew = true;
    if (head + tail + 1 < n && fits(shown(head + 1, tail))) ++head, grew = true;
  }
  return shown(head, tail);
}

bool PathFit(const char* text, float maxW, ImU32 col, bool framed) {
  if (framed) ImGui::AlignTextToFramePadding();
  const std::string shown = FitPath(text, std::max(0.0f, maxW));
  const bool cut = shown != text;
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::TextUnformatted(shown.c_str());
  ImGui::PopStyleColor();
  if (cut) fullTextTooltip(text);
  return cut;
}

namespace {
float gFormColumn = 0;  // K-112b: the Logic layout's form column (0: off)
bool gFormIndentRows = true;
float gSettingsColumn = 0;  // K-112c: the settings pages' value column in Live (0: the usual 168)
}

void SetSettingsColumn(float x) { gSettingsColumn = x; }
float SettingsColumn(float x) { return gSettingsColumn > 0 && std::fabs(x - 168.0f) < 0.5f ? gSettingsColumn : x; }

void SetFormColumn(float column, bool indentRows) { gFormColumn = column, gFormIndentRows = indentRows; }
bool FormRowsIndented() { return gFormColumn > 0 && gFormIndentRows; }
float FormColumnIndent() { return gFormColumn; }

namespace {
void (*gFormLabelHook)(const char*) = nullptr;
}
void setFormLabelHook(void (*fn)(const char* label)) { gFormLabelHook = fn; }

void FormLabelFit(const char* label, float x, ImU32 col, float gap) {
  if (cmdpalette::noting()) cmdpalette::noteFormLabel(label);  // K-93: a setting's row (found, or highlighted)
  if (gFormLabelHook) gFormLabelHook(label);  // K-475 A8b: the label names the field that follows (A11yTree)
  // SameLine(x) counts from the window (or enclosing group) start, not from the indent.
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  x = SettingsColumn(x);  // K-112c: the settings form's column
  const float colX = w->Pos.x - w->Scroll.x + x + w->DC.GroupOffset.x + w->DC.ColumnsOffset.x;
  float room = colX - ImGui::GetCursorScreenPos().x - gap;
  if (gFormColumn > 0) {  // K-112b: the label ends at the column; its room reaches back to the group's edge
    const float left = w->Pos.x - w->Scroll.x + w->DC.GroupOffset.x + w->DC.ColumnsOffset.x + 8.0f;
    if (ImGui::GetCursorScreenPos().x > left) room = std::max(room, colX - gap - left);
    const float tw = label && label[0] ? ImGui::CalcTextSize(theme::fitText(label, std::max(0.0f, room))).x : 0.0f;
    ImGui::SetCursorScreenPos(ImVec2(std::floor(std::max(colX - gap - room, colX - gap - tw)), ImGui::GetCursorScreenPos().y));
  }
  TextFit(label, room, col, true);
  ImGui::SameLine(x);
}

}  // namespace gl::ui
