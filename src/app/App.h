// Gridline — application state shared by all windows (UI thread only).
#pragma once
#include <atomic>
#include <cstdint>
#include <thread>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#include "RackReveal.h"
#include "../core/SelectionFollow.h"
#include "../core/I18n.h"
#include "../core/Timeline.h"
#include "../core/Backup.h"
#include "../core/MenuOpsExtra.h"
#include "../core/Document.h"
#include "../core/MultiNoteEdit.h"
#include "../core/Launcher.h"
#include "../core/Recents.h"
#include "../core/MidiRecord.h"
#include "../core/PlayedLog.h"
#include "../core/MpeInput.h"
#include "../engine/AudioRecord.h"
#include "../core/MidiTemplates.h"
#include "../core/ProjectFiles.h"
#include "../core/Settings.h"
#include "../core/SmoothScroll.h"
#include "../core/SmoothZoom.h"
#include "../core/TrackpadGesture.h"
#include "../core/Templates.h"
#include "../core/ThreadJoin.h"
#include "../engine/AudioEngine.h"
#include "../engine/DeadlineCounter.h"
#include "../engine/AudioWasapi.h"
#include "../engine/MidiOutTake.h"
#include "../engine/ProjectLoad.h"
#include "../engine/Sample.h"
#include "../engine/UiSounds.h"
#include "Midi.h"
#include "MixerState.h"

struct ImFont;

namespace gl {
namespace settingssearch {
struct State;
}
namespace collab {
class Controller;
// K-484: deletes App::collab (App.cpp); the plugin shell (GRIDLINE_PLUGIN_SHELL) never makes one, so
// its build of App.cpp links no collaboration code.
struct ControllerDeleter {
  void operator()(Controller* c) const;
};
}
namespace versionsui {
struct SavedState;  // K-471 P2 (VersionsUi.h)
}

// Grid snap choices shared by the piano roll and playlist.

// Editing tools of the piano roll and the playlist. J-11 added Slip (playlist:
// move a clip's content inside it), Play (audition / scrub while held), Zoom
// (drag a range, click in, right-click out) and Detune (drag notes' fine pitch).
enum class Tool { Draw, Paint, Erase, Select, Slice, Mute, Slip, Play, Zoom, Detune, Bend, Warp, Fade, Marquee,
                  Text, Glue, Solo, AutoSelect, AutoCurve, Vibrato };  // K-262: Vibrato = the piano roll's vibrato tool; R05-17: the Tracks layout's own tools  // K-25: Bend = the piano roll's pitch bend tool; K-85: Warp = the playlist's warp markers

struct PianoRollState {
  float pxPerTick = 0.25f;
  float rowHeight = 14.0f;
  float scrollX = 0, scrollY = -1;  // -1: centre on C5 at first open
  bool centred = false;             // J-67: first-open centring done (scrollY < 0 is an elastic overscroll now)
  smoothscroll::Axis axX, axY;      // J-67: smooth scrolling / elastic edges
  smoothzoom::Glide zoomGlide;      // J-188: smooth zooming
  smoothzoom::RowGlide rowGlide;    // K-24: Alt+wheel row height, anchored at the pointer
  gesture::SmartZoomTimeline smartZoom;  // K-410: trackpad smart-zoom toggle state
  Tool tool = Tool::Draw;
  Snap snap = Snap::Line;
  SnapGrid effGrid;          // grid the last frame snapped to (for the snap chip; may be a fraction of a tick)
  float gridFirm = 1.0f;     // how much firmer the grid lines are drawn (dev input pianogridfirm: 0 = as before, for comparisons)
  float zoomRequest = 1.0f;  // zoom buttons/keys: applied once the canvas size is known
  // 0.7.8: a drag of the time zoom slider asks for this zoom (px per tick) this frame (0: none). It is
  // applied to the logical view, never as a ratio of the drawn (gliding) zoom, around the point held
  // since the press: tick zoomSliderTick at zoomSliderPx px; zoomSliderFrame: the frame it last applied.
  float zoomSliderSet = 0, zoomSliderPx = 0;
  double zoomSliderTick = 0;
  int zoomSliderFrame = -1;
  bool fitRequest = false;   // zoom to fit the pattern
  // K-560: the Score is the notes' window in front (else the piano roll): the View menu zooms it.
  bool scoreInFront = false, scoreFit = false;
  float scoreZoom = 1.0f;
  Tick scoreValue = 0;  // K-560: the length a note written in the Score gets: a step of step record while it is in front
  bool zoomInit = false;     // first frame: default zoom (16th notes ~20 px wide at any PPQ)
  std::set<size_t> selected;  // note indices in the current (pattern, channel) list
  ObjectId selPattern = kNoId, selChannel = kNoId;
  Tick lastLength = 0;  // remembered note length (0 = one step)
  int lastVelocity = 100;
  bool lastSet = false;  // R02-17: a note was touched or the velocity set (else the layout's defaults)
  bool ghostNotes = true;
  // K-532 (c): Smooth's own Ghost notes switch (off at the start, as its reference editor; Studio's
  // stays on). ghosts(): the one the layout in front uses.
  bool smoothGhostNotes = false;
  bool& ghosts(bool smooth) { return smooth ? smoothGhostNotes : ghostNotes; }
  std::vector<Note> clipboard;
  // J-11 helpers.
  int stampChord = -1;        // tools::chords() index drawn by Draw / Paint (-1 = single notes)
  int stampInversion = 0;
  bool stampOnce = false;     // J-27: the stamp turns off after one chord
  int stampAuto = 0;          // J-27: chord from the scale: 0 off, 1 bottom up, 2 top down; K-477 H2: 3 the chord lane's chord
  int scaleRoot = 0;          // 0..11 (C..B)
  int scale = 0;              // tools::scales() index; 0 = no scale highlighting
  bool snapToScale = false;   // drawn and moved notes land on the scale
  bool keyNames = false;      // note names on every key (else only on C)
  bool fold = false;          // K-112 (Live): only the rows that hold notes
  bool highlightScale = true; // K-112 (Live): rows outside the scale shaded (the scale stays chosen)
  std::set<ObjectId> ghostChannels;  // channels shown as ghost notes (empty = all others)
  // K-198: channels edited beside the target channel (a.selChannel, where new notes go): their
  // notes show solid in their colour and a click on one makes its channel the target.
  std::set<ObjectId> editChannels;
  // K-198 follow-up: notes of the edited channels selected beside `selected` (the target's); moves,
  // drags, nudges, transposes, deletes and copies take them all in one undo step.
  multinote::Selection editSel;
  std::vector<multinote::ChannelNote> multiClipboard;  // a copy that spans channels (each note keeps its channel)
};

// Channel rack view state (J-11): zipped rows, graph / keyboard editor lane,
// the step under the pointer (insert / delete step).
struct RackState {
  std::set<ObjectId> zipped;
  bool showGraph = false;
  int graphLane = 0;           // tools::StepLane
  ObjectId hoverChannel = kNoId;
  int hoverStep = -1;
  // J-84: the step area scrolls sideways (long patterns, narrow racks).
  float stepScroll = 0;          // px into the step content (drawn, may be elastically past an edge)
  smoothscroll::Axis axStep;     // J-67 smooth scroll / elastic edges
  float lastAvail = 0;           // rows pane inner width last frame (bottom bar reserve)
  float viewX0 = 0, viewX1 = 0;  // step viewport, screen x (time scroller alignment)
  float originX = 0;             // row origin, screen x (bottom bar alignment)
  bool thumbDrag = false;        // time scroller thumb dragged
  float thumbGrab = 0;           // pointer offset into the thumb
  int lastPlayStep = -1;         // page follow while the pattern plays
};

struct PlaylistState {
  float pxPerTick = 0.17f;
  float trackHeight = 46.0f;
  float scrollX = 0, scrollY = 0;
  smoothscroll::Axis axX, axY;  // J-67: smooth scrolling / elastic edges
  smoothzoom::Glide zoomGlide;  // J-188: smooth zooming
  // K-24: vertical zoom (the track height) anchored at the pointer: Alt+wheel,
  // the vertical scroller's ends, the View menu; remembered in ui.playlistTrackHeight.
  smoothzoom::RowGlide rowGlide;
  gesture::SmartZoomTimeline smartZoom;  // K-410: trackpad smart-zoom toggle state
  Tool tool = Tool::Draw;
  Snap snap = Snap::Line;
  SnapGrid effGrid;              // grid the last frame snapped to (for the snap chip; may be a fraction of a tick)
  float zoomRequest = 1.0f;      // toolbar zoom buttons: applied once the canvas size is known
  // 0.7.8: a drag of the time zoom slider asks for this zoom (px per tick) this frame (0: none). It is
  // applied to the logical view, never as a ratio of the drawn (gliding) zoom, around the point held
  // since the press: tick zoomSliderTick at zoomSliderPx px; zoomSliderFrame: the frame it last applied.
  float zoomSliderSet = 0, zoomSliderPx = 0;
  double zoomSliderTick = 0;
  int zoomSliderFrame = -1;
  bool fitRequest = false;       // zoom to fit the song
  double farZoom = 0;            // K-519: how far out the zoom goes (px per tick; the whole song, last frame; 0: not known yet)
  Tick selStart = 0, selEnd = 0; // time selection (selEnd <= selStart: none)
  // R01-18 (Tracks layout): the tool held Cmd gives (the reference's Command-click tool), and the
  // Marquee tool's area: a time range on a run of tracks (mqB <= mqA: none).
  Tool cmdTool = Tool::Marquee;
  Tick mqA = 0, mqB = 0;
  int mqT0 = 0, mqT1 = -1;
  std::set<ObjectId> selected;  // clip ids
  std::set<int> selTracks;      // N48-05: Clips: the tracks a time selection drawn in the lanes covers (empty: every track)
  std::set<int> trackSel;       // GitHub #46: selected track headers (indexes; Ctrl / Shift+click), moved together
  std::vector<std::vector<int>> trackMoves;  // K-94: tracks inserted or deleted since the last frame (Document::tracksMoved): the rename, menu or drag it holds goes along
  std::vector<Clip> clipboard;
  // K-112B (R10-03, Smooth): the R and I of the instrument tracks' headers, by the sound the track
  // plays: record enable (a take goes on the armed track, and what is played is heard on it) and
  // input monitoring (live notes play the track's sound while another track is selected). A
  // session state, as the reference's MIDI arm is a performance switch: never saved.
  std::set<ObjectId> midiArm, midiMonitor;
  // J-28: FL-style playlist controls.
  ClipKind srcKind = ClipKind::Pattern;  // current clip source (what draw / paint place);
  ObjectId srcId = kNoId;                //   patterns follow App::curPattern
  // J-118: the clip brush: the clip last clicked (kNoId: none, the source's
  // natural clip). Draw / paint place copies of it while it is a clip of the
  // current source; `brush` keeps its settings for when it is deleted.
  ObjectId brushId = kNoId;
  Clip brush;
  int pickerTab = 0;                     // clip source picker: 0 patterns, 1 audio, 2 automation
  bool pickerOpen = true;                // picker panel shown (Alt+P)
  // J-82: picker selection (Ctrl+click adds, Shift+click a range) of the
  // current tab; Delete deletes it while the picker has the focus.
  std::set<ObjectId> pickerSel;
  bool pickerFocus = false;              // last click landed in the picker
  char pickerFind[64] = "";              // K-645: the picker's search text (every tab; cleared with the project)
  bool stretchResize = false;            // Shift+M: resizing audio clips stretches them
  bool showFades = true;                 // Shift+F: fade handles on audio clips
  int patternPreview = 0;                // J-173: pattern clips show 0 notes and automation, 1 notes, 2 automation
  bool zeroCross = false;                // audio clip edges land on zero crossings
  bool sliceSnapTransients = false;      // K-418: Slice tool snaps cuts to nearest audio transient
  bool wideHeaders = false;              // track headers: wide / narrow
  Snap lastSnap = Snap::Line;            // snap the magnet restores
  int quickZoom = 0;                     // pending quick zoom (1..3: 4 / 16 / 64 bars fill the view)
  bool zoomSelRequest = false;           // pending zoom on the selection (time selection, else selected clips)
};

struct FileDialogState {
  bool open = false;
  bool save = false;
  std::string title;
  std::string dir;
  std::string name;
  std::vector<std::string> exts;  // accepted extensions (lower case, with dot)
  std::function<void(const std::string&)> onOk;
  // J-52: file types the dialog offers (a type list beside the name); the
  // chosen one sets `exts`. `nameForType` renames the file when a save
  // dialog's type changes. `typeIndex` is read by onOk.
  std::vector<FileType> types;
  int typeIndex = 0;
  std::function<std::string(const std::string& name, int type)> nameForType;
  std::string confirmOverwrite;  // save: the existing file the next OK replaces
  std::string devAccept;  // J-167 dev-input "dialogopen": OK with this path once the dialog is up
};

struct Toast {
  std::string text;     // shown (interface language)
  double until = 0;
  bool error = false;
  // J-78: a click copies the English message + details (toast::clipboardText).
  std::string english;  // untranslated message
  std::string details;  // file path, error code, missing files … ("" = none)
  double copiedUntil = 0;  // "Copied" feedback shows until then
  uint64_t serial = 0;     // stable ImGui id
  // K-112c checkpoint 55: buttons on the card (an offer: "Play them once"); a click runs one and
  // closes the card. Empty: a plain message.
  struct Action {
    std::string label;  // English (shown translated)
    std::function<void()> run;
  };
  std::vector<Action> actions;
  bool closable = true;  // K-532 (f): false, no × (a notice the user acknowledges with its button)
  bool warning = false;  // K-532 (f): an orange lamp (P.hot): something needs the user's attention; error wins
  bool lead = false;  // K-534: the first sentence on a line of its own in the semibold weight (toast::splitLead)
  bool fullText = false;  // K-472 V6: every line shown, however many (a list the user must read whole); else up to four
};

class App {
 public:
  App();
  ~App();

  // ---- document & engine ----
  // PH-09: running as a plugin inside another application (the host owns the
  // project, audio and MIDI): no backups, autosave, devices or plugin scans,
  // one processing thread. Set right after construction.
  bool embedded = false;
  // K-689: the host renders (offline): a program build waits for the sounds it plays instead of leaving them out until later.
  bool waitForSounds = false;
  // PH-09: extra entries for a parameter's context menu (plugin build: host macros).
  std::function<void(ParamId)> extraParamMenu;
  // J-131: one built-in plugin on its own (Gridline Suite in another host):
  // plugin menus keep the plugin's own items (no channel / slot operations).
  bool singlePlugin = false;
  Document doc;
  // J-111: collaborative projects (app/CollabUi.h); made on first use.
  std::unique_ptr<collab::Controller, collab::ControllerDeleter> collab;
  bool showCollab = false, showJoin = false, showSyncReview = false, showChat = false;
  AudioEngine engine{44100.0};
  ProgramBuilder builder;
  Settings settings;
  std::unique_ptr<BackupManager> backups;
  std::string projectPath;  // "" = never saved
  SaveFormat projectFormat = SaveFormat::Gridline;  // what Save writes to projectPath (J-52)
  std::string openedFrom;   // J-52: FL project / zip the song was opened from (projectPath "")
  // The file the project is known by: projectPath, else openedFrom.
  const std::string& projectFile() const { return projectPath.empty() ? openedFrom : projectPath; }
  std::vector<std::string> recentFiles;  // most recent first (recent.txt)
  // J-141: the welcome launcher (app/LauncherUi.h): shown at start-up and from the logo.
  launcher::State home;

  void syncEngine();  // rebuild the engine program after edits
  Song playedSong(const Song& s);  // K-87 frozen units, K-270 soloed Stage rooms
  void forceRebuild() { builtRevision_ = ~0ull; }  // the next syncEngine() rebuilds (PH-09: macro links)
  // 0.7.8: an edit is waiting for the engine (syncEngine runs after the frame is drawn): a plugin just
  // put on a track has no instance yet, and loads before the next frame. Not a failed load.
  bool enginePending() const { return doc.revision() != builtRevision_; }
  void tick(double now);  // per-frame housekeeping (backups, toasts, GC)

  // ---- selection ----
  ObjectId curPattern = kNoId;
  ObjectId pianoFromClip = kNoId;  // K-477 H0 (A9): the playlist clip the piano roll was opened from (its chords and key)
  ObjectId selChannel = kNoId;
  std::set<ObjectId> selChannels;
  ObjectId selMixer = kNoId;
  MixerViewState mixerView;  // mixer layout, meters, multi-selection, armed tracks (J-12)
  ObjectId settingsChannel = kNoId;        // channel settings window target
  int channelTab = 0;                       // channel settings window tab (0 plugin, 1 misc, 2 envelope)
  std::pair<ObjectId, int> fxEditor{kNoId, -1};  // effect editor window target
  PianoRollState piano;
  PlaylistState playlist;
  RackState rack;

  // ---- windows ----
  bool showBrowser = true, showRack = true, showPiano = true, showPlaylist = true, showMixer = true;
  bool showSettings = false, showInfo = false, showHistory = false, showHistoryTimeline = false, showAbout = false, showExport = false;
  bool showShortcuts = false;
  bool showPluginManager = false;  // Options > Plugin manager
  bool showImportReport = false;
  // FL Studio preset library import (runs on a worker thread).
  struct PresetImport {
    std::thread worker;
    std::atomic<bool> running{false}, cancel{false}, finished{false};
    std::atomic<size_t> done{0}, total{0};
    std::string summary;  // written by the worker before `finished`
    ~PresetImport() {
      cancel = true;
      gl::threads::safeJoin(worker);
    }
  } presetImport;
  void startPresetImport();
  void pollPresetImport();
  bool showLivePads = false;    // live mode pads window
  bool showPerformance = false;  // "Performance" window (CPU per channel / insert / effect)
  bool showGroove = false;       // K-151: the Groove editor (swing presets, app/GrooveUi.h)
  bool showScore = false;        // K-560: the Score window (app/ScorePanel.h)
  bool showLfoBoard = false;     // K-247: the LFO board (app/LfoUi.h)
  bool showLfoDetail = false;    // K-247: the selected LFO in a window of its own
  int stageSeen = -1;            // stageui::sync: showStage as it last was (-1: not looked at yet)
  bool showStage = false;        // the mixer window shows the Stage view (app/StageView.h, setting ui.mixerView)
  bool showMaster = false;       // RN-09 "Master chain" quick panel
  // CPU use per channel, insert and effect slot, sampled from the engine's
  // profiling counters while the mixer or the Performance window is open
  // (Performance.cpp).
  struct PerfStats {
    enum Kind : int { Channel, Insert, Slot };
    struct Key {
      int kind;
      ObjectId id;
      int slot;
      bool operator<(const Key& o) const { return std::tie(kind, id, slot) < std::tie(o.kind, o.id, o.slot); }
    };
    std::map<Key, uint64_t> lastNs;  // counter values at the last sample
    std::map<Key, float> load;       // fraction of one core's real time over the last period
    double lastT = -1;
    float cpuPeak = 0;  // worst block load during the last period
    DropoutsSincePlay drops;  // K-474 I-1: dropouts (and JACK xruns) since playback last began
    std::map<ObjectId, double> taskWeight;  // K-474 I-5: smoothed cost per channel / mixer track (the builder's task order)
    std::map<ObjectId, double> taskWeightSent;  // ... as last handed to the builder
    double taskWeightSentAt = -1;               // ... and when (ImGui time, s)
    float get(int kind, ObjectId id, int slot = -1) const {
      auto it = load.find({kind, id, slot});
      return it == load.end() ? 0.f : it->second;
    }
    // An insert: its own processing (inputs, strip, sends) plus its effects.
    float insertTotal(ObjectId id) const {
      float t = get(Insert, id);
      for (auto it = load.lower_bound({Slot, id, -1}); it != load.end() && it->first.kind == Slot && it->first.id == id; ++it) t += it->second;
      return t;
    }
  } perf;
  // Mixer processing threads from the "audio.threads" setting (0 = automatic).
  int processingThreads() const;
  bool typingKeyboard = false;  // computer keyboard plays the selected channel
  bool recordArmed = false;
  bool metronome = false;
  bool resetLayout = false;
  RackReveal rackReveal;  // J-77: choosing PAT shows the channel rack (main loop)
  bool quitRequested = false;
  bool confirmDiscard = false;  // unsaved-changes prompt open
  // J-82: short yes / no prompt ("Delete 'Drum loop' and its 6 clips?"):
  // `action` runs on the confirm button; Cancel / Esc drop it.
  struct ConfirmPrompt {
    bool open = false;
    std::string title, subtitle, okLabel;
    std::function<void()> action;
    // K-106: a third answer (a "No" that still does something), shown when noLabel is set.
    std::string noLabel;
    std::function<void()> noAction;
    bool okFirst = false;  // K-475: the action is the careful answer (Keep both): the keys start on it, N answers nothing
    std::string about;     // K-475: what it is about (file names), over the subtitle with a little space between
  } confirm;
  std::function<void()> afterDiscard;
  // Song edits picked in a menu drawn inside a window that keeps pointers into the song while it
  // draws (the channel rack's rows): a whole-song edit replaces the song's containers, so they run
  // at the start of the next frame instead (main loop), in order.
  void later(std::function<void()> fn) { later_.push_back(std::move(fn)); }
  void runLater() {
    std::vector<std::function<void()>> q;
    q.swap(later_);
    for (auto& f : q) f();
  }
  std::vector<std::function<void()>> later_;

  // Audio device (opened by main).
  std::vector<std::string> audioDevices;
  std::string audioDevice;  // "" = system default
  int audioSampleRate = 44100;
  int audioBuffer = 256;
  bool audioReopen = false;
  bool audioDeviceOpen = false;  // K-547: a sound device runs the engine (openAudio; false once it is unplugged)
  std::string audioStatus;
  // K-95: cross-platform audio backend status, exact latency readout, and automatic fallback reason.
  wasapi::BackendStatus audioBackendStatus;
  // K-6: ASIO backend (Windows; simulated drivers with GRIDLINE_FAKE_ASIO). Filled by main.
  struct AsioState {
    bool available = false;  // offered in Settings > Audio
    bool active = false;     // the engine runs on the driver now
    std::vector<std::string> drivers;
    std::string error;       // why the last open failed ("" = it did not)
    std::string driver;      // open driver
    int numIn = 0, numOut = 0;
    std::vector<std::string> inNames, outNames;
    std::vector<int> bufferChoices, rates;
    int minBuffer = 0, maxBuffer = 0, preferredBuffer = 0, granularity = 0;
    int buffer = 0, rate = 0, inLatency = 0, outLatency = 0;
    int inputs = 0;          // device inputs opened (engine inputs In 1..)
    int inFirst = 0, mainOut = 0;
    bool mono = false;       // one output only
    int extraOuts = 0;       // extra output pairs fed by mixer tracks
    std::string format;      // sample format of the main output
    bool outputReady = false;
    bool panelRequest = false;  // UI: open the driver's control panel (main loop)
  } asio;
  // K-357: JACK / PipeWire audio backend (Linux; simulated server with GRIDLINE_FAKE_JACK). Filled by main.
  struct JackPortView {
    std::string shortName;
    std::string fullName;
    std::string alias;
    bool input = false;
    int channel = 0;
    std::vector<std::string> connected;
  };
  struct JackState {
    bool available = false;        // offered in Settings > Audio
    bool libraryMissing = false;   // libjack / pipewire-jack could not be loaded
    bool active = false;           // the engine runs on JACK now
    bool viaPipeWire = false;
    bool fake = false;
    bool waitingReturn = false;    // fell back to SDL after shutdown, probing for server return
    std::string error;             // why the last open failed or the server stopped
    std::string clientName;
    int rate = 0;
    int buffer = 0;
    int inputs = 0;
    int outputs = 0;
    int extraPairs = 0;
    int inLatency = 0;
    int outLatency = 0;
    int xruns = 0;
    std::vector<JackPortView> inPorts;
    std::vector<JackPortView> outPorts;
    std::vector<std::string> extOutPorts;  // other apps' output ports (connectable to our inputs)
    std::vector<std::string> extInPorts;   // other apps' input ports (connectable from our outputs)
    // UI / project -> main loop requests:
    bool reconnectRequest = false;
    bool restoreProjectLinks = false;
    bool refreshGraphRequest = false;
    struct PatchRequest {
      bool connect = true;
      std::string own;
      std::string peer;
    };
    std::vector<PatchRequest> patchRequests;
  } jack;
  std::function<std::vector<Song::PortLink>()> captureJackLinks;  // K-357: live snapshot at save time
  // Audio input & recording (J-8): input device (Settings → Audio), the
  // recording session (armed mixer tracks → playlist audio clips) and the
  // record filter (what the record button records).
  std::vector<std::string> audioInputDevices;
  std::string audioInputDevice;  // "" = no input, "*" = system default
  int audioInputChannels = 2;    // channels the engine receives (clamped to kMaxInputChannels)
  int audioInputHwChannels = 0;  // K-430: actual hardware channels opened on the capture device
  int audioInputReqChannels = 0; // K-430: channels requested in Settings > Audio
  int audioInputRate = 0;        // K-430: capture device sample rate (may differ from engine rate)
  int audioInputBuffer = 0;      // K-430: capture device buffer frames (have.samples)
  int audioInputOutFrames = 0;   // K-430: output buffer frames when input opened
  double audioInputOpenedAt = 0; // K-430: app.now when capture device opened (zero-frame stall warning)
  bool audioInputLiveDevice = false;  // K-430: real SDL capture device (not synth/loopback/test)
  // c080-hype-bugs: false while the audio runs on a device without a real-time deadline (SDL's dummy or
  // disk driver, the video clock): its blocks' timing says nothing about Gridline's load, so the CPU
  // readouts show a dash instead of a number.
  bool audioClockRealtime = true;
  // The load every CPU readout shows: negative = no reading (no real-time device, or no whole window of
  // blocks measured yet), drawn as a dash. A real device's reading is shown as measured, overloads too.
  float cpuLoadShown() const { return audioClockRealtime ? engine.cpuLoad() : -1.0f; }
  // "23" (no sign) or "--" for a reading of cpuLoadShown().
  static std::string cpuNumber(float load) { return load < 0.0f ? std::string("--") : std::to_string(CpuMeter::displayPercent(load)); }
  int audioOutputPairs = 0;      // K-101 follow-up: extra output pairs of the system audio device (channels 3-4, ...)
  int audioInputLatency = 0;     // samples: capture buffer + jitter buffer + output buffer
  std::string audioInputStatus;
  bool recAudio = true;          // record filter: audio into the playlist (armed tracks)
  bool recAudioEditor = false;   // record filter: audio into the audio editor of armed tracks
  bool recPunch = true;          // punch in/out at the playlist time selection
  AudioRecorder audioRec;
  bool audioRecSession = false, audioRecFinishing = false;
  double audioRecStopTime = 0;
  int audioRecLoopRestore = -1;  // looping to restore once nothing records past the song end (-1 = unchanged)
  bool recRollingPrev = false;   // last frame: the record button armed and the transport rolling (J-175)
  bool audioRecArmedPrev = false;
  void processAudioRecording();  // per frame (AudioRecordUi.cpp)

  // MIDI.
  // K-479: everything played, kept a while (core/PlayedLog): the MIDI inputs' driver threads append to it (under
  // MidiManager's lock), the interface adds the notes it plays itself and marks what it did with each. Declared
  // before `midi`, so it outlives the driver threads. lockPlayed(): hold it around any use of the log.
  std::unique_ptr<PlayedLog> playedLog;
  // K-479 P6: the recording running now: the history position it began at and the clock then (its steps are noted
  // with the clock window its notes were heard in, played::noteRecording).
  size_t recNoteFrom = 0;
  double recNoteT0 = 0;
  std::unique_lock<std::mutex> lockPlayed();
  std::vector<PlayedEvent> playedEvents(double seconds);  // the last `seconds` (oldest first; keepSeconds applies)
  std::vector<PlayedNote> playedNotes(double seconds);    // their notes (unmarked: the selected channel)
  std::unique_ptr<MidiManager> midi;
  bool midiLearning = false;   // the remote control dialog waits for a control (midiLearnTarget)
  ParamId midiLearnTarget;
  void processMidi();          // per frame: recording, learning, controller links, templates, sync
  // ---- J-17 keyboard / MIDI workflow (MidiWorkflow.cpp, MidiUi.cpp) ----
  RemoteMapper remote;                         // link takeover state
  std::vector<ControllerTemplate> controllerTemplates;
  void loadControllerTemplates();              // shipped + user templates
  std::string assetsDir;                       // set by main
  std::string templatesUserDir() const;        // <config>/midi-templates
  // Remote control settings dialog ("Link to controller…"): edits remoteEdit;
  // remoteEditIndex = index in Song::links, -1 = a new link.
  bool showRemoteDialog = false;
  bool remoteListening = false;                // the dialog takes the next control moved
  ControllerLink remoteEdit;
  int remoteEditIndex = -1;
  void openRemoteDialog(ParamId target);
  void openRemoteDialog(RemoteAction action, uint32_t arg = 0);  // K-100: arg: a Pads ring slot action's place
  void openRemoteDialogForLink(int index);
  // Multilink: move controls in Gridline, then hardware controls in the same
  // order; each hardware control links to the next touched control.
  bool multilink = false;
  std::vector<ParamId> multilinkQueue;
  uint64_t multilinkSerial_ = 0;
  // Focused plugin window (template knobs drive its first parameters).
  ObjectId focusPluginOwner = kNoId;
  int focusPluginSlot = -1;
  // Recording.
  RecordOptions recOptions;
  int countInBars = 0;                         // count-in before recording starts
  int countInLength = 1;                       // N59-10: the count-in's length while it is off (the switches turn it on at this)
  bool stepRecord = false;                     // step editing from the keyboard (stopped transport)
  NoteRecorder recorder;
  MidiOutTake outTake;         // K-438: recording an instrument's MIDI output (menuparity::midiOutTakeFrame)
  bool outTakePlayed = false;  // the transport played since it started
  StepRecorder stepRecorder;
  MpeInput mpeIn;  // K-99: an MPE controller's per-note pitch, pressure and timbre (recorded into the notes' lanes)
  TypingKeyboard typing;
  // Starts playback (with the count-in when recording).
  void startPlayback();
  void runAction(RemoteAction action, bool fromMmc = false, uint32_t arg = 0);  // K-100: arg (ControllerLink::index)
  // Notes played by any source (MIDI, typing keyboard): recording and step record. `stamp`: when the
  // key was played (MidiManager::clockNow seconds; < 0: now). K-479: `playedSeq`, a MIDI input's note: the seq
  // its driver thread logged it under (marked here); else the note is logged here (played inside Gridline).
  void playedNoteOn(ObjectId channel, int pitch, int velocity, double stamp = -1, uint32_t playedSeq = PlayedLog::kNoSeq);
  void playedNoteOff(ObjectId channel, int pitch, double stamp = -1, uint32_t playedSeq = PlayedLog::kNoSeq);
  // K-499 (#93 item 6): the keys a person holds now (MIDI input, the typing keyboard, the on-screen keys):
  // pitch -> how many presses hold it; the control bar's chord readout reads them.
  std::map<int, int> heldKeys;
  // GitHub #71: a step record key: +1 Right, -1 Left, 0 Backspace (on the piano roll's grid).
  void stepRecordKey(int dir);
  Tick stepRecordGrid() const;  // a step of step record: the piano roll's grid, or the length chosen in the Score while that is in front
  // K-226: the tick the performer heard at `stamp` (< 0: now): what a note played then records at.
  double recordTick(double stamp = -1) const;
  void followRecording();  // per frame, after the input: the recording follows the transport
  void publishMidi();                          // routing / sync settings → engine and drivers
  // K-48: one tapper for the top bar button, its key, the controller action and the Tools menu.
  ops::TapTempo tapper;
  uint64_t tapRunSerial_ = 0;  // the history step this run of taps writes to (0: none yet)
  // Registers a tap on the beat and returns the tempo read so far (0 before the second tap), without
  // changing the song (the Tools menu measures, then sets).
  double tapMeasure();
  // A tap on the beat: from the second tap on the song tempo follows, one undo step for a run of taps.
  void tapTempo();
  void tapReset();
  // A run of taps is open: the next tap continues it.
  bool tapListening() const;
  // Seconds since the last tap (a large value when there is none).
  double tapAge() const;
  void importMidi(const std::string& path);
  // J-52: FL Studio projects (.flp) open as projects: the converted song,
  // shown under the FL file's name (`openedFrom`) with the import report; Save
  // asks where and in which format (never writes over the .flp unasked).
  // Zipped projects: Gridline zips and FL Studio zipped loop packages are
  // unpacked in the cache and opened from there (K-45, core/ProjectArchive.h).
  // J-167: every project opens through the project loader (openProject).
  projload::Loader projectLoad;
  // A project is being read or prepared: the loading window shows (after a short delay) and
  // blocks every input to the project behind.
  bool projectLoading() const { return projectLoad.active() || projectLoad.phase() == projload::Phase::Ready; }
  // The loading window is up (loading, or showing why a project could not open).
  bool projectLoadBlocking() const { return projectLoading() || projectLoad.phase() == projload::Phase::Failed; }
  // Runs the current load to its end now (no frames): embedded builds, tools, the launcher dev view.
  void finishProjectLoad();
  // Cancel: the open project stays exactly as it was (the launcher comes back if it was up).
  void cancelProjectLoad();
  // The failure window's Close.
  void dismissProjectLoad();
  // Quit: a running load is cancelled and its reader joined.
  void shutdownProjectLoad();
  const std::string& projectLoadName() const { return load_.shownAs; }  // the file being opened
  struct ImportReport {
    std::string source;                   // file name
    bool missingPluginsOnly = false;      // Q-14: native project missing-plugins view (not an FLP import)
    std::vector<std::pair<std::string, int>> counts;
    std::vector<std::pair<std::string, int>> unmapped;
    std::vector<std::pair<std::string, int>> mapped;  // J-94: "FL plugin → Gridline plugin"
    std::vector<std::string> warnings;
  } importReport;
  void exportMidi(const std::string& path, bool patternOnly);

  FileDialogState fileDialog;
  std::vector<Toast> toasts;
  std::string hint;  // status/hint bar text for this frame
  std::string focusWindow;  // window to bring to front next frame

  // Fonts (set by main).
  ImFont* fontRegular = nullptr;
  ImFont* fontBold = nullptr;
  ImFont* fontLarge = nullptr;
  ImFont* fontMono = nullptr;
  ImFont* fontMonoBold = nullptr;
  ImFont* fontItalic = nullptr;  // c080: Inter Italic (Notes page); null when the file is missing

  // ---- actions ----
  void newProject();
  bool openProject(const std::string& path);
  // Saves in the format the file name says (.flp, .zip FL package, else Gridline).
  bool saveProject(const std::string& path);
  // J-80: FL Studio formats are written by a background job (instruments
  // rendered to samples): the save completes, and `then` runs, when it ends.
  bool saveProjectAs(const std::string& path, SaveFormat format, std::function<void()> then = {});
  void save();     // to projectPath, or Save As
  // Save dialog with the format list (Gridline, FL Studio project, FL Studio
  // zipped loop package); `then` runs after a successful save.
  void saveAs(std::function<void()> then = {});
  void openDialog();
  void exportAudio(const std::string& path, int bits, int sampleRate, bool patternOnly, bool normalize);
  void guardUnsaved(std::function<void()> action);  // runs now, or after the user confirms
  // K-483: an assistant's command never closes Gridline and never opens, starts or replaces a project: those are the
  // user's to do (decision 2026-11-15). While one runs (assistantFrames: a keyboard command acts some frames later)
  // guardUnsaved, startProject, openProject and quitting do nothing and say so in assistantStopped. run_command also
  // refuses the known ones by name before; this catches every other way there.
  int assistantFrames = 0;
  bool assistantStopped = false;
  bool stopsAssistant() { return assistantFrames > 0 && (assistantStopped = true); }

  ObjectId addInstrument(const std::string& pluginType, const std::string& samplePath = "");
  // K-125: a channel the user just added (or whose instrument they replaced) opens its editor at
  // once, in front and focused; an installed plugin opens its own window. Called by the user's add
  // paths only: project loads, undo / redo, collaborators' edits, paste / clone, scripts and test
  // batches never open windows. K-289: whether it opens is decided by autoOpens below.
  void showNewInstrument(ObjectId channel);
  // K-569: a channel shown by hand (its button in the Channel rack; showNewInstrument): in Studio's Device
  // chain when "ui.pluginsInDeviceChain" is on and the chain in view can show it, else its window (a second
  // click closes that). Commands that name a window (openChannelWindow) keep opening it.
  void showChannel(ObjectId channel);
  // K-289: opens the channel's window now (a command that names opening, such as "Open in ...").
  void openChannelWindow(ObjectId channel);
  // K-289: the one rule for opening the window of something just added by hand. A plugin or
  // instrument (`type`, its `data`) opens its window, except: what is dropped on a mixer track or
  // slot (an AddRouteScope with MixerDrop around the drop) opens nothing, and a channel playing an
  // audio file (a sampler with a file, a loop's slicer, ...) never opens one by any route.
  // Programmatic adds (scripts, AI tools, project import, undo / redo, collaborators' edits) never
  // reach it: they do not call showNewInstrument, and Document::onPluginPlaced skips them.
  enum class AddRoute { Hand, MixerDrop };
  AddRoute addRoute = AddRoute::Hand;
  bool autoOpens(const std::string& type, const std::string& data) const;
  class AddRouteScope {
   public:
    AddRouteScope(App& a, AddRoute r) : a_(a), was_(a.addRoute) { a.addRoute = r; }
    ~AddRouteScope() { a_.addRoute = was_; }
    AddRouteScope(const AddRouteScope&) = delete;
    AddRouteScope& operator=(const AddRouteScope&) = delete;

   private:
    App& a_;
    AddRoute was_;
  };
  void selectPattern(ObjectId id);
  void selectChannel(ObjectId id, bool additive = false);
  void openPianoRoll(ObjectId channel);
  // K-234: once a frame: the mixer follows the selected channel and the channels follow the
  // selected mixer track (core/SelectionFollow.h; setting rack.selectionFollows).
  void followSelection();

  // `from` (who starts it) and `channel` go to the player with the sound (PreviewInfo, K-612).
  void previewSample(const std::string& path, const char* from = "", ObjectId channel = kNoId);
  // K-42: a file on a web drive: decoded in the background, starts when it has arrived.
  // K-612: whether the preview `from` started of `path` plays or still loads; and stops what `from` started, nothing else.
  bool previewsFrom(const char* from, const std::string& path) const;
  void stopPreviewFrom(const char* from);
  void previewWhenReady(const std::string& path, const char* from = "", ObjectId channel = kNoId);
  void pollPreview();
  void stopPreview();
  // A notification card; `details` (path, code) is not shown but is copied
  // with the message when the card is clicked (J-78).
  void notify(const std::string& text, bool error = false, const std::string& details = "");
  void warn(const std::string& text);  // K-358: a notice with the orange light: what was asked for was not done
  // K-112c checkpoint 55: a notification with buttons (an offer), up for `seconds` (and while hovered).
  void notifyAction(const std::string& text, std::vector<Toast::Action> actions, double seconds = 15.0);
  // Dev: runs button `index` of the newest card with buttons (false: none).
  bool runToastAction(size_t index);
  // K-545e: the hint bar speaks the interface language: a hint that is a catalogue text shows translated (a
  // literal English hint); one already translated or built from translated parts shows as given.
  void setHint(const std::string& text) { hint = i18n::tr(text.c_str()); }
  std::string windowTitle() const;
  std::string configDir() const;
  void addRecent(const std::string& path);
  // J-141: recent list management (the launcher): saved at once.
  bool removeRecent(const std::string& path);
  size_t removeMissingRecents();
  void clearRecents();  // J-148: favourites stay
  int64_t recentOpenedAt(const std::string& path) const;  // Unix seconds, 0 = unknown
  // J-148: favourite projects (a heart on their launcher tile; never pushed off the list).
  bool isFavouriteProject(const std::string& path) const { return recentFavourites_.count(path) != 0; }
  bool setFavouriteProject(const std::string& path, bool on);
  // The project moved (renamed folder or file): its entry moves to the front, favourite mark kept.
  void moveRecent(const std::string& oldPath, const std::string& newPath);
  size_t favouriteProjectCount() const { return recentFavourites_.size(); }
  // J-141: Close project (launcher): asks about unsaved changes, then shows the launcher
  // with no project open.
  void closeProject();
  // J-141: the launcher's sketch cache folder (<config>/launcher/sketches).
  std::string sketchCacheDir() const;

  // ---- J-48 interface sounds (engine/UiSounds.h) ----
  uisound::Player uiSounds;          // mixed after the master in the audio callback (main.cpp)
  uisound::Gate uiSoundGate;         // per-event cool-down
  bool uiSoundsDisabled = false;     // --no-ui-sounds, GRIDLINE_NO_UI_SOUNDS, screenshot / profile runs
  std::string windowSystem;          // K-153: the window system in use, for people ("Wayland", "X11"); set by the program
  bool uiSoundsReady = false;        // set with the startup sound, once the window is up (no sounds while launching)
  bool scanByUser = false;           // the running plugin scan was started from the UI (its end gets a sound)
  // Plays an interface sound if the settings and the muting rules allow it.
  bool uiSound(uisound::Event e);
  // J-133: sound themes (setting "sound.theme", assets/sounds/<theme>/). Called when the
  // device opens (sync: the device is paused) and when the setting changes (async: the
  // clips load on a worker thread and are handed to the player when ready, see tick()).
  void loadSoundTheme(double deviceRate, bool sync);
  // Plays one event of any theme (Settings preview), at the interface-sound volume.
  bool previewSoundTheme(const std::string& theme, uisound::Event e = uisound::Event::Startup);
  std::string uiSoundTheme;          // theme of the clips installed or loading ("" = none yet)
  double uiSoundRate = 0;            // device rate the clips were loaded for

  double now = 0;  // seconds since start (frame time)
  std::string browserSearch;  // text put into the browser's search field once (--browser-search)

  // ---- menu actions (Menus.cpp / ContextMenus.cpp) ----
  // Editor that Edit-menu commands (cut/copy/paste/delete/select) act on: the
  // last focused of the four editors.
  enum class EditFocus { None, Rack, Piano, Playlist, Mixer };
  EditFocus editFocus = EditFocus::None;
  int settingsTab = -1;  // settings tab to bring to front on next open (-1 = keep)
  std::shared_ptr<settingssearch::State> settingsSearch;  // GitHub #117 (SettingsSearchUi.cpp)
  // Saves next to the current file as "<name> 2", "<name> 3", … (or Save As if never saved).
  void saveNewVersion();
  // K-472 V2: replaces the song with the newest version that differs from it (undoable; a version of
  // the current state is kept first), else with the newest backup written before versions.
  bool revertToLastVersion();
  // K-472: a version right before an edit that replaces much of the project (restoring a backup or a
  // checkpoint, newly scanned plugins replacing the song): of unsaved work only, one per 30 s at most.
  void backupBeforeRiskyEdit(const std::string& what = "a big change");
  // Templates: "" = empty project, "starter" = default kit, "demo" = demo song,
  // otherwise a template file path. The result is an unsaved project.
  void newFromTemplate(const std::string& which);
  bool saveAsTemplate(const std::string& name, const std::string& category = "", const std::string& description = "");
  std::vector<std::string> templateFiles() const;  // user templates (full paths)
  // Renders one WAV per used insert track (solo render) into `dir`. Returns the file count.
  int exportStems(const std::string& dir, int bits, int sampleRate);
  void closeAllWindows();
  void closePluginWindows();

  // ---- J-24: templates, startup, autosave, settings depth ----
  bool showNewProject = false;    // File > New from template... (template browser)
  bool showSaveTemplate = false;  // File > Save as template...
  // Replaces the project with an unsaved one made from `s` (templates, new project).
  void startProject(Song s);
  Song starterSong() const;  // built-in starter kit: four drum voices and a synth
  // New-project defaults from the settings (tempo, PPQ, time signature, author, pattern length).
  void applyProjectDefaults(Song& s) const;
  // Settings > General > On startup (after main has set assetsDir). The very first launch on a
  // machine (no settings file yet) opens the demo song instead, once.
  // J-141: `plainLaunch` (no command-line arguments) lets the welcome launcher show.
  void applyStartup(bool plainLaunch = false);
  // Log level / log file and language from the settings.
  void applySettingsHooks();
  std::string languageDir() const;  // assets/i18n: translation catalogues
  bool freshInstall() const { return freshInstall_; }  // no settings file existed at start
  std::string templatesDir() const;  // <config>/templates (user templates)
  // Shipped + user templates (cached; rescan after saving or deleting one).
  const std::vector<TemplateInfo>& templates(bool rescan = false);
  const TemplateInfo* findTemplate(const std::string& key);  // key "Category/Name"

 private:
  uint64_t builtRevision_ = ~0ull;
  uint64_t builtSampleGen_ = 0;   // SampleCache::generation() of the last build (J-30)
  bool freshInstall_ = false;     // no settings file existed when the app started (J-135)
  bool settingsDamageTold_ = false;  // K-532 (f): the damaged settings file's notice was put up
  bool k534Told_ = false;  // K-534: the card about Clips and Smooth was put up this run
  std::map<std::string, int64_t> recentTimes_;  // J-141: last opened / saved per recent path
  std::set<std::string> recentFavourites_;       // J-148: favourite projects (listed paths)
  void saveRecents();
  // J-148: the recent list as one value (taken from / given back to the members above).
  recents::List takeRecents();
  void putRecents(recents::List&& l);
  bool openProjectFile(const std::string& path);  // openProject without the launcher hand-over
  // J-167: the project loader (ProjectLoadUi.cpp).
  void startProjectLoad(const std::string& path, bool collab);
  void pollProjectLoad();      // per frame (tick): a slice of work, the swap when ready
  void completeProjectLoad();  // the prepared project replaces the open one
  struct LoadContext {
    std::string shownAs;      // the file the user opened (recent list, window title)
    bool collab = false;      // a collaborative project (its session opens at the swap)
    launcher::State homeBefore;  // the launcher as it was (restored on cancel / failure)
    bool failReported = false;
  } load_;
  void rememberSketch(const std::string& path);  // J-141: the open song's sketch for the launcher
  double trimSamplesAt_ = -1;     // drop the replaced project's samples from the cache at this time (J-30)
  int64_t lastBackupCheck_ = 0;
  SamplePtr preview_;
  selfollow::State selFollow_;  // K-234: what followSelection saw last
  PreviewInfo pendingPreview_;  // (its path is empty: nothing waits)
  uint64_t pendingAsk_ = 0;     // K-612: its request (AudioEngine::askPreview)
  double lastCcTime_ = -1;
  double lastRecPos_ = 0;
  ObjectId recTakeShown_ = kNoId;  // K-226: the take the editors were last moved to
  std::map<uint64_t, int> templateKnobDown_;  // template buttons: last pressed state
  int64_t lastAutosave_ = 0;
  std::vector<TemplateInfo> templates_;
  bool templatesScanned_ = false;
  bool autosaving_ = false;      // J-48: autosave writes quietly
  // K-471 P2: an autosave's text and synced write run on a worker from a copy of the song (never on the
  // interface thread); tick finishes it (marks the project saved as of when it began, keeps its version).
  std::future<std::string> autosaveJob_;  // empty text: written
  std::function<void(const std::string& err)> autosaveDone_;
  const versionsui::SavedState* autosavedAs_ = nullptr;  // (while finishAutosave runs `saved`)
  public:
  // Waits for an autosave still being written (`wait`; else only one already done) and finishes it.
  void finishAutosave(bool wait);
  private:
  bool wasRecording_ = false;    // J-48: record start / stop sounds
  bool wasScanning_ = false;     // J-48: plugin scan finished sound
  uint64_t lastHostedGen_ = 0;   // Q-14: resolves missing placeholders / stand-ins as scans register plugins
  // The project's installed-plugin types with no scanned class yet (as of revision missingTypesRev_):
  // a scan that registers one of them is what "newly scanned" means (resolveNewlyScannedPlugins).
  std::set<std::string> missingHostedTypes_;
  uint64_t missingTypesRev_ = ~uint64_t{0};
  void noteMissingHostedTypes();
  void resolveNewlyScannedPlugins();
  std::future<std::unique_ptr<uisound::Bank>> soundThemeLoad_;  // J-133: theme loading off the UI thread
};

App& app();  // the single application instance
// PH-09: the instance app() returns (plugin builds run one per plugin
// instance, all on the host's main thread); returns the previous one.
App* setCurrentApp(App* a);

}  // namespace gl
