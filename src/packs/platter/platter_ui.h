// Gridline — "platter" pack: Platter editor internals shared by its parts.
//   platter_ui.cpp        frame: the controller question, the top bar, the
//                         mapping drawer, shared helpers, the waveform bands
//   platter_console_ui.cpp  the console layout on one design grid: the top
//                         strip, the waveforms, the decks (header, tempo fader,
//                         platter, sync / key / modes, motor dials, CUE / PLAY,
//                         pads, loops), the mixer or channel strip, the picker
//   platter_deck_ui.cpp   parts drawn at screen coordinates: the waveform lanes,
//                         the phase meter, CUE / PLAY, the hot cue pads
//   platter_tick_ui.cpp   per frame for every setup, open or not: controller
//                         values into parameters (and automation), cues the
//                         decks set, recorded takes into the project, LEDs
// UI thread only.
#pragma once
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../app/PluginUI.h"
#include "../../third_party/imgui/imgui.h"
#include "platter.h"

namespace gl::packs::platter::pv {

// Three-band peaks of a track (low / mid / high, 0..255 per block), made once per
// file on a worker thread; the waveforms colour by them.
inline constexpr int kBandBlock = 256;
struct Bands {
  std::atomic<bool> ready{false};
  int64_t frames = 0;
  double sampleRate = 44100;
  std::vector<uint8_t> lo, mid, hi;
};
std::shared_ptr<const Bands> bandsFor(const SamplePtr& s, const std::string& path);

// Per deck, UI only.
struct DeckUi {
  // A track loaded here (Load, a drop, Import from URL): its first analysis joins the load's
  // undo step, so one undo takes the track off again.
  std::string foldPath;
  uint64_t foldSerial = 0;
  std::string path;
  seltmann::JobPtr job;               // analysis + peaks of `path`
  std::shared_ptr<const Bands> bands;
  bool platterDrag = false, rimDrag = false;  // the hand on the record (scratch) / on the rim (nudge)
  PlatterGrip grip;     // the hand on the record
  double lastAngle = 0; // the rim's last angle
  bool waveDrag = false;
  float waveGrabX = 0;
  double strobe = 0;  // strobe dots' drift (turns): stands still at 1.0x
  double rimTurn = 0; // last platter angle (turns), for the strobe
  double padGlow[kHotCues] = {};
  bool padHeld[kHotCues] = {};        // J-204: the pad sent a press its release still owes
  uint32_t padDowns = 0, padUps = 0;  // J-204 (trace): hot cue presses and releases the pads sent
};

// Per editor (one per setup), UI only.
struct Ed {
  std::string data;  // PluginState::data the model was parsed from
  bool parsed = false;
  Model m;
  std::array<DeckUi, kDecks> d;
  // controller question
  bool setup = false;     // shown (first open, or "Controller...")
  int setupProfile = 0;   // index into profiles()
  int setupLayout = LayoutTwo;
  int setupSide = 0;      // one-deck layout: the controller side that plays it
  std::string setupDevice;
  bool setupInit = false;
  // mapping drawer
  bool drawer = false;
  bool drawerJog = false;  // (dev hook GRIDLINE_PLATTER_DRAWER=1jog: keep the jog wheel's row in view)
  int drawerTab = 0;      // 0 deck A, 1 deck B, 2 mixer
  int learn = -1;         // control waiting for a MIDI message
  int learnDeck = 0;
  uint32_t learnSeq = 0;
  char presetName[64] = {};
  double zoomSeconds = 8;  // the scrolling waveforms' width in seconds
  bool demoDone = false;
  int demoPlay = 0;        // dev hook: decks to start once ready (bit d)
  int demoHots = 0;        // dev hook: decks that get a few hot cues once analysed (bit d)
  std::string lastTrace;
};
Ed& ed(const PluginTarget& t);
// One notch of the scroll wheel over a platter nudges it as this much of a turn of its rim.
inline constexpr double kScrollNudgeTurns = 1.0 / 32;

// ---- colours / text
ImU32 accent();
ImU32 hot();                       // lit states (SYNC, KEY, modes, kills)
ImU32 deckColor(int d, float alpha = 1.0f);
ImU32 hotColor(int k, float alpha = 1.0f);
ImU32 cueColor();
void textC(ImDrawList* dl, ImFont* f, float size, ImVec2 c, ImU32 col, const char* s);
void textR(ImDrawList* dl, ImFont* f, float size, ImVec2 rt, ImU32 col, const char* s);
std::string fmtTime(double seconds);
std::string keyName(int key, bool minor);
// Section frame at absolute coordinates with a small caps title; returns the content origin.
ImVec2 panel(ImDrawList* dl, App& a, ImVec2 p0, ImVec2 p1, const char* title, const char* caption = nullptr);
// Flat button (icon and / or text); `on` lights it (the hot role), `primary` fills it with the accent.
bool button(const char* id, ImVec2 p0, ImVec2 size, const char* text, bool on, const char* hint, int icon = -1, bool primary = false);
float buttonNeed(const char* text, int icon, float h, float minW);
// Pills (segmented choice).
bool pills(App& a, const char* id, ImVec2 p0, float w, float h, const char* const* labels, int count, int& cur, const char* const* hints = nullptr);
// A padlock (open when `open`), centred.
void padlock(ImDrawList* dl, ImVec2 c, float size, ImU32 col, bool open);
// Small caps label.
void caps(ImDrawList* dl, App& a, ImVec2 p, ImU32 col, const char* s);

// ---- parameters
double param(App& a, const PluginTarget& t, int k);
bool on(App& a, const PluginTarget& t, int k);
void flip(App& a, const PluginTarget& t, int k);

// ---- model edits / the runtime
void commit(App& a, const PluginTarget& t, Ed& e, const Model& m, const char* label, uint64_t mergeKey = 0);
LiveView live(App& a, const PluginTarget& t, int deck);
MixView mixLive(App& a, const PluginTarget& t);
Generator* deckGen(App& a, const PluginTarget& t);
// `ns`: when the input was read (hub::nowNs; 0: now). The hand's moves pass the frame's start
// (frameNs), so the time the editor takes to draw up to them is not heard as unevenness.
void send(App& a, const PluginTarget& t, int deck, uint8_t kind, uint8_t control = 0, double v = 0, double w = 0, int64_t ns = 0);
int64_t frameNs();
// Every pointer place ImGui took in this frame, in order (a hand on the record follows each one, not
// just the frame's last: read once a frame, the hand's travel per control period beats between one
// and two frames and the record warbles). Each has the time it is taken to have come, spread evenly
// over the time since the last frame; `delay` (s) is that time: the moves are heard that much later
// so they keep their spacing. They are sent stamped with the frame (`now`) and heard wait[k] s after
// it (the deck places the frame's stamp within its own block, so a late audio block cannot bunch
// them up or hold them back). No move this frame: the pointer where it is, now.
struct FramePointer {
  static constexpr int kMax = 16;
  int n = 0;
  ImVec2 p[kMax];
  double wait[kMax] = {};
  int64_t now = 0;
  double delay = 0;
};
FramePointer framePointer();
void press(App& a, const PluginTarget& t, int deck, int control, bool down);
void openLoadDialog(App& a, const PluginTarget& t, int deck);
// Puts `path` on deck `deck` (deck A: the first line of the data).
void loadOnDeck(App& a, const PluginTarget& t, int deck, const std::string& path);
std::string mappingDir(App& a);
bool deckReady(const Ed& e, int d);
// Dev hook (GRIDLINE_PLATTER_TRACE): prints where a control is ("platter: rect <name> x0 y0 x1 y1") when it moves.
void traceRect(const char* name, ImVec2 p0, ImVec2 p1);
// Dev hooks for the end-to-end platter test (GRIDLINE_PLATTER_HAND / _TAPE, platter_devhand_ui.cpp):
// called once a frame with deck `d`'s platter centre, radius and the turns its record is drawn at.
void devHand(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 c, float R, double drawnTurns);

// ---- parts
void drawDrawer(App& a, const PluginTarget& t, Ed& e, ImVec2 p0, ImVec2 p1, const LiveView& lv);
double srcRateOf(const DeckModel& m);
// The waveform lane of an empty or analysing deck (load and import buttons).
void drawEmptyLane(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1);
// The whole track (click to jump) and the scrolling waveform (drag to scratch, scroll to zoom).
void drawOverview(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv);
void drawWave(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv);
// Each deck's bar as cells and the phase offset between the decks.
void drawPhase(App& a, Ed& e, ImVec2 p0, ImVec2 p1, const LiveView* lv);
// CUE or PLAY (press and release go to the deck as the control).
void roundButton(App& a, const PluginTarget& t, int d, const char* id, ImVec2 c, float r, const char* label, int control, bool lit, ImU32 hue,
                 const char* hint);
// Cell k of an n-column grid over [x0, x1] at whole pixels (the pads and the loop row under them).
void gridCell(float x0, float x1, int n, float gap, int k, float& c0, float& c1);
// The eight hot cue pads in [p0, p1] (J-204: every press sends its release).
void drawPads(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv, float gap = 6.0f);
// The console: the top strip, then the decks and the mixer (or the controller picker), at
// `width`. `avail`: the height the window has for it (J-158: the waveforms give way first; 0: no
// limit). Returns the console's screen rect; the J-160 drop targets come back in `dropA` / `dropB`
// (lane, panel).
struct ConsoleRects {
  ImVec2 p0, p1;
  ImVec2 dropA[2][2], dropB[2][2];
  int dropsA = 0, dropsB = 0;
};
ConsoleRects drawConsole(App& a, const PluginTarget& t, Ed& e, float width, float avail, const LiveView* lv, const MixView& mv);
// The console's design height for a layout and a squeeze (0 natural .. 1 most compact).
float consoleHeight(bool two, bool picker, float squeeze);
inline constexpr float kConsoleW = 1240;

}  // namespace gl::packs::platter::pv
