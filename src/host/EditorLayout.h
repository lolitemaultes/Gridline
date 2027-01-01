// Gridline — geometry of a hosted plugin's window (pure functions, tested).
//
// An installed plugin opens as itself: its own interface fills the top of a
// Gridline window, a compact control bar (presets, bypass, sandbox, generic,
// CPU / latency, settings) runs under it at the plugin's width, and the
// optional settings panel (processing, MIDI, sidechain, parameters) unfolds
// under the bar, growing the window. Collapsing the panel restores the
// plugin + bar size. The bar never covers the plugin.
//
//   +---------------------------+  y = 0
//   |   plugin's own interface  |  plugin rect (centred when narrower than
//   |                           |  the minimum window width)
//   +---------------------------+
//   | < preset >  ON SB GEN ... |  bar: one row, or two when narrow
//   +---------------------------+
//   |  settings panel (opt.)    |  panel rect (0 high when collapsed)
//   +---------------------------+
//
// Units: the window system's logical units (points on macOS, pixels on X11),
// the same units plugin editors report their size in.
#pragma once
#include <cstdint>
#include <vector>

namespace gl::host::layout {

inline constexpr int kBarRowH = 28;      // one row of the control bar
inline constexpr int kBarPad = 5;        // bar inner padding
inline constexpr int kGap = 4;           // gap between bar items
inline constexpr int kMinWindowW = 232;  // narrowest window (tiny plugins sit centred)
inline constexpr int kPanelH = 340;      // height of the unfolded settings panel
inline constexpr int kPanelMinW = 460;   // the unfolded panel widens narrow windows to this
inline constexpr int kMinPluginW = 64, kMinPluginH = 48;

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  int right() const { return x + w; }
  int bottom() const { return y + h; }
  bool empty() const { return w <= 0 || h <= 0; }
  bool overlaps(const Rect& o) const { return !empty() && !o.empty() && x < o.right() && o.x < right() && y < o.bottom() && o.y < bottom(); }
  bool contains(const Rect& o) const { return o.x >= x && o.y >= y && o.right() <= right() && o.bottom() <= bottom(); }
  bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

// Items of the control bar, in reading order.
enum BarItem : int {
  kBarPrev = 0,  // previous preset
  kBarPreset,    // preset name / menu (stretches)
  kBarNext,      // next preset
  kBarBypass,    // plugin on / bypassed
  kBarSandbox,   // run in sandbox
  kBarOffline,   // K-437: internet access (opens the Internet page; lit while blocked)
  kBarGeneric,   // generic parameter editor instead of the plugin's interface
  kBarRoute,     // J-195: route the instrument's channel to a free mixer track (channels only)
  kBarCpu,       // CPU and latency readout (dropped first when narrow)
  kBarSettings,  // unfold the settings panel
  kBarDock,      // 0.7.8: put the interface inside Gridline (the application's own windows only)
  kBarItemCount
};

// Preferred / minimum widths of each item.
int barItemWidth(BarItem item);
inline constexpr int kPresetMinW = 80, kPresetMaxW = 300;  // K-437: 80 (was 96), room for the internet switch
inline constexpr int kBarOfflineWideW = 62;                // K-437: the internet switch in words (OFFLINE)

struct BarLayout {
  int height = kBarRowH;
  int rows = 1;
  Rect items[kBarItemCount];
  bool visible[kBarItemCount] = {};
};
// Lays the bar out for a window `width` wide (clamped to kMinWindowW): one
// row when everything fits, otherwise presets + settings on the first row and
// the switches (and the readout, when it fits) on the second. The route button
// takes its room from the preset box on one row (never from the row's width);
// `route`: the bar has it (an instrument's window, not an effect's). `dock`: the bar has the button
// that puts the interface inside Gridline; like the route button it takes its room from the preset
// box on one row, and goes on the second row with the switches. Item rects are relative to the
// bar's top-left corner.
BarLayout layoutBar(int width, bool route = false, bool dock = false);
inline constexpr float kBarBoxRound = 3.0f;  // the readout box's rounded corners
struct LoadLine {
  float x0 = 0, x1 = 0;
};
// The load line at the foot of a readout box from x0 to x1: between the rounded corners, never over them.
LoadLine loadLine(float x0, float x1, float load);
// Narrowest width that keeps the bar on one row.
int oneRowBarWidth();

struct WindowLayout {
  int w = 0, h = 0;  // window content size
  Rect plugin, bar, panel;
};
// Window for a plugin view of pluginW x pluginH with the panel folded
// (panelH = 0) or unfolded (panelH > 0). `scale`: window units per unit of
// Gridline's own interface (X11 at a system scale: the plugin's size and panelH
// are in window pixels, the bar is laid out in interface units and takes
// scale times its height). The result is in window units.
WindowLayout layoutWindow(int pluginW, int pluginH, int panelH, double scale = 1.0);
// Window without a plugin view (a sandboxed plugin's bar window: the
// interface lives in the sandbox process' own window above it).
WindowLayout layoutBarWindow(int width, int panelH);
// The user resized the window to winW x winH: the plugin size this asks
// for (before the plugin's own constraints).
void pluginSizeForWindow(int winW, int winH, int panelH, int& pluginW, int& pluginH, double scale = 1.0);
// A layout of layoutWindow in the bar's own interface units (what pluginbar::draw takes).
WindowLayout barUnits(const WindowLayout& L, double scale);

// Moves a window rect inside the screen work area (never resizes; the
// top-left corner wins when the window is larger than the area).
Rect fitOnScreen(Rect r, const Rect& work);
// Where a new plugin window goes: its remembered position, or cascaded from
// the work area's centre by `index` windows.
Rect placeWindow(int w, int h, const Rect& work, bool remembered, int rx, int ry, int index);

// Which editor a plugin opens with.
enum class EditorMode {
  Native,   // the plugin's own interface (always the default when it has one)
  Generic,  // Gridline's parameter list: plugins without an interface, or the user asked for it
};
EditorMode chooseEditorMode(bool pluginHasInterface, bool userChoseGeneric);

// 0.7.8: where an installed plugin's own interface opens: inside Gridline (in its plugin window
// inside the main window, with Gridline's header above it, like a built-in editor) or in a window
// of its own (the bar under it). `settingInside`: Settings > Interface, "Open installed plugins";
// `pluginChoice`: the plugin's own choice (kChoiceSetting: none, follow the setting); `canEmbed`:
// the interface can sit inside one of Gridline's windows on this system (not a sandboxed interface
// shown by the sandbox process on macOS, not Gridline on Wayland).
enum class InterfacePlace { Inside, OwnWindow };
inline constexpr int kChoiceSetting = 0, kChoiceInside = 1, kChoiceOwnWindow = 2;
InterfacePlace chooseInterfacePlace(bool settingInside, int pluginChoice, bool canEmbed);
// The choice kept for a plugin the person put inside (or in its own window): none when the setting
// does that anyway, so the plugin follows the setting again if it changes.
int interfaceChoiceFor(bool settingInside, bool inside);

// 0.7.8: an interface docked inside one of Gridline's windows, in that window's units. `full`: its
// rectangle; `clip`: what its pane shows (scrolled, cut by the pane's and the window's edges);
// `covers`: Gridline's windows, menus, tooltips and notices in front of it. A cover across a whole
// edge of what shows trims it; the others become holes cut out of it. Where the window system
// cannot cut holes (`holesCut` false) an interface with anything else in front of it hides.
struct DockedShow {
  Rect visible;              // the part shown (empty: hidden)
  std::vector<Rect> holes;   // cut out of it (inside `visible`)
};
DockedShow dockedShow(const Rect& full, const Rect& clip, const std::vector<Rect>& covers, bool holesCut);
Rect intersect(const Rect& a, const Rect& b);
// K-667: the same covers with their round corners (`radii`, one a cover, in the same units), as rows inside `visible`: at a
// corner they step in along the arc, so the interface reaches the edge. A unit the cover fills at least half of is the cover's.
std::vector<Rect> roundedHoles(const std::vector<Rect>& covers, const std::vector<float>& radii, const Rect& visible);

}  // namespace gl::host::layout
