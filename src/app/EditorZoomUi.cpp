// Gridline - K-19: plugin editor zoom, see EditorZoomUi.h.
#include "A11yTree.h"  // K-475 A8
#include "EditorZoomUi.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/EditorZoom.h"
#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "App.h"
#include "Theme.h"
#include "DialogLayout.h"
#include "GsfLive.h"
#include "Widgets.h"

extern float GImGuiGridlineTextGridY;  // imgui_draw.cpp (GRIDLINE PATCH, K-614)

namespace gl::edzoomui {
namespace {

struct Slot {
  std::string type;
  bool zoomable = true;
  float contentW = 0;
  float chromeW = 0;    // K-210b: the window's own rows around the editor (unzoomed) need this width at least
  float extraH = 0;     // ... and this height (last frame), beside the editor's region
  float rowW = 0;       // ... and the width their rows took last frame (the plugin header at its narrowest)
  float rowsAbove = 0;  // this frame: the width of the window's rows above the region (the plugin header)
  int regionFrame = -10;  // the last frame the region was drawn (a window page without the editor draws none)
  // K-216: the window's own rows above the region this frame (the host's vertices from rowsVtx0 to
  // rowsVtx1) and what they drew (unclipped, screen px)
  int rowsFrame = -10;
  unsigned rowsVtx0 = 0, rowsVtx1 = 0;
  bool rowsValid = false;
  ImRect rows;
  ImVec2 design{0, 0};  // the content's size at 100 % (logical px), last frame
  // cleanup-079: of that height, what a stretching surface took beyond its smallest size (roomBelow / stretched):
  // the zoom is fitted to the editor at its smallest, so the stretch fills the room instead of shrinking the zoom
  float stretch = 0, stretchNow = 0;
  int stretchFrame = -10;
  // cleanup-079: the room the window is sized in this frame (ui::EditorArea(), or in Clips the whole work area
  // when the room above the band would make the editor smaller than it can be: it then floats over the band)
  ImVec2 area{0, 0};
  bool overBand = false;
  float z = 1;          // this frame's zoom
  float lastWant = 0;   // cleanup-079: the size asked for last frame, and the frame the fitted zoom last fell
  int fellFrame = -100;  // (it settles instead of flipping, below)
  float autoZ = 0;      // the automatic zoom picked when the window appeared (0 = not yet)
  int lastFrame = -10;  // last frame the window was drawn
  int shownFrames = 0;  // frames since it appeared
  int recentre = 0;     // frames left to hold the window's centre at `centre` (it settles on a new size)
  ImVec2 centre{0, 0};
  // this frame's magnified region
  bool active = false;
  bool inlineMode = false;  // K-404: inline scaled region inside a container (Device chain)
  ImGuiWindow* host = nullptr;
  ImGuiWindow* child = nullptr;
  ImVec2 origin{0, 0};
  ImRect clip;
  ImVec2 savedFb{1, 1};
  ImVec2 savedVpPos{0, 0}, savedVpSize{0, 0};  // the viewport's rectangle, seen from the region (see begin())
  ImVec2 savedMax{0, 0}, savedIdeal{0, 0};  // K-136: the host's content extent before a reduced editor
  ImDrawList* fg = nullptr;
  int fgStart = 0;
  // K-147 fit report: the editor's ink (what it drew, screen px) against its window
  bool inkValid = false, bodyValid = false;
  bool grouped = false;  // drawn at 100 % straight into the window (no region): measured from hostVtx0
  unsigned hostVtx0 = 0, hostVtx1 = ~0u;
  float overflow = 0;  // how far the laid-out items reach past the region on the right (design px)
  ImRect ink, body, inner, innerClip;
  // the plugin's editor body (markBody): where it starts and the width it says it has
  const ImDrawList* bodyDl = nullptr;
  unsigned bodyVtx = 0, bodyVtxEnd = ~0u;
  float bodyY = 0, bodyEndY = FLT_MAX, bodyW = 0;
  int bodyFrame = -1;
  ImVec2 pad{0, 0};
  // K-286: where the window was last seen inside the main window (closed and opened again, it
  // comes back there instead of centred; a popped-out window opens inside the main window again)
  bool placed = false, reopened = false;
  ImVec2 placedPos{0, 0};
  // drag-resizing with the corner grip
  bool dragging = false;
  float dragZ0 = 1, liveZ = 1;
  ImVec2 dragM0{0, 0}, dragW0{1, 1};
};

float& current() {
  static float z = 1;
  return z;
}
ImVec2& currentOrigin() {  // the top-left of the editor region being drawn (its zoom's fixed point)
  static ImVec2 o{0, 0};
  return o;
}

// K-615: a host can hold several Gridline windows, each with editors and a pointer of its own (told
// apart by their Dear ImGui contexts; the application has one).
template <class T>
std::map<const ImGuiContext*, T>& perWindow() {
  static std::map<const ImGuiContext*, T> all;
  return all;
}
std::map<std::string, Slot>& slots() { return perWindow<std::map<std::string, Slot>>()[ImGui::GetCurrentContext()]; }
std::map<std::string, ImVec2>& designCache() {  // per plugin type: the last design size (opens at once at its zoom)
  static std::map<std::string, ImVec2> m;
  return m;
}

// Family windows of last frame's magnified regions (for the pointer): the window, its
// region's origin and zoom, and the clip of the region (inside: child windows) or none (popups).
struct Member {
  ImVec2 origin;
  float z = 1;
  bool inside = true;
  ImRect clip;
  const ImGuiWindow* rootChild = nullptr;  // K-404: isolates sibling inline scaled editors
};
std::unordered_map<const ImGuiWindow*, Member>& members() {
  return perWindow<std::unordered_map<const ImGuiWindow*, Member>>()[ImGui::GetCurrentContext()];
}
struct Pointer {
  ImU32 lastId = 0;
  int downMask = 0;
  bool captured = false;
  Member capture;
  ImVec2 lastReal{-FLT_MAX, -FLT_MAX};
  ImVec2 exact{-FLT_MAX, -FLT_MAX};  // K-538: the last pointer mapped into a magnified editor, unrounded
};
Pointer& pointer() { return perWindow<Pointer>()[ImGui::GetCurrentContext()]; }

float rememberedZoom(App& a, const std::string& type) { return edzoom::zoomFor(a.settings.getString("ui.editorZoom"), type); }
// K-136: GRIDLINE_PLUGIN_WINDOW_SIZE (tests): a fixed global size instead of the setting
// (the test suite runs the editors at their design size, 1, unless a test clears it).
float globalZoom(App& a) {
  static const char* env = std::getenv("GRIDLINE_PLUGIN_WINDOW_SIZE");
  if (env && *env) return edzoom::globalSize(std::strtod(env, nullptr));
  return edzoom::globalSize(a.settings.getNumber("ui.pluginWindowSize"));
}
// K-223: a type designed for 100 % (Plasma) opens at its full size, not at the global size.
bool fullSize(const std::string& type) {
  const PluginInfo* p = findPlugin(type);
  return p && p->editorFullSize;
}
void remember(App& a, const std::string& type, float z) { a.settings.set("ui.editorZoom", edzoom::withZoom(a.settings.getString("ui.editorZoom"), type, z)); }

// K-147: the window around the editor: its padding on both sides and the title bar (no
// scrollbar: the window is sized to fit, it only scrolls when even kFitMin is too large).
ImVec2 chrome() {
  const ImGuiStyle& st = ImGui::GetStyle();
  return ImVec2(2 * st.WindowPadding.x, 2 * st.WindowPadding.y + ImGui::GetFrameHeight());
}

ImVec2 mapIn(const Member& m, ImVec2 q) { return ImVec2(edzoom::toEditor(m.origin.x, q.x, m.z), edzoom::toEditor(m.origin.y, q.y, m.z)); }
ImVec2 mapOut(ImVec2 o, float z, ImVec2 p) { return ImVec2(edzoom::toScreen(o.x, p.x, z), edzoom::toScreen(o.y, p.y, z)); }

void scaleVertices(ImDrawList* dl, int from, ImVec2 o, float z) {
  for (int i = from; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos = mapOut(o, z, dl->VtxBuffer[i].pos);
}

// K-147: the bounding box of what a draw list shows (screen px). A command clipped only
// by its window (no clip rectangle of the editor's own) counts unclipped, so content that
// runs past the window is found; one the editor clipped itself counts as clipped.
void addInk(ImRect& ink, bool& any, const ImDrawList* dl, int cmd0, int cmd1, const ImRect& wclip, ImVec2 o, float z, unsigned vtxFrom = 0,
            unsigned vtxTo = ~0u) {
  cmd1 = std::min(cmd1, dl->CmdBuffer.Size);
  for (int c = std::max(0, cmd0); c < cmd1; ++c) {
    const ImDrawCmd& cmd = dl->CmdBuffer[c];
    if (cmd.UserCallback || cmd.ElemCount == 0) continue;
    ImRect bb(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
    for (unsigned i = 0; i < cmd.ElemCount; ++i) {
      const unsigned vi = dl->IdxBuffer[static_cast<int>(cmd.IdxOffset + i)] + cmd.VtxOffset;
      if (vi >= static_cast<unsigned>(dl->VtxBuffer.Size) || vi < vtxFrom || vi >= vtxTo) continue;
      const ImDrawVert& v = dl->VtxBuffer[static_cast<int>(vi)];
      if ((v.col & IM_COL32_A_MASK) == 0) continue;  // anti-aliasing fringes
      bb.Add(v.pos);
    }
    if (bb.Min.x > bb.Max.x) continue;
    const ImRect clip(cmd.ClipRect.x, cmd.ClipRect.y, cmd.ClipRect.z, cmd.ClipRect.w);
    const bool own = clip.Min.x > wclip.Min.x + 0.5f || clip.Min.y > wclip.Min.y + 0.5f || clip.Max.x < wclip.Max.x - 0.5f || clip.Max.y < wclip.Max.y - 0.5f;
    if (own) bb.ClipWithFull(clip);
    if (bb.Min.x >= bb.Max.x || bb.Min.y >= bb.Max.y) continue;
    ink.Add(ImRect(mapOut(o, z, bb.Min), mapOut(o, z, bb.Max)));
    any = true;
  }
}

void grip(App& a, Slot& s) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (!w || w->SkipItems || !s.zoomable) return;
  const float g = theme::kS4;
  const ImVec2 br(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
  const ImRect bb(ImVec2(br.x - g, br.y - g), br);
  const ImGuiID id = w->GetID("##edzoomgrip");
  ImGui::PushClipRect(w->Rect().Min, w->Rect().Max, false);
  ImGui::KeepAliveID(id);
  bool hovered = false, held = false;
  const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
  gsf::live::autoItemAt("##edzoomgrip", id, bb.Min, bb.Max);  // K-482 H1: <window>/zoomGrip (no ImGui item of its own)
  a11ytree::nodeAt(id, bb.Min, bb.Max, a11y::Role::Button, i18n::tr("Editor zoom"));  // K-475 A8: drag the corner to zoom
  const ImGuiIO& io = ImGui::GetIO();
  if (pressed) {
    s.dragging = true;
    s.dragZ0 = s.liveZ = s.z;
    s.dragM0 = io.MousePos;
    s.dragW0 = ImVec2(std::max(1.0f, w->Size.x), std::max(1.0f, w->Size.y));
  }
  if (s.dragging && held) {
    const float rx = (s.dragW0.x + io.MousePos.x - s.dragM0.x) / s.dragW0.x;
    const float ry = (s.dragW0.y + io.MousePos.y - s.dragM0.y) / s.dragW0.y;
    s.liveZ = edzoom::roundZoom(s.dragZ0 * std::max(rx, ry));  // proportions kept: the larger stretch wins
  } else if (s.dragging) {
    s.dragging = false;
    remember(a, s.type, s.liveZ);
  }
  if (hovered || held) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
    char b[160];
    std::snprintf(b, sizeof b, "%s  (%.0f %%)", i18n::tr("Drag to resize the editor; its size is remembered for this plugin"),
                  static_cast<double>(s.z * 100.0f));
    a.setHint(b);
  }
  const auto& P = theme::pal();
  const ImU32 c = held ? P.hot : hovered ? P.text : P.textFaint;
  ImDrawList* dl = w->DrawList;
  // K-286: three short diagonals in the corner, kept in the window's padding (never over the editor's corner)
  for (int k = 1; k <= 3; ++k) {
    const float d = static_cast<float>(k) * 3.0f;
    dl->AddLine(ImVec2(br.x - 3 - d, br.y - 3), ImVec2(br.x - 3, br.y - 3 - d), c, 1.0f);
  }
  ImGui::PopClipRect();
}

}  // namespace

constexpr int kReopenFrames = 8;  // K-286: frames a window opened again holds its place while its size settles

// K-286: a window opened again goes where it was, moved only as far as it takes to keep the whole
// window in the work area (a taller editor than last time)
static void placeReopened(Slot& s) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  // K-297: another window already there (Smooth hands the effect it showed to a window of its own
  // at this place) moves this one down and right by a title bar, as fresh windows cascade
  const ImGuiContext& g = *GImGui;
  const float step = g.FontSize + g.Style.FramePadding.y * 2.0f;
  for (int pass = 0; pass < 8; ++pass) {
    bool hit = false;
    for (const ImGuiWindow* w : g.Windows) {
      if (w == s.host || !w->WasActive || w->Hidden || (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) continue;
      if (std::fabs(w->Pos.x - s.placedPos.x) <= 4.0f && std::fabs(w->Pos.y - s.placedPos.y) <= 4.0f) hit = true;
    }
    if (!hit) break;
    s.placedPos.x += step, s.placedPos.y += step;
  }
  ImVec2 p = s.placedPos;
  if (s.host && s.shownFrames > 1) {
    const ImVec2 sz = s.host->Size;
    p.x = std::max(vp->WorkPos.x, std::min(p.x, vp->WorkPos.x + vp->WorkSize.x - sz.x));
    p.y = std::max(vp->WorkPos.y, std::min(p.y, vp->WorkPos.y + vp->WorkSize.y - sz.y));
  }
  ImGui::SetNextWindowPos(p, ImGuiCond_Always);
}

static float autoFitMaxH(const ImGuiWindow* w);
constexpr float kStretchReadable = 0.85f;  // cleanup-079: a stretching editor's smallest fitted size (it scrolls below)

float prepare(App& a, const char* key, const std::string& type, float contentW, bool zoomable, float chromeW) {
  Slot& s = slots()[key];
  const int frame = ImGui::GetFrameCount();
  // K-210b: the window's own rows (drawn at the interface size, outside the zoomed region) took
  // this much of its height last frame
  if (s.host && s.regionFrame == frame - 1 && s.design.y > 0) {
    s.extraH = std::max(0.0f, s.host->DC.CursorMaxPos.y - s.host->DC.CursorStartPos.y - std::ceil(s.design.y * s.z));
    s.rowW = s.rowsAbove;
  }
  if (s.lastFrame < frame - 1) s.reopened = s.placed;  // K-286: opened again: where it was, not centred
  if (s.lastFrame >= frame - 1 && s.type != type && s.host && s.shownFrames > 1) {
    // K-297: another plugin shown in the open window keeps the window's top-left (it re-centred,
    // jumping by half the size difference every time another effect was opened)
    s.reopened = true;
    s.placedPos = s.host->Pos;
  }
  if (s.lastFrame < frame - 1 || s.type != type) {  // (re)appeared, or another plugin in the window
    s.shownFrames = 0;
    s.rowW = 0;
    s.autoZ = 0;
    s.dragging = false;
    if (s.type != type) {
      auto it = designCache().find(type);
      s.design = it != designCache().end() ? it->second : ImVec2(0, 0);
    }
  }
  if (s.lastFrame != frame) ++s.shownFrames;
  s.lastFrame = frame;
  // cleanup-079: an editor with a surface that stretches to the room (Scribe) reported it a frame or two ago
  const bool stretches = s.type == type && s.stretchFrame >= frame - 2;
  s.type = type;
  s.zoomable = zoomable;
  s.contentW = contentW;
  s.chromeW = chromeW;
  if (!zoomable) {
    s.area = ImVec2(0, 0), s.overBand = false;
    if (s.reopened && s.shownFrames <= kReopenFrames) placeReopened(s);
    return s.z = 1.0f;
  }
  ImVec2 area = ui::EditorArea();
  // cleanup-079: a floating window is never taller than ImGui's auto-fit allows (the display's work area, which
  // on a display smaller than the window's room is less than that room): a stretching editor, which fills the
  // room it is given, has its zoom fitted to what the window can get
  if (stretches && !(s.host && s.host->DockIsActive)) area.y = std::min(area.y, autoFitMaxH(s.host));
  ImVec2 ch = chrome();
  ch.y += s.extraH;  // K-210b: the window's own rows keep their size: the editor gets the rest
  const float fitH = std::max(0.0f, s.design.y - s.stretch);  // cleanup-079: the editor at its smallest
  const float winW = contentW + ch.x, winH = fitH > 0 ? fitH + ch.y : 0.0f;
  float want = s.dragging ? s.liveZ : rememberedZoom(a, type);
  if (!(want > 0)) {  // K-136: the global size (or the automatic one, when that is on and larger)
    const bool fit = a.settings.getBool("ui.pluginWindowFit");
    // (c080: the automatic size is measured from the editor and the window's frame only, never the
    // window's own rows (extraH): those are known a frame later or not, depending on the zoom the
    // window first opened at, so the pick changed with the global size)
    if (fit && s.autoZ <= 0 && winH > 0) s.autoZ = edzoom::autoZoom(winW, fitH + chrome().y, area.x, area.y);
    want = std::max(globalZoom(a), fit && s.autoZ > 0 ? s.autoZ : 0.0f);
    if (fullSize(type)) want = std::max(want, 1.0f);  // K-223: full size, reduced below only to fit the screen
  }
  // K-147: the editor (not its chrome) is what scales: it gets the room the chrome leaves.
  // (a few px to spare: a window exactly as tall as the room would show a scrollbar for a rounding px)
  // (when the window's own rows leave no room at all, the editor takes its smallest size and the window scrolls)
  float z = edzoom::fitZoom(want, contentW, fitH, area.x - ch.x - 4.0f, std::max(1.0f, area.y - ch.y - 4.0f));
  s.overBand = false;  // (K-534: no band under the editors now; the dev report still prints it)
  // cleanup-079 round 2: a stretching editor (a note canvas) is never shrunk below a readable size to fit the
  // height: when its width allows it keeps 85 % at least (or the size asked for, if smaller) and its window
  // scrolls instead (at 200 % on 1440 x 900 the height alone took Scribe down to 60 %).
  if (stretches && contentW > 0) {
    const float zWide = std::floor((area.x - ch.x - 4.0f) / contentW * 100.0f + 1e-3f) / 100.0f;
    z = std::max(z, std::min({edzoom::clampZoom(want), zWide, kStretchReadable}));
  }
  s.area = area;
  // Tests that pin the size (GRIDLINE_PLUGIN_WINDOW_SIZE, see globalZoom) click at design
  // positions: there a large editor keeps its size and scrolls, as before K-147.
  static const bool pinned = [] {
    const char* env = std::getenv("GRIDLINE_PLUGIN_WINDOW_SIZE");
    return env && *env;
  }();
  if (pinned) z = std::max(z, std::min(edzoom::clampZoom(want), 1.0f));
  // cleanup-079: a stretching editor's fitted zoom can flip between sizes frame after frame (the window's own rows
  // wrap at the narrower width and take the room the wider one had, and the editor takes what is left). With the
  // same size asked for, a rise within a few frames of a fall is that flip: the window keeps the smaller zoom and
  // settles. A new size asked for is taken at once; other editors are not held.
  if (std::fabs(want - s.lastWant) > 1e-4f || s.dragging) s.fellFrame = -100;
  s.lastWant = want;
  if (z < s.z - 0.001f) s.fellFrame = frame;
  else if (stretches && z > s.z + 0.001f && frame - s.fellFrame < 8) z = s.z;
  const float prev = s.z;
  s.z = std::fabs(z - 1.0f) > 0.001f ? z : 1.0f;
  if (std::fabs(prev - s.z) > 0.001f) s.rowW = 0;  // another size: the rows are measured again at the editor's width
  ImGuiViewport* vp = ImGui::GetMainViewport();
  if (s.reopened && s.shownFrames <= kReopenFrames) {
    placeReopened(s);  // its top-left stays put while its size settles
  } else if (s.shownFrames <= 4 && (s.z != 1.0f || std::fabs(prev - s.z) > 0.001f)) {  // opened at another size: centred on its final size
    s.centre = ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.45f);
    s.recentre = 4;
  } else if (std::fabs(prev - s.z) > 0.001f && !s.dragging && s.host && s.shownFrames > 1) {
    // Another size picked: the window grows or shrinks about its centre (a drag keeps its corner).
    s.centre = ImVec2(s.host->Pos.x + s.host->Size.x * 0.5f, s.host->Pos.y + s.host->Size.y * 0.5f);
    s.recentre = 4;  // the auto-sized window settles over a few frames
  }
  if (s.recentre > 0) {
    --s.recentre;
    // K-286: about its centre, but never past the work area's top or left (a window grown taller
    // than the room above its centre had its title bar and header row cut off at the top)
    const ImVec2 sz = s.host && s.shownFrames > 1 ? s.host->Size : ImVec2(0, 0);
    const ImVec2 p0(s.centre.x - sz.x * 0.5f, s.centre.y - sz.y * 0.5f);
    ImVec2 p = p0;
    p.x = std::max(vp->WorkPos.x, std::min(p.x, vp->WorkPos.x + vp->WorkSize.x - sz.x));
    p.y = std::max(vp->WorkPos.y, std::min(p.y, vp->WorkPos.y + vp->WorkSize.y - sz.y));
    if (sz.x > 0 && (p.x != p0.x || p.y != p0.y)) {
      ImGui::SetNextWindowPos(ImVec2(std::round(p.x), std::round(p.y)), ImGuiCond_Always);
    } else {
      ImGui::SetNextWindowPos(s.centre, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    }
  }
  return s.z;
}

void begin(App&, const char* key) {
  Slot& s = slots()[key];
  ImGuiContext& g = *GImGui;
  s.host = ImGui::GetCurrentWindow();
  s.regionFrame = ImGui::GetFrameCount();
  s.rowsAbove = std::max(0.0f, s.host->DC.CursorMaxPos.x - s.host->DC.CursorStartPos.x);
  if (s.rowsFrame == s.regionFrame) s.rowsVtx1 = static_cast<unsigned>(s.host->DrawList->VtxBuffer.Size);
  s.child = nullptr;
  // K-147: every built-in editor is drawn in its own region of exactly its width (at 100 %
  // too), so the window, the header and the editor agree at every size.
  s.active = s.zoomable && s.z != 1.0f;
  s.grouped = !s.active;
  s.hostVtx0 = static_cast<unsigned>(s.host->DrawList->VtxBuffer.Size);
  s.hostVtx1 = ~0u;
  // K-286: an editor narrower than its window (the window's own rows need more width: a small
  // effect's header, the channel window's rows) sits in the middle, not against the left edge
  if (s.zoomable) {
    const float regionW = s.active ? std::floor(s.contentW * s.z + 0.01f) : s.contentW;
    const float spare = ImGui::GetContentRegionAvail().x - regionW;
    if (spare >= 2.0f) ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + std::floor(spare * 0.5f), ImGui::GetCursorScreenPos().y));
  }
  s.origin = ImGui::GetCursorScreenPos();
  current() = s.z;
  currentOrigin() = s.origin;
  s.inner = s.host->InnerRect;
  s.innerClip = s.host->InnerClipRect;
  s.pad = s.host->WindowPadding;
  if (!s.active) {
    ImGui::BeginGroup();
    // K-216: at 100 % a built-in editor keeps inside its width, as it does in its region at any
    // other size (a glow or shadow past it would reach into the window's padding, at its edge)
    if (s.zoomable) ImGui::PushClipRect(ImVec2(s.origin.x, s.origin.y - 4096), ImVec2(s.origin.x + s.contentW, s.origin.y + 16384), true);
    return;
  }
  s.clip = s.host->InnerClipRect;
  s.savedMax = s.host->DC.CursorMaxPos;
  s.savedIdeal = s.host->DC.IdealMaxPos;
  if (s.z < 1.0f)  // K-136: a reduced editor is laid out at its full design size, past the smaller window's edges
    ImGui::PushClipRect(ImVec2(s.origin.x - 4096, s.origin.y - 4096), ImVec2(s.origin.x + 16384, s.origin.y + 16384), false);
  ImGuiViewportP* vp = s.host->Viewport;
  s.savedFb = vp->FramebufferScale;
  // The region is laid out at its design size: a reduced editor's lower rows lie past the screen in
  // layout coordinates, and ImGui takes no hover over an item outside the viewport (its main rect),
  // so they could not be clicked (Plasma's play bar and its Keyboard button at 1440 x 900). While the
  // region is drawn, the viewport is the screen seen in the region's coordinates.
  s.savedVpPos = vp->Pos, s.savedVpSize = vp->Size;
  {
    const ImVec2 a = mapIn(Member{s.origin, s.z, true, {}}, vp->Pos), b = mapIn(Member{s.origin, s.z, true, {}}, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y));
    GImGuiGridlineTextGridY = a.y;  // K-614: text keeps to device rows in the magnified region too
    vp->Pos = ImVec2(std::min(a.x, vp->Pos.x), std::min(a.y, vp->Pos.y));
    vp->Size = ImVec2(std::max(b.x, s.savedVpPos.x + s.savedVpSize.x) - vp->Pos.x, std::max(b.y, s.savedVpPos.y + s.savedVpSize.y) - vp->Pos.y);
  }
  if (s.z != 1.0f) {
    vp->FramebufferScale = ImVec2(s.savedFb.x * s.z, s.savedFb.y * s.z);  // glyphs baked at the magnified density
    g.DrawListSharedData.InitialFringeScale = 1.0f / s.z;                 // anti-aliasing stays one device pixel wide
  }
  s.fg = ImGui::GetForegroundDrawList(vp);
  s.fgStart = s.fg->VtxBuffer.Size;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##edzoom", ImVec2(s.contentW, 0), ImGuiChildFlags_AutoResizeY,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  s.child = ImGui::GetCurrentWindow();
}

void markRows(const char* key) {
  Slot& s = slots()[key];
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (!w) return;
  s.rowsFrame = ImGui::GetFrameCount();
  s.rowsVtx0 = static_cast<unsigned>(w->DrawList->VtxBuffer.Size);
  s.rowsVtx1 = s.rowsVtx0;
}

float currentZoom() { return current(); }
float zoomOf(const char* key) {
  const auto it = slots().find(key);
  return it != slots().end() && it->second.lastFrame >= ImGui::GetFrameCount() - 1 ? it->second.z : 1.0f;
}
// The tallest ImGui's auto-fit makes window `w`: the main work area, or its monitor's, less the safe padding.
static float autoFitMaxH(const ImGuiWindow* w) {
  float h = ImGui::GetMainViewport()->WorkSize.y;
  const ImGuiWindow* root = w && w->RootWindow ? w->RootWindow : w;
  const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  if (root && root->ViewportAllowPlatformMonitorExtend >= 0 && root->ViewportAllowPlatformMonitorExtend < pio.Monitors.Size)
    h = pio.Monitors[root->ViewportAllowPlatformMonitorExtend].WorkSize.y;
  return h - 2.0f * ImGui::GetStyle().DisplaySafeAreaPadding.y;
}
static Slot* drawingSlot() {
  ImGuiWindow* cur = ImGui::GetCurrentWindow();
  const int f = ImGui::GetFrameCount();
  for (auto& [k, s] : slots())
    if (s.regionFrame == f && s.zoomable && s.host && (s.host == cur || s.child == cur)) return &s;
  return nullptr;
}
void stretched(float h) {
  if (Slot* s = drawingSlot()) s->stretchNow = std::max(0.0f, h), s->stretchFrame = ImGui::GetFrameCount();
}
bool inEditorWindow() { return drawingSlot() != nullptr; }
float roomBelow() {
  if (Slot* sp = drawingSlot()) {
    Slot& s = *sp;
    // docked: the dock's height; floating: the room the window may take (nextWindowSize's cap)
    // (ImGui's auto-fit never makes a floating window taller than autoFitMaxH)
    const float room = s.host->DockIsActive ? s.host->InnerRect.GetHeight() + chrome().y : std::min(s.area.y, autoFitMaxH(s.host));
    if (!(room > 0)) return 0;
    const float full = (room - chrome().y - s.extraH - 6.0f) / std::max(0.1f, s.z);
    return std::max(0.0f, full - (ImGui::GetCursorScreenPos().y - s.origin.y));
  }
  return 0;
}
ImVec2 toScreenHere(ImVec2 p) { return current() == 1.0f ? p : mapOut(currentOrigin(), current(), p); }

void markBodyEnd() {
  for (auto& [key, s] : slots())
    if (s.bodyFrame == ImGui::GetFrameCount() && s.bodyDl == ImGui::GetWindowDrawList() && s.bodyVtxEnd == ~0u) {
      s.bodyVtxEnd = static_cast<unsigned>(s.bodyDl->VtxBuffer.Size);
      s.bodyEndY = ImGui::GetCursorScreenPos().y;
    }
}

void markBody(float width) {
  for (auto& [key, s] : slots())
    if (s.lastFrame == ImGui::GetFrameCount() && s.host && ((s.active && current() == s.z && s.child) || (s.grouped && s.zoomable)) &&
        ImGui::GetCurrentWindow()->RootWindow == s.host->RootWindow) {
      s.bodyDl = ImGui::GetWindowDrawList();
      s.bodyVtx = static_cast<unsigned>(s.bodyDl->VtxBuffer.Size);
      s.bodyY = ImGui::GetCursorScreenPos().y;
      s.bodyVtxEnd = ~0u;
      s.bodyEndY = FLT_MAX;
      s.bodyW = width;
      s.bodyFrame = ImGui::GetFrameCount();
    }
}

void end(App& a, const char* key) {
  Slot& s = slots()[key];
  current() = 1;
  ImGuiContext& g = *GImGui;
  if (!s.active) {
    if (s.zoomable) ImGui::PopClipRect();
    ImGui::EndGroup();
    s.design = ImVec2(std::max(s.contentW, ImGui::GetItemRectSize().x), ImGui::GetItemRectSize().y);
    s.stretch = s.stretchFrame == ImGui::GetFrameCount() ? s.stretchNow : 0.0f;
    s.overflow = s.zoomable ? std::max(0.0f, ImGui::GetItemRectMax().x - (s.origin.x + s.contentW)) : 0.0f;
  } else {
    s.design = s.child ? s.child->Size : ImVec2(s.contentW, 0);
    // K-492: the region's height is what the editor laid out this frame. The child sizes itself to its content a frame
    // late, so on the frame a window first leaves 100 % (the region begins) its size was nearly nothing and the
    // window collapsed to its title and header rows for a frame while its corner was dragged.
    if (s.child) s.design.y = std::max(s.design.y, std::ceil(s.child->DC.CursorMaxPos.y - s.child->DC.CursorStartPos.y));
    s.stretch = s.stretchFrame == ImGui::GetFrameCount() ? s.stretchNow : 0.0f;
    s.overflow = s.child ? std::max(0.0f, s.child->DC.CursorMaxPos.x - (s.child->Pos.x + s.contentW)) : 0.0f;
    ImGui::EndChild();
    if (s.z < 1.0f) {  // the window holds only the reduced picture (not the design size laid out above)
      ImGui::PopClipRect();
      s.host->DC.CursorMaxPos = s.savedMax;
      s.host->DC.IdealMaxPos = s.savedIdeal;
    }
    ImGuiViewportP* vp = s.host->Viewport;
    vp->FramebufferScale = s.savedFb;
    vp->Pos = s.savedVpPos, vp->Size = s.savedVpSize;
    g.DrawListSharedData.InitialFringeScale = 1.0f;
    GImGuiGridlineTextGridY = FLT_MAX;
    ImGui::SetFontRasterizerDensity(s.savedFb.x);
    if (g.IO.Fonts)
      for (ImFont* f : g.IO.Fonts->Fonts)
        if (f) f->CurrentRasterizerDensity = s.savedFb.x;
    if (s.fg) scaleVertices(s.fg, s.fgStart, s.origin, s.z);  // overlays the editor drew on the foreground
    s.fg = nullptr;
    // The window holds the magnified picture (K-147: whole pixels up, never a clipped row).
    ImGui::SetCursorScreenPos(s.origin);
    ImGui::Dummy(ImVec2(std::floor(s.design.x * s.z + 0.01f), std::ceil(s.design.y * s.z - 0.01f)));
  }
  if (s.design.y > 0) designCache()[s.type] = s.design;
  if (s.host) s.hostVtx1 = static_cast<unsigned>(s.host->DrawList->VtxBuffer.Size);  // (the size grip is not the editor)
  if (const ImGuiWindow* root = s.host ? s.host->RootWindow : nullptr) {  // K-286: its place, for opening it again
    s.placed = root->Viewport == ImGui::GetMainViewport() && !root->DockIsActive;
    if (s.placed) s.placedPos = root->Pos;
  }
  grip(a, s);
}

int nextWindowSize(const char* key) {
  const Slot& s = slots()[key];
  const ImVec2 area = s.area.y > 0 ? s.area : ui::EditorArea(), ch = chrome();
  const ImGuiStyle& st = ImGui::GetStyle();
  float w = std::max({std::floor(s.contentW * s.z + 0.01f), s.chromeW, std::ceil(s.rowW - 0.01f)}) + ch.x;
  // Under the fit floor the editor is taller than the room: the window scrolls, with room for the bar.
  if (s.design.y > 0 && std::ceil(s.design.y * s.z) + ch.y + s.extraH > area.y + 0.5f) w += st.ScrollbarSize;
  const bool scrollX = w > area.x + 0.5f;
  w = std::min(w, area.x);
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, std::max(1.0f, area.y)));
  return scrollX ? ImGuiWindowFlags_HorizontalScrollbar : 0;
}

void sizeMenu(App& a, const std::string& type, const char* key) {
  const float remembered = rememberedZoom(a, type);
  const auto it = slots().find(key);
  const float shown = it != slots().end() && it->second.type == type ? it->second.z : 1.0f;
  if (!ImGui::BeginMenu(i18n::tr("Editor size"))) return;
  char b[96];
  // K-136: no size of its own: the global plugin window size (Settings > Interface).
  // K-223: a type designed for 100 % opens at its full size instead (smaller only on a small screen).
  const bool full = fullSize(type);
  std::snprintf(b, sizeof b, "%s (%.0f %%)", full ? i18n::tr("Full size, fitted to the screen") : i18n::tr("Same as other plugins"),
                static_cast<double>((remembered > 0 ? (full ? std::max(1.0f, globalZoom(a)) : globalZoom(a)) : shown) * 100.0f));
  if (ImGui::MenuItem(b, nullptr, remembered <= 0)) remember(a, type, 0);
  if (full) ui::Hint("Opens at its full size, smaller only when the screen has no room for it");
  else ui::Hint("The plugin window size set in Settings > Interface");
  ImGui::Separator();
  for (float z : edzoom::kSteps) {
    std::snprintf(b, sizeof b, "%.0f %%", static_cast<double>(z * 100.0f));
    if (ImGui::MenuItem(b, nullptr, remembered > 0 && std::fabs(remembered - z) < 0.005f)) remember(a, type, z);
  }
  if (remembered > 0 && std::none_of(std::begin(edzoom::kSteps), std::end(edzoom::kSteps), [&](float z) { return std::fabs(remembered - z) < 0.005f; })) {
    std::snprintf(b, sizeof b, "%.0f %%", static_cast<double>(remembered * 100.0f));
    ImGui::MenuItem(b, nullptr, true, false);
  }
  ImGui::EndMenu();
}

void mapPointer() {
  ImGuiContext& g = *GImGui;
  auto& ptr = pointer();
  auto& [lastId, downMask, captured, capture, lastReal, exact] = ptr;
  auto hit = [&g](ImVec2 q, Member& out) {
    for (int i = g.Windows.Size - 1; i >= 0; --i) {
      const ImGuiWindow* w = g.Windows[i];
      if (!w->Active || w->Hidden || (w->Flags & ImGuiWindowFlags_NoMouseInputs)) continue;
      if (g.MouseViewport && w->Viewport != g.MouseViewport) continue;
      const auto it = members().find(w);
      if (it == members().end()) {
        if (w->OuterRectClipped.Contains(q)) return false;  // another window is on top here
        continue;
      }
      const Member& m = it->second;
      ImRect r(mapOut(m.origin, m.z, w->OuterRectClipped.Min), mapOut(m.origin, m.z, w->OuterRectClipped.Max));
      if (m.inside) r.ClipWithFull(m.clip);
      if (r.Contains(q)) {
        out = m;
        return true;
      }
    }
    return false;
  };
  auto map = [&](ImVec2 q) {
    Member m;
    if (ptr.downMask != 0) return ptr.captured ? mapIn(ptr.capture, q) : q;  // (C++17: a lambda takes no structured binding)
    return hit(q, m) ? mapIn(m, q) : q;
  };
  bool released = false;
  for (ImGuiInputEvent& e : g.InputEventsQueue) {
    if (e.EventId <= lastId) continue;
    lastId = e.EventId;
    if (e.Type == ImGuiInputEventType_MousePos && e.MousePos.PosX > -FLT_MAX * 0.5f) {
      lastReal = ImVec2(e.MousePos.PosX, e.MousePos.PosY);
      const ImVec2 m = map(lastReal);
      e.MousePos.PosX = m.x;
      e.MousePos.PosY = m.y;
      exact = m.x != lastReal.x || m.y != lastReal.y ? m : ImVec2(-FLT_MAX, -FLT_MAX);
    } else if (e.Type == ImGuiInputEventType_MouseButton) {
      const int bit = 1 << std::clamp(e.MouseButton.Button, 0, 7);
      if (e.MouseButton.Down) {
        if (downMask == 0) captured = lastReal.x > -FLT_MAX * 0.5f && hit(lastReal, capture);
        downMask |= bit;
      } else if (downMask & bit) {
        downMask &= ~bit;
        released = downMask == 0;
      }
    }
  }
  if (released && captured) {  // the pointer is over whatever lies there now
    captured = false;
    const ImVec2 m = map(lastReal);
    ImGui::GetIO().AddMousePosEvent(m.x, m.y);
    lastId = g.InputEventsNextEventId - 1;
  }
  // K-136: a reduced editor (under 100 %) is laid out larger than it shows, so its windows'
  // rectangles reach past the picture. While the pointer is not over the picture they take
  // no mouse input this frame (ImGui finds the hovered window before they begin again).
  Member over;
  const bool onPicture = lastReal.x > -FLT_MAX * 0.5f && hit(lastReal, over);
  if (!onPicture && !(downMask != 0 && captured))
    for (auto& [w, m] : members())
      if (m.z < 1.0f) const_cast<ImGuiWindow*>(w)->Flags |= ImGuiWindowFlags_NoMouseInputs;
  // K-219: over the picture the pointer is in the editor's design coordinates. A window that is not
  // part of the editor but lies at those coordinates (the rows of the editor's own window under a
  // reduced editor, such as a channel's Note FX panel) must not take it, or ImGui finds it hovered
  // and the editor's controls there (Plasma's keyboard drawer) cannot be clicked.
  const bool held = downMask != 0 && captured;
  if (held || onPicture) {
    const Member& m = held ? capture : over;
    if (m.z != 1.0f) {
      const ImVec2 q = mapIn(m, lastReal);
      std::vector<const ImGuiWindow*> keep;  // this editor's windows and the windows they sit in
      for (const auto& [w, mm] : members()) {
        if (m.rootChild && mm.rootChild != m.rootChild) {
          // K-404: sibling inline scaled editors whose design rects overlap `q` must not steal input
          const_cast<ImGuiWindow*>(w)->Flags |= ImGuiWindowFlags_NoMouseInputs;
          continue;
        }
        for (const ImGuiWindow* p = w; p; p = p->ParentWindow) keep.push_back(p);
      }
      for (ImGuiWindow* w : g.Windows) {
        if (!w->Active || w->Hidden || (g.MouseViewport && w->Viewport != g.MouseViewport)) continue;
        if (std::find(keep.begin(), keep.end(), w) != keep.end() || !w->OuterRectClipped.Contains(q)) continue;
        w->Flags |= ImGuiWindowFlags_NoMouseInputs;
      }
    }
  }
}

// K-147: the ink of the editor in `s` this frame (before the magnified picture is scaled).
// K-142: the fit report (ink, body, header rows) is read only by the dev reports ("edzoom" and
// "fitall"); measuring walks every index the editor drew, so it runs only in a run driven by a
// dev-input script, or once such a report was asked for.
static bool gFitReportsWanted = false;
static bool fitReportsWanted() { return gFitReportsWanted || ui::devKnobsEnabled(); }

void measure(Slot& s, int frame) {
  ImGuiContext& g = *GImGui;
  s.inkValid = false;
  s.rowsValid = false;
  if (!fitReportsWanted()) return;
  if (!s.host || !s.zoomable || s.lastFrame != frame || (!s.grouped && !(s.active && s.child))) return;  // built-in editors only
  // At 100 % the editor is drawn straight into its window (from hostVtx0 on): that window's clip is the edge.
  ImGuiWindow* const top = s.grouped ? s.host : s.child;
  ImRect ink(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX), body = ink;
  bool any = false, anyBody = false;
  const bool marked = s.bodyFrame == frame && s.bodyDl;
  const ImVec2 o = s.active ? s.origin : ImVec2(0, 0);
  const float z = s.active ? s.z : 1.0f;
  for (ImGuiWindow* w : g.Windows) {  // the child windows inside the editor (sections, the magnified region)
    if (w->LastFrameActive != frame || !w->DrawList) continue;
    if (w == s.host ? !s.grouped : !(w->Flags & ImGuiWindowFlags_ChildWindow)) continue;
    if (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) continue;
    bool family = false;
    for (const ImGuiWindow* p = w; p; p = p->ParentWindow) {
      if (p == top) {
        family = true;
        break;
      }
      if (!(p->Flags & ImGuiWindowFlags_ChildWindow) || (p->Flags & ImGuiWindowFlags_Popup)) break;
    }
    if (!family && !(s.grouped && w == s.host)) continue;
    // A child window is clipped by its own rectangle: what runs past it counts as ink too.
    ImRect wclip = w->InnerClipRect;
    if (w == s.child) wclip = ImRect(-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX);
    const unsigned from = s.grouped && w == s.host ? s.hostVtx0 : 0u;
    addInk(ink, any, w->DrawList, 0, w->DrawList->CmdBuffer.Size, wclip, o, z, from, s.grouped && w == s.host ? s.hostVtx1 : ~0u);
    // The body: what the editor drew after markBody() (in that window from the mark on; child
    // windows that start below it).
    if (marked && w->DrawList == s.bodyDl) addInk(body, anyBody, w->DrawList, 0, w->DrawList->CmdBuffer.Size, wclip, o, z, s.bodyVtx, s.bodyVtxEnd);
    else if (marked && w != s.child && w != s.host && w->Pos.y >= s.bodyY - 0.5f && w->Pos.y < s.bodyEndY - 0.5f) addInk(body, anyBody, w->DrawList, 0, w->DrawList->CmdBuffer.Size, wclip, o, z);
  }
  // K-210b: the window's own rows (drawn outside the zoomed region, at the interface size) are part of
  // what the window holds: what they drew inside the window's clip counts as ink (its background,
  // title bar and size grip lie outside it)
  if (s.host && s.host->LastFrameActive == frame) {
    for (ImGuiWindow* w : g.Windows) {
      if (w->LastFrameActive != frame || !w->DrawList || (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) continue;
      bool rows = false;
      for (const ImGuiWindow* p = w; p; p = p->ParentWindow) {
        if (p == s.child) break;
        if (p == s.host) {
          rows = true;
          break;
        }
        if (!(p->Flags & ImGuiWindowFlags_ChildWindow)) break;
      }
      if (!rows) continue;
      const ImRect clip = s.host->InnerClipRect;
      for (const ImDrawVert& v : w->DrawList->VtxBuffer)
        if ((v.col & IM_COL32_A_MASK) != 0 && clip.Contains(v.pos)) ink.Add(v.pos), any = true;
    }
  }
  // K-216: the rows above the region (the plugin header): what they drew, unclipped by the window
  s.rowsValid = false;
  if (s.host && s.rowsFrame == frame && s.rowsVtx1 > s.rowsVtx0) {
    ImRect r(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
    bool anyRows = false;
    addInk(r, anyRows, s.host->DrawList, 0, s.host->DrawList->CmdBuffer.Size, s.innerClip, ImVec2(0, 0), 1.0f, s.rowsVtx0, s.rowsVtx1);
    s.rows = r;
    s.rowsValid = anyRows;
  }
  s.ink = ink;
  s.inkValid = any;
  s.body = body;
  s.bodyValid = anyBody;
}

void afterRender() {
  ImGuiContext& g = *GImGui;
  members().clear();
  const int frame = g.FrameCount;
  for (auto& [key, s] : slots()) {
    measure(s, frame);
    if (!s.active || s.lastFrame != frame || !s.child) {
      s.active = false;
      continue;
    }
    for (ImGuiWindow* w : g.Windows) {
      if (w->LastFrameActive != frame || !w->DrawList) continue;
      bool inside = true, family = false;
      for (const ImGuiWindow* p = w; p; p = p->ParentWindow) {
        if (p == s.child) {
          family = true;
          break;
        }
        if (!(p->Flags & ImGuiWindowFlags_ChildWindow)) inside = false;
      }
      if (!family) continue;
      ImDrawList* dl = w->DrawList;
      scaleVertices(dl, 0, s.origin, s.z);
      for (ImDrawCmd& c : dl->CmdBuffer) {
        ImRect r(mapOut(s.origin, s.z, ImVec2(c.ClipRect.x, c.ClipRect.y)), mapOut(s.origin, s.z, ImVec2(c.ClipRect.z, c.ClipRect.w)));
        if (inside) r.ClipWithFull(s.clip);
        c.ClipRect = ImVec4(r.Min.x, r.Min.y, r.Max.x, r.Max.y);
      }
      members()[w] = Member{s.origin, s.z, inside, s.clip, s.child};
    }
    s.active = false;
  }
  // K-404: prune stale inline slots (closed/removed/scrolled-off devices) so the map stays small.
  for (auto it = slots().begin(); it != slots().end();) {
    if (it->second.inlineMode && frame - it->second.lastFrame > 30) it = slots().erase(it);
    else ++it;
  }
}

void windowGone() {
  const ImGuiContext* c = ImGui::GetCurrentContext();
  perWindow<std::map<std::string, Slot>>().erase(c);
  perWindow<std::unordered_map<const ImGuiWindow*, Member>>().erase(c);
  perWindow<Pointer>().erase(c);
}

ImVec2 inlineDesignSize(const std::string& key, const std::string& type, float defaultW) {
  if (auto it = slots().find(key); it != slots().end() && it->second.type == type && it->second.design.y > 16.0f) return it->second.design;
  if (auto it = designCache().find(type); it != designCache().end() && it->second.y > 16.0f) return it->second;
  return ImVec2(defaultW, 0.0f);
}

void beginInline(const std::string& key, const std::string& type, float designW, float z, ImVec2 clipMin, ImVec2 clipMax) {
  Slot& s = slots()[key];
  ImGuiContext& g = *GImGui;
  const int frame = ImGui::GetFrameCount();
  s.inlineMode = true;
  s.host = ImGui::GetCurrentWindow();
  s.lastFrame = frame;
  s.regionFrame = frame;
  s.type = type;
  s.zoomable = true;
  s.contentW = std::max(160.0f, designW);
  s.z = std::fabs(z - 1.0f) > 0.001f ? z : 1.0f;
  s.child = nullptr;
  s.origin = ImGui::GetCursorScreenPos();
  s.clip = ImRect(clipMin, clipMax);
  if (s.host) s.clip.ClipWithFull(s.host->InnerClipRect);
  s.active = s.z != 1.0f;
  s.grouped = !s.active;
  current() = s.z;
  currentOrigin() = s.origin;
  if (!s.active) {
    ImGui::PushClipRect(s.clip.Min, s.clip.Max, true);
    ImGui::BeginGroup();
    return;
  }
  s.savedMax = s.host->DC.CursorMaxPos;
  s.savedIdeal = s.host->DC.IdealMaxPos;
  if (s.z < 1.0f) ImGui::PushClipRect(ImVec2(s.origin.x - 4096, s.origin.y - 4096), ImVec2(s.origin.x + 16384, s.origin.y + 16384), false);
  ImGuiViewportP* vp = s.host->Viewport;
  s.savedFb = vp->FramebufferScale;
  s.savedVpPos = vp->Pos;
  s.savedVpSize = vp->Size;
  {
    const Member tmp{s.origin, s.z, true, {}, nullptr};
    const ImVec2 a = mapIn(tmp, vp->Pos), b = mapIn(tmp, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y));
    GImGuiGridlineTextGridY = a.y;  // K-614: text keeps to device rows in the magnified region too
    vp->Pos = ImVec2(std::min(a.x, vp->Pos.x), std::min(a.y, vp->Pos.y));
    vp->Size = ImVec2(std::max(b.x, s.savedVpPos.x + s.savedVpSize.x) - vp->Pos.x, std::max(b.y, s.savedVpPos.y + s.savedVpSize.y) - vp->Pos.y);
  }
  vp->FramebufferScale = ImVec2(s.savedFb.x * s.z, s.savedFb.y * s.z);
  g.DrawListSharedData.InitialFringeScale = 1.0f / s.z;
  s.fg = ImGui::GetForegroundDrawList(vp);
  s.fgStart = s.fg->VtxBuffer.Size;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild((std::string("##edzoom_") + key).c_str(), ImVec2(s.contentW, 0), ImGuiChildFlags_AutoResizeY,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  s.child = ImGui::GetCurrentWindow();
}

void endInline(const std::string& key) {
  Slot& s = slots()[key];
  current() = 1.0f;
  ImGuiContext& g = *GImGui;
  if (!s.active) {
    ImGui::EndGroup();
    ImGui::PopClipRect();
    const ImVec2 sz = ImGui::GetItemRectSize();
    if (sz.y > 16.0f) s.design = ImVec2(std::max(s.contentW, sz.x), sz.y);
  } else {
    if (s.child && s.child->Size.y > 16.0f) s.design = ImVec2(std::max(s.contentW, s.child->Size.x), s.child->Size.y);
    ImGui::EndChild();
    if (s.z < 1.0f) {
      ImGui::PopClipRect();
      s.host->DC.CursorMaxPos = s.savedMax;
      s.host->DC.IdealMaxPos = s.savedIdeal;
    }
    ImGuiViewportP* vp = s.host->Viewport;
    vp->FramebufferScale = s.savedFb;
    vp->Pos = s.savedVpPos;
    vp->Size = s.savedVpSize;
    g.DrawListSharedData.InitialFringeScale = 1.0f;
    GImGuiGridlineTextGridY = FLT_MAX;
    ImGui::SetFontRasterizerDensity(s.savedFb.x);
    if (g.IO.Fonts)
      for (ImFont* f : g.IO.Fonts->Fonts)
        if (f) f->CurrentRasterizerDensity = s.savedFb.x;
    if (s.fg) scaleVertices(s.fg, s.fgStart, s.origin, s.z);
    s.fg = nullptr;
    ImGui::SetCursorScreenPos(s.origin);
    ImGui::Dummy(ImVec2(std::floor(s.design.x * s.z + 0.01f), std::ceil(s.design.y * s.z - 0.01f)));
  }
  if (s.design.y > 16.0f) designCache()[s.type] = s.design;
}

bool pendingWindowTransform(const void* imguiWindow, ImVec2& origin, float& z, ImVec2& clipMin, ImVec2& clipMax) {
  const auto* w = static_cast<const ImGuiWindow*>(imguiWindow);
  if (!w) return false;
  const int frame = GImGui ? GImGui->FrameCount : -1;
  for (const auto& [key, s] : slots()) {
    if (!s.active || s.lastFrame != frame || !s.child) continue;
    for (const ImGuiWindow* p = w; p; p = p->ParentWindow) {
      if (p == s.child) {
        origin = s.origin;
        z = s.z;
        clipMin = s.clip.Min;
        clipMax = s.clip.Max;
        return true;
      }
      if (!(p->Flags & ImGuiWindowFlags_ChildWindow)) break;
    }
  }
  return false;
}

bool shownAt(const void* imguiWindow, Shown& out, bool lastFrame) {
  const auto* w = static_cast<const ImGuiWindow*>(imguiWindow);
  if (!w) return false;
  if (lastFrame) {
    const auto m = members().find(w);
    if (m == members().end() || !m->second.rootChild) return false;
    const Member& k = m->second;
    out = Shown{k.rootChild, k.rootChild->ParentWindow, k.origin, k.z, k.inside, k.clip.Min, k.clip.Max};
    return true;
  }
  const int frame = GImGui ? GImGui->FrameCount : -1;
  for (const auto& [key, s] : slots()) {
    if (!s.active || s.lastFrame != frame || !s.child) continue;
    bool inside = true;
    for (const ImGuiWindow* q = w; q; q = q->ParentWindow) {  // the family afterRender() scales (popups too)
      if (q == s.child) {
        out = Shown{s.child, s.host, s.origin, s.z, inside, s.clip.Min, s.clip.Max};
        return true;
      }
      if (!(q->Flags & ImGuiWindowFlags_ChildWindow)) inside = false;
    }
  }
  return false;
}

ImVec2 toScreen(const Shown& at, ImVec2 p) { return mapOut(at.origin, at.z, p); }

bool devToScreen(const void* imguiWindow, ImVec2& p) {
  Shown at;
  if (!shownAt(imguiWindow, at)) return false;
  p = toScreen(at, p);
  return true;
}

ImVec2 devWindowSize(const char* key) {
  const auto it = slots().find(key);
  if (it == slots().end() || !it->second.host || it->second.lastFrame < ImGui::GetFrameCount() - 1) return ImVec2(0, 0);
  return it->second.host->Size;
}

void devDump(const char* key) {
  gFitReportsWanted = true;  // K-142: measured from the next frame on (when not already)
  const auto it = slots().find(key);
  if (it == slots().end() || it->second.lastFrame < ImGui::GetFrameCount() - 1) {
    std::printf("edzoom %s: not drawn\n", key);
  } else {
    const Slot& s = it->second;
    const ImGuiWindow* h = s.host;
    const ImGuiWindow* hw = GImGui->HoveredWindow;  // K-136: is the pointer over this editor (its window or a child)?
    // K-223: scroll 1 when the window shows a scrollbar or has anything to scroll to
    const int scroll = h && (h->ScrollbarX || h->ScrollbarY || h->ScrollMax.x > 0.5f || h->ScrollMax.y > 0.5f) ? 1 : 0;
    // cleanup-079: the room it was sized in, and whether it floats over Clips' band for it
    std::printf("edzoom %s: type %s zoom %.2f design %.0fx%.0f origin %.1f,%.1f window %.1f,%.1f %.1fx%.1f hovered %d scroll %d area %.0fx%.0f overband %d scrollmax %.1f,%.1f fitcap %.0f\n", key,
                s.type.c_str(), static_cast<double>(s.z), static_cast<double>(s.design.x), static_cast<double>(s.design.y), static_cast<double>(s.origin.x),
                static_cast<double>(s.origin.y), h ? static_cast<double>(h->Pos.x) : 0.0, h ? static_cast<double>(h->Pos.y) : 0.0,
                h ? static_cast<double>(h->Size.x) : 0.0, h ? static_cast<double>(h->Size.y) : 0.0, hw && h && hw->RootWindow == h->RootWindow ? 1 : 0, scroll,
                static_cast<double>(s.area.x), static_cast<double>(s.area.y), s.overBand ? 1 : 0, h ? static_cast<double>(h->ScrollMax.x) : 0.0,
                h ? static_cast<double>(h->ScrollMax.y) : 0.0, static_cast<double>(autoFitMaxH(h)));
    // K-147: what the editor drew against its window: clipped (past the window's clip, left
    // top right bottom) and spare room (inside the padding: left, right, bottom), in screen px.
    if (s.inkValid) {
      const ImRect& k = s.ink;
      const float oL = std::max(0.0f, s.innerClip.Min.x - k.Min.x), oT = std::max(0.0f, s.innerClip.Min.y - k.Min.y);
      const float oR = std::max(0.0f, k.Max.x - s.innerClip.Max.x), oB = std::max(0.0f, k.Max.y - s.innerClip.Max.y);
      const float eL = k.Min.x - (s.inner.Min.x + s.pad.x), eR = (s.inner.Max.x - s.pad.x) - k.Max.x;
      const float eB = (s.inner.Max.y - s.pad.y) - k.Max.y;
      // The body (the plugin's own editor under the header): its ink width and the width it
      // was given, both at this size (screen px).
      const float bw = s.bodyValid ? s.body.GetWidth() : 0.0f;
      std::printf("edfit %s: type %s zoom %.2f inner %.0fx%.0f ink %.0fx%.0f clipped %.0f,%.0f,%.0f,%.0f spare %.0f,%.0f,%.0f body %.0f at %.0f of %.0f region %.0f overflow %.0f\n", key,
                  s.type.c_str(), static_cast<double>(s.z), static_cast<double>(s.inner.GetWidth()), static_cast<double>(s.inner.GetHeight()),
                  static_cast<double>(k.GetWidth()), static_cast<double>(k.GetHeight()), static_cast<double>(oL), static_cast<double>(oT),
                  static_cast<double>(oR), static_cast<double>(oB), static_cast<double>(eL), static_cast<double>(eR), static_cast<double>(eB),
                  static_cast<double>(bw), static_cast<double>(s.bodyValid ? s.body.Min.x - s.origin.x : 0.0f), static_cast<double>(s.bodyW * s.z), static_cast<double>(s.contentW * s.z), static_cast<double>(s.overflow * s.z));
      // K-216: the header row: its room above (to the window's clip: under 0 its top is cut) and
      // on the right (to the padding: under 0 it touches or crosses the window's edge)
      if (s.rowsValid)
        std::printf("edrows %s: type %s zoom %.2f top %.0f right %.0f\n", key, s.type.c_str(), static_cast<double>(s.z),
                    static_cast<double>(s.rows.Min.y - s.innerClip.Min.y), static_cast<double>((s.inner.Max.x - s.pad.x) - s.rows.Max.x));
    }
    // K-286: the editor's region against the window's content width: the room left and right of it
    if (s.zoomable && s.regionFrame >= ImGui::GetFrameCount() - 1) {
      const float rw = s.active || s.z != 1.0f ? std::floor(s.contentW * s.z + 0.01f) : s.contentW;
      std::printf("edregion %s: type %s width %.0f left %.0f right %.0f\n", key, s.type.c_str(), static_cast<double>(rw),
                  static_cast<double>(s.origin.x - (s.inner.Min.x + s.pad.x)), static_cast<double>((s.inner.Max.x - s.pad.x) - (s.origin.x + rw)));
    }
  }
  std::fflush(stdout);
}

ImVec2 toScreen(const char* key, ImVec2 p) {
  const auto it = slots().find(key);
  if (it == slots().end() || it->second.z == 1.0f) return p;
  // K-210b: only the editor's region is zoomed; the window's own rows show where they are drawn
  const Slot& s = it->second;
  if (p.y < s.origin.y || (s.design.y > 0 && p.y > s.origin.y + s.design.y)) return p;
  return mapOut(s.origin, s.z, p);
}

}  // namespace gl::edzoomui

namespace gl::edzoomui {
void restorePointer() {
  // K-538: Dear ImGui rounds the pointer down to whole pixels each frame; over a magnified editor those are the
  // editor's design pixels (1.5 screen pixels at 150 %), so a dragged point could only follow the pointer to that.
  // Over one, the pointer keeps its exact place in design coordinates (and a press made this frame, its click place).
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 exact = pointer().exact;
  if (exact.x <= -FLT_MAX * 0.5f || !ImGui::IsMousePosValid(&io.MousePos)) return;
  if (std::floor(exact.x) != io.MousePos.x || std::floor(exact.y) != io.MousePos.y) return;
  io.MousePos = exact;
  for (int b = 0; b < IM_ARRAYSIZE(io.MouseClicked); ++b)
    if (io.MouseClicked[b]) io.MouseClickedPos[b] = exact;
}
}  // namespace gl::edzoomui
