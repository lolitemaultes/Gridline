// Gridline - the Live layout's own chrome (K-112 phase C): its control bar pieces, status line,
// the arrangement's track headers on the right, the device band and the info corner.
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

namespace gl {
class App;
struct Song;
struct Clip;
enum class LaunchGrid : uint8_t;
}

namespace gl::livelook {

// The Live layout is on screen, built from its region shell (the K-79 arrangement keeps Studio's chrome).
bool active(const App& a);
// K-112c: the face numbers are set in (rulers, readouts): the sans face in Live, as the refs set
// them; the monospaced one otherwise.
ImFont* numFont(const App& a);
// K-112c: the envelope line drawn over the notes (and the curve glyph of its chooser).
ImU32 envelopeColour();
// K-112c: the control bar's Capture, Session record and Draw mode. captureNow: the notes kept by
// App::capture into the current pattern (how many, with a notification); in Clips (checkpoint 48)
// into the clip the selected MIDI track plays, else a new clip in its slot that then plays. Session record: the
// record button in pattern mode, playback started; sessionRecording: it is armed in pattern mode.
// Draw mode: the arrangement's and the notes editor's tool, the pencil or select.
int captureNow(App& a);
bool sessionRecording(const App& a);
void toggleSessionRecord(App& a);
// Checkpoint 48 (Clips): Session record as the reference's, with the other clips playing on. Started
// from the control bar (the selected MIDI track: into the clip it plays, else a new clip in its
// selected or first empty slot) or an empty slot's record button (that slot). A new clip is launched
// and grows by bars while it records (up to a scene); a stop keeps its whole bars and it plays on.
// sessionRecordTarget: while the clip plays, what NoteRecorder records into (App::processMidi): its
// pattern, its length and the transport tick of its content's start. sessionRecordFrame: per Clips
// frame (launch, start, growth, the end when the transport stops or the track plays another clip).
void startSessionRecord(App& a, int track, int slot);
void stopSessionRecord(App& a);
ObjectId sessionRecordClip(const App& a);
bool sessionRecordTarget(const App& a, ObjectId& pattern, Tick& loopLength, double& origin);
void sessionRecordFrame(App& a);
// N47-01: Session record of an armed audio track (its input records while the clips play on), and the
// takes written when it stops: placed in the grid slot (true: they were Clips' and were handled).
bool sessionRecordAudio(const App& a);
bool audioTakesCommitted(App& a, const std::vector<ObjectId>& clips);
// Checkpoint 49: a Clips Session take is waiting to be written (its writing and its move into the slot
// are then one undo step).
bool audioTakePending(const App& a);
// N47-10: a track records when armed: an audio track by its mixer track's arm, a MIDI track by its arm
// button (this session) or by being the selected track (as the reference arms it by itself).
bool trackArmed(const App& a, int track);
bool midiArmedByHand(int track);
void toggleMidiArm(App& a, int track, bool exclusive);
// N47-06: the notes editor's play position for `pattern` while a launched grid clip plays it (the
// selected clip first): its tick in the pattern. False when no grid clip of it plays.
bool clipPlayhead(const App& a, ObjectId pattern, double& tick);
// N47-03 / N47-15: an instrument dropped in Clips: its track takes its name (when still the default),
// is selected, and the device band shows it (no editor window for built-in devices). False outside Clips.
bool instrumentDropped(App& a, ObjectId channel, const std::string& name);
// hunt-clips4-1119: Main or a return when it is the chosen track (its title or row clicked, no track or
// clip chosen since), else null.
const MixerTrack* chosenBus(const App& a);
// A return's title or row clicked: it is the chosen track (as selectMain for Main).
void selectReturn(App& a, ObjectId mixer);
// An effect put on Main or a return (a drop on its strip, a double-click in the browser while it is
// chosen): it stays chosen and the device band shows its chain, the new effect in it.
void busEffectAdded(App& a, ObjectId mixer);
bool drawMode(const App& a);
// N48-11: the Arrangement record switch (F9, the record button, the menu row). In Clips turning it on
// starts the transport, and the clip grid's launches are recorded into the arrangement.
void toggleArrangementRecord(App& a);
// Checkpoint 59 (N58-01): Arrangement record (F9) is running in Clips: the arrangement tick the transport
// is at now (the clip launches' clock mapped onto the arrangement as the launches are recorded), so
// moves recorded with it land in the Arrangement with the clips. arrangementCapturing: the launches are
// still being captured (they are written into the arrangement when recording stops).
bool arrangementRecordTick(const App& a, double& tick);
bool arrangementCapturing(const App& a);
// Checkpoint 59 (N58-12): a launch grid in Clips' words, the control bar's ("None", "1/16" ... "1 Bar", "Clip").
const char* gridName(LaunchGrid g);
// grid-1118: Clips' launch grid choices (None, 8 Bars ... 1/16) as menu items (`combo`: selectables); true
// with `picked` set when one was picked.
bool gridItems(LaunchGrid cur, LaunchGrid& picked, bool combo);
// N49-09: Main's title (grid, mixer band): Main selected, its chain shown.
void selectMain(App& a);
void setDrawMode(App& a, bool on);

// K-112c (C44-20, the user's "Hide it"): the live area stays where every layout stores it (the start
// of the playlist), but in Clips it is the clip grid's storage only: the arrangement view, its song
// length, its ruler numbers and song playback all begin where the live area ends, so the grid and the
// arrangement behave as two separate sets of clips. 0 outside Clips (or with no live area).
Tick arrangementOrigin(const App& a);
// Checkpoint 55 (gap 5): an Arrangement row's height in Clips, as a scale of the row height: the one the
// person dragged it to (kept per person and set, by the track's mixer track or instrument, so it follows
// a move), else the track's own (`fallback`). setRowScale: a drag (`done`: its end, which remembers it).
// Never written into the song.
float rowScale(const App& a, int track, float fallback);
// Checkpoint 56 (N55-06): the row heights' Set key follows the open Set (every frame: a first save and Save As
// carry them over); a save notes the file's fingerprint, so a Set renamed outside Gridline finds them again.
void rowHeightsFrame(App& a);
// The open Set's key for per-person notes about it (its file, or an unsaved Set's own key).
std::string setKey(const App& a);
void rowHeightsSaved(App& a, const std::string& file);
std::string fileFingerprint(const std::string& path);  // FNV-1a of the bytes and their count ("" when unreadable)
void setRowScale(App& a, int track, float scale, bool done);
// Checkpoint 54 (N53-01): whether an arrangement edit (Select all, Delete) may reach this clip: in
// Clips the clip grid's clips (the live area) are never part of the Arrangement's selection.
bool arrangementClip(const App& a, const Clip& c);
// Checkpoint 54 (N53-02): runs an arrangement edit of `s` (time ranges, recording) with the clip grid's
// clips set aside: a grid clip longer than its scene reaches past the grid's storage end, and a cut
// there would shorten it and leave its tail in the arrangement. They go back where they stood.
void withoutGridClips(const App& a, Song& s, const std::function<void(Song&)>& fn);  // (outside Clips: fn(s) as it is)

// ---- the main view: clip grid or arrangement (one at a time, Tab swaps) ----
bool gridView(const App& a);
// c080-clips-c: the clip grid's tile size (View > Clip tiles), a person's setting ("clips.tileSize"):
// livegrid::kTilesCompact, kTilesNormal (the default) or kTilesLarge.
int tileSizeSetting(const App& a);
void setTileSize(App& a, int size);
void showView(App& a, bool grid);
// hunt-clips-1119: a slot pressed in the clip grid or its clips carried to the Arrangement: Tab belongs
// to that drag (it carries the clips over), not to the view swap (it swapped straight back).
bool slotDragHeld();
// grid2-1118: Clips' edit grid keys (Cmd+1 narrower, Cmd+2 wider, Cmd+3 triplet, Cmd+4 snap, Cmd+5 fixed /
// adaptive) on the Arrangement or, while it has the keyboard, the clip editor (`which` 0 / 1), and the
// global launch quantisation keys (Cmd+6 .. 0: 1/16, 1/8, 1/4, 1 Bar, None). editGrid: the editor's grid
// lines and snap (inside Clips, once a key changed them; else they stay), called where the editor works
// them out; a pick in its snap menu gives the grid back to that menu. gridLabel: the grid as shown.
void gridKeys(App& a);
// grid2-1118 (dev input "grid2state"): prints the scene the engine launched last and its tempo, the song's
// tempo and meter, the edit grids, the selected slots, each track's launch grid and removed stop buttons,
// and every clip with launch settings of its own.
void devGrid2State(App& a, int frame);
// K-383 (dev input "clipsmeters"): the track meters Clips drew in its last frame (strips and headers):
// each one's level and held peak (dB) and its height on the Clips scale, beside the old shared scale's.
void devClipsMeters(App& a, int frame);
void editGrid(const App& a, int which, Snap snap, double pxPerTick, Tick& visGrid, SnapGrid& snapG, SnapGrid& effGrid);
std::string gridLabel(const App& a, int which);
// grid2-1118: a grid clip's launch settings box in the clip view (its launch mode, quantisation, legato and
// follow actions; `heading`: under a Launch title bar of its own, as the audio clip view's). False (and
// nothing drawn) for a clip that is not in the clip grid. followFields: the follow action fields of a
// clip's or a scene's FollowSpec (true when changed); followActionName: an action in the interface's words.
bool clipLaunchBox(App& a, ObjectId clip, bool heading);
// The clip editor's Launch and Follow chips (Clips): a part of that box (whatever the view shows), true
// when drawn; clipLaunchSummary: a chip's value ("Toggle, 1 Bar"; the follow action "Next, 2x" or "off").
enum : int { kLaunchPartLaunch = 1, kLaunchPartFollow = 2 };
bool clipLaunchParts(App& a, ObjectId clip, int parts);
std::string clipLaunchSummary(const App& a, ObjectId clip, bool follow);
bool followFields(App& a, FollowSpec& f, bool clip, Tick clipLen);
const char* followActionName(FollowAction f);
// grid2-1118: inside the Arrangement's drop target: grid clips dragged from the clip grid (GL_GRIDCLIPS)
// land at `at` (no earlier than the Arrangement's start) on `track` and the tracks after it, one undo
// step. True when that drag is the one over it (the caller takes no other payload then).
bool dropGridClips(App& a, int track, Tick at);
// Per frame while Live is active: keeps exactly one of the two views open (a view closed from a
// menu brings the other one back), and Tab swaps them when no text field has the keyboard.
void viewFrame(App& a);
// clips-audit (P6): the top of the clip or device band when one is shown (floating editors stay above it), else 0.
float bandTop(const App& a);
// Checkpoint 56, every frame in every layout: the engine's loop range (Clips: the loop brace, the song's
// cycle while it is on; the other layouts: the playlist's time selection, as before), the Clips
// Arrangement's start and its stop at the end with Loop off (N55-02), and Clips' own Punch switch
// (off by default; the other layouts keep their record.punch).
void transportFrame(App& a);
// N55-09: Consolidate (Cmd+J, Edit > Consolidate) in the Arrangement, as the reference's: the selected clips
// of each track become one clip there: MIDI clips one MIDI clip, anything with audio one rendered audio
// clip. One undo step. A message says why when nothing can be done.
void consolidate(App& a);
// N55-08: what "export the Session" renders: the clips playing now (one a track), else the selected
// scene's (the first clip of each of its slots); `label` names it ("the playing clips", "scene 3").
std::vector<ObjectId> sessionExportClips(const App& a, std::string& label);
// N55-07: the Play once offer: whether an opened Set gets it (looping short samples, not answered
// "Keep looping" for this Set before, no sample in it already playing once), and its card's words.
bool offerOneShotsWanted(const App& a);
std::string oneShotsCardText(const Song& s, const std::vector<ObjectId>& ids);
// N55-04: Clips' loop brace (the song's cycleStart / cycleEnd, on while cycleOn). Transport state as
// Smooth's cycle: never an undo step; saved with the Set. Loop on or off (a new brace of four bars from
// the play position when there is none); set from the time selection (Cmd+L).
bool loopOn(const App& a);
// The range recording loops and punches at: Clips' loop brace (whether Loop is on or not: punch uses it
// too, as the reference's), else the time selection. False when there is none.
bool recordRange(const App& a, Tick& from, Tick& to);
void toggleLoop(App& a);
void loopFromSelection(App& a);
void setLoopBrace(App& a, Tick from, Tick to, bool on);
// N45-10: a set opened in Clips shows the view it was last saved in here (the Arrangement when it was
// saved with the Arrangement in front, else the clip grid, as a new set); saving remembers which.
void projectOpened(App& a, const std::string& file);
// N47-17: a new set: its first track is selected on Clips' next frame.
void setOpenedNew();
// N47-12: the clip menu's Rename: the clip band shows the clip and its Name field takes the typing.
void renameClip(App& a, ObjectId clip);
// Checkpoint 60 (N59-07): renames the scene a click on its launch cell selected (Cmd+R), when nothing
// else was selected since; false when there is none.
bool renameSelectedScene(App& a);
// Checkpoint 49: true on the frame the clip band's Name field (MIDI or audio clip) takes the typing.
bool renameFocusNow();
// Checkpoint 49: the track menu's Rename (and Cmd+R on a selected track): in the clip grid the track's
// title becomes a name field in place, as the reference's; in the arrangement a name prompt.
void renameTrack(App& a, int track);
void projectSaved(App& a, const std::string& file);
// Per frame while Live is not active (puts back what viewFrame changes in Dear ImGui).
void leftFrame();

// ---- the arrangement's track headers (right of the lanes) ----
constexpr float kHeaderW = 216.0f;  // the header column at 100 % (wide enough for the demo song's track names)
// What part of a header is under the pointer.
// Io: checkpoint 55, the In/Out column (it acts on its own click).
enum class HeaderPart : int { None = 0, Name, Activator, Solo, Arm, Volume, BackToArrangement, Pan, Fold, Io };  // Fold: checkpoint 51, a group's
// Checkpoint 55 (gap 2): the header column's width (wider by the In/Out column while it shows).
// Checkpoint 58 (N57-04, N57-07): sized to the arrangement's width `viewW`: 180 px plus a 100 px In/Out
// column on a small window, up to 240 plus 170 on a large one (the Audio To field reads in full). The
// call sets the widths ioWidth() and every header draw use this frame.
float headerWidth(const App& a, float viewW);
// The In/Out column's width as last set by headerWidth.
float ioWidth();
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
// Draws one header and returns the part under the pointer (None when not hovered).
HeaderPart drawHeader(App& a, ImDrawList* dl, const HeaderDraw& h);
// The rows under the last track: the return tracks (mixer tracks other tracks send to), each
// with its name, volume and meter. Drawn from `top` down, between x0 and x1, while above `bottom`
// (Main's row, pinned there, excluded); a click selects the mixer track. Returns their height.
float drawBusRows(App& a, ImDrawList* dl, float x0, float x1, float top, float bottom);
// Checkpoint 58 (N57-04): how tall the return rows are under the tracks (0 while hidden), for the scroll range.
float busRowsHeight(const App& a);
// Main's row, pinned at the foot of the header column (its top at `y`), over the tracks.
void drawMainRow(App& a, ImDrawList* dl, float x0, float x1, float y);
constexpr float kBusRowH = 22.0f;
// Runs a click on a header part (mute, solo, arm). True when it was handled.
bool clickHeader(App& a, int track, HeaderPart part, bool right);
const char* headerHint(HeaderPart part);

// ---- the arrangement's extras: the overview strip and the minutes ruler under the lanes ----
constexpr float kOverviewH = 16.0f, kTimeRulerH = 18.0f;

// ---- the status line ----
void drawStatusBar(App& a);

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
// The Mixer window's body in the Clips layout (its mixer band): the clip grid's titles and strips,
// returns beside Main at the right; edits go to the same mixer parameters.
void drawMixerBand(App& a);
// K-287 (dev input "livegrid"): the next drawn clip grid prints each slot's centre and clip.
void devGridAsk();
// C44-16: the Create menu's grid items: an empty scene under the selected slot's (else at the end), and
// a one-bar MIDI clip in the selected slot (else the selected track's first empty one). Run next frame.
void gridInsertScene(App& a);
void gridInsertMidiClip(App& a);
// grid-1118: Capture and insert scene (Cmd+Shift+I): a new scene under the selected one with a copy of
// every clip playing now, which takes over from them without a break (one undo step). Back to
// arrangement (F10, the control bar's button): every track plays its arrangement clips again.
void gridCaptureScene(App& a);
void backToArrangement(App& a);
// N45-08: the track a new track goes after: the selected title or header, else the selected slot's
// track, else a selected clip's track; -1 when nothing is selected (it then goes after the tracks in
// use). newTrack makes an audio or MIDI track there and selects it (title and slot).
int selectedTrack(App& a);
int newTrack(App& a, bool audio);
// N47-11: Create's New return track (one undo step), and the detail spot shown or hidden (0.7.8: it
// comes back with the view it last showed).
void newReturnTrack(App& a);
void toggleDetail(App& a);
// 0.7.8: the detail spot under the main view shows one view at a time, in one place and at one size:
// the clip view (the selected clip's editor: notes, or the audio clip's settings) or the device view
// (the selected track's instrument and effects). clipViewShown: the clip view is the one shown;
// detailShown: either is. showDetailView: that view in the spot (`focus`: its window takes the keys
// once drawn). swapDetailView: Shift+Tab (the spot hidden: it comes back with the other view).
// trackChosen / clipChosen: a track's title, header or mixer title / a clip was clicked: once the
// button is up and no menu is open, the spot shows that track's devices / the selected clip (`focus`:
// a double-click, the keys go there too), also when the selection did not change.
bool clipViewShown(const App& a);
bool detailShown(const App& a);
void showDetailView(App& a, bool clip, bool focus);
void swapDetailView(App& a);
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
void groupTracks(App& a, int track = -1);
void ungroupTracks(App& a, int track = -1);
// Checkpoint 53 (N52-10): A shows or hides the automation lanes in the Arrangement (the reference's
// automation mode); shown by default.
void toggleAutomationLanes(App& a);
bool automationLanesShown();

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
void deviceBand(App& a, BandPick& pick);
// K-379 (dev input "liveband"): the next drawn device band prints each card: folded, its window
// shown, an installed plugin's panel shut, its width.
void devBandAsk(int frame);  // (the report names the script frame it was asked at)
// 0.7.8 (dev input "livedetail"): which view the detail spot shows, its rectangle, the status bar's
// Clip and Devices buttons lit, the clip grid in front, and the window with the keys.
void devDetailReport(App& a, int frame);
void infoCorner(App& a);  // the hovered thing's name and what it does

// ---- the clip band's left column (the piano roll draws it while Live is active) ----
// The edited clip's properties (the pattern's name, length and meter) and its track's launch
// settings, at the cursor, as tall as the space left. Returns its width (0 when the window is too
// narrow or short for it); the cursor stays where it was, so the caller indents its own content
// by the width. The column is a child of the caller's window, and the caller's content stays in its
// own window (indented, not wrapped in a child), so focus, hover and popups work as before.
float clipColumn(App& a);
// Checkpoint 58 (N57-06): a clip view column's width (c080-clips-c: three of them side by side).
constexpr float kClipColumnW = 188.0f;
// K-112 (dev, --menu device): the device band's menu of the first effect on the selected channel's
// mixer track (none: of its instrument), as its title bar opens it.
void devDeviceMenu(App& a);
// The column's pieces (the audio clip editor in the band took the old audio clip view's place): a section's
// title bar (`fill`: the clip's colour, a tinted band with a swatch; a `foldId` folds the section;
// returns whether it is open), a field's label above it (`cols` fields side by side, this one at
// `col`; the cursor is left at the field, whose width it returns), and the fades with an arrow at an
// edge past which the column scrolls (call before EndChild).
bool columnSection(App& a, const char* title, ImU32 fill, const char* foldId);
float columnRow(App& a, const char* label, int col, int cols);
// N48-12: a bars. beats. sixteenths field of the clip view (drag, wheel, arrows once picked,
// double-click to type); `duration` counts from 0. 0. 0. True when `v` changed.
bool positionField(App& a, const char* id, Tick& v, Tick lo, Tick hi, float w, const char* hint, bool duration = false);
// N48-12: the one pattern clip selected that plays `pattern` (kNoId: none) and its region in the
// notes, [Start, End): its offset and its end. The clip view's fields and the notes editor's brace
// both show and change it (setClipRegion: one undo step per drag with `mergeKey`).
ObjectId clipRegion(const App& a, ObjectId pattern, Tick& start, Tick& end);
void setClipRegion(App& a, ObjectId clip, Tick start, Tick end, const char* label, uint64_t mergeKey = 0);
// K-112c (round 23): a read-only value in a box the field's colour with its 1 px rim, `w` wide and a
// frame tall, its text where a field's text starts (the refs box every value in the clip column).
void valueBox(App& a, const char* text, float w);
void columnScrollEdges();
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
void selectSlot(App& a, int t, int k);          // as a click (the clip band shows it)
bool deleteSlot(App& a, int t, int k);
void duplicateSlot(App& a, int t, int k);       // into the slot below (a scene is inserted when it is full)
}  // namespace surface

}  // namespace gl::livelook
