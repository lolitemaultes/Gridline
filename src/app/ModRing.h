// Gridline - K-476 M1: the one modulation ring and drop target for every control (core/ModLayer.h).
//
// - Every control bound to a parameter calls overlay() right after its item (lfoui::knobOverlay /
//   controlOverlay, ui::ParamFader, and pui::devItemHere for the editors' own skins). It is drawn once
//   per item and frame, whichever of those paths reaches it first.
// - At rest: one combined ring, the reach of every link as a quiet band and the live value as a dot.
// - On hover, while a link's depth is Alt-dragged, or while one of its sources is hovered elsewhere (a
//   board card, a macro): stacked arcs, one per source in its colour, the hovered or edited one on top.
// - While a source is dragged (GL_MODSRC, or the board's GL_LFO): every control that can take it shows
//   a drop ring; dropping links it (mod::add: board sources 25 percent around the knob, macros and
//   controllers from the knob's value up by 25 percent). Stepped targets warn in the tooltip.
// - A rectangle control (a fader, a switch, a choice) shows the same along its foot.
// No restyling: the control draws itself as before; the ring sits around it.
#pragma once
#include "../../third_party/imgui/imgui.h"
#include <string>
#include <vector>
#include "../core/ModLayer.h"

namespace gl {
class App;
}

namespace gl::modring {

inline constexpr const char* kPayload = "GL_MODSRC";  // a mod::ModSourceRef
inline constexpr float kNewDepth = 0.25f;              // what a drop links with

// Inside BeginDragDropSource: makes `src` the payload.
void sourcePayload(const mod::ModSourceRef& src);
// The source being dragged now (GL_MODSRC), false when none. With the song: an LFO card's GL_LFO too.
bool dragSource(mod::ModSourceRef& out);
bool dragSource(const Song& s, mod::ModSourceRef& out);
// A source hovered somewhere this frame (a board card, a macro name): the knobs it drives show their
// stacked arcs with it on top. Valid for the frame it is set in and the next.
void hoverSource(const mod::ModSourceRef& src);
bool hoveredSource(mod::ModSourceRef& out);
// K-476 M4c: a control hovered somewhere else this frame (a row of the board's Links list): wherever that
// control is drawn, it is lit (an outline in the accent colour) and shows its stacked arcs, with `link`'s
// on top when one is given (a link button hovered). Valid for the frame it is set in and the next.
void hoverTarget(ParamId pid, mod::LinkId link = 0);
bool hoveredTarget(ParamId& pid, mod::LinkId& link);
// K-476 M4c: whether the control hovered with hoverTarget could be seen when it was lit last frame (drawn, not
// scrolled or clipped away, no other window over it). False while the hover is new (nothing to tell yet: *known
// false), and when the control was not drawn at all or was covered (*known true): the row then offers Show the knob.
bool targetInView(ParamId pid, bool* known);
// Where the control `pid` was lit last frame (its centre and radius, a rectangle's half size); false when it was not.
bool litAt(ParamId pid, ImVec2* c, float* r);

// A source's drag handle over the last item, or over p0..p1 as a new invisible item (no drawing; the
// cursor is put back where it was): drag it onto any control to link it; hovering shows the drag cursor
// and lights what it already moves. `name`: shown beside the pointer while dragging (translated here).
void sourceItem(const mod::ModSourceRef& src, const char* name, ImVec2 p0 = ImVec2(), ImVec2 p1 = ImVec2());

// A spot nothing of the overlay may reach (a badge beside a knob): a round neighbour for the ring fit.
void keepClear(ImVec2 c, float r);
// Draws the frame's rings, arcs, dots and drop outlines, each fitted to its control's cell (half the gap
// to the nearest neighbour less 1 px), and runs an arc's depth drag. Once a frame, before ImGui::Render.
void flush();

// The colour a source draws in on the current theme.
ImU32 colour(const mod::ColourRole& c);

// The overlay of the control just drawn (the last item): a round knob (centre c, radius r) or a
// rectangle (mn..mx). `active`: the control is being dragged. `rings` false: the drop target only (the LFO
// board's "Show on knobs" switched off). `ring`: the width of a flat knob's own value ring on its rim, or 0 (K-626).
void overlay(App& a, ParamId pid, ImVec2 c, float r, bool round, ImVec2 mn, ImVec2 mx, bool active, bool rings = true, float ring = 0);

// Test / dev hooks: what the last frames drew.
struct DevStats {
  int frame = 0;
  int overlays = 0;      // overlay() calls drawn this frame (after the once-per-item check)
  int skipped = 0;       // calls for an item already drawn this frame
  int rings = 0;         // controls with a ring
  int stacked = 0;       // controls showing stacked arcs
  int dropTargets = 0;   // controls offering a drop
  int lit = 0;           // controls lit by hoverTarget
  int litVisible = 0;    // of those, the ones that could be seen
};
DevStats devStats();
// K-476: the last frame's no-intersect check: no ring, arc, dot or outline of a control reaches another
// control (1 px from its face) or another control's shapes (2 px), in the same window. Arcs count as
// their whole circle (they move as links change).
struct Check {
  int faces = 0, shapes = 0, violations = 0;
  std::vector<std::string> examples;
};
Check check();
// Dev input "modring": "modring frame F: overlays N skipped S rings R stacked K drops D revision V links L undo U";
// "modring sources": every source item drawn last frame ("  source <kind> <owner> <slot> <output> at <x> <y>");
// "modring arcs": the stacked arcs drawn last frame ("  arc <link id> at <x> <y>", their middle);
// "modring check": the no-intersect check of the last frame ("modring check frame F: faces N shapes M violations V");
// "modring lit": the controls lit by hoverTarget last frame ("  lit <owner> <index> at <x> <y> visible <0|1>", their
// centre, and whether it could be seen);
// "modring droptip": the drop tooltip shown this frame or the last, its lines joined by " | ";
// "modring links": every song link ("  link <kind> <owner> <slot> <output> -> <owner> <index> range <min> <max> amount <a>").
void devCommand(App& a, int frame, const std::string& what = "");

}  // namespace gl::modring
