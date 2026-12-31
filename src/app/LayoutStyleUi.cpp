// Gridline - the layout style in the interface (K-112). See LayoutStyleUi.h.
#include "LayoutStyleUi.h"
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "App.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "Look.h"
#include "Theme.h"
#include "TrackerView.h"

namespace gl::layoutui {

namespace {
struct Geometry {
  ImVec2 framePadding, itemSpacing, titleAlign;
  float frameRounding = 0, grabRounding = 0, tabRounding = 0, windowRounding = 0, childRounding = 0, popupRounding = 0, separator = 0;
  float frameBorder = 0;
  float scrollbarRounding = 0, popupBorder = 0;  // K-106 cp21
  float menuItemRounding = 0;  // K-112D
  float tabCloseSelected = 0;  // K-297
};
Geometry gBase;
bool gStyled = false;
bool gCornered = false;  // K-499: the Corners setting changed the roundings (restored at frame end)

// K-499 (#93 item 7): every rounding of the style times the Corners setting's scale.
void scaleCorners(Geometry& g, float k) {
  g.frameRounding *= k;
  g.grabRounding *= k;
  g.tabRounding *= k;
  g.windowRounding *= k;
  g.childRounding *= k;
  g.popupRounding *= k;
  g.scrollbarRounding *= k;
  g.menuItemRounding *= k;
}
const layout::Style* gStyle = nullptr;
uint64_t gFrameThemeGen = 0;  // K-395: detect any mid-frame theme::apply() so stale overrides are never restored

Geometry read(const ImGuiStyle& st) {
  Geometry g;
  g.framePadding = st.FramePadding;
  g.itemSpacing = st.ItemSpacing;
  g.titleAlign = st.WindowTitleAlign;
  g.frameRounding = st.FrameRounding;
  g.grabRounding = st.GrabRounding;
  g.tabRounding = st.TabRounding;
  g.windowRounding = st.WindowRounding;
  g.childRounding = st.ChildRounding;
  g.popupRounding = st.PopupRounding;
  g.separator = st.DockingSeparatorSize;
  g.frameBorder = st.FrameBorderSize;
  g.scrollbarRounding = st.ScrollbarRounding;
  g.popupBorder = st.PopupBorderSize;
  g.tabCloseSelected = st.TabCloseButtonMinWidthSelected;
  g.menuItemRounding = st.MenuItemRounding;
  return g;
}
void write(ImGuiStyle& st, const Geometry& g) {
  st.FramePadding = g.framePadding;
  st.ItemSpacing = g.itemSpacing;
  st.WindowTitleAlign = g.titleAlign;
  st.FrameRounding = g.frameRounding;
  st.GrabRounding = g.grabRounding;
  st.TabRounding = g.tabRounding;
  st.WindowRounding = g.windowRounding;
  st.ChildRounding = g.childRounding;
  st.PopupRounding = g.popupRounding;
  st.DockingSeparatorSize = g.separator;
  st.FrameBorderSize = g.frameBorder;
  st.ScrollbarRounding = g.scrollbarRounding;
  st.PopupBorderSize = g.popupBorder;
  st.TabCloseButtonMinWidthSelected = g.tabCloseSelected;
  st.MenuItemRounding = g.menuItemRounding;
}
}  // namespace

const layout::Style& style() { return gStyle ? *gStyle : layout::style(layout::Preset::Studio); }

bool styled() { return gStyled; }

void beginStyleFrame(App& a, bool welcomeScreen) {
  theme::resetPaletteStack();  // K-395: never carry a leaked temporary palette across frames
  gFrameThemeGen = theme::generation();
  gStyle = shellBuilt(a, active()) ? &layout::style(active()) : &layout::style(layout::Preset::Studio);
  gStyled = false;
  gCornered = false;
  const layout::Style& s = *gStyle;
  // K-499: the person's corners (Settings > Appearance > Corners) times the layout's own; plugin editors
  // put x1 back (BaseStyleScope).
  const double cornerSetting = a.settings.getNumber("ui.cornerScale");
  const float cornerScale = layout::cornerFactor(s, cornerSetting);  // (the Tracker: 1, its own look)
  theme::setCornerFactor(cornerScale);
  GImGuiGridlineTabInk = theme::shownTabInk(theme::pal());  // K-544: the shown tab's name (ImGui has no colour for it)
  // K-106: the Tracker's menus use its own words (Song, Roll, Steps) for the shared items.
  GImGuiGridlineMenuLabel = !welcomeScreen && s.preset == layout::Preset::Tracker ? &trackerview::menuWords : nullptr;
  // rsz-1118: dock splitters of a region shell: a band beside the main view keeps its size while the main
  // view takes the drag, the regions' own limits stop it, and the hover / held line is the layout's own.
  GImGuiGridlineSplitterCentre = false;
  GImGuiGridlineSplitterLimits = nullptr;
  GImGuiGridlineSplitterLine = 0.0f;
  if (welcomeScreen || layout::isStudio(s)) {  // Studio and the welcome screen: nothing changes (but the corners)
    if (cornerScale != 1.0f) {
      ImGuiStyle& st = ImGui::GetStyle();
      gBase = read(st);
      Geometry g = gBase;
      scaleCorners(g, cornerScale);
      write(st, g);
      gCornered = true;
    }
    return;
  }
  ImGuiStyle& st = ImGui::GetStyle();
  if (shellBuilt(a, active())) {
    GImGuiGridlineSplitterCentre = true;
    GImGuiGridlineSplitterLimits = &splitterLimits;
  }
  gBase = read(st);
  Geometry g = gBase;
  g.framePadding = ImVec2(s.fieldPadX, s.fieldPadY);
  g.itemSpacing = ImVec2(s.itemSpacingX, s.rowSpacing);
  g.frameRounding = s.frameRounding;
  // (K-452: a layout with Studio's corners keeps Studio's grab rounding too)
  g.grabRounding = s.frameRounding == gBase.frameRounding ? gBase.grabRounding : std::min(s.frameRounding, gBase.grabRounding * 2.0f);
  g.tabRounding = s.tabRounding;
  g.windowRounding = g.childRounding = g.popupRounding = s.panelRounding;
  if (s.menuRounding >= 0) g.popupRounding = s.menuRounding;
  g.separator = s.panelGap;
  // K-297: a docked panel's tab shows its close button all the time, not only under the pointer (a
  // panel docked in a side region was otherwise closed from the View menu only).
  g.tabCloseSelected = -1.0f;
  // K-452: Smooth and Clips keep Studio's window captions (left aligned, the regular face, the caption
  // colours) and Studio's outlined fields and buttons; Smooth's centred bold titles, flat faces, blue accent
  // and grey faces, and Clips' body-coloured captions and square menus, are gone.
  // K-106 cp21 (look audit): the Tracker's scroll bars square (no rounded thumb) and its menus framed by
  // a line, as the classic screens; plugin editors keep theirs (BaseStyleScope).
  if (s.preset == layout::Preset::Tracker) g.scrollbarRounding = 0, g.popupBorder = 1;
  scaleCorners(g, cornerScale);  // K-499 (x1 in the Tracker)
  write(st, g);
  gStyled = true;
}

void endStyleFrame() {
  // rsz-1118: a dock divider under the pointer or held keeps its resize cursor whatever a window drawn
  // after the dock space asked for (the pointer outruns the edge into a panel during a fast drag).
  if (GImGuiGridlineSplitterFrame == ImGui::GetFrameCount()) {
    ImGui::SetMouseCursor(GImGuiGridlineSplitterCursor);
  }
  GImGuiGridlineToggleW = 0.0f;  // never carried into the next frame (a group left open by an early return)
  GImGuiGridlineMenuLive = false;
  const bool themeChanged = theme::generation() != gFrameThemeGen;  // K-395: never overwrite a new theme with frame-start colours
  if (gStyled || gCornered) write(ImGui::GetStyle(), gBase);
  gCornered = false;
  theme::setCornerFactor(1.0f);  // (between frames: the base)
  GImGuiGridlineCheckRounding = -1.0f;
  GImGuiGridlineRadioDot = -1.0f;
  GImGuiGridlineMenuHover = 0;
  GImGuiGridlineMenuLabel = nullptr;
  GImGuiGridlineMenuRight = false;
  GImGuiGridlineTitleFont = nullptr;
  look::setFlatFaces(false);
  theme::resetPaletteStack();
  if (themeChanged) theme::apply(theme::isDark());
  gStyled = false;
}

namespace {
int gBaseDepth = 0;  // open BaseStyleScopes (a plugin body drawing)
}

bool inBaseStyle() { return gBaseDepth > 0; }

namespace {
float gToggleSaved[16];  // the check box field width at each open scope (a plugin body draws plain boxes)
bool gMenuSaved[16];     // the Live menu look at each open scope
}

BaseStyleScope::BaseStyleScope() {
  corner = theme::cornerFactor();  // K-499: a plugin editor keeps its own corners
  theme::setCornerFactor(1.0f);
  if (gBaseDepth < 16) gToggleSaved[gBaseDepth] = GImGuiGridlineToggleW, gMenuSaved[gBaseDepth] = GImGuiGridlineMenuLive;
  GImGuiGridlineToggleW = 0.0f;
  GImGuiGridlineMenuLive = false;  // a plugin body's menus keep ImGui's look
  ++gBaseDepth;
  if (gCornered && !gStyled) {  // K-499: Studio's sizes are the base already; only the corners go back
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, gBase.frameRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, gBase.grabRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, gBase.childRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, gBase.popupRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, gBase.tabRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, gBase.scrollbarRounding);
    pushed = 6;
    menuRight = GImGuiGridlineMenuRight;  // (kept as they are)
    flat = look::flatFaces();
    return;
  }
  if (!gStyled) return;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, gBase.framePadding);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, gBase.itemSpacing);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, gBase.frameRounding);
  ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, gBase.grabRounding);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, gBase.childRounding);
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, gBase.popupRounding);
  ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, gBase.tabRounding);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, gBase.frameBorder);  // K-112b: the Tracks layout's flat controls stay out
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, gBase.scrollbarRounding);  // K-106 cp21
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, gBase.popupBorder);
  pushed = 10;
  menuRight = GImGuiGridlineMenuRight;  // K-112b: the editor's own menus keep their look
  GImGuiGridlineMenuRight = false;
  flat = look::flatFaces();  // checkpoint 29: an editor's buttons keep their own faces
  look::setFlatFaces(false);
}

BaseStyleScope::~BaseStyleScope() {
  theme::setCornerFactor(corner);
  --gBaseDepth;
  if (gBaseDepth >= 0 && gBaseDepth < 16) GImGuiGridlineToggleW = gToggleSaved[gBaseDepth], GImGuiGridlineMenuLive = gMenuSaved[gBaseDepth];
  if (pushed) ImGui::PopStyleVar(pushed);
  if (pushed) GImGuiGridlineMenuRight = menuRight;
  if (pushed) look::setFlatFaces(flat);
}

BaseBorderScope::BaseBorderScope() {
  if (!gStyled) return;
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, gBase.frameBorder);
  pushed = true;
  menuRight = GImGuiGridlineMenuRight;  // K-112b: a plugin window's own menus keep their look
  GImGuiGridlineMenuRight = false;
  flat = look::flatFaces();  // checkpoint 29: a plugin window's buttons keep their own faces
  look::setFlatFaces(false);
}

BaseBorderScope::~BaseBorderScope() {
  if (pushed) ImGui::PopStyleVar();
  if (pushed) GImGuiGridlineMenuRight = menuRight;
  if (pushed) look::setFlatFaces(flat);
}

float dockMargin() { return gStyled ? style().outerMargin : 4.0f; }

float statusBarHeight() { return gStyled && style().statusBarH <= 0 ? 0.0f : theme::kStatusBarH; }

bool menuTitles() { return !gStyled || style().menuHeadings; }

void menuHeading(const char* text) {
  if (menuTitles()) ImGui::SeparatorText(text);
  else ImGui::Separator();
}

}  // namespace gl::layoutui
