// Gridline - the clip grid (the Pads view draws the session grid through it) and the Clips code Studio, the
// Tracker and Pads still use: track headers, the device band, slot edits, the detail spot (K-112 phase C;
// moved from LiveLook, K-534 D4c).
//
// Everything here draws the same data and runs the same commands as Studio: a header's activator
// is the track's mute, S is its solo, the arm dot is the linked mixer track's record arm, the device
// band's knobs are the plugins' own parameters (undo, automation and controller links as anywhere
// else). Nothing here writes a project field of its own, so a collaborator in any other layout sees
// every edit as their own view shows it. Colours come from the theme roles and the person's track
// and channel colours only.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Timeline.h"
#include "../core/Types.h"
#include "TransportShared.h"

namespace gl {
class App;
struct Song;
struct Clip;
enum class LaunchGrid : uint8_t;
}

namespace gl::livelook {

// K-534: moved to TransportShared (Studio and the Tracker use them; their Studio / Tracker arms kept).
using arrangement::arrangementOrigin;
using arrangement::gridHidden;
using arrangement::songOrigin;
using arrangement::songTickOf;
using arrangement::arrangementClip;
using arrangement::withoutGridClips;
using arrangement::loopOn;
using arrangement::recordRange;
using arrangement::toggleLoop;
using arrangement::loopFromSelection;
using arrangement::setLoopBrace;

// A return's title or row clicked: it is the chosen track (as selectMain for Main).
void selectReturn(App& a, ObjectId mixer);
// K-112c: Draw mode: the arrangement's and the notes editor's tool, the pencil or select.
bool drawMode(const App& a);
// Checkpoint 59 (N58-12): a launch grid in Clips' words, the control bar's ("None", "1/16" ... "1 Bar", "Clip").
const char* gridName(LaunchGrid g);
// grid-1118: Clips' launch grid choices (None, 8 Bars ... 1/16) as menu items (`combo`: selectables); true
// with `picked` set when one was picked.
bool gridItems(LaunchGrid cur, LaunchGrid& picked, bool combo);
// N49-09: Main's title (grid, mixer band): Main selected, its chain shown.
void selectMain(App& a);


// ---- the main view: clip grid or arrangement (one at a time, Tab swaps) ----
bool gridView(const App& a);
// c080-clips-c: the clip grid's tile size (View > Clip tiles), a person's setting ("clips.tileSize"):
// livegrid::kTilesCompact, kTilesNormal (the default) or kTilesLarge.
int tileSizeSetting(const App& a);
void showView(App& a, bool grid);
// grid2-1118 (dev input "grid2state"): prints the scene the engine launched last and its tempo, the song's
// tempo and meter, the edit grids, the selected slots, each track's launch grid and removed stop buttons,
// and every clip with launch settings of its own.
void devGrid2State(App& a, int frame);
// grid2-1118: the edit grid of the Arrangement or the clip editor (`which` 0 / 1; its Clips keys left with
// K-534 D1b). editGrid: records the grid the editor worked out (its lines and snap stay as they are);
// gridLabel: that grid as shown (the dev grid report).
void editGrid(const App& a, int which, Snap snap, double pxPerTick, Tick& visGrid, SnapGrid& snapG, SnapGrid& effGrid);
std::string gridLabel(const App& a, int which);
// The clip editor's Launch and Follow chips (Clips): a part of that box (whatever the view shows), true
// when drawn; clipLaunchSummary: a chip's value ("Toggle, 1 Bar"; the follow action "Next, 2x" or "off").
enum : int { kLaunchPartLaunch = 1, kLaunchPartFollow = 2 };
std::string clipLaunchSummary(const App& a, ObjectId clip, bool follow);
const char* followActionName(FollowAction f);
// Per frame while Live is not active (puts back what viewFrame changes in Dear ImGui).
void leftFrame();

// ---- the arrangement's track headers (right of the lanes) ----
constexpr float kHeaderW = 216.0f;  // the header column at 100 % (wide enough for the demo song's track names)
// What part of a header is under the pointer.
// Io: checkpoint 55, the In/Out column (it acts on its own click).
enum class HeaderPart : int { None = 0, Name, Activator, Solo, Arm, Volume, BackToArrangement, Pan, Fold, Io };  // Fold: checkpoint 51, a group's
struct HeaderDraw {
  int track = -1;
  ImVec2 h0, h1;          // the header's rectangle
  bool hovered = false;   // the pointer is over this header
  bool selected = false;  // in the header selection
  bool lit = false;       // moving with a header drag
  ImVec2 mouse;
  int number = 0;         // checkpoint 54: the number Clips shows it by (trackmodes::trackNumbers)
  bool lane = false;      // checkpoint 54 (N53-03): an automation lane: its parameter's name only, no controls
  float ioW = 0.0f;       // checkpoint 56 (N55-10): the In/Out column's width, right of the name
};
constexpr float kBusRowH = 22.0f;
// Runs a click on a header part (mute, solo, arm). True when it was handled.
bool clickHeader(App& a, int track, HeaderPart part, bool right);
const char* headerHint(HeaderPart part);

// ---- the arrangement's extras: the overview strip and the minutes ruler under the lanes ----
constexpr float kOverviewH = 16.0f, kTimeRulerH = 18.0f;

// ---- the clip grid (the Live pads window's body in the Live layout) ----
// Tracks as columns, scenes as rows: scene k is the k-th span of kSceneBars bars of the live
// area, and a track's slot in it holds the clips that start there (Studio's live area, unchanged).
// Under the slots each column has its mixer controls, aligned with the column.
constexpr int kSceneBars = 4;
// c080-pads-dock: the Pads window (Studio, Smooth) draws this same clip grid, with its own additions passed in
// GridExtras: a row under the stop row (the crossfader sides), more menu items (controller links), what a
// double-click on a clip opens, and an overlay drawn last inside the grid (the controller ring box, its dev
// targets) from the grid's own geometry (GridView, valid during that call only). Clips passes none: as before.
struct GridRect {
  ImVec2 a, b;
};
struct GridView {
  ImDrawList* dl = nullptr;
  int nScenes = 0, rows = 0;
  std::vector<int> cols;                        // the shown track columns, left to right (a folded group's members left out)
  std::function<GridRect(int t, int k)> slot;   // track t's slot in scene row k, as drawn
  std::function<GridRect(int k)> scene;         // scene row k's launch cell
  std::function<GridRect(int t)> stop;          // track t's stop cell
  float launchW = 0;                            // a tile's launch key, from its left
  ImVec2 clip0, clip1;                          // where slot rows show (the track columns' visible part)
  bool hovered = false;                         // the grid's window is under the pointer
};
struct GridExtras {
  float footH = 0;                                         // a pinned row under the stop row (0: none)
  bool wholeColumns = false;                               // a track column the pinned scene column would cut is not shown (it scrolls in)
  std::function<void(int t, ImVec2 q0, ImVec2 q1)> footCell;  // each track column's cell of that row
  std::function<void(ImVec2 q0, ImVec2 q1)> footMain;        // the scene column's cell of it
  std::function<void(int t, int k)> slotMenu;              // items after a slot's menu
  std::function<void(int k)> sceneMenu;                    // after a scene's menu
  std::function<void(int t)> titleMenu;                    // after a track title's menu
  std::function<void(ObjectId clip)> clipOpened;           // a double-click on a clip (none: Clips' clip view)
  std::function<void(const GridView&)> overlay;
};
void drawClipGrid(App& a, const GridExtras* extras = nullptr);
// K-287 (dev input "livegrid"): the next drawn clip grid prints each slot's centre and clip.
void devGridAsk();
// grid-1118: Back to arrangement (F10, the control bar's button): every track plays its arrangement clips
// again.
void backToArrangement(App& a);
// N45-08: the selected track: the selected title or header, else the selected slot's track, else a
// selected clip's track; -1 when nothing is selected. newTrack makes an audio or MIDI track after the
// tracks in use and selects it (title and slot); K-538: "after the selected track" (newTrackAfter with
// selectedTrack) was the Clips layout's, retired in K-534, and Studio always appended.
int selectedTrack(App& a);
int newTrack(App& a, bool audio);
// 0.7.8: the detail spot under the main view shows one view at a time, in one place and at one size:
// the clip view (the selected clip's editor: notes, or the audio clip's settings) or the device view
// (the selected track's instrument and effects). showDetailView: that view in the spot (`focus`: its window takes the keys
// once drawn). swapDetailView: Shift+Tab (the spot hidden: it comes back with the other view).
// trackChosen / clipChosen: a track's title, header or mixer title / a clip was clicked: once the
// button is up and no menu is open, the spot shows that track's devices / the selected clip (`focus`:
// a double-click, the keys go there too), also when the selection did not change.
void trackChosen();
void clipChosen(bool focus = false);
int newTrackAfter(App& a, bool audio, int after);
// Checkpoint 51: Cmd+G groups the selected tracks (`track` >= 0: that track's menu: the selection
// when it holds that track, else the track alone) into a group track; Cmd+Shift+G ungroups the
// selected group (a member selected: its group). trackmodes::groupTracks / ungroupTracks.
// N50-02: whether a clip of this kind may land on the track in Clips: MIDI clips on MIDI tracks,
// audio clips on audio tracks, nothing on a group track (automation clips anywhere).
bool clipFitsTrack(const Song& s, ClipKind kind, int track);
// Checkpoint 52: Clips' Delete / Duplicate of the selected tracks (or `track`): a group brings its tracks.
void deleteTracks(App& a, int track);
void duplicateTracks(App& a, int track, bool withContent = true);  // K-351: false: Duplicate without notes

// ---- parts drawn the Live way (LayoutParts calls these while Live is active) ----
// The device chain as a row of devices (cards only: nothing is drawn above it). `pick` is the chain's
// device (the one opened last: from the mixer, the rack or View); `open` says it was opened since the
// last frame: the band selects and unfolds it, and its editor opens in its floating window, as in
// Studio (the layout homes the instrument and effect windows as floating windows). A click on a
// device's title selects it; its fold arrow (or a double-click on its name) folds it to a strip in
// place and back; its window button (or a double-click on its picture) opens or closes its editor's
// window. A sampler's card holds its settings (the Audio clip window's band form) unless its window
// button asked for them in the Audio clip window (`insWindow`: the band then leaves them to it). An
// installed plugin shows Gridline's parameter rows (all of them up to 64, else the ones chosen with
// Configure) and its window button shows the plugin's own window.
struct BandPick {
  int kind = 0;  // 0 instrument, 1 effect slot, 2 master chain (its own window)
  int slot = -1;
  ObjectId fxTrack = kNoId;
  bool open = false;
  bool insWindow = false;
};

// Checkpoint 58 (N57-06): a clip view column's width (c080-clips-c: three of them side by side).
constexpr float kClipColumnW = 188.0f;
// K-112 (dev, --menu device): the device band's menu of the first effect on the selected channel's
// mixer track (none: of its instrument), as its title bar opens it.
void devDeviceMenu(App& a);
// The clip the clip band shows as an audio clip: the one clip selected in the playlist or the
// launch grid when it is an audio clip, else kNoId (the band then shows the notes editor).
ObjectId focusedAudioClip(App& a);

// K-112 (dev): the text centring check. devCentreAsk() (dev input "centre") asks for one report;
// devCentreFrame() prints it during the frame: per font and size, the capital height and baseline
// from the font, and how far the older "(h - size) / 2 - 1" formula sits from the true centre.
void devCentreAsk();
void devCentreFrame(App& a);

// Control surfaces (a pad controller's session page, app/LaunchpadUi.cpp): the clip grid as the screen
// shows it. Columns skip folded group members, automation lanes and gap tracks, as the grid does.
// Every edit runs the grid's own (one undo step, shared in a collaboration).
namespace surface {
std::vector<int> columns(const App& a);         // the playlist track of each column
int scenes(const App& a);                       // the scenes the live area holds
ObjectId slotClip(const App& a, int t, int k);  // the first clip of track t's slot in scene k (kNoId: empty)
void launchClip(App& a, ObjectId clip);         // as its launch triangle
void launchScene(App& a, int k);                // as the scene's launch cell
}  // namespace surface

}  // namespace gl::livelook
