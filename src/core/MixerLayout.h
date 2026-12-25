// Gridline — mixer layout for thin panes (J-38). Pure geometry, no ImGui, so
// tests can check every width.
//
// K-629: every number here follows from the pane's size alone, never from the frame before, so the
// same size gives the same picture whichever way the edge was pulled. All full strips are equally
// wide in whole pixels; pixels left over go one each into the first gaps (`spread`).
//
// Below stackBelow() logical pixels the mixer stacks: the strips flow into rows
// (master first, then the inserts, wrapping like text), the strips stretch
// so each row fills the pane instead of leaving a ragged gap, every row
// keeps a usable fader height (rows scroll vertically rather than shrink), and
// the inspector sits below the strips when the pane is tall enough. Secondary
// elements go first when room runs out: the master's dB scale, then the
// inspector.
#pragma once
#include <string>
#include <vector>

namespace gl::mixlayout {

inline constexpr float kColumnBelow = 520.0f;   // narrower panes always stack
inline constexpr float kMinStripW = 54.0f;      // compact strip
inline constexpr float kMaxStripW = 84.0f;      // stretched strips in a column (few tracks only)
inline constexpr float kMasterScaleFrom = 76.0f;  // stacked: a narrower master strip shows no dB scale; from here it leaves 5 to 6 px free on both sides
inline constexpr float kNameMinPx = 40.0f;      // room for a short strip name
inline constexpr float kInspectorMinH = 200.0f;
inline constexpr float kInspectorMaxH = 380.0f;
inline constexpr float kComfortExtra = 110.0f;  // fader travel above the bare minimum strip
inline constexpr float kRowGap = 6.0f;

struct Input {
  float below = kColumnBelow;   // stacks when narrower than this (stackBelow())
  float width = 0, height = 0;  // area below the toolbar (logical px)
  int strips = 1;               // master + inserts (master first)
  float masterScaleW = 16.0f;   // the master's dB scale (0: off); it stays inside a strip's width
  float minStripH = 176.0f;     // shortest strip for the current view options
  float bandH = 0;              // group band above each row
  float addButtonW = 36.0f;     // "+" after the last strip
  float padding = 8.0f;         // strips pane padding (each side)
  float scrollbarW = 8.0f;
  float gap = 2.0f;
  // GitHub #58: a width of its own per strip (master first; 0 or missing: the computed width), for
  // slim strips (narrow tracks, folded groups).
  std::vector<float> widths;
  float inspectorH = 0;         // dragged inspector height (0: automatic)
};

struct Cell {
  int index = 0;  // 0 = master
  int row = 0;
  float x = 0, w = 0;  // relative to the content origin
};

struct Layout {
  bool column = false;           // stacked thin-pane layout (false: the normal side-by-side mixer)
  bool showInspector = true;
  bool masterScale = true;       // the master keeps its dB scale
  float stripsH = 0, inspectorH = 0;  // column: heights of the strips pane and the inspector below it
  float contentW = 0;            // usable width inside the strips pane
  float stripW = 0;              // insert strip width (master: + masterW - stripW)
  float masterW = 0;
  int perRow = 1, rows = 1;
  int spread = 0;                // the first `spread` gaps of a row are 1 px wider
  float rowH = 0;                // strip height
  float rowPitch = 0;            // distance between row tops (band + strip + gap)
  int addRow = 0;                // "+" button position
  float addX = 0;
  std::vector<Cell> cells;
};

// Comfortable row height in a column (minimum strip + fader travel).
float minRowHeight(const Input& in);
Layout compute(const Input& in);

// The toolbar (J-38, J-46, K-629): which optional groups show in `room` pixels. Each item's width
// includes the gap (and divider) before it; the lowest rank stays longest. An item shows only when
// every item of a lower rank does, so groups give way in one fixed order at every width. What is
// dropped stays in the mixer menu.
struct ToolbarItem {
  float w = 0;
  int rank = 0;
};
std::vector<bool> toolbarFit(float room, const std::vector<ToolbarItem>& items);

// The side-by-side mixer (stackBelow() and wider): the master zone (the left dock, master first)
// beside the strips that wrap into rows, the "+" button, the right dock, then the inspector.
// The master zone spans every row, so no empty space is left under it (K-338).
//
// Who gets the width (K-629): the inspector its own width (automatic or dragged); the strips the
// rest, evenly, up to stripMaxW(). Only when they are at that limit does the inspector take more, up
// to kInspectorMostW; what is left after that stays empty at the right end. Strips that do not all
// fit scroll sideways, and are stretched so that whole strips show, none cut by the inspector.
inline constexpr float kInspectorMinW = 240.0f;
inline constexpr float kInspectorMaxW = 320.0f;   // automatic width
inline constexpr float kInspectorMostW = 640.0f;  // the most it takes, by itself or dragged
inline constexpr float kInspectorTwoColumns = 504.0f;  // its sections stand in two columns from here
inline constexpr float kStripsMinW = 160.0f;      // what a dragged inspector leaves the strips
inline constexpr float kPaneGap = 6.0f;           // room at the right of the strips pane: with kPaneEnd the last whole strip keeps 8 px, as on the left
inline constexpr float kPaneEnd = 2.0f;           // the last whole strip ends here before the pane's edge: the next one starts at it
// Insert strip per size (0 compact, 1 normal, 2 wide): where it starts and how far it stretches.
// Normal stops under 86 px, where a strip's effect list would change its rows (K-626).
float stripBaseW(int stripSize);
float stripMaxW(int stripSize);
struct WideInput {
  float width = 0;          // the mixer, inspector included
  int size = 1;             // strip size: 0 compact, 1 normal, 2 wide
  bool inspector = true;
  float preferred = 0;      // the dragged inspector width (0: automatic)
  int rows = 1;             // 1..4
  int left = 0, leftSlim = 0;    // strips in the master zone beside the master: full, slim (GitHub #58)
  int right = 0, rightSlim = 0;  // strips in the right dock
  std::vector<bool> middle;      // the strips that wrap into rows, in order (true: slim)
  float slimW = 30.0f;
  float masterExtra = 24.0f;     // the master is this much wider than an insert
  float gap = 2.0f;
  float dividerW = 12.0f;   // room for the line after the master zone
  float addW = 40.0f;       // the "+" button and its margins
  float padding = 8.0f;     // strips pane padding (each side)
  float tail = 8.0f;        // room after the last strip
  float bar = 0;            // the strips pane's vertical scrollbar (strips higher than the pane): kept clear
};
struct Wide {
  float stripW = 66, masterW = 90;
  int spread = 0;           // the first `spread` gaps of each middle row are 1 px wider
  float lead = 0;           // the 1 or 2 px the gaps cannot take, before the middle strips
  float inspectorW = 0;
  float stripsW = 0;        // the strips pane
  float contentW = 0;       // what it holds, padding included
  bool scrolls = false;     // more strips than fit
  int whole = 0;            // whole middle strips shown at scroll 0
};
int perRow(int strips, int rows);
Wide wide(const WideInput& in);
// Where middle strip `k` starts, from the left edge of the middle zone (its row's first strip: 0).
float middleX(const WideInput& in, const Wide& w, int k);
// The strips docked beside the master, with the gap before them (0: none).
float leftDockW(const WideInput& in, const Wide& w);
// Below this width the mixer stacks: beside the inspector there must be room for the master and
// four inserts at their starting width.
float stackBelow(int stripSize, bool inspector, float masterExtra);

// GitHub #93 item 2: the inspector per strip size (0 compact, 1 normal, 2 wide). Compact strips
// start it at kInspectorCompactW and let a drag go down to it; the others keep 240-320. Each size
// keeps its own dragged width (Normal under the K-338 key, so older settings carry over).
inline constexpr float kInspectorCompactW = 200.0f;
float inspectorMinW(int stripSize);
// The widest a drag gets in a mixer `width` wide.
float inspectorDragMaxW(float width, int stripSize);
// Stacked: the inspector's highest dragged height, one strip of `minStripH` left above it.
float inspectorDragMaxH(const Input& in);
const char* inspectorWidthKey(int stripSize);

// A strip's height (K-629). Everything but the fader has a fixed height, so more height goes to the
// fader and meter; past kFaderEasy the effect list (when on) shows more rows, up to its limit; the
// fader stops at kFaderMost. With less height: the waveform goes first, then the effect list shrinks
// to two rows (it scrolls by itself), then the fader gets shorter, and below that the pane scrolls.
// The waveform and the full effect list stay in the inspector's and the track's menus.
inline constexpr float kFaderMin = 36.0f, kFaderKeep = 90.0f, kFaderEasy = 320.0f, kFaderMost = 800.0f;
struct HeightInput {
  float height = 0;        // one strip's share of the pane
  float fixedH = 140.0f;   // a strip without fader, list and waveform
  int slotRows = 0;        // rows the effect list needs (0: the list is off)
  int slotRowsMax = 10;
  float slotRowH = 18.0f, slotBoxPad = 12.0f;
  float waveH = 0;         // 0: off
};
struct Height {
  float stripH = 0, faderH = 0;
  int slotRows = 0;
  bool wave = false;
};
Height stripHeight(const HeightInput& in);

// GitHub #93 item 3: the inspector's sections fold. `setting` is the per-person choice (-1 not
// chosen yet, 0 open, 1 folded); until one is made the section follows `autoFolded` (the EQ:
// folded while the track's EQ is flat).
bool sectionFolded(double setting, bool autoFolded);
// A folded EQ's one-line summary: "Flat", or the band with the biggest gain ("+3.0 dB at 2.4k")
// and how many other bands are on (", 2 more").
// `flat` and `more` are the words used (the app passes them translated).
std::string eqSummary(const float gain[3], const float freq[3], const char* flat = "Flat", const char* more = "more");

// What stays in view while the mixer is resized (K-629). The place the user scrolled to is kept as
// the first strip whole in view and how far it stands into the pane, so it is found again at every
// size; at the end of the strips it stays at the end. The selected strip stays in view if it was.
struct ScrollPlace {
  int strip = -1;    // position in the order shown (-1: at the start)
  float into = 0;    // px between the pane's start and that strip
  bool end = false;  // scrolled to the end
  bool selected = false;  // the selected strip was whole in view
};
// `from`, `to`: each strip's start and end along the scrolled axis; `pane`: the pane's length on it.
ScrollPlace scrollPlace(const std::vector<float>& from, const std::vector<float>& to, float scroll, float most, float pane, int selected);
// Scrolling by whole strips: `stops` are the places (ascending) where a strip starts at the pane's edge,
// the start and the end. scrollStep: from `at`, the stop closest to `px` further on, at least the next one.
// scrollRest: the closest stop, where a free scroll comes to rest.
float scrollStep(const std::vector<float>& stops, float at, float px);
float scrollRest(const std::vector<float>& stops, float at);
float scrollFor(const ScrollPlace& at, const std::vector<float>& from, const std::vector<float>& to, float most, float pane, int selected);

// The height of a strip in the master zone: every row's strip, band and gap.
float masterZoneH(int rows, float rowH, float bandH, float rowGap);

}  // namespace gl::mixlayout
