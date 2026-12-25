// Gridline - the region shell of a layout (K-112): a small tree of named regions.
//
// Each layout splits the dock area into named regions ("logic.inspector", "live.device",
// "tracker.header"). A region splits off one edge of its parent's remaining area, in the
// order the regions are listed; what is left of the whole area is the layout's centre
// region. Sizes are a share of the parent or fixed pixels, with limits. A region can be
// hidden (its windows close and its space goes back to its parent).
//
// The windows each region holds come from core/LayoutHomes.h. The app builds dock nodes
// from the tree (app/LayoutShellUi.cpp); this file is pure data and geometry, tested alone.
//
// What the dock file cannot hold (hidden regions, dragged region sizes, pane tabs) is the region State, saved per person in settings.json under
// "layout.<id>.state" (never in a project, never sent to collaborators).
//
// Studio is listed for its homes and geometry, but keeps its own dock builder
// (app/Shell.cpp buildDefaultLayout), so it stays exactly as it was.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "LayoutPreset.h"
#include "Workspace.h"

namespace gl::layout {

enum class Edge : uint8_t { Left, Right, Top, Bottom };
// How the windows of one region are switched.
enum class TabStyle : uint8_t {
  Dock,   // dock tabs (Studio)
  None,   // one window, no tabs
  Pages,  // page buttons in a strip (Tracker pages)
  // K-237: a narrow vertical tab rail along the pane's outer edge (the Tracker's side pane): the
  // pane's open windows, one in front.
  Rail,
};

struct RegionSize {
  float share = 0;     // of the parent's remaining extent along the split axis (used when px == 0)
  float px = 0;        // fixed size in logical pixels (0 = use share)
  float minPx = 0;     // never smaller than this ...
  float maxPx = 0;     // ... nor larger than this (0 = no limit) ...
  float maxShare = 0;  // ... nor this share of the parent (0 = no limit)
  float dragMaxPx = 0; // R09-06: the most a drag may make it (0: the drag limit, 70 % of the parent)
};

struct Region {
  const char* id;        // "<layout>.<name>"
  const char* parent;    // "" = the whole dock area
  Edge edge = Edge::Left;
  RegionSize size;
  bool visibleByDefault = true;
  TabStyle tabs = TabStyle::Dock;
  bool fixed = false;      // keeps its pixel size when the window is resized (bands)
  const char* group = "";  // K-112c: regions of one group show one at a time (showing one hides the others)
  // gap-1118: part of the layout's fixed design (the Tracker's header band): it stays when its last window
  // closes. Every other region collapses then, and its neighbours take the room back (app/LayoutShellUi.cpp).
  bool keep = false;
};

struct Shell {
  Preset preset = Preset::Studio;
  const char* centre = "";  // the region that gets what is left
  TabStyle centreTabs = TabStyle::Dock;  // None: the centre's window draws its own title (no dock tab)
  std::vector<Region> regions;
};
// K-237: the width of a Rail region's vertical tab rail (logical px).
constexpr float kPaneRailW = 26.0f;

const Shell& shell(Preset p);
const Region* findRegion(Preset p, const std::string& id);
// True for the centre region or a listed region of the layout.
bool hasRegion(Preset p, const std::string& id);
// K-237: a pane with tabs of its own (a Rail): its tabs can be reordered, pinned and closed.
bool hasPaneTabs(const Region& r);

// ---- per-person state of a layout's regions ----
struct State {
  std::set<std::string> hidden;                // regions hidden although visible by default
  std::set<std::string> shown;                 // regions shown although hidden by default
  // K-297: where the person dragged a region's divider (px along its split axis). Kept across
  // rebuilds (a region shown or hidden) and window resizes; a fixed band keeps it as its pixel size.
  std::map<std::string, float> regionSize;
  // K-237: each pane's tab strip (core/PaneTabs.h text form: order, pins, active tab).
  std::map<std::string, std::string> tabs;
  bool operator==(const State& o) const {
    return hidden == o.hidden && shown == o.shown && regionSize == o.regionSize && tabs == o.tabs;
  }
};
bool visible(const Shell& sh, const State& st, const std::string& region);
// Showing a region of a group hides the group's others. 0.7.8: always (the Clips clip view and device
// view are one spot, one shown at a time); `alone` is kept for the callers and no longer stacks them.
void setVisible(const Shell& sh, State& st, const std::string& region, bool on, bool alone = true);
// Compact JSON text for settings.json ("" for the default state) and back. Unknown or broken
// text gives the default state; unknown region ids are dropped.
std::string toJson(const State& st);
State fromJson(Preset p, const std::string& text);
std::string stateKey(Preset p);  // "layout.<id>.state"

// ---- geometry ----
struct Placed {
  std::string id;
  workspace::Rect rect;
  bool visible = false;
};
// Every region's rectangle in a w x h dock area (hidden regions: visible false, empty rect),
// the centre region last. Rectangles of visible regions never overlap and cover the area.
std::vector<Placed> solve(Preset p, float w, float h, const State& st);
// The size a region takes from its parent's extent `parent` along its split axis (px).
float regionExtent(const Region& r, float parent, const State& st);
// rsz-1118: the extents a divider drag may give the region in a parent that size [lo, hi] (px): the same
// limits regionExtent keeps a dragged size to, so a band let go at a limit stays exactly there.
void dragRange(const Region& r, float parent, float& lo, float& hi);

}  // namespace gl::layout
