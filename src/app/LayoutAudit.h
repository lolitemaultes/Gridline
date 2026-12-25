// Gridline — editor layout audit (Q-7). While a collection is open the
// editor building blocks (skin panels / wells / graph boxes, pui panels and
// sections, every bound control through pui::dragParamItem, skin labels and
// buttons) report their screen rectangles here; end() checks them with
// inset::check. Off (the normal case) every call is one branch.
//
// `gridline-app --layout-audit <dir>` draws every built-in editor at three
// widths (form scale 1, 1.5, 2), writes <dir>/layout_audit.tsv and a contact
// sheet <dir>/sheet.png with the problem rectangles outlined, and exits with
// the number of editors that have issues (0 = clean).
#pragma once
#include <map>
#include <string>
#include <vector>
#include "../core/Params.h"
#include "../../third_party/imgui/imgui.h"
#include "AlignCheck.h"
#include "Inset.h"

struct ImGuiWindow;

namespace gl::audit {

bool on();
void begin();
void frame(ImVec2 p0, ImVec2 p1, const char* what);
void control(ImVec2 p0, ImVec2 p1, const char* what);
// K-539: a region whose content scrolls under its edges (a custom scroll body, a panned canvas): text cut at its
// top or bottom edge is scrolled out of view, not cut off.
// pans: a canvas that pans both ways and draws its boxes in its own layers (Plasma's patch graph): its text is left
// to that editor's own layout check (only "covered" and "over a knob" are read there).
void scrollArea(ImVec2 p0, ImVec2 p1, bool pans = false);
// K-539: an opaque sheet drawn over the editor's page (a settings drawer, a dice panel): call it just before drawing
// the sheet. What was drawn or registered under it before the call is hidden on purpose and leaves the checks.
void overlay(ImVec2 p0, ImVec2 p1, const ImDrawList* dl);
// The last ImGui item as a control.
void lastItem(const char* what);
// J-128: a panel / section that groups controls for the alignment check only
// (rows, baselines and columns are compared inside the innermost group); not
// part of the Q-7 inset check.
void group(ImVec2 p0, ImVec2 p1, const char* what);
// J-128: every ImGui item drawn while the collection is open (item hook): the
// controls no helper registered (custom buttons, selectors) join the alignment
// check. Child windows are skipped.
void item(unsigned id, ImVec2 p0, ImVec2 p1);
// J-128: the kind (align::Kind) of the next control registered through
// lastItem / control (knob helpers mark their dial, sliders their track).
void nextKind(uint8_t kind);
// K-544: the next ImGui item is part of the control that follows it on its row (a clickable name beside its
// [Off | On] pair): the crowding check (CrowdCheck.h) does not compare it with that neighbour. A no-op unless an
// editor collection or the window alignment audit is open.
void nextJoined();
// K-544: the next ImGui item is one cell of a cell grid (a step sequencer's steps, a pad grid): two neighbouring
// cells are not compared by the crowding check. Forwards to alignaudit::nextGridCell() too.
void nextGridCell();
// K-544 (design owner 12-17): the next ImGui item is a field (value bar, drop-down box, readout): fields on an even
// section grid (4 px) are layout, not crowded buttons; a button beside a field still needs the group gap.
void nextField();
// K-544 (coordinator 12-17): a small glyph an editor draws inside a cell beside the cell's name (a status dot), screen
// px: the crowding check holds the gap from each mark to its name equal along a row (crowd::groupGaps). A no-op unless
// an editor collection is open.
void mark(float x0, float y0, float x1, float y1);
// K-544 (design owner 12-18): the painted track of a one-of-n row or an On/Off pair (ui::face::track, a pack's segment
// track), screen px: items touching each other pass the crowding check as one control only inside one track
// (crowd::joined). Forwards to alignaudit::track too; a no-op unless a collection is open.
void track(ImVec2 p0, ImVec2 p1);
// K-536: a graph legend's entry (its line and its word), screen px: words the look lint lets stand in a graph.
void legend(ImVec2 p0, ImVec2 p1);
// K-457: the next ImGui item switches the whole app's theme (Plasma's theme button): its job is to leave Light, so the
// light audit's crawl does not press it (k457_light_theme_kept_app forces a press to prove a switch is still caught).
// Kept for the next item whatever audit is open; themeSwitchItem() says whether the last item was so marked.
void nextThemeSwitch();
bool themeSwitchItem();

struct Report {
  std::vector<inset::Rect> frames, controls;
  std::vector<std::string> frameWhat, controlWhat;
  std::vector<inset::Issue> issues;
  // J-128 alignment: controls with their kind and clip rectangle, text runs
  // read back from the draw lists (collectText), and the findings.
  std::vector<uint8_t> controlKind;
  std::vector<inset::Rect> controlClip;
  align::Scene scene;
  std::vector<align::Finding> findings;
  std::vector<align::Box> scrollAreas;  // K-539 (scrollArea)
  std::vector<align::Box> panAreas;     // K-539 (scrollArea, pans)
  std::vector<align::Box> joinedLeft;   // K-544 (nextJoined): items joined to their right-hand neighbour
  std::vector<align::Box> gridCells;    // K-544 (nextGridCell): cells of a cell grid
  std::vector<align::Box> fields;       // K-544 (nextField): value fields and boxes
  std::vector<align::Box> marks;        // K-544 (mark): small glyphs beside a cell's name
  std::vector<align::Box> legends;      // K-536 (legend)
  std::vector<align::Box> tracks;       // K-544 (track): painted tracks of choice rows and On/Off pairs
};
// J-128: every text run drawn in `root` and its child windows this frame
// (glyph quads of the font atlas grouped into runs: layout box, baseline,
// size, clipped), appended to the open collection. Call before end().
void collectText(ImGuiWindow* root);
// Same for any window: the runs as a list (panel audit, --align-audit).
std::vector<align::Text> textRuns(ImGuiWindow* root);
// K-plasma-fit: whether an opaque fill drawn after the run (in its own draw list) covers part of its
// ink (a field or box painted over a label), or sits beside the words closer than 3 px (crowdedOnly);
// `by` gets the fill's box.
bool coveredBy(const align::Text& t, align::Box* by, bool* crowdedOnly = nullptr);
// K-536 (LookLint.h): the app's faces (align::Text::face); a dial drawn with ticks around it; and the box of the
// coloured drawing (no text) in each of `frames`, cut to the frame (empty: none).
void setFaces(const ImFont* bold, const ImFont* mono, const ImFont* monoBold);
void knobTicks(ImVec2 centre, float radius);
std::vector<align::Box> takeKnobTicks();
std::vector<align::Box> colourInk(ImGuiWindow* root, const std::vector<align::Box>& frames, const std::vector<align::Text>& texts);
// Scene of a collection (controls that are not text holders, frames, texts).
align::Scene sceneOf(const Report& r);
// Closes the collection and checks it (min inset in px).
Report end(float min = inset::kMinInset);

// J-92 parameter binding audit: while a binding collection is open, every
// parameter the editor reads (describeParam / getParam, through the core read
// hook) and every bound control (pui / skin drag controls, ui::ParamKnob /
// ParamFader) is counted per ParamId.
struct Bindings {
  std::map<uint64_t, int> reads;     // ParamId::packed() -> reads
  std::map<uint64_t, int> controls;  // ParamId::packed() -> bound drag controls
  std::map<int, int> stateReads;     // parameter index -> reads straight from the state (graphs, grids)
  // K-476 M0 (R15): controls that also drew the modulation overlay (lfoui::knobOverlay / controlOverlay:
  // rings, drop target, Alt-drag). A bound control without one cannot take a dragged source.
  std::map<uint64_t, int> overlays;  // ParamId::packed() -> overlay calls
};
void bindBegin();
void bindControl(ParamId pid);
void bindOverlay(ParamId pid);  // K-476 M0
// K-476 M0 (R15): with GRIDLINE_DEV_MODCOVER=<file>, every control bound to a parameter and every
// modulation overlay the app draws in the whole run is counted; this writes the table (at exit).
void modCoverWrite(const Song& song);
Bindings bindEnd();

}  // namespace gl::audit
