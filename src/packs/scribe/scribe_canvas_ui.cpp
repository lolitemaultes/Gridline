// Gridline - "scribe" pack: the note canvas (K-84 phase 6). See scribe_canvas.h.
//
// Layout (one aligned grid, rows kRow tall, kGap between controls, kPad inside the frame):
//   header   the Scribe glyph, the title and a summary; Edited / Original, undo, redo, preview, MIDI
//   options  key, scale, detect key | snap | correct amount and "Correct to scale" | view menu
//   body     the tool strip | the keys | the ruler over the canvas (notes, curves, waveform, playhead)
//   status   notes and selection | what the pointer is over | zoom
// The selected note's card (its controls) floats beside it in a child window.
#include "app/A11yTree.h"
#include "app/GsfLive.h"
#include "core/GsfPath.h"
#include "scribe_canvas.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/AlignCheck.h"
#include "../../app/LayoutAudit.h"
#include "../../app/App.h"
#include "../../app/CollabUi.h"
#include "../../app/DevSignal.h"
#include "../../app/EditorZoomUi.h"
#include "../../app/Keys.h"
#include "../../app/LayoutPresets.h"
#include "../../app/LayoutShellUi.h"
#include "../../app/Look.h"
#include "../../app/Theme.h"
#include "../../app/TrackerLook.h"
#include "../../app/Widgets.h"
#include "../../app/icons/IconTexture.h"
#include "../../collab/Session.h"
#include "../../core/ChordSymbol.h"
#include "../../core/Harmony.h"
#include "../../core/I18n.h"
#include "../../engine/pitch/CurveRender.h"
#include "../../engine/pitch/ScribeEngine.h"
#include "../piano_keys.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::scribe {

namespace {

namespace sm = pitch::scribe;
namespace ed = pitch::scribe::edit;
namespace lk = pitch::link;
using i18n::N_;

constexpr float kRow = 24;      // control rows
constexpr float kGap = 4;       // between peer controls
constexpr float kGroup = 12;    // between groups
constexpr float kPad = 8;       // the frame's inner margin
constexpr float kHeaderH = 40;  // the toolbar row
constexpr float kAnaH = 32;     // 0.8.0: the analysis line under it
constexpr float kToolW = 40;    // the tool strip
constexpr float kKeysW = 56;    // the keys (cleanup-079: a narrow piano that reads, with its scale gutter)
constexpr float kKeysGutter = 8;  // ... the scale marks' strip at its left
constexpr float kRulerH = 22;
constexpr float kStatusH = 24;
constexpr float kWaveH = 44;    // the waveform band at the canvas foot
constexpr float kMinNotesW = 320; // 0.8.0: the note area's narrowest beside the Inspector (narrower: it folds to its rail)
constexpr float kLabelW = 92, kValueW = 72;  // card columns (label | slider | value)

enum Tool : int { TSelect = 0, TTime, TStretch, TSplit, TJoin, TDrift, TVibrato, TLevel, TFormant, TBreath, TCount };
struct ToolDef {
  const char* id;
  const char* svg;
  const char* name;
  const char* desc;
  uint32_t role;
};
const ToolDef kTools[TCount] = {
    {"select", "square-dashed-mouse-pointer", N_("Select and move pitch"),
     N_("Click a note to select it; drag it up or down to move its pitch (Shift: fine, Alt: free), sideways to move it in time. "
        "Double-click puts it right on the snap. Shift-click selects every note up to it. Drag the diamond between two joined notes to lengthen the glide."),
     theme::role::kSelect},
    {"time", "move-horizontal", N_("Move in time"), N_("Drag notes left or right to move them in time (they land on the time snap; Alt: free)"), theme::role::kSlip},
    {"stretch", "stretch", N_("Stretch"), N_("Drag a note's start or end to make it longer or shorter (on the time snap; Alt: free)"), theme::role::kWarp},
    {"split", "scissors", N_("Split"), N_("Click a note where it should be cut in two. Drag the line between two joined notes to move where one ends and the next begins"),
     theme::role::kSlice},
    {"join", "circles-merged", C_("join regions", "Join"), N_("Click a note to join it with the next one"), theme::role::kStamp},
    {"drift", "curve-smooth", N_("Drift"), N_("Drag notes down to steady their pitch drift, up to exaggerate it. Double-click: steady, or as sung again"), theme::role::kGraph},
    {"vibrato", "sine", N_("Vibrato"), N_("Drag notes up for more vibrato, down for less. Double-click: none, or as sung again"), theme::role::kPaint},
    {"level", "speaker", N_("Level"), N_("Drag notes up to make them louder, down for quieter. Drag a note's top corner sideways to fade it in or out"), theme::role::kPlay},
    {"formant", "detune", N_("Formant"), N_("Drag notes up or down to move the voice's colour (formants) without changing the pitch"), theme::role::kGhost},
    {"breath", "denoise", N_("Consonants and breaths"),
     N_("Shows the consonants and breaths under the notes. Drag one (or a note) down to soften it, up to bring it out"), theme::role::kGhost},
};
const ed::Field kToolField[TCount] = {ed::Field::Count, ed::Field::Count, ed::Field::Count, ed::Field::Count, ed::Field::Count,
                                      ed::Field::Drift, ed::Field::Vibrato, ed::Field::Level, ed::Field::Formant, ed::Field::Consonants};

// The time snap of Move in time and Stretch (the song's grid).
enum TimeSnap : int { TSOff = 0, TSBeat, TS8, TS16, TS8T, TSCount };
const char* const kTimeSnapLabels[] = {N_("Off"), N_("Beat"), N_("1/8"), N_("1/16"), N_("1/8 triplet")};
double timeSnapTicks(int s, int ppq) {
  const double q = static_cast<double>(ppq);
  switch (s) {
    case TSBeat: return q;
    case TS8: return q / 2;
    case TS16: return q / 4;
    case TS8T: return q / 3;
    default: return 0;
  }
}

const char* const kSnapLabels[] = {N_("Off"), N_("Scale"), N_("Semitone"), N_("Chord")};
const char* const kSnapHints[] = {N_("Notes move freely"), N_("Notes land on the scale's pitches"), N_("Notes land on whole semitones"),
                                  N_("Notes land on the tones of the song's chord at that time (the scale where there is no chord)")};
const char* const kKeyNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// ---------------------------------------------------------------- view state ----
enum DragKind : int { DNone = 0, DPitch, DTime, DStretch, DField, DRubber, DPan, DSeek, DTransition, DBorder, DFade, DSpan };
struct Drag {
  int kind = DNone;
  ImVec2 at{0, 0};
  bool moved = false;
  std::vector<std::string> ids;
  std::vector<float> from;               // pitch or field values at the start
  std::vector<int64_t> o0, o1;           // offsets at the start (time, stretch)
  sm::Model start;                       // the model at the start (time and stretch limits)
  std::string note;                      // the note pressed
  std::string next;                      // transition and border: the note after it
  int edge = 0;                          // stretch and fade: 0 start, 1 end
  ed::Field field = ed::Field::Count;
  float value0 = 0;                      // transition, fade, span: the value at the start
  uint64_t merge = 0;
  double panX0 = 0, panTop = 0;
  std::vector<std::string> selBefore;    // rubber band with Shift
  uint64_t serial0 = 0;                  // the history's state when the drag began (Escape goes back to it)
  bool serialSet = false;
  std::string toggle;                    // Shift on a note: toggled in or out of the selection if the press never moves
  double freePitch = 0;                  // a pitch drag: where the pressed note would be without the snap (its outline)
  bool freeShown = false;
};

// What a pointer over the canvas would grab besides a note body (detail on point).
enum HandleKind : int { HNone = 0, HTransition, HBorder, HFadeIn, HFadeOut, HSpan };
struct Handle {
  int kind = HNone;
  std::string a, b;   // the note (and the next one for a transition or a border)
  ImVec2 at{0, 0};    // where it is drawn
  int span = -1;      // HSpan: the analysis' consonant span
};

// The Correct panel: pitch, timing, level and humanize at once, previewed while open (one undo step).
struct CorrectPanel {
  bool open = false;
  int page = 0;                       // 0 pitch, 1 timing, 2 level, 3 humanize
  float centre = 1, drift = 0;        // pitch
  int target = 0;                     // 0 scale, 1 semitone, 2 chord
  bool skipEdited = false;
  double ref = 440;                   // A4 every snap uses
  int grid = TS16;                    // timing
  float strength = 0;
  bool keepJoined = true;
  float even = 0;                     // level
  float humCents = 0, humMs = 0;      // humanize
  uint64_t seed = 1;
  std::vector<std::string> ids;       // the notes it changes (empty: every note)
  sm::Model base;                     // the model when it opened
  size_t pos0 = 0;                    // the history position when it opened
  size_t posAfter = 0;                // the history position after the last preview (lower: an undo took it back)
  bool previewed = false, dirty = false;
  double previewMs = 0;               // (dev) how long the last preview took
  double previewAt = 0;               // ImGui time of the last preview (a held slider previews at most 15 times a second)
  uint64_t merge = 0;
};

struct View {
  double x0 = 0, pps = 0;  // left edge (source seconds), pixels per second (0: fit to the notes)
  double top = 0;          // MIDI pitch at the top edge (0: fit)
  float row = 14;          // pixels per semitone
  float toolbarEnd = 0, toolbarView = 0;  // cleanup-079 (dev): the options row's last control before View, and View (screen x)
  int toolbarFolds = 0;                   // ... and how many steps it folded to fit (amount, caption, button)
  int tool = TSelect;
  ed::Snap snap = ed::Snap::Scale;
  int timeSnap = TSOff;
  std::vector<std::string> sel;
  bool showDeleted = false, showOrig = true, showWave = true, preview = true;
  bool showSpans = false, follow = true, cardMore = false, zoomSel = false;
  bool clipKeys = false;  // Ctrl or Cmd + C and V are the canvas's this frame (Copy and Paste edits)
  // the note card and the Correct panel: where they are (screen, top left), and whether they were dragged there
  ImVec2 cardAt{0, 0}, panelAt{0, 0};
  bool cardMoved = false, panelMoved = false, cardPlaced = false, panelPlaced = false;
  // (dev) the last card and panel rectangles drawn, and how many of their notes (and of all notes) they cover
  ImVec4 cardRect{0, 0, 0, 0}, panelRect{0, 0, 0, 0};
  // (dev, "scribe layout"): the menu buttons and the last menu shown, the window, canvas and status line in screen px
  std::map<std::string, ImVec4> owners;
  std::string popId;
  ImVec4 popRect{0, 0, 0, 0};
  int popFrame = -10;
  int analyseReq = -1;  // Analyse as: the switch's action on the next frame (also "scribe analyse chords|melody")
  int askMode = -1;     // ... waiting for the question (edits would go)
  pitch::link::Service::ChordHint hint;
  int hintFrame = -100;
  bool hintDismissed = false, hintShown = false;
  float anaEnd = 0, anaRight = 0;  // (dev) the analysis line's left group end and right group start
  // 0.8.0: the Inspector (docked at the canvas' right): folded to its rail this frame, unfolded over a narrow canvas,
  // its rectangle and controls (dev), which rows read "mixed", the rail as it was last frame
  bool inspRail = false, inspForce = false, prevRail = true;
  int inspFrame = -10;
  ImVec4 inspRect{0, 0, 0, 0};
  std::vector<std::pair<std::string, ImVec4>> inspItems;
  std::string inspMixed;
  std::vector<std::pair<std::string, ImVec4>> topItems;  // (dev) the toolbar's and analysis line's controls (screen px)
  ImVec4 toolRow{0, 0, 0, 0}, anaRow{0, 0, 0, 0};
  ImVec4 winRect{0, 0, 0, 0}, canvasRect{0, 0, 0, 0}, statusRect{0, 0, 0, 0};
  int cardCoversSel = 0, cardCoversAll = 0, panelCoversSel = 0, panelCoversAll = 0, cardFrame = -1, panelFrame = -1;
  bool fitted = false;  // zoomed to the notes once they are there
  bool engineUpdating = false;  // K-470 K1: "Update the note engine" is on its way
  CorrectPanel cp;
  Handle handle;           // the handle under the pointer (this frame)
  std::string pitchLabel;  // while a pitch drag runs: the note's name and cents (drawn beside it)
  Drag drag;
  int frame = -1;
  std::string hover;       // note under the pointer
  std::string menuNote;    // the note the context menu is about
  double menuSec = 0;
  ImVec2 c0{0, 0}, c1{0, 0};  // the canvas last frame
  bool aim = false;
  double aimSec = 0, aimPitch = 0;
  int aimNote = 0;  // a pending "aim" (1-based note), resolved on the next frame against the host's model
  double aimSemis = 0;
  std::vector<int> selReq;  // a pending "select" (1-based notes)
  bool selPending = false;
  std::string status;      // the status line's middle part
  std::string lastSelSent;
  struct Drawn {
    std::string id;
    ImVec4 r;          // body (screen)
    std::string name;  // its name and cents as the canvas reads them
    float rowDy = 0;   // its centre below the middle of its row (px)
  };
  std::vector<Drawn> drawn;                           // (dev "probe") the notes drawn last frame
  // (dev "probe") what the last frame showed: the pointer's cursor, the names on the keys, curve points far
  // off their note, the playhead's edge marker (-1 left, 1 right), the canvas's own undo, the note a time
  // move ran into, the cut line under the pointer (x), the pointer outline's offset from a dragged body (px)
  int cursor = 0, keyLabels = 0, curveOut = 0, playMark = 0;
  std::string anchor;  // the note last clicked (Shift-click selects from it)
  bool undoOn = false;
  std::string blocker;
  float cutX = -1, ghostDy = 0;
  std::string statusShown;                            // (dev "probe") the status line's middle part as drawn
  float statusTextW = 0, statusRoom = 0;              // (dev "layout") the middle part's drawn width and the room it has
};
std::map<std::string, View> gViews;
uint64_t gGesture = 0;
// Copy edits (Ctrl or Cmd + C on the canvas): the shaping of one note, for any Scribe view.
bool gHaveEdits = false;
ed::EditSet gEdits;
// The tuning the canvas reads pitches against (the model's A4, the one every snap uses), in semitones from
// 440 Hz; set by the canvas each frame. Rows, keys, names and cents all follow it, so a note put right on
// the snap reads +0 ct and sits on its row.
double gRefOff = 0;
double refOffOf(const sm::Model& m) { return 12.0 * std::log2(std::max(1.0, m.g.ref) / 440.0); }
std::string noteName(double midi, bool cents = true) { return ed::pitchName(midi - gRefOff, cents); }
// The status line's middle text at its room (px): the text if it fits; else its first sentences that fit
// whole; else the start cut at a word, with an ellipsis (never cut mid-word or past the room).
std::string fitStatus(ImFont* f, float fs, const std::string& t, float room) {
  auto w = [&](const std::string& x) { return f->CalcTextSizeA(fs, FLT_MAX, 0, x.c_str()).x; };
  if (w(t) <= room) return t;
  for (size_t end = t.size(); end > 1;) {
    const size_t p = t.rfind(". ", end - 2);
    if (p == std::string::npos) break;
    const std::string cut = t.substr(0, p + 1);
    if (w(cut) <= room) return cut;
    end = p + 1;
  }
  const std::string ell = "\xE2\x80\xA6";  // …
  for (size_t end = t.size(); end > 0;) {
    const size_t p = t.rfind(' ', end - 1);
    if (p == std::string::npos || p == 0) break;
    std::string cut = t.substr(0, p);
    while (!cut.empty() && (cut.back() == ',' || cut.back() == ':' || cut.back() == ';' || cut.back() == ' ')) cut.pop_back();
    if (w(cut + ell) <= room) return cut + ell;
    end = p;
  }
  return std::string();
}
double& pendingRef() {  // (dev "ref") a tuning to set on the next frame: Hz, -1 the singer's own, 0 none
  static double r = 0;
  return r;
}

uint64_t gestureKey(const char* field, const std::vector<std::string>& ids) {
  ++gGesture;
  return (lk::ops::mergeKey(field, ids) ^ (gGesture * 0x9E3779B97F4A7C15ull)) | 1;
}

bool tracker() { return layoutui::active() == layout::Preset::Tracker; }

bool inSel(const View& v, const std::string& id) { return std::find(v.sel.begin(), v.sel.end(), id) != v.sel.end(); }

double sampleRate(const CanvasHost& h) {
  if (h.model.src.sampleRate > 0) return h.model.src.sampleRate;
  return h.source && h.source->sampleRate > 0 ? h.source->sampleRate : 48000.0;
}

// ---------------------------------------------------------------- geometry ----
struct Map {
  ImVec2 c0, c1;
  double x0 = 0, pps = 100, top = 72;
  float row = 14;
  double sr = 48000;
  float x(double sec) const { return c0.x + static_cast<float>((sec - x0) * pps); }
  double sec(float px) const { return x0 + (px - c0.x) / pps; }
  float y(double midi) const { return c0.y + static_cast<float>((top - midi) * row); }
  double midi(float py) const { return top - (py - c0.y) / row; }
  float xs(double samples) const { return x(samples / sr); }
  float rowY(double semitone) const { return y(semitone + gRefOff); }  // the middle of a row (the tuning's semitone)
};

struct NoteBox {
  ImVec2 a, b;  // body
  float cy = 0;
};

NoteBox boxOf(const Map& mp, const sm::Model& m, const sm::NoteEdit& n) {
  NoteBox r;
  const float h = std::max(6.f, mp.row * 0.86f);  // (0.8.0: never under 6 px, overlapping chord notes included)
  r.cy = mp.y(sm::targetCentre(m, n));
  r.a = ImVec2(mp.xs(ed::outStart(n)), r.cy - h * 0.5f);
  r.b = ImVec2(std::max(r.a.x + 3.f, mp.xs(ed::outEnd(n))), r.cy + h * 0.5f);
  return r;
}

bool visibleNote(const View& v, const sm::NoteEdit& n) { return !n.noise && (n.on || v.showDeleted); }

// ---------------------------------------------------------------- waveform peaks ----
struct Peaks {
  std::weak_ptr<const Sample> src;
  int block = 256;
  std::vector<float> peak;
};
std::map<const Sample*, Peaks> gPeaks;

const Peaks* peaksOf(const SamplePtr& s) {
  if (!s || s->frames() == 0) return nullptr;
  auto it = gPeaks.find(s.get());
  if (it != gPeaks.end() && it->second.src.lock() == s) return &it->second;
  if (gPeaks.size() > 8) gPeaks.clear();
  Peaks p;
  p.src = s;
  const size_t n = s->frames(), nb = (n + static_cast<size_t>(p.block) - 1) / static_cast<size_t>(p.block);
  p.peak.assign(nb, 0.f);
  const bool mono = s->mono();
  for (size_t b = 0; b < nb; ++b) {
    float mx = 0;
    const size_t e = std::min(n, (b + 1) * static_cast<size_t>(p.block));
    for (size_t i = b * static_cast<size_t>(p.block); i < e; ++i) {
      mx = std::max(mx, std::fabs(s->left[i]));
      if (!mono) mx = std::max(mx, std::fabs(s->right[i]));
    }
    p.peak[b] = mx;
  }
  return &(gPeaks[s.get()] = std::move(p));
}

// ---------------------------------------------------------------- preview ----
// A renderer per owner, prepared on a worker (the source and the analysis copied in), then asked for
// one note at a time on the interface thread (the renderer's fast path, a few milliseconds).
struct PreviewSlot {
  std::mutex mu;
  std::atomic<bool> busy{false};
  bool ready = false;
  const Sample* src = nullptr;
  const pitch::MelodicAnalysis* ana = nullptr;
  std::unique_ptr<pitch::CurveRenderer> r;
};
std::map<std::string, std::shared_ptr<PreviewSlot>> gPreview;

std::shared_ptr<PreviewSlot> previewSlot(const std::string& owner, const SamplePtr& src, const std::shared_ptr<const pitch::MelodicAnalysis>& ana) {
  if (!src || !ana) return nullptr;
  std::shared_ptr<PreviewSlot>& s = gPreview[owner];
  if (!s) s = std::make_shared<PreviewSlot>();
  bool stale = false;
  {
    std::lock_guard<std::mutex> lk(s->mu);
    stale = s->src != src.get() || s->ana != ana.get();
  }
  if (stale && !s->busy.exchange(true)) {
    std::shared_ptr<PreviewSlot> slot = s;
    SamplePtr sp = src;
    std::shared_ptr<const pitch::MelodicAnalysis> an = ana;
    std::thread([slot, sp, an] {
      auto ch = std::make_shared<std::vector<std::vector<float>>>();
      ch->push_back(sp->left);
      if (!sp->mono()) ch->push_back(sp->right.vec());
      auto r = std::make_unique<pitch::CurveRenderer>();
      const bool ok = r->prepare(ch, sp->sampleRate, an);
      {
        std::lock_guard<std::mutex> lk(slot->mu);
        slot->r = ok ? std::move(r) : nullptr;
        slot->ready = ok;
        slot->src = sp.get();
        slot->ana = an.get();
      }
      slot->busy.store(false);
    }).detach();
  }
  return s;
}

bool playNote(App& a, const CanvasHost& h, const std::string& id) {
  const int ix = h.model.index(id);
  if (ix < 0 || !h.source) return false;
  auto slot = previewSlot(h.owner, h.source, lk::Service::get().analysis(h.owner));
  if (!slot) return false;
  std::lock_guard<std::mutex> lk(slot->mu);
  if (!slot->ready || !slot->r || slot->src != h.source.get()) return false;
  slot->r->setModel(h.model);
  pitch::Preview p;
  if (!slot->r->renderPreview(static_cast<size_t>(ix), p) || p.data.empty() || p.data[0].empty()) return false;
  auto s = std::make_shared<Sample>();
  s->sampleRate = sampleRate(h);
  s->left = std::move(p.data[0]);
  if (p.data.size() > 1) s->right = std::move(p.data[1]);
  else s->setMono();
  a.engine.preview(s, true);
  return true;
}

// ---------------------------------------------------------------- small widgets ----
// A text button at a rectangle (Tracker: a bevel button). `label` is English (translated here).
// (dev) the last item as a menu's button, and the menu window drawn now, for "scribe layout"
ImVec4 screenRect(ImVec2 a0, ImVec2 a1) {
  const ImVec2 p = edzoomui::toScreenHere(a0), q = edzoomui::toScreenHere(a1);
  return ImVec4(p.x, p.y, q.x, q.y);
}
// A menu opens under the button that opened it (the last item): its left edge on the button's, or for a button at
// the right of a row its right edge on the button's, so it never covers the button nor runs past the window
void menuUnder(bool alignRight = false) {
  const ImVec2 a0 = ImGui::GetItemRectMin(), a1 = ImGui::GetItemRectMax();
  ImGui::SetNextWindowPos(ImVec2(alignRight ? a1.x : a0.x, a1.y + 2), ImGuiCond_Appearing, ImVec2(alignRight ? 1.f : 0.f, 0.f));
}
void topRect(View& v, const char* name, ImVec2 a0, ImVec2 a1) { v.topItems.push_back({name, screenRect(a0, a1)}); }
void topHere(View& v, const char* name) { topRect(v, name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
void ownerHere(View& v, const char* id) { v.owners[id] = screenRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
void popupHere(View& v, const char* id) {
  const ImGuiWindow* w = ImGui::GetCurrentWindow();
  v.popId = id, v.popFrame = ImGui::GetFrameCount();
  v.popRect = ImVec4(w->Pos.x, w->Pos.y, w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
}

bool buttonAt(App& a, const char* id, const char* label, ImVec2 p0, float w, bool on = false, const char* hint = nullptr, bool primary = false,
              bool enabled = true) {
  ImGui::PushID(id);
  bool r = false;
  ImGui::BeginDisabled(!enabled);
  if (tracker()) {
    r = trackerview::bevelButton(a, "##b", label, p0, ImVec2(p0.x + w, p0.y + kRow), on, hint ? i18n::tr(hint) : nullptr);
  } else {
    ImGui::SetCursorScreenPos(p0);
    // (cleanup-079: a primary action that cannot run now has the normal disabled look, not the lit fill)
    r = primary && enabled ? ui::PrimaryButton(label, w, hint ? i18n::tr(hint) : nullptr, enabled) : ui::TextButton(label, on, w, hint ? i18n::tr(hint) : nullptr);
  }
  ImGui::EndDisabled();
  ImGui::PopID();
  return r && enabled;
}

// An icon button (a glyph from assets/icons/ui) at a square.
// K-475 A8c: an icon's spoken name: its hint's first clause, translated ("Undo (the project's history...)" -> "Undo").
std::string a11yHintName(const char* hint) {
  std::string n = hint ? i18n::tr(hint) : "";
  for (const char* cut : {" (", ": ", ". "})
    if (const size_t at = n.find(cut); at != std::string::npos && at > 0) n.resize(at);
  return n;
}

bool iconAt(App& a, const char* id, const char* svg, ImVec2 p0, float size, bool on, const char* hint, uint32_t role = 0, bool enabled = true,
            const char* label = nullptr) {
  (void)a;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p0);
  ImGui::BeginDisabled(!enabled);
  const bool click = ImGui::InvisibleButton(id, ImVec2(size, size));
  if (label) {  // the dev "atitem" finds it by this name
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, label, g.LastItemData.StatusFlags);
  }
  if (a11ytree::collecting() && !label) {  // K-475 A8c: named by its hint; pressed when lit
    a11ytree::node(a11y::Role::Button, a11yHintName(hint));
    if (on) a11ytree::states(a11y::state::Pressed);
  }
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImGui::EndDisabled();
  const ImVec2 p1(p0.x + size, p0.y + size);
  const ImU32 roleCol = role ? theme::rgb(role) : 0;
  if (tracker()) {
    trackerview::bevelBox(dl, p0, p1, held || on);
    if (on) dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), theme::withAlpha(theme::pal().hot, 0.85f));
  } else {
    ui::IconFace(dl, p0, p1, hov && enabled, held, on, roleCol);
  }
  const ImU32 ink = !enabled ? theme::pal().textFaint
                   : tracker() ? (on ? theme::contrastText(theme::pal().hot) : theme::pal().text)
                               : ui::IconInk(hov, on, roleCol);
  icons::draw(dl, svg, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), std::min(18.f, size - 8), ink);
  if (hint && hov) ui::Hint(i18n::tr(hint));
  return click && enabled;
}

// One of n at a rectangle (Tracker: a row of bevel buttons). True when *idx changed.
bool segmentedAt(App& a, const char* id, const char* const* labels, const char* const* hints, int n, int* idx, ImVec2 p0, float segW,
                 const std::vector<bool>& enabled = {}) {
  bool changed = false;
  if (tracker()) {
    for (int i = 0; i < n; ++i) {
      ImGui::PushID(i);
      const bool en = enabled.empty() || enabled[static_cast<size_t>(i)];
      const ImVec2 q(p0.x + static_cast<float>(i) * (segW + 1), p0.y);
      if (buttonAt(a, id, labels[i], q, segW, *idx == i, hints ? hints[i] : nullptr, false, en) && *idx != i) *idx = i, changed = true;
      ImGui::PopID();
    }
    return changed;
  }
  ImGui::SetCursorScreenPos(p0);
  int v = *idx;
  if (ui::Segmented(id, labels, n, &v, segW, kRow, hints) && v != *idx) {
    const bool en = enabled.empty() || enabled[static_cast<size_t>(v)];
    if (en) *idx = v, changed = true;
  }
  // each segment by its label (the dev "atitem" and the interface audit find them; the widget itself
  // registers one item per segment without a name)
  ImGuiContext& g = *ImGui::GetCurrentContext();
  for (int i = 0; i < n; ++i) {
    ImGui::PushID(id);
    const ImGuiID sid = ImGui::GetID(i);
    ImGui::PopID();
    g.LastItemData.ID = sid;
    g.LastItemData.Rect = ImRect(ImVec2(p0.x + 2 + segW * static_cast<float>(i), p0.y + 2), ImVec2(p0.x + 2 + segW * static_cast<float>(i + 1), p0.y + kRow - 2));
    gsf::live::item((gsf::camel(id) + "[#option:" + std::to_string(i) + "]/label").c_str());  // GSF: the label record of segment i (named before the item info, so its English text does not name it "scale" / "correct")
    IMGUI_TEST_ENGINE_ITEM_INFO(sid, i18n::tr(labels[i]), 0);
  }
  return changed;
}

// Text in the label style, vertically centred in a row at p.
void labelAt(ImVec2 p, const char* text, bool dim = true) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  dl->AddText(ImVec2(p.x, std::floor(p.y + (kRow - fs) * 0.5f)), dim ? P.textDim : P.text, text);
}
float textW(const char* s) { return ImGui::CalcTextSize(s).x; }

}  // namespace

// ---------------------------------------------------------------- the editor top's controls ----
namespace tb {
float textW(const char* s) { return ImGui::CalcTextSize(s).x; }
float buttonW(const char* label, int dot) { return std::max(56.f, std::ceil(textW(i18n::tr(label)) + 20 + (dot && !tracker() ? textW("      ") : 0.f))); }
bool button(App& a, const char* id, const char* label, ImVec2 p, float w, bool on, const char* hint, bool enabled, int dot) {
  const auto& P = theme::pal();
  // (the dot leads the caption: the label moves right by its room)
  std::string lab = i18n::tr(label);
  if (tracker()) dot = 0;  // (a Tracker bevel button lights when on: no dot, its caption as it is)
  if (dot) lab = "      " + lab;  // (room for the dot before the caption)
  const bool r = buttonAt(a, id, lab.c_str(), p, w, on, hint, false, enabled);
  if (dot) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float tw = textW(lab.c_str()), sw = textW("      ");
    const ImVec2 c(std::round(p.x + (w - tw) * 0.5f + sw * 0.5f - 1), std::round(p.y + kRow * 0.5f));
    if (dot == 3) dl->AddCircleFilled(c, 4.f, enabled ? theme::litRole(theme::role::kDelete) : P.textFaint);
    else ui::Led(dl, c, 3.5f, dot == 2);
  }
  return r;
}
bool icon(App& a, const char* id, const char* svg, ImVec2 p, bool on, const char* hint, bool enabled, const char* label) {
  return iconAt(a, id, svg, p, kRow, on, hint, 0, enabled, label);
}
bool field(App& a, const char* id, const char* text, ImVec2 p, float w, const char* hint, bool chevron, bool mono, bool enabled, float lead,
           const char* atName) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  ImGui::BeginDisabled(!enabled);
  const bool click = ImGui::InvisibleButton(id, ImVec2(std::max(1.f, w), kRow));
  {  // the dev "atitem" finds it by its text
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, atName ? atName : text, g.LastItemData.StatusFlags);
  }
  const bool hov = ImGui::IsItemHovered();
  ImGui::EndDisabled();
  const ImVec2 q(p.x + w, p.y + kRow);
  const float rnd = tracker() ? 0.f : theme::kRadiusBase;
  dl->AddRectFilled(p, q, ImGui::GetColorU32(hov && enabled ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), rnd);
  dl->AddRect(p, q, P.line, rnd);
  ImFont* f = mono && a.fontMono ? a.fontMono : (a.fontRegular ? a.fontRegular : ImGui::GetFont());
  const float fs = ImGui::GetFontSize() * (mono ? 0.92f : 1.f);
  const float tx = p.x + 8 + lead, tr = q.x - (chevron ? 22.f : 8.f);
  dl->PushClipRect(ImVec2(tx, p.y), ImVec2(std::max(tx, tr), q.y), true);
  dl->AddText(f, fs, ImVec2(tx, std::floor(p.y + (kRow - fs) * 0.5f)), enabled ? P.text : P.textFaint, text);
  dl->PopClipRect();
  if (chevron) ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(std::round(q.x - 12), std::round(p.y + kRow * 0.5f)), 10, P.textDim);
  if (hint && hov) ui::Hint(i18n::tr(hint));
  return click && enabled;
}
void label(ImVec2 p, const char* text) { labelAt(p, text, true); }
void divider(ImVec2 p) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(std::round(p.x) + 0.5f, p.y + 3), ImVec2(std::round(p.x) + 0.5f, p.y + kRow - 3), theme::pal().line);
}
void menuUnder(bool alignRight) { gl::packs::scribe::menuUnder(alignRight); }
}  // namespace tb

namespace {

// A value slider row of the note card (Tracker: a value bar): label | bar | value. Drag sets the value
// (Shift fine), double-click the default, right-click the parameter menu (reset, type, apply to all).
// Returns 1 while it changed (*out the new value), 2 when the menu asked for "every selected note".
struct SliderSpec {
  const char* id;
  const char* label;
  float v, lo, hi, def;
  const char* hint;
  std::string (*fmt)(float);
  bool centred = false;
  bool mixed = false;  // 0.8.0: several notes selected whose values differ (the value reads "mixed")
};
std::string gTypeBuf;
int sliderRow(App& a, const SliderSpec& s, ImVec2 p0, float w, float* out, bool* typedOut) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(s.id);
  labelAt(p0, i18n::tr(s.label));
  const ImVec2 b0(p0.x + kLabelW, p0.y + 4), b1(p0.x + w - kValueW - kGap, p0.y + kRow - 4);
  int res = 0;
  float v = s.v;
  const float span = std::max(1e-6f, s.hi - s.lo);
  if (tracker()) {
    double o = v;
    if (trackerview::valueBar("##bar", b0, b1, v, s.lo, s.hi, s.centred, &o, s.hint ? i18n::tr(s.hint) : nullptr)) {
      *out = static_cast<float>(o);
      res = 1;
    }
  } else {
    ImGui::SetCursorScreenPos(ImVec2(b0.x, p0.y));
    ImGui::InvisibleButton("##bar", ImVec2(b1.x - b0.x, kRow));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    {
      ImGuiContext& g = *ImGui::GetCurrentContext();
      IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, s.label, g.LastItemData.StatusFlags);
    }
    if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f)) {
      const ImGuiIO& io = ImGui::GetIO();
      float nv;
      if (io.KeyShift) nv = v + io.MouseDelta.x / (b1.x - b0.x) * span * 0.1f;
      else nv = s.lo + std::clamp((io.MousePos.x - b0.x) / (b1.x - b0.x), 0.f, 1.f) * span;
      nv = gl::clampSafe(nv, s.lo, s.hi);
      if (nv != v) *out = nv, res = 1;
    } else if (act && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      const float nv = s.lo + std::clamp((ImGui::GetIO().MousePos.x - b0.x) / (b1.x - b0.x), 0.f, 1.f) * span;
      if (!ImGui::GetIO().KeyShift && nv != v) *out = nv, res = 1;
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) *out = s.def, res = 1;
    look::Slider sl;
    sl.norm = (v - s.lo) / span;
    sl.bipolar = s.centred;
    sl.state = (hov ? look::Hover : 0) | (act ? look::Active : 0);
    look::slider(dl, b0, b1, sl);
    if (s.hint && hov) ui::Hint(i18n::tr(s.hint));
  }
  const bool rclick = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  // the value
  const ImVec2 v0(p0.x + w - kValueW, p0.y + 2), v1(p0.x + w, p0.y + kRow - 2);
  if (tracker()) trackerview::bevelBox(dl, v0, v1, true);
  else dl->AddRectFilled(v0, v1, P.field, theme::kRadiusSmBase);
  const bool showMixed = s.mixed && res != 1;
  const std::string txt = showMixed ? std::string(i18n::tr("mixed")) : s.fmt(res == 1 ? *out : v);
  theme::centreText(dl, showMixed || !a.fontMono ? (a.fontRegular ? a.fontRegular : ImGui::GetFont()) : a.fontMono, ImGui::GetFontSize() * 0.92f, v0, v1,
                    showMixed ? P.textDim : tracker() ? trackerview::valueInk() : P.text, txt.c_str());
  ImGui::SetCursorScreenPos(v0);
  ImGui::InvisibleButton("##val", ImVec2(v1.x - v0.x, v1.y - v0.y));
  const bool vr = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    gTypeBuf = s.fmt(v);
    ImGui::OpenPopup("##type");
  }
  if (rclick || vr) ImGui::OpenPopup("##pmenu");
  if (ImGui::BeginPopup("##pmenu")) {
    ImGui::TextDisabled("%s", i18n::tr(s.label));
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Reset to default"))) *out = s.def, res = 1;
    if (ImGui::MenuItem(i18n::tr("Type a value..."))) {
      gTypeBuf = s.fmt(v);
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      ImGui::OpenPopup("##type");
      ImGui::PopID();
      return res;
    }
    if (ImGui::MenuItem(i18n::tr("Set every selected note to this"))) *out = v, res = 2;
    if (ImGui::MenuItem(i18n::tr("Lowest"))) *out = s.lo, res = 1;
    if (ImGui::MenuItem(i18n::tr("Highest"))) *out = s.hi, res = 1;
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##type")) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s", gTypeBuf.c_str());
    ImGui::SetNextItemWidth(140);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputText("##t", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) {
      char* e = nullptr;
      const double x = std::strtod(buf, &e);
      if (e != buf && std::isfinite(x)) {
        *out = gl::clampSafe(static_cast<float>(x), s.lo, s.hi);
        res = 1;
        if (typedOut) *typedOut = true;
      }
      ImGui::CloseCurrentPopup();
    } else {
      gTypeBuf = buf;
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return res;
}

std::string fmtPct(float v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d %%", static_cast<int>(std::lround(v * 100)));
  return b;
}
std::string fmtMs(float v) {
  char b[24];
  if (v <= 0) return i18n::tr("auto");
  std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(v * 1000)));
  return b;
}
std::string fmtFade(float v) {
  char b[24];
  if (v <= 0) return i18n::tr("none");
  std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(v * 1000)));
  return b;
}
std::string fmtDb(float v) {
  char b[24];
  if (v <= -59.95f) return "-inf dB";
  std::snprintf(b, sizeof b, "%+.1f dB", static_cast<double>(v));
  return b;
}
std::string fmtSt(float v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f st", static_cast<double>(v));
  return b;
}
std::string fmtPitch(float v) { return noteName(v); }

// ---------------------------------------------------------------- chords ----
ed::ChordAt chordFn(App& a, const CanvasHost& h) {
  const Song& s = a.doc.song();
  if (!s.harmony.showsLane() || !h.tickOfSec) return {};
  const double sr = sampleRate(h);
  const Harmony* hm = &s.harmony;
  std::function<double(double)> tick = h.tickOfSec;
  return [hm, tick, sr](const sm::NoteEdit& n) {
    std::array<bool, 12> pcs{};
    const double mid = (ed::outStart(n) + ed::outEnd(n)) * 0.5 / sr;
    if (const HarmonyChord* c = harmony::chordAt(*hm, static_cast<Tick>(std::llround(tick(mid))))) pcs = harmony::pitchClasses(c->spell);
    return pcs;
  };
}

// ---------------------------------------------------------------- edits ----
bool apply(CanvasHost& h, const char* label, const std::function<bool(sm::Model&)>& fn, uint64_t merge = 0) {
  return h.edit && h.edit(label, fn, merge);
}

std::vector<std::string> targets(const View& v, const std::string& pressed) {
  if (!pressed.empty() && !inSel(v, pressed)) return {pressed};
  return v.sel;
}

void deleteNotes(CanvasHost& h, View& v, bool on) {
  if (v.sel.empty()) return;
  const std::vector<std::string> ids = v.sel;
  apply(h, on ? "restore notes" : "delete notes", [&](sm::Model& m) { return ed::setOn(m, ids, on) > 0; });
}

bool splitAt(App& a, CanvasHost& h, View& v, const std::string& id, double outSample) {
  const int ix = h.model.index(id);
  if (ix < 0) return false;
  const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(ix)];
  const double o0 = ed::outStart(n), o1 = ed::outEnd(n);
  if (o1 <= o0) return false;
  const double u = std::clamp((outSample - o0) / (o1 - o0), 0.0, 1.0);
  const int64_t s = n.t0 + static_cast<int64_t>(std::llround(u * static_cast<double>(n.t1 - n.t0)));
  const std::string nid = ed::mintId(h.model, localSite(a));
  const bool ok = apply(h, "split note", [&](sm::Model& m) { return ed::split(m, id, s, nid); });
  if (ok) v.sel = {id, nid};
  else a.notify(i18n::tr("Scribe: the note is too short to split there"), false);
  return ok;
}

bool joinNext(App& a, CanvasHost& h, View& v, const std::string& id) {
  const std::string nx = ed::nextNote(h.model, id);
  const bool ok = !nx.empty() && apply(h, "join notes", [&](sm::Model& m) { return ed::join(m, id, nx); });
  if (ok) v.sel = {id};
  else a.notify(i18n::tr("Scribe: there is no next note to join"), false);
  return ok;
}

bool pasteEditsTo(CanvasHost& h, const std::vector<std::string>& ids) {
  if (!gHaveEdits || ids.empty()) return false;
  const ed::EditSet e = gEdits;
  return apply(h, "paste edits", [&](sm::Model& m) { return ed::pasteEdits(m, ids, e) > 0; });
}

// The double-click: the notes right on the snap target (Off: the nearest semitone), one undo step.
bool centreNotes(App& a, CanvasHost& h, View& v, const std::vector<std::string>& ids) {
  if (ids.empty()) return false;
  const ed::Snap s = v.snap;
  const ed::ChordAt ch = chordFn(a, h);
  return apply(h, "centre notes", [&](sm::Model& m) { return ed::centre(m, ids, s, ch) > 0; });
}

// Source samples -> the nearest point of the song's grid `ticks` apart (null without a time map).
std::function<double(double)> gridFn(const CanvasHost& h, double ticks) {
  if (!h.tickOfSec || !h.secOfTick || ticks <= 0) return {};
  const double sr = sampleRate(h);
  std::function<double(double)> tick = h.tickOfSec, sec = h.secOfTick;
  return [tick, sec, sr, ticks](double s) { return sec(std::round(tick(s / sr) / ticks) * ticks) * sr; };
}

// ---- the Correct panel ----
double singerRef(const CanvasHost& h) {
  auto ana = lk::Service::get().analysis(h.owner);
  return ana ? sm::singerA4(*ana) : 0.0;
}

void correctPreview(App& a, CanvasHost& h, View& v) {
  CorrectPanel& c = v.cp;
  const auto startedAt = std::chrono::steady_clock::now();
  const sm::Model base = c.base;
  const std::vector<std::string> ids = c.ids;
  ed::CorrectOpts co;
  co.centre = c.centre, co.drift = c.drift, co.skipEdited = c.skipEdited;
  co.snap = c.target == 1 ? ed::Snap::Semitone : c.target == 2 ? ed::Snap::Chord : ed::Snap::Scale;
  const ed::ChordAt ch = chordFn(a, h);
  const std::function<double(double)> grid = gridFn(h, timeSnapTicks(c.grid, a.doc.song().ppq));
  auto ana = lk::Service::get().analysis(h.owner);
  const double ref = c.ref, strength = c.strength, even = c.even, cents = c.humCents, ms = c.humMs;
  const bool keepJoined = c.keepJoined;
  const uint64_t seed = c.seed;
  // From the notes as they were when the panel opened (only the fields the panel sets), so moving a
  // slider back undoes its part; one undo step for the whole time the panel is open.
  apply(h, "correct notes", [&](sm::Model& m) {
    for (const sm::NoteEdit& b : base.notes) {
      if (!ids.empty() && std::find(ids.begin(), ids.end(), b.id) == ids.end()) continue;
      const int j = m.index(b.id);
      if (j < 0) continue;
      sm::NoteEdit& n = m.notes[static_cast<size_t>(j)];
      n.pitch = b.pitch, n.drift = b.drift, n.o0 = b.o0, n.o1 = b.o1, n.gainDb = b.gainDb;
    }
    m.g.ref = base.g.ref;
    ed::setReference(m, ref);
    if (co.centre > 0 || co.drift > 0) ed::correct(m, ids, co, ch);
    if (strength > 0 && grid) ed::quantize(m, ids, grid, strength, keepJoined);
    if (even > 0 && ana) ed::evenLevels(m, ids, even, [&](const sm::NoteEdit& n) { return ed::noteLevelDb(*ana, n); });
    if (cents > 0 || ms > 0) ed::humanize(m, ids, cents, ms, seed);
    return true;
  }, c.merge);
  c.previewed = true;
  c.posAfter = a.doc.history().position();
  c.previewMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startedAt).count();
  c.dirty = false;
}

void correctOpen(App& a, CanvasHost& h, View& v) {
  CorrectPanel& c = v.cp;
  const int page = c.page;
  const float centre = c.centre, drift = c.drift, strength = c.strength, even = c.even;
  const int target = c.target, grid = c.grid;
  const bool skip = c.skipEdited, keep = c.keepJoined;
  c = CorrectPanel();
  // (the amounts are remembered between openings; humanize starts at none)
  c.page = page, c.centre = centre, c.drift = drift, c.strength = strength, c.even = even, c.target = target, c.grid = grid, c.skipEdited = skip,
  c.keepJoined = keep;
  if (v.snap == ed::Snap::Semitone) c.target = 1;
  else if (v.snap == ed::Snap::Chord) c.target = 2;
  c.open = true;
  c.ids = v.sel;
  c.base = h.model;
  c.ref = h.model.g.ref;
  c.pos0 = c.posAfter = a.doc.history().position();
  c.merge = gestureKey("correct", c.ids);
  c.seed = static_cast<uint64_t>(ImGui::GetFrameCount()) * 2654435761ull + 1;
  correctPreview(a, h, v);
}

void correctClose(App& a, View& v, bool keep) {
  CorrectPanel& c = v.cp;
  if (!c.open) return;
  c.open = false;
  // (the history may be at its cap, so the step is known by its label, not by the position)
  if (!keep && c.previewed && a.doc.history().undoLabel() == "correct notes")
    a.later([&a] { a.doc.undo(); });
  c.base = sm::Model();
}

// ---------------------------------------------------------------- the frame parts ----
// 0.8.0: the analysis line under the toolbar: Analyse as (Melody | Chords and parts, Beta), the chords hint after a
// melodic reading that sounds like chords; at the right the take's state, Bounce (a clip), Edited | Original and
// the note preview. One quiet row.
void drawAnalysis(App& a, CanvasHost& h, View& v, ImVec2 p0, float w) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p0.x + w, p0.y), P.line);
  const float y = p0.y + (kAnaH - kRow) * 0.5f;
  const float fs = ImGui::GetFontSize();
  const bool seeded = !h.model.notes.empty();
  const bool chordsNow = h.model.ana.mode == "polyphonic";
  v.anaRow = screenRect(p0, ImVec2(p0.x + w, p0.y + kAnaH));
  // right side first (from the right edge): preview, Edited | Original, Bounce, the take's state
  float xr = p0.x + w - kPad;
  xr -= kRow;
  const bool prevHit = iconAt(a, "##prev", "headphones", ImVec2(xr, y), kRow, v.preview, N_("Preview: a note plays when you click it and after you move it"), theme::role::kPlay); gsf::live::item("preview"); if (prevHit)
    v.preview = !v.preview;
  topHere(v, "preview");
  static const char* const ab[] = {N_("Edited"), N_("Original")};
  static const char* const abH[] = {N_("Plays the edited notes"), N_("Plays the original audio (the edits are kept)")};
  const float segW = std::max(72.f, std::ceil(std::max(textW(i18n::tr(ab[0])), textW(i18n::tr(ab[1]))) + 24));
  xr -= kGap + segW * 2 + 3;
  int idx = h.bypass ? 1 : 0;
  if (segmentedAt(a, "##ab", ab, abH, 2, &idx, ImVec2(xr, y), segW) && h.setBypass) h.setBypass(idx == 1);
  topRect(v, "edited", ImVec2(xr, y), ImVec2(xr + segW * 2 + 3, y + kRow));
  if (h.bounce) {
    const float bw = tb::buttonW(N_("Bounce"));
    xr -= kGap + bw;
    const bool can = h.status.takeReady && !h.bypass && h.status.edited;
    if (buttonAt(a, "bounce", N_("Bounce"), ImVec2(xr, y), bw, false,
                 N_("The clip plays the edited take as a new audio file; the original file stays in the project (undoable)"), false, can))
      h.bounce();
    topHere(v, "bounce");
  }
  std::string st;
  if (h.status.phase == lk::Phase::Rendering) st = i18n::tr("Rendering...");
  else if (h.status.phase == lk::Phase::Ready && h.status.edited && h.status.takeReady && !h.bypass) st = i18n::tr("Edited take ready");
  // left: Analyse as
  float x = p0.x + kPad;
  labelAt(ImVec2(x, y), i18n::tr("Analyse as"));
  topRect(v, "caption-analyse", ImVec2(x, y), ImVec2(x + textW(i18n::tr("Analyse as")), y + kRow));
  x += textW(i18n::tr("Analyse as")) + kGap * 2;
  static const char* const am[] = {N_("Melody"), N_("Chords and parts")};
  static const char* const amH[] = {N_("One line at a time: a voice, a lead, a bass line"),
                                    N_("Notes that sound together, each part on its own (Beta): chords, pads, a choir")};
  const float amW = std::ceil(std::max(textW(i18n::tr(am[0])), textW(i18n::tr(am[1]))) + 24);
  int mode = chordsNow ? 1 : 0;
  ImGui::BeginDisabled(h.owner.empty());
  if (segmentedAt(a, "##anamode", am, amH, 2, &mode, ImVec2(x, y), amW) && (mode == 1) != chordsNow) {
    if (h.status.edited) v.askMode = mode;  // the notes' edits go: ask first
    else v.analyseReq = mode;
  }
  ImGui::EndDisabled();
  topRect(v, "analyse", ImVec2(x, y), ImVec2(x + amW * 2 + 3, y + kRow));
  x += amW * 2 + 3 + kGap;
  {
    const float bw = ui::BetaBadge(dl, ImVec2(x, std::round(y + (kRow - 16) * 0.5f)), 16);
    topRect(v, "beta", ImVec2(x, std::round(y + (kRow - 16) * 0.5f)), ImVec2(x + bw, std::round(y + (kRow - 16) * 0.5f) + 16));
    x += bw + kGroup;
  }
  v.anaEnd = x;
  // Analyse as, with edits to lose: one question (the switch is one undo step all the same)
  if (v.askMode >= 0) ImGui::OpenPopup("##anaask");
  tb::menuUnder();
  if (ImGui::BeginPopup("##anaask")) {
    popupHere(v, "anaask");
    ImGui::TextUnformatted(v.askMode == 1 ? i18n::tr("Analyse as chords and parts?") : i18n::tr("Analyse as a melody?"));
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("The notes are found afresh: your note edits go (Undo brings them back)."));
    ImGui::Spacing();
    if (ui::PrimaryButton(i18n::tr("Analyse"), 96)) v.analyseReq = v.askMode, v.askMode = -1, ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    if (ui::TextButton(i18n::tr("Cancel"), false, 96)) v.askMode = -1, ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  } else {
    v.askMode = -1;
  }
  // the chords hint (a melodic reading that sounds like chords), every few frames as the service asks
  if (!chordsNow && seeded && !h.owner.empty() && h.source && ImGui::GetFrameCount() - v.hintFrame >= 15) {
    v.hint = lk::Service::get().chordHint(h.owner, h.source, h.model);
    v.hintFrame = ImGui::GetFrameCount();
  }
  const float stW = st.empty() ? 0.f : textW(st.c_str());
  const float roomR = xr - kGroup - (st.empty() ? 0.f : stW + kGroup);
  v.hintShown = false;
  if (!chordsNow && v.hint.applies && v.hint.show && !v.hintDismissed) {
    const char* lead = i18n::tr("This sounds like chords.");
    const char* ask = i18n::tr("Analyse as chords and parts?");
    const float lw = textW(lead), aw = textW(ask);
    if (x + lw + 6 + aw + 6 + kRow <= roomR) {
      const float ty = std::floor(y + (kRow - fs) * 0.5f);
      dl->AddText(ImVec2(x, ty), P.textDim, lead);
      const float ax = x + lw + 6;
      ImGui::SetCursorScreenPos(ImVec2(ax, y));
      const bool click = ImGui::InvisibleButton("##chordhint", ImVec2(aw, kRow));
      {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, ask, g.LastItemData.StatusFlags);
      }
      const bool hov = ImGui::IsItemHovered();
      const ImU32 link = hov ? theme::lit(P.hot) : P.hot;
      dl->AddText(ImVec2(ax, ty), link, ask);
      dl->AddLine(ImVec2(ax, ty + fs + 1), ImVec2(ax + aw, ty + fs + 1), theme::withAlpha(link, hov ? 0.9f : 0.5f));
      if (hov) ui::Hint(i18n::tr("Reads the sound again as chords and parts (one undo step)"));
      if (click) {
        if (h.status.edited) v.askMode = 1;
        else v.analyseReq = 1;
      }
      if (iconAt(a, "##hintx", "x", ImVec2(ax + aw + 6, y), kRow, false, N_("Not now (keeps the melody)"))) v.hintDismissed = true;
      v.hintShown = true;
      devsig::reach("scribe-hint:" + std::to_string(h.object));  // (dev: "waitfor scribe-hint:<channel or clip>")
      topRect(v, "hint", ImVec2(x, y), ImVec2(ax + aw + 6 + kRow, y + kRow));
      x = ax + aw + 6 + kRow + kGroup;
    }
  }
  if (!st.empty() && xr - kGroup - stW >= x) {
    dl->AddText(ImVec2(xr - kGroup - stW, std::floor(y + (kRow - fs) * 0.5f)), P.textDim, st.c_str());
    topRect(v, "state", ImVec2(xr - kGroup - stW, y), ImVec2(xr - kGroup, y + kRow));
  }
  v.anaRight = xr;
}

void keyMenu(CanvasHost& h) {
  // K-477 H5: or the song's key where the take starts (one key per take)
  if (ImGui::MenuItem(i18n::tr("From the song's key"), nullptr, h.model.g.fromSong))
    apply(h, h.model.g.fromSong ? "own key" : "key from the song", [](sm::Model& m) {
      m.g.fromSong = !m.g.fromSong;
      return true;
    });
  ImGui::Separator();
  for (int k = 0; k < 12; ++k)
    if (ImGui::MenuItem(kKeyNames[k], nullptr, h.model.g.key == k)) {
      const sm::Globals g = h.model.g;
      apply(h, "scale key", [&](sm::Model& m) {
        if (m.g.key == k) return false;
        ed::setScale(m, k, g.minor, g.mask);
        return true;
      });
    }
}
void scaleMenu(CanvasHost& h) {
  const auto& sc = ed::scales();
  for (size_t i = 0; i < sc.size(); ++i)
    if (ImGui::MenuItem(i18n::tr(sc[i].name), nullptr, h.model.g.mask == sc[i].mask)) {
      const int key = h.model.g.key;
      const ed::ScaleDef d = sc[i];
      apply(h, "scale", [&](sm::Model& m) {
        if (m.g.mask == d.mask && m.g.minor == d.minor) return false;
        ed::setScale(m, key, d.minor, d.mask);
        return true;
      });
    }
}

void detectKey(App& a, CanvasHost& h) {
  auto ana = lk::Service::get().analysis(h.owner);
  if (!ana) {
    a.notify(i18n::tr("Scribe: the notes are still being read"), false);
    return;
  }
  // the notes as edited: their target pitches, weighted by length
  std::vector<pitch::Note> ns;
  for (const sm::NoteEdit& n : h.model.notes) {
    if (!n.on || n.noise) continue;
    pitch::Note x;
    x.start = n.t0 + n.o0, x.end = n.t1 + n.o1;
    x.pitch = static_cast<float>(sm::targetCentre(h.model, n));
    x.levelDb = -20 + n.gainDb;
    ns.push_back(x);
  }
  pitch::KeyGuess best, second;
  pitch::detectKeyFromNotes(ns, sampleRate(h), best, second, pitch::estimateTuning(ns));
  const uint16_t mask = best.minor ? 0x5AD : 0xAB5;
  const bool changed = apply(h, "detect key", [&](sm::Model& m) {
    if (m.g.key == best.root && m.g.mask == mask) return false;
    ed::setScale(m, best.root, best.minor, mask);
    return true;
  });
  char b[96];
  std::snprintf(b, sizeof b, "%s %s %s", i18n::tr("Scribe: the key sounds like"), kKeyNames[best.root], best.minor ? i18n::tr("minor") : i18n::tr("major"));
  if (!changed) a.notify(b, false);
}

// 0.8.0: the toolbar: Key, Scale, Detect | Snap, Grid (the time snap), Correct... ; at the right undo / redo, View and
// Export MIDI. When the width runs short it lets go of, in turn, its captions (Key, Snap, Grid), the time snap (into
// the View menu), then Correct... (into the View menu): the row never runs under the right group.
void drawOptions(App& a, CanvasHost& h, View& v, ImVec2 p0, float w) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p0.x + w, p0.y), P.line);
  const float y = p0.y + (kHeaderH - kRow) * 0.5f;
  float x = p0.x + kPad;
  const bool seeded = !h.model.notes.empty();
  v.topItems.clear();
  v.toolRow = screenRect(p0, ImVec2(p0.x + w, p0.y + kHeaderH));
  // K-470 K1: a finished "Update the note engine" lands as one undo step
  if (v.engineUpdating) {
    pitch::scribe::EngineUpdate up;
    std::string err;
    const int r = lk::Service::get().pollEngineUpdate(h.owner, &up, &err);
    if (r != 0) v.engineUpdating = false;
    if (r < 0) a.notify(std::string(i18n::tr("Scribe: the note engine could not be updated: ")) + err, false);
    if (r > 0) {
      const size_t lost = up.unmapped.size();
      apply(h, "update the note engine", [&](sm::Model& m) {
        m = up.model;
        return true;
      });
      char b[160];
      if (lost)
      std::snprintf(b, sizeof b, "%s",
                    i18n::plural(static_cast<long>(lost), "Scribe: the note engine is updated; %d edited note found no note and was left out (Undo brings it back)",
                                 "Scribe: the note engine is updated; %d edited notes found no note and were left out (Undo brings them back)").c_str());
      else std::snprintf(b, sizeof b, "%s", i18n::tr("Scribe: the note engine is updated; every edit was carried over (Undo goes back)"));
      a.notify(b, false);
    }
  }
  // the right group, measured first: undo / redo, View, Export MIDI
  const bool undoesOpening = h.isClip && a.doc.history().undoLabel() == "edit notes";
  v.undoOn = a.doc.history().canUndo() && !undoesOpening;
  const float midiW = tb::buttonW(N_("Export MIDI...")), viewW = tb::buttonW(N_("View"));
  const float rightW = kRow * 2 + kGap + kGroup + viewW + kGap + midiW;
  const float rx = p0.x + w - kPad - rightW;
  // the left group's widths, and how far it folds
  const int si = ed::scaleIndex(h.model.g.scaleMask());
  const char* sname = h.model.g.fromSong ? N_("from the song") : si >= 0 ? ed::scales()[static_cast<size_t>(si)].name : N_("Custom");
  const float keyW = 56, scaleW = 136, detW = tb::buttonW(N_("Detect"));
  float snW = 0;
  for (const char* l : kSnapLabels) snW = std::max(snW, std::ceil(textW(i18n::tr(l)) + 20));
  const float tsW = 76, corrW = tb::buttonW(N_("Correct..."));
  const float capKey = textW(i18n::tr("Key")) + kGap * 2, capSnap = textW(i18n::tr("Snap")) + kGap * 2, capGrid = textW(i18n::tr("Grid")) + kGap * 2;
  auto need = [&](bool caps, bool time, bool corr) {
    return (caps ? capKey + capSnap : 0.f) + keyW + kGap + scaleW + kGap + detW + kGroup * 2 + 1 + snW * 4 + 3 +
           (time ? kGroup + (caps ? capGrid : 0.f) + tsW : 0.f) + (corr ? kGap + corrW : 0.f) + kGroup;
  };
  const float room = rx - x;
  const bool caps = need(true, true, true) <= room;
  const bool showTime = need(caps, true, true) <= room || need(caps, true, false) <= room;
  const bool showCorrect = need(caps, showTime, true) <= room;
  v.toolbarFolds = (caps ? 0 : 1) + (showTime ? 0 : 1) + (showCorrect ? 0 : 1);
  // key and scale (menus), Detect
  if (caps) {
    labelAt(ImVec2(x, y), i18n::tr("Key"));
    topRect(v, "caption-key", ImVec2(x, y), ImVec2(x + textW(i18n::tr("Key")), y + kRow));
    x += capKey;
  }
  const bool keyHit = tb::field(a, "##key", kKeyNames[h.model.g.scaleKey()], ImVec2(x, y), keyW,
      h.model.g.fromSong ? N_("The song's key where this take starts (a key change later in the take is not followed)") : N_("The scale's key (snapping and Correct to scale use it)"), true, false, seeded); gsf::live::item("scaleKey"); if (keyHit)
    ImGui::OpenPopup("##keym");
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##keym");
  ownerHere(v, "key");
  topHere(v, "key");
  menuUnder();
  if (ImGui::BeginPopup("##keym")) {
    popupHere(v, "key");
    keyMenu(h);
    ImGui::EndPopup();
  }
  x += keyW + kGap;
  const bool scaleHit = tb::field(a, "##scale", i18n::tr(sname), ImVec2(x, y), scaleW, N_("The scale the notes snap to"), true, false, seeded); gsf::live::item("scale"); if (scaleHit) ImGui::OpenPopup("##scalem");
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##scalem");
  ownerHere(v, "scale");
  topHere(v, "scale");
  menuUnder();
  if (ImGui::BeginPopup("##scalem")) {
    popupHere(v, "scale");
    scaleMenu(h);
    ImGui::EndPopup();
  }
  x += scaleW + kGap;
  if (buttonAt(a, "detect", N_("Detect"), ImVec2(x, y), detW, false, N_("Sets the key and scale from the notes as they are now"), false, seeded)) detectKey(a, h);
  topHere(v, "detect");
  x += detW + kGroup;
  tb::divider(ImVec2(x, y));
  x += 1 + kGroup;
  // snap
  if (caps) {
    labelAt(ImVec2(x, y), i18n::tr("Snap"));
    topRect(v, "caption-snap", ImVec2(x, y), ImVec2(x + textW(i18n::tr("Snap")), y + kRow));
    x += capSnap;
  }
  const bool chords = a.doc.song().harmony.showsLane();
  int sn = static_cast<int>(v.snap);
  if (segmentedAt(a, "##snap", kSnapLabels, kSnapHints, 4, &sn, ImVec2(x, y), snW, {true, true, true, chords})) v.snap = static_cast<ed::Snap>(sn);
  if (!chords && v.snap == ed::Snap::Chord) v.snap = ed::Snap::Scale;
  topRect(v, "snap", ImVec2(x, y), ImVec2(x + snW * 4 + 3, y + kRow));
  x += snW * 4 + 3;
  auto timeMenu = [&]() {
    for (int i = 0; i < TSCount; ++i)
      if (ImGui::MenuItem(i18n::tr(kTimeSnapLabels[i]), nullptr, v.timeSnap == i)) v.timeSnap = i;
  };
  const char* tsHint = N_("Grid: where Move in time and Stretch land: on the song's grid, or free (Off). Alt while dragging: free");
  if (showTime) {
    x += kGroup;
    if (caps) {
      labelAt(ImVec2(x, y), i18n::tr("Grid"));
      topRect(v, "caption-grid", ImVec2(x, y), ImVec2(x + textW(i18n::tr("Grid")), y + kRow));
      x += capGrid;
    }
    if (tb::field(a, "##timesnap", i18n::tr(kTimeSnapLabels[v.timeSnap]), ImVec2(x, y), tsW, tsHint, true, false, seeded, 0, "Grid")) ImGui::OpenPopup("##timesnapm");
    ownerHere(v, "timesnap");
    topHere(v, "timesnap");
    menuUnder();
    if (ImGui::BeginPopup("##timesnapm")) {
      popupHere(v, "timesnap");
      timeMenu();
      ImGui::EndPopup();
    }
    x += tsW;
  }
  const char* corrHint = v.sel.empty() ? N_("Tunes, tightens and evens out every note, with a preview: pitch, timing, level and a human touch")
                                       : N_("Tunes, tightens and evens out the selected notes, with a preview: pitch, timing, level and a human touch");
  if (showCorrect) {
    x += kGap;
    if (buttonAt(a, "correct", N_("Correct..."), ImVec2(x, y), corrW, v.cp.open, corrHint, false, seeded)) {
      if (v.cp.open) correctClose(a, v, false);
      else correctOpen(a, h, v);
    }
    topHere(v, "correct");
    x += corrW;
  }
  // the right group
  float xr = rx;
  const bool undoHit = iconAt(a, "##undo", "undo-2", ImVec2(xr, y), kRow, false, undoesOpening ? N_("No note edits to undo (the app's Undo would close these notes)") : N_("Undo (the project's history: note edits are steps in it)"), 0, v.undoOn); gsf::live::item("undo"); if (undoHit)
    a.later([&a] { a.doc.undo(); });
  topHere(v, "undo");
  xr += kRow + kGap;
  const bool redoHit = iconAt(a, "##redo", "redo-2", ImVec2(xr, y), kRow, false, N_("Redo (the project's history: note edits are steps in it)"), 0, a.doc.history().canRedo()); gsf::live::item("redo"); if (redoHit)
    a.later([&a] { a.doc.redo(); });
  topHere(v, "redo");
  xr += kRow + kGroup;
  const float vx = xr;
  if (buttonAt(a, "view", N_("View"), ImVec2(xr, y), viewW, false, N_("What the canvas shows"))) ImGui::OpenPopup("##viewm");
  ownerHere(v, "view");
  topHere(v, "view");
  menuUnder(true);
  if (ImGui::BeginPopup("##viewm")) {
    popupHere(v, "view");
    if (!showCorrect && ImGui::MenuItem(i18n::tr("Correct..."), nullptr, v.cp.open, seeded)) {
      if (v.cp.open) correctClose(a, v, false);
      else correctOpen(a, h, v);
    }
    if (!showTime) {
      if (ImGui::BeginMenu(i18n::tr("Grid"))) {
        timeMenu();
        ImGui::EndMenu();
      }
    }
    if (!showCorrect || !showTime) ImGui::Separator();
    ImGui::MenuItem(i18n::tr("Show deleted notes"), nullptr, &v.showDeleted);
    ImGui::MenuItem(i18n::tr("Original pitch"), nullptr, &v.showOrig);
    ImGui::MenuItem(i18n::tr("Waveform"), nullptr, &v.showWave);
    ImGui::MenuItem(i18n::tr("Consonants and breaths"), nullptr, &v.showSpans);
    ImGui::MenuItem(i18n::tr("Follow the song position"), nullptr, &v.follow);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Fit the notes"))) v.fitted = false;
    if (ImGui::MenuItem(i18n::tr("Zoom to the selection"), nullptr, false, !v.sel.empty())) v.zoomSel = true;
    if (pitch::scribe::engineOutdated(h.model)) {  // K-470 K1: notes found by an older engine (they keep sounding as they did)
      ImGui::Separator();
      if (ImGui::MenuItem(v.engineUpdating ? i18n::tr("Updating the note engine...") : i18n::tr("Update the note engine"), nullptr, false, !v.engineUpdating))
        v.engineUpdating = lk::Service::get().startEngineUpdate(h.owner, h.source, h.model);
      if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("These notes were found by an older note engine and sound as they did. Updating reads the sound again with the newest one and carries your edits over (one undo step)."));
    }
    ImGui::EndPopup();
  }
  xr += viewW + kGap;
  if (buttonAt(a, "midi", N_("Export MIDI..."), ImVec2(xr, y), midiW, false, N_("Saves the notes as a MIDI file, with or without the sung line as pitch bend"),
               false, seeded && h.exportMidi))
    ImGui::OpenPopup("##midim");
  ownerHere(v, "midi");
  topHere(v, "midi");
  menuUnder(true);
  if (ImGui::BeginPopup("##midim")) {
    popupHere(v, "midi");
    if (ImGui::MenuItem(i18n::tr("Notes only"))) h.exportMidi(false);
    if (ImGui::MenuItem(i18n::tr("Notes with pitch bend"))) h.exportMidi(true);
    if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("Each note also carries its sung line as edited (drift, vibrato, glides) as pitch bend"));
    ImGui::EndPopup();
  }
  v.toolbarEnd = x;  // (dev: the left group's end, and the right group's start)
  v.toolbarView = rx;
  (void)vx;
}

void drawTools(App& a, View& v, ImVec2 p0, float h) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, ImVec2(p0.x + kToolW, p0.y + h), tracker() ? P.surface800 : P.surface900);
  dl->AddLine(ImVec2(p0.x + kToolW - 0.5f, p0.y), ImVec2(p0.x + kToolW - 0.5f, p0.y + h), P.line);
  const float s = 30, x = p0.x + (kToolW - s) * 0.5f;
  float y = p0.y + kPad;
  for (int t = 0; t < TCount; ++t) {
    if (t == TSplit || t == TDrift) {  // groups: pitch and time | cut and join | sound
      dl->AddLine(ImVec2(x + 4, y + 1), ImVec2(x + s - 4, y + 1), P.line);
      y += kGroup - kGap;
    }
    if (y + s > p0.y + h) break;
    char id[24], lbl[64];
    std::snprintf(id, sizeof id, "##tool%d", t);
    std::snprintf(lbl, sizeof lbl, "%s tool", kTools[t].id);
    const std::string tip = std::string(i18n::tr(kTools[t].name)) + " (" + std::to_string((t + 1) % 10) + "): " + i18n::tr(kTools[t].desc);
    const bool toolHit = iconAt(a, id, kTools[t].svg, ImVec2(x, y), s, v.tool == t, nullptr, kTools[t].role, true, lbl); gsf::live::item(("tools/tool[#option:" + std::to_string(t) + "]").c_str()); if (toolHit) v.tool = t;
    if (ImGui::IsItemHovered()) {
      ui::Hint(tip);
      v.status = tip;
    }
    y += s + kGap;
  }
}

// The ruler: the song's bars (and the chord track when the song has one); a click moves the song position.
void drawRuler(App& a, CanvasHost& h, View& v, const Map& mp, ImVec2 r0, ImVec2 r1) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(r0, r1, tracker() ? P.surface800 : P.surface900);
  dl->AddLine(ImVec2(r0.x, r1.y - 0.5f), ImVec2(r1.x, r1.y - 0.5f), P.line);
  if (!h.tickOfSec || !h.secOfTick) return;
  const Song& s = a.doc.song();
  const double tA = h.tickOfSec(mp.sec(r0.x)), tB = h.tickOfSec(mp.sec(r1.x));
  const double bar = std::max<double>(1, static_cast<double>(s.barTicks())), beat = std::max<double>(1, static_cast<double>(s.beatTicks()));
  const double pxPerBar = (mp.x(h.secOfTick(tA + bar)) - mp.x(h.secOfTick(tA)));
  int every = 1;
  while (pxPerBar * every < 36 && every < 4096) every *= 2;
  const bool beats = pxPerBar / (bar / beat) > 10;
  ImDrawList* cdl = dl;
  cdl->PushClipRect(r0, r1, true);
  const double first = std::floor(std::max(0.0, tA) / bar) * bar;
  int guard = 0;
  for (double t = first; t <= tB && guard < 2000; t += beats ? beat : bar, ++guard) {
    const float x = std::round(mp.x(h.secOfTick(t))) + 0.5f;
    const double barNo = t / bar;
    const bool isBar = std::fabs(barNo - std::round(barNo)) < 1e-6;
    if (isBar && static_cast<long long>(std::llround(barNo)) % every == 0) {
      cdl->AddLine(ImVec2(x, r0.y + 6), ImVec2(x, r1.y), P.lineStrong);
      char b[24];
      std::snprintf(b, sizeof b, "%lld", static_cast<long long>(std::llround(barNo)) + 1);
      ImFont* f = a.fontMono ? a.fontMono : ImGui::GetFont();
      const float fs = ImGui::GetFontSize() * 0.82f;
      if (x + 3 + f->CalcTextSizeA(fs, FLT_MAX, 0, b).x <= r1.x)  // (cleanup-079: no number cut off at the right edge)
        cdl->AddText(f, fs, ImVec2(x + 3, r0.y + 3), P.textDim, b);
    } else if (!isBar) {
      cdl->AddLine(ImVec2(x, r1.y - 5), ImVec2(x, r1.y), P.line);
    }
  }
  // chords (the song's chord track)
  if (s.harmony.showsLane()) {
    for (const harmony::Span& sp : harmony::resolvedChords(s.harmony)) {
      if (static_cast<double>(sp.end) < tA || static_cast<double>(sp.start) > tB || !sp.chord) continue;
      const float x = mp.x(h.secOfTick(static_cast<double>(sp.start)));
      const std::string sym = sp.chord->symbol();
      cdl->AddText(a.fontRegular ? a.fontRegular : ImGui::GetFont(), ImGui::GetFontSize() * 0.8f, ImVec2(std::max(x, r0.x) + 3, r0.y + kRulerH * 0.5f), P.hot,
                   sym.c_str());
    }
  }
  cdl->PopClipRect();
  // a click (or drag) on the ruler moves the song position
  ImGui::SetCursorScreenPos(r0);
  ImGui::InvisibleButton("##ruler", ImVec2(std::max(1.f, r1.x - r0.x), r1.y - r0.y));
  audit::nextKind(align::kPad), audit::control(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), "ruler");  // (a surface to click along, not a button)
  gsf::live::item("ruler");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Ruler"));  // K-475 A8c: a click moves the song position
  if (ImGui::IsItemHovered()) v.status = i18n::tr("Click to move the song position here");
  if (ImGui::IsItemActive() && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
    const double t = h.tickOfSec(mp.sec(ImGui::GetIO().MousePos.x));
    a.engine.setPosition(static_cast<Tick>(std::max(0.0, std::round(t))));
  }
}

// The keys: a narrow piano (cleanup-079). A gutter at the left holds the scale's marks; the white keys take the
// full width with a line between neighbours, the black keys lie over them, shorter, from the outer edge; the C keys
// carry their names. Below 6 px a semitone the keys are plain rows (a piano that small would not read).
int drawKeys(App& a, CanvasHost& h, const Map& mp, ImVec2 k0, ImVec2 k1) {
  int labels = 0;
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(k0, k1, tracker() ? P.surface800 : P.surface900);
  dl->PushClipRect(k0, k1, true);
  const float px0 = k0.x + kKeysGutter, px1 = k1.x - 1;  // the piano
  const int lo = std::max(0, static_cast<int>(std::floor(mp.midi(k1.y) - gRefOff)) - 1), hi = std::min(127, static_cast<int>(std::ceil(mp.midi(k0.y) - gRefOff)) + 1);
  const bool piano = mp.row >= 6;
  // the shared narrow piano (packs/piano_keys.h): white keys the full width with opaque seams, black keys over them
  vkeys::draw(dl, px0, px1, lo, hi, piano, [&](double v) { return mp.rowY(v); },
              [&](int m) { return vkeys::isBlack(vkeys::pcOf(m)) ? P.keyBlack : P.keyWhite; }, vkeys::seamColour(P.keyWhite, P.keyBlack),
              tracker() ? 0.f : 1.5f);
  // the scale's marks (gutter) and the C names (on the C keys, past the black keys' ends)
  const ImU32 nameInk = theme::contrastText(P.keyWhite);
  for (int m = lo; m <= hi; ++m) {
    const int pc = m % 12;
    const float yc = mp.rowY(static_cast<double>(m));
    const bool inScale = (h.model.g.scaleMask() >> (((pc - h.model.g.scaleKey()) % 12 + 12) % 12)) & 1;
    if (inScale && mp.row >= 5) dl->AddCircleFilled(ImVec2(k0.x + kKeysGutter * 0.5f, yc), std::min(2.0f, mp.row * 0.18f), theme::withAlpha(P.hot, 0.9f));
    // C everywhere it fits; every white key's name at a comfortable row height (the black keys' names would sit on
    // the white keys' seams)
    if ((pc == 0 && mp.row >= 9) || (mp.row >= 14 && !vkeys::isBlack(pc))) {
      const std::string nm = ed::pitchName(m, false);
      const float fs = std::min(ImGui::GetFontSize() * 0.72f, mp.row * 0.95f);
      ImFont* f = a.fontMono ? a.fontMono : ImGui::GetFont();
      const float tw = f->CalcTextSizeA(fs, FLT_MAX, 0, nm.c_str()).x;
      if (yc - fs * 0.5f < k0.y || yc + fs * 0.5f > k1.y) continue;  // only a name that shows whole (never cut at the lane's ends)
      dl->AddText(f, fs, ImVec2(px1 - 2 - tw, yc - fs * 0.5f), pc == 0 ? nameInk : theme::withAlpha(nameInk, 0.62f), nm.c_str());
      ++labels;
    }
  }
  dl->PopClipRect();
  dl->AddLine(ImVec2(k1.x - 0.5f, k0.y), ImVec2(k1.x - 0.5f, k1.y), P.line);
  return labels;
}

// The edited pitch at a frame (MODEL.md 3.3, without the synthetic vibrato and the crossfades).
double editedAt(const sm::Model& m, const sm::NoteEdit& n, double F, double C) {
  if (C <= 0) C = F;
  const double P = sm::targetCentre(m, n);
  return F + (P - n.orig) + (n.drift * m.g.steady - 1.0) * (C - n.orig) + (n.vib - 1.0) * (F - C);
}

void dashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col) {
  const float d = 4;
  for (float x = a.x; x < b.x; x += d * 2) {
    dl->AddLine(ImVec2(x, a.y), ImVec2(std::min(x + d, b.x), a.y), col);
    dl->AddLine(ImVec2(x, b.y), ImVec2(std::min(x + d, b.x), b.y), col);
  }
  for (float y = a.y; y < b.y; y += d * 2) {
    dl->AddLine(ImVec2(a.x, y), ImVec2(a.x, std::min(y + d, b.y)), col);
    dl->AddLine(ImVec2(b.x, y), ImVec2(b.x, std::min(y + d, b.y)), col);
  }
}

struct PeerSel {
  ImU32 col;
  std::string name;
  std::set<std::string> ids;
};

// The sung note under a model note (the analysis note it overlaps most), for its confidence. Analyser 3 only: older
// analyses' confidence is a voicing mean, not a chance of being right, so their notes stay as they were drawn.
const pitch::Note* sungNote(const pitch::MelodicAnalysis* ana, const sm::NoteEdit& n) {
  if (!ana || ana->analyserVersion < 3 || ana->notes.empty()) return nullptr;
  auto it = std::lower_bound(ana->notes.begin(), ana->notes.end(), n.t0, [](const pitch::Note& a, int64_t t) { return a.end <= t; });
  const pitch::Note* best = nullptr;
  int64_t most = 0;
  for (; it != ana->notes.end() && it->start < n.t1; ++it) {
    const int64_t ov = std::min(it->end, n.t1) - std::max(it->start, n.t0);
    if (ov > most) most = ov, best = &*it;
  }
  return best;
}
const char* doubtText(uint8_t d) {
  switch (static_cast<pitch::NoteDoubt>(d)) {
    case pitch::NoteDoubt::TwoPitches: return N_("Unsure: two notes at once?");
    case pitch::NoteDoubt::Short: return N_("Unsure: very short");
    case pitch::NoteDoubt::Unsteady: return N_("Unsure: the pitch wavers");
    default: return N_("Unsure: breathy or weakly pitched");
  }
}

// Chords and parts: each voice of overlapping notes in its own colour (role colours, deepened by the light theme),
// voice 0 the lowest
constexpr uint32_t kVoiceCols[6] = {theme::role::kPaint, theme::role::kSnap, theme::role::kDraw, theme::role::kStamp, theme::role::kMute,
                                     theme::role::kWarp};
ImU32 voiceCol(int voice) { return theme::litRole(kVoiceCols[static_cast<size_t>(voice) % 6]); }

// A note's body: its colour, and how much of it covers the canvas (an uncertain reading is fainter)
ImU32 noteRest() {
  const auto& P = theme::pal();
  return theme::mix(P.surface600, P.text, P.dark ? 0.35f : 0.60f);  // (0.8.0: at least 3:1 against the canvas at rest, both themes)
}
float noteAlpha(bool unsure, bool hov) { return unsure ? (hov ? 0.60f : 0.45f) : (hov ? 1.00f : 0.85f); }
// A colour at `alpha` over the canvas against the canvas itself (WCAG ratio, 1 to 21)
float overCanvas(ImU32 col, float alpha) {
  const auto& P = theme::pal();
  auto lin = [](float c) { return c <= 0.03928f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
  auto lum = [&](float r, float g, float b) { return 0.2126f * lin(r) + 0.7152f * lin(g) + 0.0722f * lin(b); };
  const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(P.well), fg = ImGui::ColorConvertU32ToFloat4(col);
  const float r = fg.x * alpha + bg.x * (1 - alpha), g = fg.y * alpha + bg.y * (1 - alpha), b = fg.z * alpha + bg.z * (1 - alpha);
  const float l1 = lum(r, g, b), l2 = lum(bg.x, bg.y, bg.z);
  return (std::max(l1, l2) + 0.05f) / (std::min(l1, l2) + 0.05f);
}
// A note body's fill: its colour at `alpha`, moved toward black (light theme) or white (dark) as far as it takes to stand 3:1 against the
// canvas (a voice colour on the light canvas, an uncertain reading at its fainter alpha); cached per palette
ImU32 noteFill(ImU32 base, float alpha) {
  static std::map<std::pair<ImU32, int>, ImU32> cache;
  static uint64_t gen = ~0ull;
  if (gen != theme::generation()) cache.clear(), gen = theme::generation();
  const auto key = std::make_pair(base, static_cast<int>(alpha * 100));
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  ImU32 c = base;
  const ImU32 far = theme::contrastText(theme::pal().well);  // paper or ink, the far end from the canvas (the text colour is not far enough at 45 %)
  for (int k = 0; k < 40 && overCanvas(c, alpha) < 3.0f; ++k) c = theme::mix(c, far, 0.08f);
  return cache[key] = theme::withAlpha(c, alpha);
}
// (dev) a resting note's body against the canvas: grey, or a voice's colour
float noteContrast(bool unsure, int voice = -1) {
  const float al = noteAlpha(unsure, false);
  const ImU32 f = noteFill(voice >= 0 ? voiceCol(voice) : noteRest(), al);
  return overCanvas(theme::withAlpha(f, 1.f), al);
}

void drawNotes(App& a, CanvasHost& h, View& v, const Map& mp, const std::vector<PeerSel>& peers) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const sm::Model& m = h.model;
  std::shared_ptr<const pitch::MelodicAnalysis> ana = lk::Service::get().analysis(h.owner);
  const bool trk = tracker();
  const float rnd = trk ? 0.f : std::min(6.f, mp.row * 0.4f);
  const ImU32 rest = noteRest();
  const ImU32 hot = P.hot;
  const bool playing = a.engine.playing() && a.engine.mode() == PlayMode::Song && h.secOfTick;  // (0.8.0: song mode only, as Scribe plays)
  const double playSec = playing ? h.secOfTick(static_cast<double>(a.engine.position())) : 0.0;
  bool labelOn = false;
  ImVec2 labelAt(0, 0);
  v.drawn.clear();
  v.curveOut = 0;
  v.ghostDy = 0;
  v.cutX = -1;
  // in time order; with chords and parts the selected notes last (drawn over the notes they overlap)
  static std::vector<size_t> order;
  order.clear();
  bool poly = false;
  if (ana)
    for (const sm::NoteEdit& n : m.notes)
      if (pitch::scribe::voiceOf(*ana, n) >= 0) {
        poly = true;
        break;
      }
  for (int pass = 0; pass < (poly ? 2 : 1); ++pass)
    for (size_t i = 0; i < m.notes.size(); ++i)
      if (!poly || inSel(v, m.notes[i].id) == (pass == 1)) order.push_back(i);
  for (size_t oi : order) {
    const sm::NoteEdit& n = m.notes[oi];
    const int index = static_cast<int>(oi) + 1;
    if (!visibleNote(v, n)) continue;
    const NoteBox b = boxOf(mp, m, n);
    if (b.b.x < mp.c0.x - 2 || b.a.x > mp.c1.x + 2 || b.b.y < mp.c0.y - 40 || b.a.y > mp.c1.y + 40) continue;
    {
      const double tc = sm::targetCentre(m, n);
      v.drawn.push_back({n.id, ImVec4(b.a.x, b.a.y, b.b.x, b.b.y), noteName(tc), b.cy - mp.rowY(std::round(tc - gRefOff))});
    }
    const bool sel = inSel(v, n.id), hov = v.hover == n.id;
    const bool moved = std::fabs(n.pitch - n.orig) > 0.04f || n.o0 != 0 || n.o1 != 0;
    // the original (sung) place, faint and dashed, when the note moved
    if (v.showOrig && moved && n.on) {
      const float h2 = (b.b.y - b.a.y) * 0.5f, oy = mp.y(n.orig);
      dashedRect(dl, ImVec2(mp.xs(static_cast<double>(n.t0)), oy - h2), ImVec2(mp.xs(static_cast<double>(n.t1)), oy + h2),
                 theme::withAlpha(P.textFaint, sel || hov ? 0.7f : 0.4f));
    }
    // body
    if (!n.on) {
      dashedRect(dl, b.a, b.b, theme::withAlpha(sel ? hot : P.textFaint, 0.8f));
    } else {
      // an uncertain reading (analyser 3, under one half): a fainter body (the reason is in the status line on hover)
      const pitch::Note* sung = sungNote(ana.get(), n);
      const bool unsure = sung && sung->confidence < 0.5f && !moved;
      const int voice = poly ? pitch::scribe::voiceOf(*ana, n) : -1;
      const ImU32 fill = sel ? theme::withAlpha(hot, 0.30f) : noteFill(voice >= 0 ? voiceCol(voice) : rest, noteAlpha(unsure, hov));
      dl->AddRectFilled(b.a, b.b, fill, rnd);
      if (voice >= 0) dl->AddRect(b.a, b.b, P.dark ? P.surface950 : P.line, rnd, 0, 1.f);  // overlapping notes stay apart
      // how loud it is along its length: a faint band from the middle, wide where the note is loud
      if (ana && ana->hop > 0 && !ana->levelDb.empty() && b.b.x - b.a.x > 6 && b.b.y - b.a.y > 6) {
        const double srcLen = static_cast<double>(std::max<int64_t>(1, n.t1 - n.t0)), outLen = ed::outEnd(n) - ed::outStart(n);
        const float half = (b.b.y - b.a.y) * 0.5f - 1.5f;
        const ImU32 band = theme::withAlpha(sel ? hot : P.text, sel ? 0.30f : 0.14f);
        const float stepPx = 2;
        const int64_t lastFrame = static_cast<int64_t>(ana->levelDb.size()) - 1;
        for (float x = std::max(b.a.x, mp.c0.x); x < std::min(b.b.x, mp.c1.x); x += stepPx) {
          const double out = mp.sec(x) * mp.sr;
          const double src = static_cast<double>(n.t0) + (out - ed::outStart(n)) * srcLen / std::max(1.0, outLen);
          const int64_t fi = gl::clampSafe<int64_t>(static_cast<int64_t>(src) / ana->hop, 0, lastFrame);
          const float db = ana->levelDb[static_cast<size_t>(fi)] + n.gainDb;
          const float hh = std::clamp((db + 48.f) / 48.f, 0.f, 1.f) * half;
          if (hh >= 0.5f) dl->AddRectFilled(ImVec2(x, b.cy - hh), ImVec2(std::min(x + stepPx, b.b.x), b.cy + hh), band);
        }
      }
      if (playing) {
        const double ph = playSec * mp.sr;
        if (ph >= ed::outStart(n) && ph < ed::outEnd(n)) dl->AddRect(ImVec2(b.a.x - 1, b.a.y - 1), ImVec2(b.b.x + 1, b.b.y + 1), P.playhead, rnd + 1, 0, 2.f);
      }
      if (sel) dl->AddRect(b.a, b.b, hot, rnd, 0, 1.5f);
      else if (hov) dl->AddRect(b.a, b.b, theme::withAlpha(P.text, 0.5f), rnd);
      if (n.id == v.blocker) dl->AddRect(ImVec2(b.a.x - 1, b.a.y - 1), ImVec2(b.b.x + 1, b.b.y + 1), P.danger, rnd + 1, 0, 2.f);
    }
    // collaborators' selection
    for (const PeerSel& ps : peers)
      if (ps.ids.count(n.id)) dl->AddRect(ImVec2(b.a.x - 2.5f, b.a.y - 2.5f), ImVec2(b.b.x + 2.5f, b.b.y + 2.5f), ps.col, rnd + 2, 0, 1.5f);
    // curves: the sung pitch faint where it was, the edited one over the note
    if (ana && ana->hop > 0 && n.on) {
      const int64_t f0 = std::max<int64_t>(0, n.t0 / ana->hop), f1 = std::min<int64_t>(static_cast<int64_t>(ana->f0.size()), n.t1 / ana->hop + 1);
      const double srcLen = static_cast<double>(std::max<int64_t>(1, n.t1 - n.t0)), outLen = ed::outEnd(n) - ed::outStart(n);
      const double framesPerPx = 1.0 / std::max(1e-9, mp.pps * ana->hop / mp.sr);
      const int64_t step = std::max<int64_t>(1, static_cast<int64_t>(framesPerPx));
      static std::vector<ImVec2> orig, edit;  // (reused: no allocation per note per frame)
      orig.clear(), edit.clear();
      const ImU32 cEdit = sel ? theme::lit(hot) : theme::withAlpha(P.text, hov ? 0.85f : 0.55f);
      const ImU32 cOrig = theme::withAlpha(P.textFaint, sel || hov ? 0.6f : 0.3f);
      auto flush = [&](std::vector<ImVec2>& pts, ImU32 col, float th) {
        if (pts.size() >= 2) dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, th);
        pts.clear();
      };
      const double tcN = sm::targetCentre(m, n);
      double lastEp = 0;
      for (int64_t i = f0; i < f1; i += step) {
        const double F = ana->f0[static_cast<size_t>(i)];
        const double Cq = i < static_cast<int64_t>(ana->centre.size()) ? ana->centre[static_cast<size_t>(i)] : F;
        const double epq = F > 0 ? editedAt(m, n, F, Cq) : 0.0;
        // a frame an octave or more off its note, or a jump of over 5 semitones from the last one: a reading
        // error (octave slip, an unvoiced frame), not singing; the line breaks there instead of spiking
        if (F > 0 && (std::fabs(epq - tcN) > 12 || (!edit.empty() && std::fabs(epq - lastEp) > 5))) {
          flush(orig, cOrig, 1.f);
          flush(edit, cEdit, sel ? 1.6f : 1.1f);
          if (std::fabs(epq - tcN) > 12) continue;
        }
        lastEp = epq;
        if (F <= 0) {
          flush(orig, cOrig, 1.f);
          flush(edit, cEdit, sel ? 1.6f : 1.1f);
          continue;
        }
        const double C = i < static_cast<int64_t>(ana->centre.size()) ? ana->centre[static_cast<size_t>(i)] : F;
        const double s = static_cast<double>(i * ana->hop);
        if (v.showOrig && moved) orig.push_back(ImVec2(mp.xs(s), mp.y(F)));
        const double out = ed::outStart(n) + (s - static_cast<double>(n.t0)) * outLen / srcLen;
        const double ep = editedAt(m, n, F, C);
        if (std::fabs(ep - sm::targetCentre(m, n)) > 12) ++v.curveOut;
        edit.push_back(ImVec2(mp.xs(out), mp.y(ep)));
      }
      flush(orig, cOrig, 1.f);
      flush(edit, cEdit, sel ? 1.6f : 1.1f);
    }
    // detail on point or select: the name, and stretch handles with the stretch tool
    if (v.drag.kind == DPitch && n.id == v.drag.note && v.drag.freeShown) {
      // the pointer's own place, as an outline, while the body waits on its snap
      const float gy = b.cy + (mp.y(v.drag.freePitch) - mp.y(n.pitch));
      if (std::fabs(gy - b.cy) >= 1.f) {
        const float hh = (b.b.y - b.a.y) * 0.5f;
        dl->AddRect(ImVec2(b.a.x, gy - hh), ImVec2(b.b.x, gy + hh), theme::withAlpha(hot, 0.55f), rnd);
        v.ghostDy = gy - b.cy;
      }
    }
    if (v.tool == TSplit && v.drag.kind == DNone && v.handle.kind == HNone && n.id == v.hover && n.on) {
      // where a click cuts: a dashed line under the pointer
      const float cx = gl::clampSafe(ImGui::GetIO().MousePos.x, b.a.x + 1, b.b.x - 1);
      for (float y = b.a.y - 3; y < b.b.y + 3; y += 6) dl->AddLine(ImVec2(cx, y), ImVec2(cx, std::min(y + 3, b.b.y + 3)), hot, 1.5f);
      v.cutX = cx;
    }
    if (v.drag.kind != DNone && n.id == v.drag.note && !v.pitchLabel.empty()) {
      // while it is dragged: what the drag does (name and cents, the time moved, the amount), beside it (drawn
      // once every note is, so no note covers it)
      labelAt = ImVec2(b.b.x + 6, b.cy), labelOn = true;
    } else if ((sel || hov) && b.b.x - b.a.x > 30 && mp.row >= 10) {
      const std::string nm = noteName(sm::targetCentre(m, n), false);
      const float fs = ImGui::GetFontSize() * 0.78f;
      dl->AddText(a.fontMono ? a.fontMono : ImGui::GetFont(), fs, ImVec2(b.a.x + 3, b.a.y - fs - 1), sel ? hot : P.textDim, nm.c_str());
    }
    if (hov && v.tool == TTime && v.drag.kind == DNone && n.on) {
      // Move in time: the note's start and end marked where the pointer is
      const ImU32 ink = theme::withAlpha(hot, 0.9f);
      for (const float ex : {b.a.x, b.b.x}) dl->AddLine(ImVec2(ex, b.a.y - 4), ImVec2(ex, b.b.y + 4), ink, 1.5f);
      const float ay = b.a.y - 6, ax0 = b.a.x + 2, ax1 = b.b.x - 2;
      if (ax1 - ax0 > 14) {
        dl->AddLine(ImVec2(ax0, ay), ImVec2(ax1, ay), ink, 1.f);
        dl->AddTriangleFilled(ImVec2(ax0, ay), ImVec2(ax0 + 5, ay - 3), ImVec2(ax0 + 5, ay + 3), ink);
        dl->AddTriangleFilled(ImVec2(ax1, ay), ImVec2(ax1 - 5, ay - 3), ImVec2(ax1 - 5, ay + 3), ink);
      }
    }
    if ((sel || hov) && v.tool == TStretch && n.on) {
      dl->AddRectFilled(ImVec2(b.a.x - 2, b.a.y), ImVec2(b.a.x + 2, b.b.y), hot);
      dl->AddRectFilled(ImVec2(b.b.x - 2, b.a.y), ImVec2(b.b.x + 2, b.b.y), hot);
    }
    // the dev pointer target (labelled, for "atitem")
    if (b.b.x > mp.c0.x && b.a.x < mp.c1.x) {
      char lbl[48];
      std::snprintf(lbl, sizeof lbl, "scribe note %d", index);
      const ImVec2 cA(std::max(b.a.x, mp.c0.x), b.a.y), cB(std::min(b.b.x, mp.c1.x), b.b.y);
      ImGuiContext& g = *ImGui::GetCurrentContext();
      const ImGuiID id = ImGui::GetID(lbl);
      g.LastItemData.ID = id;
      g.LastItemData.Rect = ImRect(cA, cB);
      g.LastItemData.StatusFlags = 0;
      IMGUI_TEST_ENGINE_ITEM_INFO(id, lbl, 0);
    }
  }
  if (labelOn) {
    const float fs = ImGui::GetFontSize() * 0.86f;
    ImFont* f = a.fontMono ? a.fontMono : ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, v.pitchLabel.c_str());
    // beside the note, kept on the canvas (to its left when the right edge is near)
    ImVec2 t0(labelAt.x, labelAt.y - ts.y * 0.5f - 2);
    if (t0.x + ts.x + 8 > mp.c1.x - 2) t0.x = std::max(mp.c0.x + 2, mp.c1.x - 2 - ts.x - 8);
    t0.y = gl::clampSafe(t0.y, mp.c0.y + 2, mp.c1.y - ts.y - 6);
    dl->AddRectFilled(t0, ImVec2(t0.x + ts.x + 8, t0.y + ts.y + 4), theme::popupBg(P), trk ? 0.f : 3.f);
    dl->AddText(f, fs, ImVec2(t0.x + 4, t0.y + 2), hot, v.pitchLabel.c_str());
  }
}

void drawWave(CanvasHost& h, const Map& mp, ImVec2 w0, ImVec2 w1) {
  const Peaks* pk = peaksOf(h.source);
  if (!pk) return;
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float mid = (w0.y + w1.y) * 0.5f, half = (w1.y - w0.y) * 0.5f - 2;
  const ImU32 col = theme::withAlpha(P.textFaint, 0.45f);
  for (float x = w0.x; x < w1.x; x += 1.f) {
    const double s0 = mp.sec(x) * mp.sr, s1 = mp.sec(x + 1) * mp.sr;
    if (s1 < 0) continue;
    const int64_t b0 = std::max<int64_t>(0, static_cast<int64_t>(s0) / pk->block), b1 = static_cast<int64_t>(s1) / pk->block;
    if (b0 >= static_cast<int64_t>(pk->peak.size())) break;
    float mx = 0;
    for (int64_t b = b0; b <= std::min<int64_t>(b1, static_cast<int64_t>(pk->peak.size()) - 1); ++b) mx = std::max(mx, pk->peak[static_cast<size_t>(b)]);
    const float hh = std::max(0.5f, std::min(1.f, mx) * half);
    dl->AddLine(ImVec2(x + 0.5f, mid - hh), ImVec2(x + 0.5f, mid + hh), col);
  }
}

// The canvas background: rows (black keys darker, the scale's tones a shade lighter), the song's beats.
void drawGrid(App& a, CanvasHost& h, const Map& mp) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(mp.c0, mp.c1, P.well);
  const int lo = static_cast<int>(std::floor(mp.midi(mp.c1.y) - gRefOff)), hi = static_cast<int>(std::ceil(mp.midi(mp.c0.y) - gRefOff));
  for (int m = std::max(0, lo); m <= std::min(127, hi); ++m) {
    const int pc = m % 12;
    const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    const float yt = mp.rowY(m + 0.5), yb = mp.rowY(m - 0.5);
    if (black) dl->AddRectFilled(ImVec2(mp.c0.x, yt), ImVec2(mp.c1.x, yb), theme::withAlpha(P.surface950, P.dark ? 0.35f : 0.06f));
    if (pc == 0) dl->AddLine(ImVec2(mp.c0.x, std::round(yb) + 0.5f), ImVec2(mp.c1.x, std::round(yb) + 0.5f), P.gridBar);
  }
  if (!h.tickOfSec || !h.secOfTick) return;
  const Song& s = a.doc.song();
  const double tA = h.tickOfSec(mp.sec(mp.c0.x)), tB = h.tickOfSec(mp.sec(mp.c1.x));
  const double bar = std::max<double>(1, static_cast<double>(s.barTicks())), beat = std::max<double>(1, static_cast<double>(s.beatTicks()));
  const double pxPerBeat = mp.x(h.secOfTick(tA + beat)) - mp.x(h.secOfTick(tA));
  const double stepT = pxPerBeat >= 12 ? beat : bar;
  int guard = 0;
  for (double t = std::floor(std::max(0.0, tA) / stepT) * stepT; t <= tB && guard < 3000; t += stepT, ++guard) {
    const float x = std::round(mp.x(h.secOfTick(t))) + 0.5f;
    if (x < mp.c0.x || x > mp.c1.x) continue;
    const double bn = t / bar;
    const bool isBar = std::fabs(bn - std::round(bn)) < 1e-6;
    dl->AddLine(ImVec2(x, mp.c0.y), ImVec2(x, mp.c1.y), isBar ? P.gridBar : P.gridBeat);
  }
}


// How many visible notes (and of them, how many in `ids`) lie under a rectangle (dev readout).
void notesUnder(const CanvasHost& h, const View& v, const Map& mp, ImVec2 p, ImVec2 size, const std::vector<std::string>& ids, int& inIds, int& all) {
  inIds = all = 0;
  for (const sm::NoteEdit& n : h.model.notes) {
    if (!visibleNote(v, n)) continue;
    const NoteBox b = boxOf(mp, h.model, n);
    if (b.b.x < p.x || b.a.x > p.x + size.x || b.b.y < p.y || b.a.y > p.y + size.y) continue;
    if (b.b.x < mp.c0.x || b.a.x > mp.c1.x || b.b.y < mp.c0.y || b.a.y > mp.c1.y) continue;
    ++all;
    if (std::find(ids.begin(), ids.end(), n.id) != ids.end()) ++inIds;
  }
}



std::string fmtHz(float v) {
  char b[24];
  std::snprintf(b, sizeof b, "%.1f Hz", static_cast<double>(v));
  return b;
}
std::string fmtCt(float v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d ct", static_cast<int>(std::lround(v)));
  return b;
}
std::string fmtMsPlain(float v) {
  char b[24];
  std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(v)));
  return b;
}

// A switch on a panel row: the label at the control column (Tracker: a bevel button lit while on).
bool checkAt(App& a, const char* id, const char* label, ImVec2 p0, float w, bool* val, const char* hint) {
  if (tracker()) {
    const bool r = buttonAt(a, id, label, p0, w, *val, hint);
    if (r) *val = !*val;
    return r;
  }
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + (kRow - ImGui::GetFrameHeight()) * 0.5f));
  const bool r = ImGui::Checkbox(i18n::tr(label), val);
  if (hint && ImGui::IsItemHovered()) ui::Hint(i18n::tr(hint));
  ImGui::PopID();
  return r;
}

// The Correct panel (a child window docked at the canvas' top right while open). Every change previews
// at once; Apply keeps it (one undo step), Cancel (or Esc) takes it back.
// ---------------------------------------------------------------- the Inspector ----
// 0.8.0: the note editor and Correct, docked at the canvas' right (never over the notes): tabs Note | Correct, the
// note's header, its rows in sections that fold (their fold remembered), Reset and Delete pinned at the foot; with
// nothing selected a quiet summary of the take. It folds to a 36 px rail (remembered), its width drags (240 to 400).
constexpr float kInspEdgeW = 6;  // the grip of the Inspector's left edge: its own strip between the canvas and the Inspector
constexpr float kInspMin = 240, kInspMax = 400, kRailW = 40, kInspEnd = 8, kInspTabsH = 40, kInspHeadH = 60, kInspFootH = 56;
const char* const kSections[] = {"pitch", "sound", "fades", "breath"};
bool sectionOpen(App& a, const View& v, int k) {
  if (v.cardMore) return true;  // (dev "scribe more on": every section open)
  const std::string s = "," + a.settings.getString("scribe.inspectorOpen") + ",";
  return s.find(std::string(",") + kSections[k] + ",") != std::string::npos;
}
void setSectionOpen(App& a, int k, bool on) {
  std::string out;
  for (int i = 0; i < 4; ++i) {
    const std::string s = "," + a.settings.getString("scribe.inspectorOpen") + ",";
    const bool o = i == k ? on : s.find(std::string(",") + kSections[i] + ",") != std::string::npos;
    if (o) out += (out.empty() ? "" : ",") + std::string(kSections[i]);
  }
  a.settings.set("scribe.inspectorOpen", out);
}
// (dev) an Inspector control as shown: clipped to the part of it in view (rows scrolled out of the body are left out)
void inspItem(View& v, const char* name, ImVec2 a0, ImVec2 a1) {
  const ImRect clip = ImGui::GetCurrentWindow()->ClipRect;
  const ImVec2 c0(std::max(a0.x, clip.Min.x), std::max(a0.y, clip.Min.y)), c1(std::min(a1.x, clip.Max.x), std::min(a1.y, clip.Max.y));
  if (c1.x - c0.x < 2 || c1.y - c0.y < 2) return;
  v.inspItems.push_back({name, screenRect(c0, c1)});
}

// A section's header row: the chevron, its title and (folded) a one-line summary. True when clicked.
bool sectionHead(App& a, View& v, const char* id, const char* title, bool open, const std::string& summary, ImVec2 p, float w) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p);
  const bool click = ImGui::InvisibleButton(id, ImVec2(w, kRow));
  {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, i18n::tr(title), g.LastItemData.StatusFlags);
  }
  const bool hov = ImGui::IsItemHovered();
  icons::draw(dl, open ? "chevron-down" : "chevron-right", ImVec2(p.x + 8, p.y + kRow * 0.5f), 12, hov ? P.text : P.textDim);
  ImFont* bold = a.fontBold ? a.fontBold : ImGui::GetFont();
  const float fs = ImGui::GetFontSize();
  dl->AddText(bold, fs, ImVec2(p.x + 20, std::floor(p.y + (kRow - fs) * 0.5f)), P.text, i18n::tr(title));
  if (!open && !summary.empty()) {
    const float tw = bold->CalcTextSizeA(fs, 1e9f, 0, i18n::tr(title)).x;
    const float sx = p.x + 20 + tw + kGroup;
    dl->PushClipRect(ImVec2(sx, p.y), ImVec2(p.x + w, p.y + kRow), true);
    const float sw = textW(summary.c_str());
    dl->AddText(ImVec2(std::max(sx, p.x + w - sw), std::floor(p.y + (kRow - fs) * 0.5f)), P.textDim, summary.c_str());
    dl->PopClipRect();
  }
  inspItem(v, (std::string("head-") + (id + 2)).c_str(), p, ImVec2(p.x + w, p.y + kRow));
  return click;
}

void drawInspector(App& a, CanvasHost& h, View& v, const Map& mp, ImVec2 p0, ImVec2 p1, bool seeded) {
  const auto& P = theme::pal();
  const bool trk = tracker();
  v.inspItems.clear();
  v.inspMixed.clear();
  v.inspRect = ImVec4(p0.x, p0.y, p1.x, p1.y), v.inspFrame = ImGui::GetFrameCount();
  const float W = p1.x - p0.x, H = p1.y - p0.y;
  CorrectPanel& c = v.cp;
  if (c.open) {
    // an undo from anywhere (the Edit menu, the header, a key) while Correct is open takes the preview back: the
    // notes are as they were when it opened, and it closes without previewing again; another edit landed on top
    // while it was open (a collaborator, another window): what is previewed stays as its own step and it closes
    const size_t pos = a.doc.history().position();
    if (pos < c.posAfter || pos > c.posAfter || (c.previewed && pos != c.pos0 && a.doc.history().undoLabel() != "correct notes")) {
      c.open = false;
      c.base = sm::Model();
    }
  }
  // the width: its left edge drags (unfolded)
  if (!v.inspRail) {
    // (docked, it has its own strip left of the Inspector: under the canvas or the Inspector, neither half took the press)
    ImGui::SetCursorScreenPos(ImVec2(p0.x - kInspEdgeW, p0.y));
    ImGui::InvisibleButton("##inspedge", ImVec2(kInspEdgeW, H));
    {  // the dev "atitem" finds it by this name
      ImGuiContext& g = *ImGui::GetCurrentContext();
      IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, "scribe inspector edge", g.LastItemData.StatusFlags);
    }
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) ui::Hint(i18n::tr("Drag to make the Inspector wider or narrower"));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f) && ImGui::GetIO().MouseDelta.x != 0) {
      const double nw = std::clamp(a.settings.getNumber("scribe.inspectorWidth") - ImGui::GetIO().MouseDelta.x, double(kInspMin), double(kInspMax));
      a.settings.set("scribe.inspectorWidth", nw);
    }
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(trk ? P.surface800 : P.surface800));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##scinsp", ImVec2(W, H), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  // K-475 A8c: the panel's child window registers itself as an item (ImGui's test-engine hook in Begin): a named group
  if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetCurrentWindow()->ID, a11y::Role::Group, i18n::tr("Inspector"));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(p0.x + 0.5f, p0.y), ImVec2(p0.x + 0.5f, p1.y), trk ? P.lineStrong : P.line);
  if (trk) trackerview::bevelBox(dl, p0, p1, false);
  const float pad = 12, x = p0.x + pad, w = W - pad * 2;
  bool close = false, keep = false;
  // ---- the rail
  if (v.inspRail) {
    float y = p0.y + 8;
    const float cx = p0.x + (W - kRow) * 0.5f;
    if (iconAt(a, "##inspopen", "chevron-left", ImVec2(cx, y), kRow, false, N_("Show the Inspector (the note's settings and Correct)"))) {
      a.settings.set("scribe.inspectorFolded", false), v.inspForce = true;
    }
    inspItem(v, "unfold", ImVec2(cx, y), ImVec2(cx + kRow, y + kRow));
    y += kRow + kGroup;
    if (iconAt(a, "##inspnote", "sliders-vertical", ImVec2(cx, y), kRow, false, N_("The note's settings"))) {
      a.settings.set("scribe.inspectorFolded", false), v.inspForce = true;
      if (c.open) correctClose(a, v, false);
    }
    inspItem(v, "rail-note", ImVec2(cx, y), ImVec2(cx + kRow, y + kRow));
    y += kRow + kGap;
    if (iconAt(a, "##inspcorr", "magnet", ImVec2(cx, y), kRow, c.open, N_("Correct: tune, tighten and even out the notes"), 0, seeded)) {
      a.settings.set("scribe.inspectorFolded", false), v.inspForce = true;
      if (!c.open) correctOpen(a, h, v);
    }
    inspItem(v, "rail-correct", ImVec2(cx, y), ImVec2(cx + kRow, y + kRow));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return;
  }
  // ---- the tabs and the fold button
  {
    const float ty = p0.y + (kInspTabsH - kRow) * 0.5f;
    static const char* const tabs[] = {N_("Note"), N_("Correct")};
    static const char* const tabH[] = {N_("The selected note's settings"), N_("Tunes, tightens and evens out the notes, with a preview")};
    const float fx = p0.x + W - kInspEnd - kRow;  // under the window's own last button, as the rail's icons
    const float segW = std::floor((fx - 8 - x - 3) / 2);
    int tab = c.open ? 1 : 0;
    if (segmentedAt(a, "##insptab", tabs, tabH, 2, &tab, ImVec2(x, ty), segW, {true, seeded})) {
      if (tab == 1 && !c.open) correctOpen(a, h, v);
      else if (tab == 0 && c.open) correctClose(a, v, false);
    }
    inspItem(v, "tabs", ImVec2(x, ty), ImVec2(x + segW * 2 + 3, ty + kRow));
    if (iconAt(a, "##inspfold", "chevron-right", ImVec2(fx, ty), kRow, false, N_("Fold the Inspector to its rail (the canvas takes the room)"))) {
      a.settings.set("scribe.inspectorFolded", true), v.inspForce = false;
    }
    inspItem(v, "fold", ImVec2(fx, ty), ImVec2(fx + kRow, ty + kRow));
    dl->AddLine(ImVec2(p0.x, p0.y + kInspTabsH - 0.5f), ImVec2(p1.x, p0.y + kInspTabsH - 0.5f), P.line);
  }
  const float bodyTop = p0.y + kInspTabsH, footTop = p1.y - kInspFootH;
  if (c.open) {
    // ---- Correct
    ImGui::SetCursorScreenPos(ImVec2(p0.x, bodyTop));
    ImGui::BeginChild("##inspcorrbody", ImVec2(W, std::max(1.f, footTop - bodyTop)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    float y = ImGui::GetCursorScreenPos().y + 8;
    const float y0 = y;
    static const char* const pages[] = {N_("Pitch"), N_("Timing"), N_("Level"), N_("Humanize")};
    static const char* const pageHints[] = {N_("Tune the notes: their centres onto the snap, their slow wander steadier"),
                                            N_("Tighten the timing: note starts toward the song's grid"), N_("Even out how loud the notes are"),
                                            N_("Small random changes in pitch and time, for a natural or doubled take")};
    segmentedAt(a, "##cpage", pages, pageHints, 4, &c.page, ImVec2(x, y), (w - 3) / 4);
    inspItem(v, "pages", ImVec2(x, y), ImVec2(x + w, y + kRow));
    y += kRow + kGroup;
    auto slider = [&](const char* id, const char* label, float& val, float lo, float hi, float def, const char* hint, std::string (*fmt)(float)) {
      SliderSpec s{id, label, val, lo, hi, def, hint, fmt, false};
      float nv = val;
      if (sliderRow(a, s, ImVec2(x, y), w, &nv, nullptr) && nv != val) val = nv, c.dirty = true;
      inspItem(v, id, ImVec2(x, y), ImVec2(x + w, y + kRow));
      y += kRow + kGap;
    };
    auto segRow = [&](const char* id, const char* label, const char* const* labels, const char* const* hints, int n, int& idx, const std::vector<bool>& en) {
      labelAt(ImVec2(x, y), i18n::tr(label));
      // (the Inspector is narrow: when the segments would cut their words the row puts them under its label)
      float widest = 0;
      for (int q = 0; q < n; ++q) widest = std::max(widest, textW(i18n::tr(labels[q])));
      const float gaps = tracker() ? static_cast<float>(n - 1) : 3.f;
      const bool under = (w - kLabelW - gaps) / static_cast<float>(n) < widest + 16;
      if (under) y += kRow + kGap;
      const float sx = under ? x : x + kLabelW;
      const float segW = (x + w - sx - gaps) / static_cast<float>(n);
      if (segmentedAt(a, id, labels, hints, n, &idx, ImVec2(sx, y), segW, en)) c.dirty = true;
      inspItem(v, id + 2, ImVec2(sx, y), ImVec2(x + w, y + kRow));
      y += kRow + kGap;
    };
    auto check = [&](const char* id, const char* label, bool& val, const char* hint) {
      const bool fits = textW(i18n::tr(label)) + 32 <= w - kLabelW;
      if (checkAt(a, id, label, ImVec2(fits ? x + kLabelW : x, y), fits ? w - kLabelW : w, &val, hint)) c.dirty = true;
      inspItem(v, id + 2, ImVec2(fits ? x + kLabelW : x, y), ImVec2(x + w, y + kRow));
      y += kRow + kGap;
    };
    if (c.page == 0) {
      slider("centre", N_("Centre"), c.centre, 0, 1, 1, N_("How far each note's centre moves onto the snap (100 %: exactly)"), fmtPct);
      slider("drift", N_("Steady"), c.drift, 0, 1, 0, N_("How much of each note's slow wander around its centre is taken out (the vibrato stays)"), fmtPct);
      static const char* const tg[] = {N_("Scale"), N_("Semitone"), N_("Chord")};
      static const char* const tgH[] = {N_("Onto the scale's pitches"), N_("Onto the nearest semitone"), N_("Onto the tones of the song's chord at each note")};
      const bool chords = a.doc.song().harmony.showsLane();
      if (!chords && c.target == 2) c.target = 0, c.dirty = true;
      segRow("##ctarget", N_("Snap to"), tg, tgH, 3, c.target, {true, true, chords});
      const double singer = singerRef(h);
      char hint[192];
      if (singer > 0)
        std::snprintf(hint, sizeof hint, i18n::tr("The A4 the pitches snap to. The singer's own tuning is %.1f Hz (double-click to use it)"), singer);
      else
        std::snprintf(hint, sizeof hint, "%s", i18n::tr("The A4 the pitches snap to (double-click: 440 Hz)"));
      float ref = static_cast<float>(c.ref);
      const float before = ref;
      slider("tuning", N_("Tuning"), ref, 415, 465, static_cast<float>(singer > 0 ? singer : 440.0), hint, fmtHz);
      if (ref != before) c.ref = std::round(static_cast<double>(ref) * 10.0) / 10.0;
      // the singer's own tuning (detected), and a way back to it after a typed or dragged one
      {
        char sung[96];
        if (singer > 0) std::snprintf(sung, sizeof sung, i18n::tr("The singer's A4: %.1f Hz"), singer);
        else std::snprintf(sung, sizeof sung, "%s", i18n::tr("The singer's A4: still being read"));
        const float uw = std::max(84.f, textW(i18n::tr("Use it")) + 20);
        const float sw = textW(sung);
        const bool side = x + kLabelW + sw + kGap <= x + w - uw;  // (the button beside the text, or under it)
        labelAt(ImVec2(side ? x + kLabelW : x, y), sung);
        inspItem(v, "singer", ImVec2(side ? x + kLabelW : x, y), ImVec2((side ? x + kLabelW : x) + sw, y + kRow));
        if (!side) y += kRow + kGap;
        if (buttonAt(a, "##cuse", N_("Use it"), ImVec2(x + w - uw, y), uw, false, N_("Snap to the singer's own tuning"), false,
                     singer > 0 && std::fabs(singer - c.ref) > 0.05))
          c.ref = singer, c.dirty = true;
        inspItem(v, "useit", ImVec2(x + w - uw, y), ImVec2(x + w, y + kRow));
        y += kRow + kGap;
      }
      check("##cskip", N_("Leave notes I changed by hand"), c.skipEdited, N_("Notes whose pitch, drift, vibrato or timing you already changed stay as they are"));
    } else if (c.page == 1) {
      static const char* const gl[] = {N_("Beat"), N_("1/8"), N_("1/16"), N_("1/8 T")};
      static const char* const glH[] = {N_("Every beat"), N_("Every eighth note"), N_("Every sixteenth note"), N_("Every eighth-note triplet")};
      int gi = std::clamp(c.grid - TSBeat, 0, 3);
      segRow("##cgrid", N_("Grid"), gl, glH, 4, gi, {});
      c.grid = TSBeat + gi;
      slider("strength", N_("Strength"), c.strength, 0, 1, 0, N_("How far each note's start moves toward the grid (100 %: exactly)"), fmtPct);
      check("##cjoin", N_("Keep joined notes joined"), c.keepJoined, N_("A note that ran into the next one still does: its end follows that note's new start"));
      if (!h.tickOfSec) labelAt(ImVec2(x, y), i18n::tr("This editor has no song grid"));
    } else if (c.page == 2) {
      slider("even", N_("Even out"), c.even, 0, 1, 0, N_("How far each note's loudness moves toward the average of the notes"), fmtPct);
    } else {
      slider("humpitch", N_("Pitch"), c.humCents, 0, 50, 0, N_("The most a note's centre moves, up or down"), fmtCt);
      slider("humtime", N_("Timing"), c.humMs, 0, 50, 0, N_("The most a note moves earlier or later"), fmtMsPlain);
      const float agW = std::min(160.f, w - kLabelW);
      if (buttonAt(a, "##cagain", N_("Another variation"), ImVec2(x + kLabelW, y), agW, false, N_("New random changes with the same amounts"), false,
                   c.humCents > 0 || c.humMs > 0))
        ++c.seed, c.dirty = true;
      inspItem(v, "again", ImVec2(x + kLabelW, y), ImVec2(x + kLabelW + agW, y + kRow));
    }
    ImGui::SetCursorScreenPos(ImVec2(x, y0));
    ImGui::Dummy(ImVec2(w, y - y0 + 8));
    const bool focusedBody = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGui::EndChild();
    // the foot: what it changes, Cancel and Apply
    dl->AddLine(ImVec2(p0.x, footTop + 0.5f), ImVec2(p1.x, footTop + 0.5f), P.line);
    char scope[96];
    if (c.ids.empty()) std::snprintf(scope, sizeof scope, "%s", i18n::tr("Changes every note"));
    else std::snprintf(scope, sizeof scope, "%s", i18n::plural(static_cast<long>(c.ids.size()), "Changes the %d selected note", "Changes the %d selected notes").c_str());
    const float fy = footTop + 6;
    dl->PushClipRect(ImVec2(x, fy), ImVec2(x + w, fy + 18), true);
    dl->AddText(a.fontRegular ? a.fontRegular : ImGui::GetFont(), ImGui::GetFontSize() * 0.86f, ImVec2(x, fy + 1), P.textDim, scope);
    dl->PopClipRect();
    const float by = p1.y - 8 - kRow, bw = std::floor((w - kGap) / 2);
    if (buttonAt(a, "##ccancel", N_("Cancel"), ImVec2(x, by), bw, false, N_("The notes go back as they were (Esc)"))) close = true;
    inspItem(v, "cancel", ImVec2(x, by), ImVec2(x + bw, by + kRow));
    if (buttonAt(a, "##capply", N_("Apply"), ImVec2(x + bw + kGap, by), bw, false, N_("Keeps the changes (one undo step)"), true)) keep = true;
    inspItem(v, "apply", ImVec2(x + bw + kGap, by), ImVec2(x + bw * 2 + kGap, by + kRow));
    const bool focused = focusedBody || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    v.panelRect = ImVec4(p0.x, p0.y, W, H), v.panelFrame = ImGui::GetFrameCount();
    notesUnder(h, v, mp, p0, ImVec2(W, H), c.ids, v.panelCoversSel, v.panelCoversAll);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (!ImGui::GetIO().WantTextInput) {
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true, keys::claimEscape();
      if (focused && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) keep = true;
    }
    const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::GetTime() - c.previewAt < 1.0 / 15;
    if (c.dirty && !close && (!held || keep)) correctPreview(a, h, v), c.previewAt = ImGui::GetTime();
    if (keep) correctClose(a, v, true);
    else if (close) correctClose(a, v, false);
    return;
  }
  // ---- Note: nothing selected, a quiet summary of the take
  const int ix = v.sel.empty() ? -1 : h.model.index(v.sel.front());
  if (!seeded || ix < 0) {
    float y = bodyTop + 16;
    ImFont* bold = a.fontBold ? a.fontBold : ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    dl->PushClipRect(ImVec2(x, bodyTop), ImVec2(x + w, p1.y), true);
    dl->AddText(bold, fs, ImVec2(x, y), P.text, seeded ? i18n::tr("Select a note to edit it") : i18n::tr("No notes yet"));
    y += fs + 6;
    const char* how = seeded ? i18n::tr("Click a note, or drag a box around several. Its settings show here.")
                             : i18n::tr("Load audio and Scribe finds its notes.");
    dl->AddText(nullptr, 0, ImVec2(x, y), P.textDim, how, nullptr, w);
    y += ImGui::CalcTextSize(how, nullptr, false, w).y + 18;
    inspItem(v, "empty", ImVec2(x, bodyTop + 16), ImVec2(x + w, y));
    if (seeded) {
      int on = 0, changed = 0;
      float lo = 999, hi = -999;
      for (const sm::NoteEdit& n : h.model.notes) {
        if (n.noise || !n.on) continue;
        ++on;
        const float c0 = static_cast<float>(sm::targetCentre(h.model, n));
        lo = std::min(lo, c0), hi = std::max(hi, c0);
        if (std::fabs(n.pitch - n.orig) > 0.04f || n.o0 != 0 || n.o1 != 0 || n.drift != 1 || n.vib != 1 || n.gainDb != 0 || n.formant != 0) ++changed;
      }
      dl->AddText(bold, fs * 0.9f, ImVec2(x, y), P.textDim, i18n::tr("This take"));
      y += fs + 6;
      const int si = ed::scaleIndex(h.model.g.scaleMask());
      char keyS[64], range[64], len[32], nn[16], ch[16];
      std::snprintf(keyS, sizeof keyS, "%s %s", kKeyNames[h.model.g.scaleKey()], h.model.g.fromSong ? i18n::tr("from the song") : si >= 0 ? i18n::tr(ed::scales()[static_cast<size_t>(si)].name) : i18n::tr("custom scale"));
      std::snprintf(range, sizeof range, "%s %s %s", noteName(lo, false).c_str(), i18n::tr("to"), noteName(hi, false).c_str());
      const double secs = h.source && h.source->sampleRate > 0 ? static_cast<double>(h.source->frames()) / h.source->sampleRate : 0.0;
      std::snprintf(len, sizeof len, "%d:%04.1f", static_cast<int>(secs / 60), std::fmod(secs, 60.0));
      std::snprintf(nn, sizeof nn, "%d", on);
      std::snprintf(ch, sizeof ch, "%d", changed);
      const char* const labels[] = {C_("musical notes", "Notes"), N_("Key"), N_("Range"), N_("Length"), N_("Changed")};
      const char* const vals[] = {nn, keyS, on ? range : "-", len, ch};
      for (int k = 0; k < 5; ++k) {
        dl->AddText(ImVec2(x, y), P.textDim, i18n::tr(labels[k]));
        dl->AddText(ImVec2(x + 88, y), P.text, vals[k]);
        y += fs + 6;
      }
      inspItem(v, "summary", ImVec2(x, y - (fs + 6) * 6), ImVec2(x + w, y));
    }
    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return;
  }
  // ---- Note: the selected note (and the others selected with it)
  const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(ix)];
  const std::vector<std::string> ids = v.sel;
  {
    float y = bodyTop + 8;
    ImFont* big = a.fontLarge ? a.fontLarge : (a.fontBold ? a.fontBold : ImGui::GetFont());
    const float fs = ImGui::GetFontSize();
    const std::string pn = noteName(sm::targetCentre(h.model, n), false);
    dl->AddText(big, fs * 1.45f, ImVec2(x, y), n.on ? P.text : P.textFaint, pn.c_str());
    char l1[96], l2[128];
    if (v.sel.size() > 1) std::snprintf(l1, sizeof l1, "%s", i18n::plural(static_cast<long>(v.sel.size()), "%d note", "%d notes").c_str());
    else std::snprintf(l1, sizeof l1, "%s %d %s %d%s", i18n::tr("Note"), ix + 1, i18n::tr("of"), static_cast<int>(h.model.notes.size()), n.on ? "" : i18n::tr(", deleted"));
    if (v.sel.size() > 1) {
      std::string names;
      for (size_t k = 0; k < v.sel.size() && k < 6; ++k) {
        const int j = h.model.index(v.sel[k]);
        if (j >= 0) names += (names.empty() ? "" : ", ") + noteName(sm::targetCentre(h.model, h.model.notes[static_cast<size_t>(j)]), false);
      }
      std::snprintf(l2, sizeof l2, "%s", names.c_str());
    } else {
      std::snprintf(l2, sizeof l2, "%s %s, %.2f s", i18n::tr("Sung"), noteName(n.orig).c_str(), static_cast<double>(n.t1 - n.t0) / mp.sr);
    }
    const float tx = x + 52, bx = p0.x + W - pad - kRow * 3 - kGap * 2;
    dl->PushClipRect(ImVec2(tx, y), ImVec2(bx - kGap, y + kInspHeadH), true);
    dl->AddText(a.fontBold ? a.fontBold : ImGui::GetFont(), fs, ImVec2(tx, y + 1), P.text, l1);
    dl->AddText(a.fontRegular ? a.fontRegular : ImGui::GetFont(), fs * 0.86f, ImVec2(tx, y + fs + 4), P.textDim, l2);
    dl->PopClipRect();
    inspItem(v, "header", ImVec2(x, y), ImVec2(bx - kGap, y + fs * 2 + 6));
    // previous / next note (time order), play
    std::vector<std::pair<double, std::string>> order;
    for (const sm::NoteEdit& m : h.model.notes)
      if (visibleNote(v, m)) order.push_back({ed::outStart(m), m.id});
    std::sort(order.begin(), order.end());
    int at = -1;
    for (size_t k = 0; k < order.size(); ++k)
      if (order[k].second == n.id) at = static_cast<int>(k);
    if (iconAt(a, "##inspprev", "chevron-left", ImVec2(bx, y), kRow, false, N_("The note before"), 0, at > 0) && at > 0) v.sel = {order[static_cast<size_t>(at - 1)].second};
    inspItem(v, "prev", ImVec2(bx, y), ImVec2(bx + kRow, y + kRow));
    if (iconAt(a, "##inspnext", "chevron-right", ImVec2(bx + kRow + kGap, y), kRow, false, N_("The note after"), 0, at >= 0 && at + 1 < static_cast<int>(order.size())) &&
        at >= 0 && at + 1 < static_cast<int>(order.size()))
      v.sel = {order[static_cast<size_t>(at + 1)].second};
    inspItem(v, "next", ImVec2(bx + kRow + kGap, y), ImVec2(bx + kRow * 2 + kGap, y + kRow));
    if (iconAt(a, "##inspplay", "play-filled", ImVec2(bx + (kRow + kGap) * 2, y), kRow, false, N_("Plays this note as edited"), theme::role::kPlay, n.on))
      playNote(a, h, n.id);
    inspItem(v, "play", ImVec2(bx + (kRow + kGap) * 2, y), ImVec2(bx + kRow * 3 + kGap * 2, y + kRow));
  }
  // the rows, in sections that fold
  struct Row {
    SliderSpec s;
    ed::Field f;  // Count: the pitch
  };
  auto rangeOf = [](ed::Field f, float& lo, float& hi) { ed::fieldRange(f, lo, hi); };
  float goLo, goHi, fiLo, fiHi, foLo, foHi, csLo, csHi, brLo, brHi;
  rangeOf(ed::Field::GlideOut, goLo, goHi), rangeOf(ed::Field::FadeIn, fiLo, fiHi), rangeOf(ed::Field::FadeOut, foLo, foHi);
  rangeOf(ed::Field::Consonants, csLo, csHi), rangeOf(ed::Field::Breath, brLo, brHi);
  const Row rows[] = {
      {{"pitch", N_("Pitch"), n.pitch, std::max(0.f, n.orig - 12), std::min(127.f, n.orig + 12), n.orig, N_("The note's pitch (right-click: reset to the sung pitch)"), fmtPitch, false}, ed::Field::Count},
      {{"drift", N_("Drift"), n.drift, 0, 2, 1, N_("How much of the sung pitch drift is kept: 0 % holds the pitch steady, 200 % exaggerates it"), fmtPct, false}, ed::Field::Drift},
      {{"vibrato", N_("Vibrato"), n.vib, 0, 2, 1, N_("How much of the sung vibrato is kept: 0 % removes it, 200 % doubles it"), fmtPct, false}, ed::Field::Vibrato},
      {{"transition", N_("Transition"), n.glideIn, 0, 0.5f, 0, N_("How long the pitch takes to glide in from the note before (auto: as sung)"), fmtMs, false}, ed::Field::GlideIn},
      {{"level", N_("Level"), n.gainDb, -60, 12, 0, N_("The note's level"), fmtDb, false}, ed::Field::Level},
      {{"formant", N_("Formant"), n.formant, -12, 12, 0, N_("Moves the voice's colour (formants) up or down without changing the pitch"), fmtSt, true}, ed::Field::Formant},
      {{"transout", N_("Glide out"), n.glideOut, goLo, std::min(goHi, 0.5f), 0, N_("How long the pitch takes to glide into the note after (auto: as sung)"), fmtMs, false},
       ed::Field::GlideOut},
      {{"fadein", N_("Fade in"), n.fadeIn, fiLo, std::min(fiHi, 0.5f), 0, N_("The note rises from silence over this time"), fmtFade, false}, ed::Field::FadeIn},
      {{"fadeout", N_("Fade out"), n.fadeOut, foLo, std::min(foHi, 0.5f), 0, N_("The note falls to silence over this time"), fmtFade, false}, ed::Field::FadeOut},
      {{"consonants", N_("Consonants"), n.consDb, csLo, csHi, 0, N_("The level of the consonants that lead into this note (s, t, k and the like)"), fmtDb, false},
       ed::Field::Consonants},
      {{"breath", N_("Breath"), n.breathDb, brLo, brHi, 0, N_("The level of the breath before this note"), fmtDb, false}, ed::Field::Breath},
  };
  auto valueOf = [](const sm::NoteEdit& m, int k) {
    const float f[] = {m.pitch, m.drift, m.vib, m.glideIn, m.gainDb, m.formant, m.glideOut, m.fadeIn, m.fadeOut, m.consDb, m.breathDb};
    return f[k];
  };
  bool mixed[11] = {};
  for (int k = 0; k < 11; ++k)
    for (const std::string& id : v.sel) {
      const int j = h.model.index(id);
      if (j >= 0 && std::fabs(valueOf(h.model.notes[static_cast<size_t>(j)], k) - valueOf(n, k)) > 1e-4f) mixed[k] = true;
    }
  static const char* const mixedNames[] = {"pitch", "drift", "vibrato", "transition", "level", "formant", "transout", "fadein", "fadeout", "consonants", "breath"};
  for (int k = 0; k < 11; ++k)
    if (mixed[k]) v.inspMixed += (v.inspMixed.empty() ? "" : ",") + std::string(mixedNames[k]);
  const float headBottom = bodyTop + kInspHeadH;
  dl->AddLine(ImVec2(p0.x, headBottom - 0.5f), ImVec2(p1.x, headBottom - 0.5f), P.line);
  ImGui::SetCursorScreenPos(ImVec2(p0.x, headBottom));
  ImGui::BeginChild("##inspbody", ImVec2(W, std::max(1.f, footTop - headBottom)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  {
    static const int secRows[4][5] = {{0, 1, 2, 3, 6}, {4, 5, -1, -1, -1}, {7, 8, -1, -1, -1}, {9, 10, -1, -1, -1}};
    static const char* const secIds[4] = {"##secpitch", "##secsound", "##secfades", "##secbreath"};
    static const char* const secTitles[4] = {N_("Pitch"), N_("Sound"), N_("Fades"), N_("Consonants and breath")};
    const float y0 = ImGui::GetCursorScreenPos().y + 6;
    float y = y0;
    for (int sct = 0; sct < 4; ++sct) {
      const bool open = sectionOpen(a, v, sct);
      std::string summary;
      if (sct == 2) summary = std::string(i18n::tr("in")) + " " + fmtFade(n.fadeIn) + "  " + i18n::tr("out") + " " + fmtFade(n.fadeOut);
      if (sct == 3) summary = fmtDb(n.consDb) + "  " + fmtDb(n.breathDb);
      if (sct == 0) summary = fmtPitch(n.pitch);
      if (sct == 1) summary = fmtDb(n.gainDb);
      if (sectionHead(a, v, secIds[sct], secTitles[sct], open, summary, ImVec2(x, y), w)) setSectionOpen(a, sct, !open);
      y += kRow + kGap;
      if (open) {
        for (int q = 0; q < 5; ++q) {
          const int k = secRows[sct][q];
          if (k < 0) continue;
          Row rr = rows[k];
          rr.s.mixed = mixed[k];
          const Row& r = rr;
          const ImVec2 rp(x, y);
    float nv = r.s.v;
          bool typed = false;
          const int res = sliderRow(a, r.s, rp, w, &nv, &typed);
          if (res) {
            static std::string lastId;
            static uint64_t key = 0;
            const bool fresh = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || typed || res == 2 || lastId != r.s.id || !ImGui::IsMouseDown(ImGuiMouseButton_Left);
            if (fresh) key = gestureKey(r.s.id, ids), lastId = r.s.id;
            const uint64_t merge = (typed || res == 2 || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) ? 0 : key;
            if (r.f == ed::Field::Count) {
              // the pitch: every selected note moves by the same amount as this one
              const double d = static_cast<double>(nv) - n.pitch;
              apply(h, "note pitch", [&](sm::Model& m) {
                int k = 0;
                for (const std::string& id : ids) {
                  const int j = m.index(id);
                  if (j < 0) continue;
                  k += ed::setPitch(m, {id}, m.notes[static_cast<size_t>(j)].pitch + d);
                }
                return k > 0;
              }, merge);
            } else {
              const ed::Field f = r.f;
              apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, ids, f, nv) > 0; }, merge);
            }
          }

          inspItem(v, mixedNames[k], rp, ImVec2(x + w, y + kRow));
          y += kRow + kGap;
        }
      }
      y += kGap;
    }
    ImGui::SetCursorScreenPos(ImVec2(x, y0));
    ImGui::Dummy(ImVec2(w, y - y0 + 4));
  }
  ImGui::EndChild();
  // the foot: Reset (aspects), Delete / Restore, the keys
  {
    dl->AddLine(ImVec2(p0.x, footTop + 0.5f), ImVec2(p1.x, footTop + 0.5f), P.line);
    const float fy = footTop + 8, bw = std::floor((w - kGap) / 2);
    if (buttonAt(a, "##inspreset", N_("Reset..."), ImVec2(x, fy), bw, false, N_("Undoes the changes to the selected notes: their pitch, timing, level, formant or all (R)")))
      ImGui::OpenPopup("##inspresetm");
    inspItem(v, "reset", ImVec2(x, fy), ImVec2(x + bw, fy + kRow));
    menuUnder();
    if (ImGui::BeginPopup("##inspresetm")) {
      popupHere(v, "reset");
      static const char* const names[] = {N_("Pitch"), N_("Timing"), N_("Level"), N_("Formant"), N_("Everything")};
      static const char* const labels[] = {"reset pitch", "reset timing", "reset level", "reset formant", "reset notes"};
      for (int k = 0; k < static_cast<int>(ed::Aspect::Count); ++k)
        if (ImGui::MenuItem(i18n::tr(names[k]), k == static_cast<int>(ed::Aspect::All) ? "R" : nullptr)) {
          const ed::Aspect asp = static_cast<ed::Aspect>(k);
          apply(h, labels[k], [&](sm::Model& m) { return ed::resetAspect(m, ids, asp) > 0; });
        }
      ImGui::EndPopup();
    }
    const float dx = x + bw + kGap;
    if (n.on) {
      if (buttonAt(a, "delete", N_("Delete note"), ImVec2(dx, fy), bw, false, N_("Silences the selected notes; Show deleted brings them back (Delete)")))
        deleteNotes(h, v, false);
    } else if (buttonAt(a, "restore", N_("Restore note"), ImVec2(dx, fy), bw, false, N_("The deleted note sounds again"), true)) {
      deleteNotes(h, v, true);
    }
    inspItem(v, "delete", ImVec2(dx, fy), ImVec2(dx + bw, fy + kRow));
    const float hy = fy + kRow + 4;
    const char* hint = i18n::tr("S split, J join, R reset, Delete");
    ImFont* f = a.fontRegular ? a.fontRegular : ImGui::GetFont();
    dl->PushClipRect(ImVec2(x, hy), ImVec2(x + w, p1.y - 2), true);
    dl->AddText(f, ImGui::GetFontSize() * 0.8f, ImVec2(x, hy), P.textFaint, hint);
    dl->PopClipRect();
  }
  v.cardRect = ImVec4(p0.x, p0.y, W, H), v.cardFrame = ImGui::GetFrameCount();
  notesUnder(h, v, mp, p0, ImVec2(W, H), v.sel, v.cardCoversSel, v.cardCoversAll);
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

void noteMenu(App& a, CanvasHost& h, View& v) {
  if (!ImGui::BeginPopup("##scribenote")) return;
  const int ix = h.model.index(v.menuNote);
  if (ix < 0) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const sm::NoteEdit n = h.model.notes[static_cast<size_t>(ix)];
  ImGui::TextDisabled("%s %d  %s", i18n::tr("Note"), ix + 1, noteName(sm::targetCentre(h.model, n)).c_str());
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Play note"), nullptr, false, n.on)) playNote(a, h, n.id);
  if (n.on) {
    if (ImGui::MenuItem(i18n::tr("Delete note"), "Del")) deleteNotes(h, v, false);
  } else if (ImGui::MenuItem(i18n::tr("Restore note"))) {
    deleteNotes(h, v, true);
  }
  const std::vector<std::string> ids = v.sel.empty() ? std::vector<std::string>{n.id} : v.sel;
  if (ImGui::BeginMenu(i18n::tr("Reset"))) {
    static const char* const names[] = {N_("Pitch"), N_("Timing"), N_("Level"), N_("Formant"), N_("Everything")};
    static const char* const labels[] = {"reset pitch", "reset timing", "reset level", "reset formant", "reset notes"};
    for (int k = 0; k < static_cast<int>(ed::Aspect::Count); ++k)
      if (ImGui::MenuItem(i18n::tr(names[k]), k == static_cast<int>(ed::Aspect::All) ? "R" : nullptr)) {
        const ed::Aspect asp = static_cast<ed::Aspect>(k);
        apply(h, labels[k], [&](sm::Model& m) { return ed::resetAspect(m, ids, asp) > 0; });
      }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Centre on the snap"), i18n::tr("Double-click"))) centreNotes(a, h, v, ids);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Split here"), "S")) splitAt(a, h, v, n.id, v.menuSec * sampleRate(h));
  if (ImGui::MenuItem(i18n::tr("Join with the next note"), "J", false, !ed::nextNote(h.model, n.id).empty())) joinNext(a, h, v, n.id);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Copy edits"), keys::shownText("Ctrl+C"))) gEdits = ed::copyEdits(n), gHaveEdits = true;
  if (ImGui::MenuItem(i18n::tr("Paste edits"), keys::shownText("Ctrl+V"), false, gHaveEdits)) pasteEditsTo(h, ids);
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Select"))) {
    if (ImGui::MenuItem(i18n::tr("Notes on the same pitch"))) v.sel = ed::samePitch(h.model, n.id);
    if (ImGui::MenuItem(i18n::tr("This note and every one after it"))) v.sel = ed::notesAfter(h.model, n.id);
    if (ImGui::MenuItem(i18n::tr("This note and every one before it"))) v.sel = ed::notesBefore(h.model, n.id);
    if (ImGui::MenuItem(i18n::tr("Notes more than 20 cents off the snap")))
      v.sel = ed::offPitch(h.model, 20, v.snap == ed::Snap::Off ? ed::Snap::Semitone : v.snap, chordFn(a, h));
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Every note"), keys::shownText("Ctrl+A"))) v.sel = ed::existing(h.model, {});
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Correct..."))) correctOpen(a, h, v);
  ImGui::EndPopup();
}

// ---------------------------------------------------------------- interaction ----
std::string hitNote(const View& v, const Map& mp, const sm::Model& m, ImVec2 p, int* edge) {
  // the selected notes first (they are on top), then the rest from the last drawn
  for (int pass = 0; pass < 2; ++pass)
    for (auto it = m.notes.rbegin(); it != m.notes.rend(); ++it) {
      if (!visibleNote(v, *it) || (pass == 0) != inSel(v, it->id)) continue;
      const NoteBox b = boxOf(mp, m, *it);
      const float slop = 3;
      if (p.x >= b.a.x - slop && p.x <= b.b.x + slop && p.y >= b.a.y - slop && p.y <= b.b.y + slop) {
        if (edge) *edge = (p.x - b.a.x) < (b.b.x - p.x) ? 0 : 1;
        return it->id;
      }
    }
  return {};
}

// The wave lane's consonant and breath spans with the note each belongs to (as the renderer reads them).
bool spansShown(const View& v) { return v.showWave && (v.showSpans || v.tool == TBreath); }

// What the pointer would grab besides a note body, for the current tool: the glide diamond between two
// joined notes (Select), the border between them (Split), a fade corner (Level), a span (Consonants and
// breaths). Detail on point: nothing of it is drawn at rest.
Handle findHandle(const View& v, const Map& mp, const CanvasHost& h, ImVec2 p) {
  Handle r;
  const sm::Model& m = h.model;
  if (p.x < mp.c0.x || p.x > mp.c1.x || p.y < mp.c0.y || p.y > mp.c1.y) return r;
  if (v.tool == TSelect || v.tool == TSplit) {
    float best = v.tool == TSelect ? 7.f : 5.f;
    for (size_t i = 0; i < m.notes.size(); ++i) {
      const sm::NoteEdit& A = m.notes[i];
      if (!A.on || A.noise) continue;
      const float bx = mp.xs(ed::outEnd(A));
      if (std::fabs(p.x - bx) > best) continue;
      const int jb = m.index(ed::nextNote(m, A.id));
      if (jb < 0) continue;
      const sm::NoteEdit& B = m.notes[static_cast<size_t>(jb)];
      if (!B.on || B.noise || B.t0 != A.t1) continue;
      const NoteBox ba = boxOf(mp, m, A), bb = boxOf(mp, m, B);
      if (v.tool == TSelect) {
        const ImVec2 c(bx, (ba.cy + bb.cy) * 0.5f);
        const float d = std::max(std::fabs(p.x - c.x), std::fabs(p.y - c.y));
        if (d <= best) best = d, r.kind = HTransition, r.a = A.id, r.b = B.id, r.at = c;
      } else {
        const float y0 = std::min(ba.a.y, bb.a.y) - 2, y1 = std::max(ba.b.y, bb.b.y) + 2;
        if (p.y >= y0 && p.y <= y1) best = std::fabs(p.x - bx), r.kind = HBorder, r.a = A.id, r.b = B.id, r.at = ImVec2(bx, (y0 + y1) * 0.5f);
      }
    }
    return r;
  }
  if (v.tool == TLevel) {
    for (const sm::NoteEdit& n : m.notes) {
      if (!n.on || n.noise || (v.hover != n.id && !inSel(v, n.id))) continue;
      const NoteBox b = boxOf(mp, m, n);
      const ImVec2 fi(std::min(b.b.x, b.a.x + static_cast<float>(n.fadeIn * mp.pps)), b.a.y), fo(std::max(b.a.x, b.b.x - static_cast<float>(n.fadeOut * mp.pps)), b.a.y);
      if (std::fabs(p.x - fi.x) <= 5 && std::fabs(p.y - fi.y) <= 5) return Handle{HFadeIn, n.id, {}, fi, -1};
      if (std::fabs(p.x - fo.x) <= 5 && std::fabs(p.y - fo.y) <= 5) return Handle{HFadeOut, n.id, {}, fo, -1};
    }
    return r;
  }
  if (spansShown(v) && p.y >= mp.c1.y - kWaveH) {
    auto ana = lk::Service::get().analysis(h.owner);
    if (!ana) return r;
    const double s = mp.sec(p.x) * mp.sr;
    for (size_t i = 0; i < ana->consonants.size(); ++i) {
      const pitch::ConsonantSpan& cs = ana->consonants[i];
      if (s < static_cast<double>(cs.start) || s > static_cast<double>(cs.end)) continue;
      const std::string owner = ed::spanOwner(m, cs);
      if (owner.empty()) continue;
      r.kind = HSpan, r.a = owner, r.span = static_cast<int>(i), r.at = p;
      return r;
    }
  }
  return r;
}

void drawHandles(const CanvasHost& h, const View& v, const Map& mp) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const sm::Model& m = h.model;
  Handle hd = v.handle;
  if (v.drag.kind == DTransition) hd = Handle{HTransition, v.drag.note, v.drag.next, {}, -1};
  else if (v.drag.kind == DBorder) hd = Handle{HBorder, v.drag.note, v.drag.next, {}, -1};
  else if (v.drag.kind == DFade) hd = Handle{v.drag.edge ? HFadeOut : HFadeIn, v.drag.note, {}, {}, -1};
  // the glide between joined notes: a small diamond, only where the pointer is
  if (hd.kind == HTransition) {
    const int ia = m.index(hd.a), ib = m.index(hd.b);
    if (ia >= 0 && ib >= 0) {
      const sm::NoteEdit& A = m.notes[static_cast<size_t>(ia)];
      const sm::NoteEdit& B = m.notes[static_cast<size_t>(ib)];
      const NoteBox ba = boxOf(mp, m, A), bb = boxOf(mp, m, B);
      const float bx = mp.xs(ed::outEnd(A)), cy = (ba.cy + bb.cy) * 0.5f;
      const float g = std::max(A.glideOut, B.glideIn);
      if (g > 0) {
        const float half = static_cast<float>(g * mp.pps * 0.5);
        dl->AddLine(ImVec2(bx - half, ba.cy), ImVec2(bx + half, bb.cy), theme::withAlpha(P.hot, 0.8f), 1.5f);
      }
      const float r = 5;
      dl->AddQuadFilled(ImVec2(bx, cy - r), ImVec2(bx + r, cy), ImVec2(bx, cy + r), ImVec2(bx - r, cy), P.hot);
    }
  } else if (hd.kind == HBorder) {
    const int ia = m.index(hd.a), ib = m.index(hd.b);
    if (ia >= 0 && ib >= 0) {
      const NoteBox ba = boxOf(mp, m, m.notes[static_cast<size_t>(ia)]), bb = boxOf(mp, m, m.notes[static_cast<size_t>(ib)]);
      const float bx = std::round(mp.xs(ed::outEnd(m.notes[static_cast<size_t>(ia)]))) + 0.5f;
      dl->AddLine(ImVec2(bx, std::min(ba.a.y, bb.a.y) - 4), ImVec2(bx, std::max(ba.b.y, bb.b.y) + 4), P.hot, 2.f);
    }
  }
  // fades: with the Level tool, on the pointed and selected notes
  if (v.tool == TLevel)
    for (const sm::NoteEdit& n : m.notes) {
      if (!n.on || n.noise || (v.hover != n.id && !inSel(v, n.id) && v.drag.note != n.id)) continue;
      const NoteBox b = boxOf(mp, m, n);
      const float fi = std::min(b.b.x, b.a.x + static_cast<float>(n.fadeIn * mp.pps)), fo = std::max(b.a.x, b.b.x - static_cast<float>(n.fadeOut * mp.pps));
      const ImU32 ink = theme::withAlpha(P.hot, 0.9f);
      if (fi > b.a.x + 1) dl->AddLine(ImVec2(b.a.x, b.b.y), ImVec2(fi, b.a.y), ink, 1.2f);
      if (fo < b.b.x - 1) dl->AddLine(ImVec2(fo, b.a.y), ImVec2(b.b.x, b.b.y), ink, 1.2f);
      for (int k = 0; k < 2; ++k) {
        const ImVec2 c(k ? fo : fi, b.a.y);
        const bool lit = (hd.kind == (k ? HFadeOut : HFadeIn)) && hd.a == n.id;
        dl->AddCircleFilled(c, lit ? 4.5f : 3.5f, lit ? P.hot : theme::withAlpha(P.text, 0.8f));
      }
    }
}

// The consonants and breaths on the wave lane: consonants one tint, breaths another, the pointed one lit.
void drawSpans(const CanvasHost& h, const View& v, const Map& mp) {
  if (!spansShown(v)) return;
  auto ana = lk::Service::get().analysis(h.owner);
  if (!ana) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float y0 = mp.c1.y - kWaveH + 2, y1 = mp.c1.y - 2;
  const ImU32 cCons = theme::rgb(theme::role::kSlice), cBreath = theme::rgb(theme::role::kGhost);
  const float rr = tracker() ? 0.f : 2.f;
  for (size_t i = 0; i < ana->consonants.size(); ++i) {
    const pitch::ConsonantSpan& cs = ana->consonants[i];
    const float x0 = mp.x(static_cast<double>(cs.start) / mp.sr), x1 = std::max(x0 + 2, mp.x(static_cast<double>(cs.end) / mp.sr));
    if (x1 < mp.c0.x || x0 > mp.c1.x) continue;
    const bool breath = cs.kind == pitch::SpanKind::Breath;
    const bool lit = v.handle.kind == HSpan && v.handle.span == static_cast<int>(i);
    const ImU32 c = breath ? cBreath : cCons;
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), theme::withAlpha(c, lit ? 0.45f : 0.22f), rr);
    if (lit) dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), c, rr);
  }
}

void beginDrag(CanvasHost& h, View& v, int kind, const std::string& note, ImVec2 at) {
  Drag d;
  d.kind = kind;
  d.at = at;
  d.note = note;
  d.ids = targets(v, note);
  d.start = h.model;
  for (const std::string& id : d.ids) {
    const int j = h.model.index(id);
    const sm::NoteEdit* n = j >= 0 ? &h.model.notes[static_cast<size_t>(j)] : nullptr;
    d.from.push_back(n ? n->pitch : 0.f);
    d.o0.push_back(n ? n->o0 : 0);
    d.o1.push_back(n ? n->o1 : 0);
  }
  v.drag = d;
}

// The view stays near the take: at most a tenth of the canvas before its start or after its end.
void clampView(View& v, const CanvasHost& h, const Map& mp) {
  const double sr = sampleRate(h);
  const double total = h.model.src.frames > 0 ? static_cast<double>(h.model.src.frames) / sr : (h.source ? h.source->seconds() : 0.0);
  if (total <= 0 || v.pps <= 0) return;
  const double span = (mp.c1.x - mp.c0.x) / v.pps;
  v.x0 = gl::clampSafe(v.x0, -span * 0.1, std::max(-span * 0.1, total - span * 0.9));
}

// The drags that scroll the view when the pointer leaves the canvas: the pointer as they read it is kept on
// the canvas (the note waits at the edge while the view scrolls on under it).
bool scrollsVertically(int k) { return k == DPitch || k == DRubber; }
bool scrollsSideways(int k) { return k == DTime || k == DStretch || k == DRubber; }
ImVec2 dragPointer(const View& v, const Map& mp) {
  ImVec2 p = ImGui::GetIO().MousePos;
  const float m = std::min(mp.row * 0.5f, (mp.c1.y - mp.c0.y) * 0.25f);
  const float yLo = mp.c0.y + m, yHi = std::max(yLo, mp.c1.y - (v.showWave ? kWaveH : 0.f) - m);
  if (scrollsVertically(v.drag.kind)) p.y = gl::clampSafe(p.y, yLo, yHi);
  if (scrollsSideways(v.drag.kind)) p.x = gl::clampSafe(p.x, mp.c0.x, mp.c1.x);
  return p;
}

void dragging(App& a, CanvasHost& h, View& v, const Map& mp) {
  Drag& d = v.drag;
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 ptr = dragPointer(v, mp);
  const ImVec2 dm(ptr.x - d.at.x, ptr.y - d.at.y);
  if (!d.serialSet) d.serial0 = a.doc.history().stateSerial(), d.serialSet = true;
  if (!d.moved && std::fabs(dm.x) < 3 && std::fabs(dm.y) < 3) return;
  if (!d.moved && d.kind == DPitch && v.tool == TSelect && d.toggle.empty() && std::fabs(dm.x) > 2 * std::fabs(dm.y)) {
    d.kind = DTime;  // Select: a drag that starts sideways moves the notes in time (one that starts up or down, the pitch)
    v.blocker.clear();
  }
  d.moved = true;
  switch (d.kind) {
    case DPitch: {
      double semis = -dm.y / mp.row;
      ed::Snap s = v.snap;
      if (io.KeyShift) semis *= 0.1, s = ed::Snap::Off;  // fine: cents
      if (io.KeyAlt) s = ed::Snap::Off;                  // free
      for (size_t i = 0; i < d.ids.size(); ++i)
        if (d.ids[i] == d.note && i < d.from.size()) d.freePitch = d.from[i] + semis, d.freeShown = s != ed::Snap::Off;
      if (!d.merge) d.merge = gestureKey("p", d.ids);
      const ed::ChordAt ch = chordFn(a, h);
      // on the semitone snap a note keeps its own cents (a note sung 20 ct sharp stays 20 ct sharp)
      const bool rel = s == ed::Snap::Semitone;
      apply(h, "move note pitch", [&](sm::Model& m) { return ed::dragPitch(m, d.ids, d.from, semis, s, ch, rel) > 0; }, d.merge);
      const int j = h.model.index(d.note);
      if (j >= 0) {
        const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(j)];
        v.pitchLabel = noteName(sm::targetCentre(h.model, n));
        char b[64];
        std::snprintf(b, sizeof b, "  (%+.2f st)", static_cast<double>(n.pitch - d.from.front()));
        v.status = std::string(i18n::tr("Pitch")) + " " + v.pitchLabel + b;
      }
      break;
    }
    case DTime:
    case DStretch: {
      int64_t samples = static_cast<int64_t>(std::llround(dm.x / mp.pps * mp.sr));
      // the time snap (Alt: free): the pressed note's start (Move) or the dragged edge (Stretch) lands on the grid
      if (v.timeSnap != TSOff && !io.KeyAlt) {
        const auto grid = gridFn(h, timeSnapTicks(v.timeSnap, a.doc.song().ppq));
        const int j = d.start.index(d.note);
        if (grid && j >= 0) {
          const sm::NoteEdit& n0 = d.start.notes[static_cast<size_t>(j)];
          const double edgeAt = d.kind == DStretch && d.edge == 1 ? ed::outEnd(n0) : ed::outStart(n0);
          samples = static_cast<int64_t>(std::llround(grid(edgeAt + static_cast<double>(samples)) - edgeAt));
        }
      }
      sm::Model probe = d.start;
      int64_t got = 0;
      if (d.kind == DTime) got = ed::moveTime(probe, d.ids, samples);
      else got = ed::stretch(probe, d.note, d.edge, samples);
      if (!d.merge) d.merge = gestureKey(d.kind == DTime ? "o" : "s", d.ids);
      // the moved offsets only (a collaborator's other edits stay)
      std::vector<std::pair<std::string, std::pair<int64_t, int64_t>>> want;
      for (const sm::NoteEdit& n : probe.notes)
        if (std::find(d.ids.begin(), d.ids.end(), n.id) != d.ids.end() || n.id == d.note) want.push_back({n.id, {n.o0, n.o1}});
      apply(h, d.kind == DTime ? "move notes in time" : "stretch note", [&](sm::Model& m) {
        bool any = false;
        for (const auto& w : want) {
          const int j = m.index(w.first);
          if (j < 0) continue;
          sm::NoteEdit& n = m.notes[static_cast<size_t>(j)];
          if (n.o0 != w.second.first || n.o1 != w.second.second) n.o0 = w.second.first, n.o1 = w.second.second, any = true;
        }
        return any;
      }, d.merge);
      char b[64];
      std::snprintf(b, sizeof b, "%+.0f ms", static_cast<double>(got) / mp.sr * 1000.0);
      v.status = std::string(i18n::tr(d.kind == DTime ? "Moving in time" : "Stretching")) + " " + b;
      v.pitchLabel = b;
      // a move that went less far than the pointer: the note it ran into is marked and named (the notes keep
      // their order; the one in the way is never moved without being selected)
      v.blocker.clear();
      if (d.kind == DTime && std::llabs(got) + 1 < std::llabs(samples)) {
        int lo = INT32_MAX, hi = -1;
        for (const std::string& id : d.ids) {
          const int j = probe.index(id);
          if (j >= 0) lo = std::min(lo, j), hi = std::max(hi, j);
        }
        const int step = samples > 0 ? 1 : -1;
        for (int k = samples > 0 ? hi + 1 : lo - 1; hi >= 0 && k >= 0 && k < static_cast<int>(probe.notes.size()); k += step) {
          const sm::NoteEdit& nb = probe.notes[static_cast<size_t>(k)];
          if (nb.noise || std::find(d.ids.begin(), d.ids.end(), nb.id) != d.ids.end()) continue;
          v.blocker = nb.id;
          break;
        }
        if (!v.blocker.empty()) {
          v.pitchLabel = std::string(b) + ", " + i18n::tr(samples > 0 ? "the next note is in the way" : "the note before is in the way");
          v.status += std::string("  (") + i18n::tr("select it too to move both") + ")";
        }
      }
      break;
    }
    case DField: {
      float lo = 0, hi = 1;
      ed::fieldRange(d.field, lo, hi);
      const bool db = d.field == ed::Field::Level || d.field == ed::Field::Consonants || d.field == ed::Field::Breath;
      const float perPx = db ? 0.2f : d.field == ed::Field::Formant ? 0.05f : 0.01f;
      const float dv = -dm.y * perPx * (io.KeyShift ? 0.1f : 1.f);
      if (!d.merge) d.merge = gestureKey(ed::fieldKey(d.field), d.ids);
      std::vector<float> start;
      for (const std::string& id : d.ids) {
        const int j = d.start.index(id);
        start.push_back(j >= 0 ? ed::fieldValue(d.start.notes[static_cast<size_t>(j)], d.field) : 0.f);
      }
      const ed::Field f = d.field;
      apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) {
        int k = 0;
        for (size_t i = 0; i < d.ids.size(); ++i) k += ed::setField(m, {d.ids[i]}, f, gl::clampSafe(start[i] + dv, lo, hi));
        return k > 0;
      }, d.merge);
      // the resulting amount of the pressed note, beside it (and the change in the status line)
      const int jp = d.start.index(d.note);
      const float res = gl::clampSafe((jp >= 0 ? ed::fieldValue(d.start.notes[static_cast<size_t>(jp)], f) : 0.f) + dv, lo, hi);
      const std::string val = db ? fmtDb(res) : f == ed::Field::Formant ? fmtSt(res) : fmtPct(res);
      v.pitchLabel = std::string(i18n::tr(kTools[v.tool].name)) + " " + val;
      char b[64];
      std::snprintf(b, sizeof b, "%+.2f", static_cast<double>(dv));
      v.status = v.pitchLabel + "  (" + b + ")";
      break;
    }
    case DTransition: {
      // sideways: the glide between the two notes, longer to the right
      const float sec = std::clamp(d.value0 + static_cast<float>(dm.x / mp.pps) * (io.KeyShift ? 0.1f : 1.f), 0.f, 0.5f);
      if (!d.merge) d.merge = gestureKey("tr", {d.note, d.next});
      const std::string na = d.note, nb = d.next;
      apply(h, "note transition", [&](sm::Model& m) { return ed::setTransition(m, na, nb, sec) > 0; }, d.merge);
      v.status = std::string(i18n::tr("Glide")) + " " + fmtMs(sec);
      break;
    }
    case DBorder: {
      // the border between two joined notes, in source samples (the first note's time map)
      const int j = d.start.index(d.note);
      if (j < 0) break;
      const sm::NoteEdit& n0 = d.start.notes[static_cast<size_t>(j)];
      const double outLen = std::max(1.0, ed::outEnd(n0) - ed::outStart(n0));
      const double srcPerOut = static_cast<double>(n0.t1 - n0.t0) / outLen;
      const int64_t at = n0.t1 + static_cast<int64_t>(std::llround(dm.x / mp.pps * mp.sr * srcPerOut));
      if (!d.merge) d.merge = gestureKey("bd", {d.note, d.next});
      const std::string na = d.note, nb = d.next;
      const sm::Model& start = d.start;
      apply(h, "move note border", [&](sm::Model& m) {
        // from the border where the drag began, so a drag back puts it back
        const int ia = m.index(na), ib = m.index(nb), sa = start.index(na), sb = start.index(nb);
        if (ia < 0 || ib < 0 || sa < 0 || sb < 0) return false;
        sm::NoteEdit& A = m.notes[static_cast<size_t>(ia)];
        sm::NoteEdit& B = m.notes[static_cast<size_t>(ib)];
        if (A.t1 != B.t0) return false;
        A = start.notes[static_cast<size_t>(sa)], B = start.notes[static_cast<size_t>(sb)];
        ed::moveBorder(m, na, nb, at);
        return true;
      }, d.merge);
      char b[64];
      std::snprintf(b, sizeof b, "%+.0f ms", dm.x / mp.pps * 1000.0);
      v.status = std::string(i18n::tr("Moving the border")) + " " + b;
      break;
    }
    case DFade: {
      // a top corner sideways: inward lengthens the fade
      const float dir = d.edge == 0 ? 1.f : -1.f;
      const ed::Field f = d.edge == 0 ? ed::Field::FadeIn : ed::Field::FadeOut;
      float lo = 0, hi = 1;
      ed::fieldRange(f, lo, hi);
      const float sec = gl::clampSafe(d.value0 + dir * static_cast<float>(dm.x / mp.pps), lo, std::min(hi, 2.f));
      if (!d.merge) d.merge = gestureKey(ed::fieldKey(f), {d.note});
      const std::string id = d.note;
      apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, {id}, f, sec) > 0; }, d.merge);
      v.status = std::string(i18n::tr(d.edge == 0 ? "Fade in" : "Fade out")) + " " + fmtFade(sec);
      break;
    }
    case DSpan: {
      float lo = 0, hi = 1;
      ed::fieldRange(d.field, lo, hi);
      const float dbv = gl::clampSafe(d.value0 - dm.y * 0.2f * (io.KeyShift ? 0.1f : 1.f), lo, hi);
      if (!d.merge) d.merge = gestureKey(ed::fieldKey(d.field), {d.note});
      const std::string id = d.note;
      const ed::Field f = d.field;
      apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, {id}, f, dbv) > 0; }, d.merge);
      v.status = std::string(i18n::tr(f == ed::Field::Breath ? "Breath" : "Consonants")) + " " + fmtDb(dbv);
      break;
    }
    case DRubber: {
      const ImVec2 r0(std::min(d.at.x, ptr.x), std::min(d.at.y, ptr.y)), r1(std::max(d.at.x, ptr.x), std::max(d.at.y, ptr.y));
      ImGui::GetWindowDrawList()->AddRectFilled(r0, r1, theme::withAlpha(theme::pal().accent, 0.12f));
      ImGui::GetWindowDrawList()->AddRect(r0, r1, theme::withAlpha(theme::pal().accent, 0.7f));
      v.sel = d.selBefore;
      for (const sm::NoteEdit& n : h.model.notes) {
        if (!visibleNote(v, n)) continue;
        const NoteBox b = boxOf(mp, h.model, n);
        if (b.b.x >= r0.x && b.a.x <= r1.x && b.b.y >= r0.y && b.a.y <= r1.y && !inSel(v, n.id)) v.sel.push_back(n.id);
      }
      break;
    }
    case DPan: {
      v.x0 = d.panX0 - dm.x / v.pps;
      v.top = d.panTop + dm.y / v.row;
      break;
    }
    default: break;
  }
}

void handleKeys(App& a, CanvasHost& h, View& v, const Map& mp, bool hovered, bool clipboard) {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput) return;
  if (v.inspRail && !v.sel.empty() && !v.cp.open && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
    a.settings.set("scribe.inspectorFolded", false), v.inspForce = true;  // Enter shows the folded Inspector
  if (v.drag.kind != DNone && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    // Escape inside a drag: the drag is called off and what it changed goes back (the selection stays)
    const Drag d = v.drag;
    v.drag = Drag();
    v.pitchLabel.clear();
    v.blocker.clear();
    if (d.kind == DRubber) v.sel = d.selBefore;
    if (d.kind == DPan) v.x0 = d.panX0, v.top = d.panTop;
    if (d.serialSet && a.doc.history().stateSerial() != d.serial0) {
      const uint64_t want = d.serial0;
      a.later([&a, want] {
        if (a.doc.history().canUndo()) a.doc.undo();
        if (a.doc.history().stateSerial() != want) std::fprintf(stderr, "scribe: Escape did not bring the drag's start back\n");
      });
    }
    keys::claimEscape();
    return;
  }
  const bool ctrl = io.KeyCtrl || io.KeySuper;
  for (int t = 0; t < TCount && !ctrl; ++t)
    if (ImGui::IsKeyPressed(t == 9 ? ImGuiKey_0 : static_cast<ImGuiKey>(ImGuiKey_1 + t), false)) v.tool = t;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) v.sel = ed::existing(h.model, {});
  if (v.cp.open) return;  // (the Correct panel previews; Esc and Enter are its own)
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !v.sel.empty()) {
    v.sel.clear();
    keys::claimEscape();
  }
  if (v.sel.empty()) return;
  const std::vector<std::string> ids = v.sel;
  if (clipboard && ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
    const int j = h.model.index(ids.front());
    if (j >= 0) gEdits = ed::copyEdits(h.model.notes[static_cast<size_t>(j)]), gHaveEdits = true;
    a.notify(i18n::tr("Scribe: the note's edits are copied (paste them on other notes)"), false);
  }
  if (clipboard && ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) pasteEditsTo(h, ids);
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) deleteNotes(h, v, false);
  if (!ctrl && (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow))) {
    const double dir = ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1.0 : -1.0;
    const double step = io.KeyAlt ? 0.05 : io.KeyShift ? 0.01 : 1.0;
    apply(h, "move note pitch", [&](sm::Model& m) {
      int k = 0;
      for (const std::string& id : ids) {
        const int j = m.index(id);
        if (j >= 0) k += ed::setPitch(m, {id}, m.notes[static_cast<size_t>(j)].pitch + dir * step);
      }
      return k > 0;
    });
  }
  if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) apply(h, "reset notes", [&](sm::Model& m) { return ed::reset(m, ids) > 0; });
  if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_J, false)) joinNext(a, h, v, ids.front());
  if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false) && hovered && !v.hover.empty())
    splitAt(a, h, v, v.hover, mp.sec(io.MousePos.x) * mp.sr);
  if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
    const std::string nx = io.KeyShift ? std::string() : ed::nextNote(h.model, ids.back());
    if (!nx.empty()) v.sel = {nx};
    else if (io.KeyShift) {
      const int j = h.model.index(ids.front());
      if (j > 0) v.sel = {h.model.notes[static_cast<size_t>(j - 1)].id};
    }
  }
}

void fit(View& v, const CanvasHost& h, float cw, float ch) {
  const sm::Model& m = h.model;
  const double sr = sampleRate(h);
  // the notes' span in time (a little room either side) and in pitch
  double s0 = 1e18, s1 = -1e18;
  double lo = 127, hi = 0;
  for (const sm::NoteEdit& n : m.notes) {
    if (n.noise) continue;
    s0 = std::min(s0, ed::outStart(n) / sr);
    s1 = std::max(s1, ed::outEnd(n) / sr);
    lo = std::min(lo, static_cast<double>(std::min(n.pitch, n.orig)));
    hi = std::max(hi, static_cast<double>(std::max(n.pitch, n.orig)));
  }
  if (hi < lo) lo = 55, hi = 72;
  if (s1 < s0) s0 = 0, s1 = m.src.frames > 0 ? static_cast<double>(m.src.frames) / sr : (h.source ? h.source->seconds() : 4.0);
  const double padT = std::max(0.1, (s1 - s0) * 0.04);
  s0 = std::max(0.0, s0 - padT), s1 += padT;
  s1 = std::max(s1, s0 + 0.5);
  v.pps = std::clamp((cw - 24) / (s1 - s0), 4.0, 4000.0);
  v.x0 = s0;
  const double span = std::max(14.0, hi - lo + 6);
  v.row = static_cast<float>(std::clamp((ch - kWaveH) / span, 7.0, 28.0));
  v.top = (hi + lo) * 0.5 + (ch - kWaveH) * 0.5 / v.row;
}

std::vector<PeerSel> peerSelections(App& a, const CanvasHost& h);

}  // namespace

// ---------------------------------------------------------------- collab ----
uint64_t localSite(App& a) {
  if (collab::Session* s = collabui::session(a)) return s->site();
  // not collaborating: this run's own random site (ids stay unique when the project is shared later)
  static const uint64_t mine = [] {
    std::random_device rd;
    return ((static_cast<uint64_t>(rd()) << 16) ^ static_cast<uint64_t>(rd())) | 1ull;
  }();
  return mine;
}

namespace {
std::vector<PeerSel> peerSelections(App& a, const CanvasHost& h) {
  std::vector<PeerSel> out;
  for (const collabui::PeerScribe& p : collabui::peerScribeSelections(a)) {
    if (p.object != h.object || p.ids.empty()) continue;
    PeerSel ps;
    ps.col = theme::rgb(p.color);
    ps.name = p.name;
    ps.ids.insert(p.ids.begin(), p.ids.end());
    out.push_back(std::move(ps));
  }
  return out;
}
}  // namespace

std::vector<std::string> selection(const std::string& viewKey) {
  auto it = gViews.find(viewKey);
  return it == gViews.end() ? std::vector<std::string>() : it->second.sel;
}

std::vector<std::string> openViews() {
  std::vector<std::string> out;
  for (const auto& [k, v] : gViews)
    if (v.frame >= ImGui::GetFrameCount() - 2) out.push_back(k);
  return out;
}

// ---------------------------------------------------------------- the editor ----
void drawCanvas(App& a, CanvasHost& h, ImVec2 size) {
  View& v = gViews[h.key];
  v.frame = ImGui::GetFrameCount();
  if (v.cp.open || !v.sel.empty() || v.drag.kind != DNone) keys::holdEscape();  // (Esc closes these first, never the window)
  if (v.analyseReq >= 0) {  // Analyse as: one undo step (the notes and their edits go; the service seeds them again)
    const bool chords = v.analyseReq == 1;
    v.analyseReq = -1;
    apply(h, "analyse as", [&](sm::Model& m) { return lk::ops::setAnalyseMode(m, chords); });
  }
  v.status.clear();
  gRefOff = refOffOf(h.model);
  const bool trk = tracker();
  std::unique_ptr<ui::ControlStyleScope> styleScope;
  if (trk) styleScope = std::make_unique<ui::ControlStyleScope>(ui::ControlStyle::Tracker);
  const auto& P = theme::pal();
  ImGui::PushID(h.key.c_str());
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float W = std::max(480.f, size.x), H = std::max(320.f, size.y);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), P.surface800);
  // drop selections of notes that are gone (a collaborator joined them, undo)
  v.sel.erase(std::remove_if(v.sel.begin(), v.sel.end(), [&](const std::string& id) { return h.model.index(id) < 0; }), v.sel.end());
  // header and options
  drawOptions(a, h, v, o, W);
  drawAnalysis(a, h, v, ImVec2(o.x, o.y + kHeaderH), W);
  const float bodyY = o.y + kHeaderH + kAnaH;
  const float bodyH = H - kHeaderH - kAnaH - kStatusH;
  dl->AddLine(ImVec2(o.x, bodyY - 0.5f), ImVec2(o.x + W, bodyY - 0.5f), P.line);
  drawTools(a, v, ImVec2(o.x, bodyY), bodyH);
  const ImVec2 k0(o.x + kToolW, bodyY + kRulerH), k1(o.x + kToolW + kKeysW, bodyY + bodyH);
  // 0.8.0: the Inspector docks at the right (the canvas narrows beside it); folded, only its rail. A window too narrow
  // for both folds it by itself; unfolded there, it lies over the canvas' right edge until it folds again.
  const bool foldedSet = a.settings.getBool("scribe.inspectorFolded");
  const float inspW = std::clamp(static_cast<float>(a.settings.getNumber("scribe.inspectorWidth")), kInspMin, kInspMax);
  const bool narrow = W - kToolW - kKeysW - inspW < kMinNotesW;
  if (foldedSet) v.inspForce = false;
  v.inspRail = foldedSet || (narrow && !v.inspForce);
  const float dockW = v.inspRail || narrow ? kRailW : inspW;
  const float shownW = v.inspRail ? kRailW : inspW;
  Map mp;
  mp.c0 = ImVec2(k1.x, bodyY + kRulerH);
  mp.c1 = ImVec2(o.x + W - dockW - (!v.inspRail && !narrow ? kInspEdgeW : 0.f), bodyY + bodyH);  // docked: the edge's strip
  mp.sr = sampleRate(h);
  const bool seeded = h.parsed && !h.model.notes.empty();
  if (seeded && !v.fitted) {
    fit(v, h, mp.c1.x - mp.c0.x, mp.c1.y - mp.c0.y);
    v.fitted = true;
  }
  if (v.pps <= 0) v.pps = 100, v.x0 = 0, v.top = 76;
  mp.x0 = v.x0, mp.pps = v.pps, mp.top = v.top, mp.row = v.row;
  if (v.prevRail && !v.inspRail && seeded && !v.sel.empty()) {  // unfolded: the selected note stays in view (the canvas scrolls once)
    const int j = h.model.index(v.sel.front());
    if (j >= 0) {
      const NoteBox b = boxOf(mp, h.model, h.model.notes[static_cast<size_t>(j)]);
      if (b.b.x > mp.c1.x - 16 && v.pps > 0) v.x0 += (b.b.x - (mp.c1.x - 16) + (mp.c1.x - mp.c0.x) * 0.25) / v.pps, mp.x0 = v.x0;
    }
  }
  v.prevRail = v.inspRail;
  v.c0 = mp.c0, v.c1 = mp.c1;
  v.canvasRect = screenRect(mp.c0, mp.c1);
  v.statusRect = screenRect(ImVec2(o.x, o.y + H - kStatusH), ImVec2(o.x + W, o.y + H));
  {
    const ImGuiWindow* root = ImGui::GetCurrentWindow()->RootWindow;
    v.winRect = ImVec4(root->InnerClipRect.Min.x, root->InnerClipRect.Min.y, root->InnerClipRect.Max.x, root->InnerClipRect.Max.y);
  }
  // the ruler's corner over the keys
  dl->AddRectFilled(ImVec2(k0.x, bodyY), ImVec2(k1.x, k0.y), trk ? P.surface800 : P.surface900);
  drawRuler(a, h, v, mp, ImVec2(mp.c0.x, bodyY), ImVec2(mp.c1.x, mp.c0.y));
  v.keyLabels = drawKeys(a, h, mp, k0, k1);
  dl->PushClipRect(mp.c0, mp.c1, true);
  drawGrid(a, h, mp);
  if (v.showWave) drawWave(h, mp, ImVec2(mp.c0.x, mp.c1.y - kWaveH), mp.c1);
  // the canvas' own item (presses, drags, the wheel)
  ImGui::SetCursorScreenPos(mp.c0);
  ImGui::InvisibleButton("##canvas", ImVec2(std::max(1.f, mp.c1.x - mp.c0.x), std::max(1.f, mp.c1.y - mp.c0.y)),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  gsf::live::item("canvas");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr(C_("musical notes", "Notes")));  // K-475 A8c: the notes' canvas (pointer edits)
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiIO& io = ImGui::GetIO();
  int edge = 0;
  v.hover = (hov || act) && seeded ? hitNote(v, mp, h.model, io.MousePos, &edge) : std::string();
  v.handle = hov && seeded && v.drag.kind == DNone ? findHandle(v, mp, h, io.MousePos) : Handle();
  if (v.handle.kind == HSpan) {
    const int j = h.model.index(v.handle.a);
    auto ana = lk::Service::get().analysis(h.owner);
    if (j >= 0 && ana && v.handle.span < static_cast<int>(ana->consonants.size())) {
      const bool br = ana->consonants[static_cast<size_t>(v.handle.span)].kind == pitch::SpanKind::Breath;
      const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(j)];
      char b[160];
      std::snprintf(b, sizeof b, br ? i18n::tr("The breath before note %d: %s (drag up or down; double-click: as sung)")
                                    : i18n::tr("A consonant of note %d: %s (drag up or down; double-click: as sung)"),
                    j + 1, fmtDb(br ? n.breathDb : n.consDb).c_str());
      v.status = b;
    }
  } else if (v.handle.kind == HTransition) {
    v.status = i18n::tr("Drag sideways: how long the pitch glides from one note into the next. Double-click: as sung");
  } else if (v.handle.kind == HBorder) {
    v.status = i18n::tr("Drag: where one note ends and the next begins. Double-click: join them");
  } else if (v.handle.kind == HFadeIn || v.handle.kind == HFadeOut) {
    v.status = i18n::tr("Drag sideways to fade the note in or out. Double-click: no fade");
  }
  if (seeded && hov && v.handle.kind != HNone && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    // a handle: its own drag (a double-click resets it)
    const Handle hd = v.handle;
    const bool dbl = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    const int ja = h.model.index(hd.a);
    const sm::NoteEdit* na = ja >= 0 ? &h.model.notes[static_cast<size_t>(ja)] : nullptr;
    if (hd.kind == HTransition && na) {
      const int jb = h.model.index(hd.b);
      if (dbl) {
        apply(h, "note transition", [&](sm::Model& m) { return ed::setTransition(m, hd.a, hd.b, 0) > 0; });
      } else {
        beginDrag(h, v, DTransition, hd.a, io.MousePos);
        v.drag.next = hd.b;
        v.drag.value0 = std::max(na->glideOut, jb >= 0 ? h.model.notes[static_cast<size_t>(jb)].glideIn : 0.f);
      }
    } else if (hd.kind == HBorder) {
      if (dbl) {
        joinNext(a, h, v, hd.a);
      } else {
        beginDrag(h, v, DBorder, hd.a, io.MousePos);
        v.drag.next = hd.b;
      }
    } else if ((hd.kind == HFadeIn || hd.kind == HFadeOut) && na) {
      const ed::Field f = hd.kind == HFadeIn ? ed::Field::FadeIn : ed::Field::FadeOut;
      if (dbl) {
        apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, {hd.a}, f, 0) > 0; });
      } else {
        beginDrag(h, v, DFade, hd.a, io.MousePos);
        v.drag.edge = hd.kind == HFadeIn ? 0 : 1;
        v.drag.value0 = hd.kind == HFadeIn ? na->fadeIn : na->fadeOut;
      }
    } else if (hd.kind == HSpan && na) {
      auto ana = lk::Service::get().analysis(h.owner);
      const bool br = ana && hd.span < static_cast<int>(ana->consonants.size()) && ana->consonants[static_cast<size_t>(hd.span)].kind == pitch::SpanKind::Breath;
      const ed::Field f = br ? ed::Field::Breath : ed::Field::Consonants;
      if (dbl) {
        apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, {hd.a}, f, 0) > 0; });
      } else {
        beginDrag(h, v, DSpan, hd.a, io.MousePos);
        v.drag.field = f;
        v.drag.value0 = br ? na->breathDb : na->consDb;
      }
    }
  } else if (seeded && hov) {
    // presses
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      const std::string id = v.hover;
      const bool add = io.KeyShift || io.KeyCtrl || io.KeySuper;
      // Shift on a note with Select: a fine pitch drag if the press moves (as the hint says), else a toggle on release
      const bool shiftFine = v.tool == TSelect && io.KeyShift && !io.KeyCtrl && !io.KeySuper && !id.empty() &&
                             !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      if (!id.empty() && v.tool != TSplit && v.tool != TJoin && !shiftFine) {
        if (add) {
          if (inSel(v, id)) v.sel.erase(std::find(v.sel.begin(), v.sel.end(), id));
          else v.sel.push_back(id);
        } else if (!inSel(v, id)) {
          v.sel = {id};
        }
        if (!shiftFine) v.anchor = id;
      }
      switch (v.tool) {
        case TSelect:
          if (!id.empty() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            // a double-click puts the note right on the snap (Split is S, or the note's menu), and shows the Inspector
            v.drag = Drag();
            centreNotes(a, h, v, targets(v, id));
            if (v.inspRail) a.settings.set("scribe.inspectorFolded", false), v.inspForce = true;
          } else if (!id.empty() && shiftFine) {
            beginDrag(h, v, DPitch, id, io.MousePos);
            v.drag.toggle = id;
          } else if (!id.empty() && !add) {
            beginDrag(h, v, DPitch, id, io.MousePos);
            if (v.preview) playNote(a, h, id);
          } else if (id.empty()) {
            beginDrag(h, v, DRubber, "", io.MousePos);
            if (add) v.drag.selBefore = v.sel;
            else v.sel.clear();
          }
          break;
        case TTime:
          if (!id.empty()) beginDrag(h, v, DTime, id, io.MousePos);
          break;
        case TStretch:
          if (!id.empty()) {
            beginDrag(h, v, DStretch, id, io.MousePos);
            v.drag.edge = edge;
          }
          break;
        case TSplit:
          if (!id.empty()) splitAt(a, h, v, id, mp.sec(io.MousePos.x) * mp.sr);
          break;
        case TJoin:
          if (!id.empty()) joinNext(a, h, v, id);
          break;
        default:
          if (!id.empty() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && (v.tool == TDrift || v.tool == TVibrato)) {
            // Drift and Vibrato: a double-click takes it out, or (when out) back as sung
            const ed::Field f = kToolField[v.tool];
            const std::vector<std::string> ids = targets(v, id);
            const int j = h.model.index(id);
            const float to = j >= 0 && ed::fieldValue(h.model.notes[static_cast<size_t>(j)], f) < 0.01f ? 1.f : 0.f;
            v.drag = Drag();
            apply(h, (std::string("note ") + ed::fieldName(f)).c_str(), [&](sm::Model& m) { return ed::setField(m, ids, f, to) > 0; });
          } else if (!id.empty()) {
            beginDrag(h, v, DField, id, io.MousePos);
            v.drag.field = kToolField[v.tool];
          }
          break;
      }
      if (id.empty() && v.tool != TSelect && !add) v.sel.clear();
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      if (!v.hover.empty()) {
        if (!inSel(v, v.hover)) v.sel = {v.hover};
        v.menuNote = v.hover;
        v.menuSec = mp.sec(io.MousePos.x);
        ImGui::OpenPopup("##scribenote");
      }
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
      beginDrag(h, v, DPan, "", io.MousePos);
      v.drag.panX0 = v.x0, v.drag.panTop = v.top;
    }
    // the wheel: scroll pitch; Shift: time; Ctrl / Cmd: zoom time at the pointer; Alt: zoom rows
    if (io.MouseWheel != 0 || io.MouseWheelH != 0) {
      const bool zoom = io.KeyCtrl || io.KeySuper;
      if (zoom) {
        const double at = mp.sec(io.MousePos.x);
        v.pps = std::clamp(v.pps * std::pow(1.15, static_cast<double>(io.MouseWheel)), 4.0, 8000.0);
        v.x0 = at - (io.MousePos.x - mp.c0.x) / v.pps;
      } else if (io.KeyAlt) {
        const double at = mp.midi(io.MousePos.y);
        v.row = std::clamp(v.row * static_cast<float>(std::pow(1.12, static_cast<double>(io.MouseWheel))), 6.f, 40.f);
        v.top = at + (io.MousePos.y - mp.c0.y) / v.row;
      } else if (io.KeyShift) {
        v.x0 -= io.MouseWheel * 60 / v.pps;
      } else {
        v.top += io.MouseWheel * 2;
        v.x0 -= io.MouseWheelH * 60 / v.pps;
      }
    }
  }
  // a drag held past the canvas's edge scrolls the view (faster further out); the drag's start moves with the
  // notes, so the note stays at the edge under the pointer while the view runs on
  if (act && v.drag.kind != DNone && v.drag.moved && seeded) {
    auto over = [](float p, float lo, float hi) { return p < lo ? p - lo : p > hi ? p - hi : 0.f; };
    const float ex = scrollsSideways(v.drag.kind) ? over(io.MousePos.x, mp.c0.x, mp.c1.x) : 0.f;
    const float ey = scrollsVertically(v.drag.kind) ? over(io.MousePos.y, mp.c0.y, mp.c1.y - (v.showWave ? kWaveH : 0.f)) : 0.f;
    if (ex != 0 || ey != 0) {
      const float dt = std::clamp(io.DeltaTime, 0.f, 0.1f);
      auto speed = [dt](float e) { return std::clamp(e * 8.f, -1400.f, 1400.f) * dt; };  // px this frame
      const double oldX0 = v.x0, oldTop = v.top;
      v.x0 += speed(ex) / v.pps;
      clampView(v, h, mp);
      v.top = std::clamp(v.top - speed(ey) / v.row, 12.0, 127.0);
      v.drag.at.x -= static_cast<float>((v.x0 - oldX0) * v.pps);
      v.drag.at.y += static_cast<float>((v.top - oldTop) * v.row);
      mp.x0 = v.x0, mp.top = v.top;
    }
  }
  if (act && v.drag.kind != DNone) dragging(a, h, v, mp);
  if (!act && v.drag.kind != DNone) {
    if (v.drag.moved && v.preview && (v.drag.kind == DPitch || v.drag.kind == DField || v.drag.kind == DStretch)) playNote(a, h, v.drag.note);
    if (!v.drag.moved && !v.drag.toggle.empty()) {
      // a Shift-click that never moved: every note from the last one clicked to this one (in time); with nothing
      // clicked before, this note in or out of the selection
      const int ja = v.anchor.empty() ? -1 : h.model.index(v.anchor), jb = h.model.index(v.drag.toggle);
      if (ja >= 0 && jb >= 0 && ja != jb) {
        for (int k = std::min(ja, jb); k <= std::max(ja, jb); ++k) {
          const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(k)];
          if (visibleNote(v, n) && !inSel(v, n.id)) v.sel.push_back(n.id);
        }
      } else {
        const auto it = std::find(v.sel.begin(), v.sel.end(), v.drag.toggle);
        if (it != v.sel.end()) v.sel.erase(it);
        else v.sel.push_back(v.drag.toggle);
        v.anchor = v.drag.toggle;
      }
    }
    v.drag = Drag();
    v.pitchLabel.clear();
    v.blocker.clear();
  }
  // follow the song position while it plays (a page at a time)
  if (v.follow && seeded && h.secOfTick && a.engine.playing() && a.engine.mode() == PlayMode::Song && v.drag.kind == DNone) {
    const double ps = h.secOfTick(static_cast<double>(a.engine.position()));
    const double span = (mp.c1.x - mp.c0.x) / v.pps;
    if (ps > v.x0 + span * 0.95 || ps < v.x0) v.x0 = std::max(0.0, ps - span * 0.05);
  }
  if (v.zoomSel && seeded) {
    v.zoomSel = false;
    double s0 = 1e18, s1 = -1e18;
    for (const std::string& id : v.sel) {
      const int j = h.model.index(id);
      if (j < 0) continue;
      s0 = std::min(s0, ed::outStart(h.model.notes[static_cast<size_t>(j)]) / mp.sr);
      s1 = std::max(s1, ed::outEnd(h.model.notes[static_cast<size_t>(j)]) / mp.sr);
    }
    if (s1 > s0) {
      const double pad = std::max(0.05, (s1 - s0) * 0.1);
      v.pps = std::clamp((mp.c1.x - mp.c0.x) / (s1 - s0 + pad * 2), 4.0, 8000.0);
      v.x0 = std::max(0.0, s0 - pad);
    }
  }
  v.top = std::clamp(v.top, 12.0, 127.0);
  if (seeded) clampView(v, h, mp);
  // the cursor tells what a press does (or what the drag does)
  {
    int cur = -1;
    const int dk = v.drag.kind;
    if (dk == DPitch) cur = v.drag.moved || v.tool != TSelect || !v.drag.toggle.empty() ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeAll;
    else if (dk == DField || dk == DSpan) cur = ImGuiMouseCursor_ResizeNS;
    else if (dk == DTime || dk == DStretch || dk == DTransition || dk == DBorder || dk == DFade) cur = ImGuiMouseCursor_ResizeEW;
    else if (dk == DPan) cur = ImGuiMouseCursor_ResizeAll;
    else if (dk == DNone && hov && seeded) {
      if (v.handle.kind == HSpan) cur = ImGuiMouseCursor_ResizeNS;
      else if (v.handle.kind != HNone) cur = ImGuiMouseCursor_ResizeEW;
      else if (!v.hover.empty()) {
        switch (v.tool) {
          case TSelect: cur = ImGuiMouseCursor_ResizeAll; break;
          case TTime:
          case TStretch: cur = ImGuiMouseCursor_ResizeEW; break;
          case TSplit:
          case TJoin: cur = ImGuiMouseCursor_Hand; break;
          default: cur = ImGuiMouseCursor_ResizeNS; break;
        }
      }
    }
    if (cur >= 0) ImGui::SetMouseCursor(cur);
  }
  if (pendingRef() != 0 && seeded) {
    const double hz = pendingRef() < 0 ? singerRef(h) : pendingRef();
    pendingRef() = 0;
    if (hz > 0) apply(h, "tuning reference", [hz](sm::Model& m) { return ed::setReference(m, hz); });
  }
  // the pointer's edits of this frame drawn this frame (no note trails the pointer by a frame); no reference
  // into the model is held here
  if (h.hasMade) {
    h.model = std::move(h.made);
    h.hasMade = false;
    gRefOff = refOffOf(h.model);
    mp.x0 = v.x0, mp.pps = v.pps, mp.top = v.top, mp.row = v.row;
    v.hover = (hov || act) && seeded ? hitNote(v, mp, h.model, io.MousePos, nullptr) : std::string();
  }
  // everything on the canvas
  if (seeded) {
    mp.x0 = v.x0, mp.pps = v.pps, mp.top = v.top, mp.row = v.row;
    drawSpans(h, v, mp);
    drawNotes(a, h, v, mp, peerSelections(a, h));
    drawHandles(h, v, mp);
  }
  // the song position
  v.playMark = 0;
  if (h.secOfTick && a.engine.mode() == PlayMode::Song) {  // (0.8.0: a pattern position is no place in the song)
    const float px = std::round(mp.x(h.secOfTick(static_cast<double>(a.engine.position())))) + 0.5f;
    if (px >= mp.c0.x && px <= mp.c1.x) dl->AddLine(ImVec2(px, mp.c0.y - kRulerH), ImVec2(px, mp.c1.y), P.playhead, 1.5f);
    else if (a.engine.playing() && seeded) {
      // playing out of view: a mark at the edge on the side the song position is
      v.playMark = px < mp.c0.x ? -1 : 1;
      const float ex = v.playMark < 0 ? mp.c0.x + 3 : mp.c1.x - 3, dir = v.playMark < 0 ? 1.f : -1.f, my = mp.c0.y + 9;
      dl->AddTriangleFilled(ImVec2(ex, my), ImVec2(ex + dir * 8, my - 5), ImVec2(ex + dir * 8, my + 5), P.playhead);
    }
  }
  // the dev pointer target
  if (v.aimNote > 0 && seeded) {
    if (v.aimNote <= static_cast<int>(h.model.notes.size())) {
      const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(v.aimNote - 1)];
      v.aim = true;
      v.aimSec = (ed::outStart(n) + ed::outEnd(n)) * 0.5 / mp.sr;
      v.aimPitch = sm::targetCentre(h.model, n) + v.aimSemis;
      std::printf("scribe aim note %d (%s) pitch %.3f -> %.3f\n", v.aimNote, n.id.c_str(), static_cast<double>(n.pitch), v.aimPitch);
    } else {
      std::printf("scribe aim: no note %d\n", v.aimNote);
    }
    std::fflush(stdout);
    v.aimNote = 0;
  }
  if (v.selPending && seeded) {
    v.sel.clear();
    for (int i : v.selReq)
      if (i >= 1 && i <= static_cast<int>(h.model.notes.size())) v.sel.push_back(h.model.notes[static_cast<size_t>(i - 1)].id);
    v.selPending = false;
  }
  if (v.aim && seeded) {
    const ImVec2 c(mp.x(v.aimSec), mp.y(v.aimPitch));
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiID id = ImGui::GetID("scribe aim");
    g.LastItemData.ID = id;
    g.LastItemData.Rect = ImRect(ImVec2(c.x - 2, c.y - 2), ImVec2(c.x + 2, c.y + 2));
    IMGUI_TEST_ENGINE_ITEM_INFO(id, "scribe aim", 0);
  }
  dl->PopClipRect();
  // the empty and analysing states
  if (!seeded) {
    const char* line = i18n::tr("Reading the audio...");
    char b[96];
    if (h.status.phase == lk::Phase::Analysing) {
      std::snprintf(b, sizeof b, i18n::tr("Finding the notes... %d%%"), static_cast<int>(std::lround(h.status.progress * 100)));
      line = b;
    } else if (h.status.phase == lk::Phase::Waiting) {
      line = i18n::tr("Waiting for the notes from a collaborator...");
    } else if (h.status.phase == lk::Phase::Failed) {
      line = h.status.error.empty() ? i18n::tr("Something went wrong") : h.status.error.c_str();
    } else if (!h.source) {
      line = i18n::tr("No audio: load a file (or drop one here)");
    }
    const ImVec2 mid((mp.c0.x + mp.c1.x) * 0.5f, (mp.c0.y + mp.c1.y) * 0.5f);
    const ImVec2 ts = ImGui::CalcTextSize(line);
    const ImVec2 b0(mid.x - std::max(ts.x * 0.5f + 24, 160.f), mid.y - 34), b1(mid.x + std::max(ts.x * 0.5f + 24, 160.f), mid.y + 34);
    dl->AddRectFilled(b0, b1, theme::popupBg(P), trk ? 0.f : theme::kRadiusLgBase);
    dl->AddRect(b0, b1, P.lineStrong, trk ? 0.f : theme::kRadiusLgBase);
    dl->AddText(ImVec2(mid.x - ts.x * 0.5f, mid.y - 16), P.text, line);
    if (h.status.phase == lk::Phase::Analysing) {
      const float pw = b1.x - b0.x - 48;
      dl->AddRectFilled(ImVec2(b0.x + 24, mid.y + 10), ImVec2(b0.x + 24 + pw, mid.y + 14), P.surface600, 2);
      dl->AddRectFilled(ImVec2(b0.x + 24, mid.y + 10), ImVec2(b0.x + 24 + pw * std::clamp(h.status.progress, 0.f, 1.f), mid.y + 14), P.hot, 2);
    }
  }
  // keys and the note's menu and card
  // Copy and Paste edits only while notes are selected and the canvas window has the focus: otherwise
  // Ctrl or Cmd + C and V stay the app's own Copy and Paste.
  v.clipKeys = seeded && !v.sel.empty() && !v.cp.open && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  if (seeded && (hov || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))) {
    keys::holdEditorKeys(v.clipKeys);  // the plain keys are the canvas's (no global command runs on them)
    handleKeys(a, h, v, mp, hov, v.clipKeys);
  }
  noteMenu(a, h, v);
  drawInspector(a, h, v, mp, ImVec2(o.x + W - shownW, bodyY), ImVec2(o.x + W, bodyY + bodyH), seeded);
  // the status line
  const float sy = o.y + H - kStatusH;
  dl->AddRectFilled(ImVec2(o.x, sy), ImVec2(o.x + W, o.y + H), trk ? P.surface800 : P.surface900);
  dl->AddLine(ImVec2(o.x, sy + 0.5f), ImVec2(o.x + W, sy + 0.5f), P.line);
  {
    int on = 0;
    for (const sm::NoteEdit& n : h.model.notes) on += n.on && !n.noise;
    char b[96];
    std::snprintf(b, sizeof b, "%s, %d %s", i18n::plural(on, "%d note", "%d notes").c_str(), static_cast<int>(v.sel.size()), i18n::tr("selected"));
    const float fs = ImGui::GetFontSize() * 0.9f;
    const float ty = sy + (kStatusH - fs) * 0.5f;
    dl->AddText(a.fontRegular ? a.fontRegular : ImGui::GetFont(), fs, ImVec2(o.x + kPad + 4, ty), P.textDim, b);
    std::string mid = v.status;
    if (mid.empty() && !v.hover.empty()) {
      const int j = h.model.index(v.hover);
      if (j >= 0) {
        const sm::NoteEdit& n = h.model.notes[static_cast<size_t>(j)];
        char nb[160];
        std::snprintf(nb, sizeof nb, "%s %s  (%s %s)  %.2f s", i18n::tr("Note"), noteName(sm::targetCentre(h.model, n)).c_str(), i18n::tr("sung"),
                      noteName(n.orig).c_str(), (ed::outEnd(n) - ed::outStart(n)) / mp.sr);
        mid = nb;
        const auto ana = lk::Service::get().analysis(h.owner);
        if (const pitch::Note* sung = sungNote(ana.get(), n); sung && sung->confidence < 0.5f) mid += std::string("    ") + i18n::tr(doubtText(sung->doubt));
      }
    }
    if (mid.empty() && seeded) mid = i18n::tr(kTools[v.tool].desc);
    v.statusShown = mid;
    char z[32];
    std::snprintf(z, sizeof z, "%d px/s", static_cast<int>(std::lround(v.pps)));
    ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
    const float zw = mono->CalcTextSizeA(fs, FLT_MAX, 0, z).x;
    const float zx = o.x + W - kPad - zw - 4;
    dl->AddText(mono, fs, ImVec2(zx, ty), P.textFaint, z);
    // the tuning every row, name and snap reads against (the singer's own A4, or one set here)
    float midEnd = zx - kGroup;
    if (seeded) {
      char rb[40];
      std::snprintf(rb, sizeof rb, "A4 = %.1f Hz", h.model.g.ref);
      const float rw = mono->CalcTextSizeA(fs, FLT_MAX, 0, rb).x;
      const ImVec2 r0(zx - kGroup - rw - 12, sy + 2), r1(zx - kGroup, o.y + H - 2);
      ImGui::SetCursorScreenPos(r0);
      ImGui::InvisibleButton("scribe tuning", ImVec2(r1.x - r0.x, r1.y - r0.y));
      const bool rh = ImGui::IsItemHovered();
      if (rh) {
        dl->AddRectFilled(r0, r1, theme::withAlpha(P.text, 0.08f), trk ? 0.f : 3.f);
        ui::Hint(i18n::tr("The tuning the rows, the note names and the snaps use: the singer's own A4 (found in the take), or one you set. Click to change it"));
      }
      if (ImGui::IsItemClicked()) ImGui::OpenPopup("##tuningm");
      dl->AddText(mono, fs, ImVec2(r0.x + 6, ty), rh ? P.text : P.textDim, rb);
      midEnd = r0.x - kGroup;
      ImGui::SetNextWindowPos(ImVec2(r0.x, r0.y - 2), ImGuiCond_Appearing, ImVec2(0.f, 1.f));  // above the status line
      if (ImGui::BeginPopup("##tuningm")) {
        const double singer = singerRef(h);
        auto setRef = [&](double hz) { apply(h, "tuning reference", [hz](sm::Model& m) { return ed::setReference(m, hz); }); };
        if (ImGui::MenuItem(i18n::tr("440 Hz (concert pitch)"), nullptr, h.model.g.ref == 440.0)) setRef(440.0);
        char sb[64];
        std::snprintf(sb, sizeof sb, "%s (%.1f Hz)", i18n::tr("The singer's own"), singer);
        if (ImGui::MenuItem(sb, nullptr, singer > 0 && std::fabs(h.model.g.ref - singer) < 0.05, singer > 0)) setRef(singer);
        ImGui::Separator();
        float hz = static_cast<float>(h.model.g.ref);
        ImGui::SetNextItemWidth(150);
        if (ImGui::DragFloat("##refhz", &hz, 0.1f, 400.f, 480.f, "%.1f Hz", ImGuiSliderFlags_AlwaysClamp))
          setRef(std::round(static_cast<double>(hz) * 10.0) / 10.0);
        ImGui::EndPopup();
      }
    }
    // the middle text starts after the count and fits its room whole: whole sentences while they fit (a long tool
    // hint drops its last ones), else cut at a word with an ellipsis; shortened, the whole text is its hover hint
    ImFont* reg = a.fontRegular ? a.fontRegular : ImGui::GetFont();
    const float midX = std::max(o.x + 180, o.x + kPad + 4 + reg->CalcTextSizeA(fs, FLT_MAX, 0, b).x + kGroup);
    const float room = std::max(0.f, midEnd - midX);
    const std::string shown = fitStatus(reg, fs, mid, room);
    v.statusTextW = reg->CalcTextSizeA(fs, FLT_MAX, 0, shown.c_str()).x;
    v.statusRoom = room;
    dl->AddText(reg, fs, ImVec2(midX, ty), P.textDim, shown.c_str());
    if (shown != mid && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        ImGui::IsMouseHoveringRect(ImVec2(midX, sy), ImVec2(midX + v.statusTextW, o.y + H)))
      ui::Hint(mid);
  }
  if (trk) dl->AddRect(o, ImVec2(o.x + W, o.y + H), P.lineStrong);  // the Tracker frame: a square hairline (a bevel box fills)
  // presence: this view's selection for collaborators
  if (seeded) {
    std::string selText;
    for (size_t i = 0; i < v.sel.size() && i < 32; ++i) selText += (i ? "," : "") + v.sel[i];
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || hov || !v.sel.empty()) collabui::setScribeSelection(h.object, selText);
  }
  ImGui::SetCursorScreenPos(o);
  ImGui::Dummy(ImVec2(W, H));
  ImGui::PopID();
  v.cursor = ImGui::GetMouseCursor();
}

// ---------------------------------------------------------------- dev ----
bool canvasDevCommand(App& a, const std::vector<std::string>& args) {
  if (args.empty()) return false;
  const std::string& c = args[0];
  auto view = [&]() -> View* {
    for (auto& [k, v] : gViews)
      if (v.frame >= ImGui::GetFrameCount() - 3) return &v;
    return nullptr;
  };
  View* v = view();
  if (c == "tool" && args.size() > 1) {
    for (int t = 0; t < TCount; ++t)
      if (args[1] == kTools[t].id && v) v->tool = t;
    std::printf("scribe tool %s\n", v ? kTools[v->tool].id : "(no view)");
  } else if (c == "snap" && args.size() > 1) {
    ed::Snap s;
    if (v && ed::parseSnap(args[1], s)) v->snap = s;
    std::printf("scribe snap %s\n", v ? ed::snapName(v->snap) : "(no view)");
  } else if (c == "view" && args.size() > 2 && args[1] == "deleted") {
    if (v) v->showDeleted = args[2] == "on";
    std::printf("scribe view deleted %d\n", v && v->showDeleted ? 1 : 0);
  } else if (c == "preview" && args.size() > 1) {
    if (v) v->preview = args[1] == "on";
    std::printf("scribe preview %d\n", v && v->preview ? 1 : 0);
  } else if (c == "select") {
    (void)a;
    if (v) {
      v->sel.clear();
      v->selReq.clear();
      for (size_t i = 1; i < args.size(); ++i) v->selReq.push_back(std::atoi(args[i].c_str()));
      v->selPending = true;
    }
    std::printf("scribe select %d\n", static_cast<int>(args.size()) - 1);
  } else if (c == "aim" && args.size() > 2) {
    // the note's centre (its index, 1-based, in time order) moved by `semitones`: a labelled point
    // "scribe aim" from the next frame on (resolved against the host's model there)
    if (v) {
      v->aimNote = std::atoi(args[1].c_str());
      v->aimSemis = std::atof(args[2].c_str());
      v->aim = false;
    }
    std::printf("scribe aim %s\n", v ? "set" : "(no view)");
  } else if (c == "keys") {
    // who has Ctrl/Cmd + C and V this frame: the canvas (Copy and Paste edits) or the app's own commands
    keys::Chord cc;
    cc.key = keys::Key::C, cc.mods = keys::kCtrl;
    keys::Chord cv = cc;
    cv.key = keys::Key::V;
    std::printf("scribe keys canvas %d copy-taken %d paste-taken %d edits %d\n", v && v->clipKeys ? 1 : 0, keys::editorTakes(cc) ? 1 : 0,
                keys::editorTakes(cv) ? 1 : 0, gHaveEdits ? 1 : 0);
  } else if (c == "overlays") {
    // the note card and the Correct panel as drawn on the last frame: where, and the notes under them
    const int now = ImGui::GetFrameCount();
    if (v)
      std::printf("scribe overlays card %d at %.0f %.0f %.0f %.0f covers-selected %d covers %d moved %d panel %d at %.0f %.0f %.0f %.0f covers-selected %d covers %d moved %d\n",
                  v->cardFrame >= now - 3 ? 1 : 0, static_cast<double>(v->cardRect.x), static_cast<double>(v->cardRect.y), static_cast<double>(v->cardRect.z),
                  static_cast<double>(v->cardRect.w), v->cardCoversSel, v->cardCoversAll, v->cardMoved ? 1 : 0, v->panelFrame >= now - 3 ? 1 : 0,
                  static_cast<double>(v->panelRect.x), static_cast<double>(v->panelRect.y), static_cast<double>(v->panelRect.z),
                  static_cast<double>(v->panelRect.w), v->panelCoversSel, v->panelCoversAll, v->panelMoved ? 1 : 0);
    else
      std::printf("scribe overlays (no view)\n");
  } else if (c == "inspector" && args.size() > 1) {
    // "inspector fold|unfold|width <px>": the Inspector as its fold button, rail and edge set it
    if (args[1] == "fold") a.settings.set("scribe.inspectorFolded", true);
    if (args[1] == "unfold") {
      a.settings.set("scribe.inspectorFolded", false);
      if (v) v->inspForce = true;
    }
    if (args[1] == "width" && args.size() > 2) a.settings.set("scribe.inspectorWidth", std::clamp(std::atof(args[2].c_str()), double(kInspMin), double(kInspMax)));
    std::printf("scribe inspector folded %d width %.0f\n", a.settings.getBool("scribe.inspectorFolded") ? 1 : 0, a.settings.getNumber("scribe.inspectorWidth"));
  } else if (c == "analyse" && args.size() > 1) {
    if (v) v->analyseReq = args[1] == "chords" ? 1 : 0;
    std::printf("scribe analyse %s\n", v ? args[1].c_str() : "(no view)");
  } else if (c == "layout") {
    // "layout [tag]": the window (its inner clip rect), the canvas, the status line, the note card and the Correct
    // panel, each menu's button and the menu shown (screen px, x0 y0 x1 y1), and the notes' contrast against the canvas
    const int now = ImGui::GetFrameCount();
    const char* tag = args.size() > 1 ? args[1].c_str() : "-";
    if (!v) {
      std::printf("scribe layout %s (no view)\n", tag);
    } else {
      auto pr = [&](const char* what, ImVec4 r) {
        std::printf("scribe layout %s %s %.0f %.0f %.0f %.0f\n", tag, what, static_cast<double>(r.x), static_cast<double>(r.y), static_cast<double>(r.z),
                    static_cast<double>(r.w));
      };
      pr("window", v->winRect);
      pr("canvas", v->canvasRect);
      pr("status", v->statusRect);
      std::printf("scribe layout %s statustext %.0f %.0f\n", tag, static_cast<double>(v->statusTextW), static_cast<double>(v->statusRoom));
      if (v->cardFrame >= now - 3) {
        const ImVec2 p = edzoomui::toScreenHere(ImVec2(v->cardRect.x, v->cardRect.y));
        const ImVec2 q = edzoomui::toScreenHere(ImVec2(v->cardRect.x + v->cardRect.z, v->cardRect.y + v->cardRect.w));
        pr("card", ImVec4(p.x, p.y, q.x, q.y));
      }
      if (v->panelFrame >= now - 3) {
        const ImVec2 p = edzoomui::toScreenHere(ImVec2(v->panelRect.x, v->panelRect.y));
        const ImVec2 q = edzoomui::toScreenHere(ImVec2(v->panelRect.x + v->panelRect.z, v->panelRect.y + v->panelRect.w));
        pr("panel", ImVec4(p.x, p.y, q.x, q.y));
      }
      if (v->popFrame >= now - 3) {
        pr((std::string("menu ") + v->popId).c_str(), v->popRect);
        auto it = v->owners.find(v->popId);
        if (it != v->owners.end()) pr((std::string("button ") + v->popId).c_str(), it->second);
      }
      if (v->inspFrame >= now - 3) {
        const ImVec2 ip = edzoomui::toScreenHere(ImVec2(v->inspRect.x, v->inspRect.y)), iq = edzoomui::toScreenHere(ImVec2(v->inspRect.z, v->inspRect.w));
        pr("inspector", ImVec4(ip.x, ip.y, iq.x, iq.y));
        for (const auto& [n, r] : v->inspItems) pr((std::string("insp ") + n).c_str(), r);
        std::printf("scribe layout %s inspstate folded %d tab %d sel %d mixed %s open %s\n", tag, v->inspRail ? 1 : 0, v->cp.open ? 1 : 0,
                    static_cast<int>(v->sel.size()), v->inspMixed.empty() ? "-" : v->inspMixed.c_str(), a.settings.getString("scribe.inspectorOpen").c_str());
      }
      pr("toolbar", v->toolRow);
      pr("analysis", v->anaRow);
      for (const auto& [n, r] : v->topItems) pr((std::string("top ") + n).c_str(), r);
      std::printf("scribe layout %s folds %d hint %d sel %d correct %d\n", tag, v->toolbarFolds, v->hintShown ? 1 : 0, static_cast<int>(v->sel.size()),
                  v->cp.open ? 1 : 0);
      std::printf("scribe layout %s contrast note %.2f unsure %.2f\n", tag, static_cast<double>(noteContrast(false)), static_cast<double>(noteContrast(true)));
      float vMin = 99, vUnsure = 99;
      for (int k = 0; k < 6; ++k) vMin = std::min(vMin, noteContrast(false, k)), vUnsure = std::min(vUnsure, noteContrast(true, k));
      std::printf("scribe layout %s contrast voices %.2f unsure %.2f\n", tag, static_cast<double>(vMin), static_cast<double>(vUnsure));
    }
  } else if (c == "timesnap" && args.size() > 1) {
    for (int i = 0; i < TSCount; ++i)
      if (v && args[1] == std::vector<std::string>{"off", "beat", "8", "16", "8t"}[static_cast<size_t>(i)]) v->timeSnap = i;
    std::printf("scribe timesnap %d\n", v ? v->timeSnap : -1);
  } else if (c == "spans" && args.size() > 1) {
    if (v) v->showSpans = args[1] == "on";
    std::printf("scribe spans %d\n", v && v->showSpans ? 1 : 0);
  } else if (c == "more" && args.size() > 1) {
    if (v) v->cardMore = args[1] == "on";
    std::printf("scribe more %d\n", v && v->cardMore ? 1 : 0);
  } else if (c == "follow" && args.size() > 1) {
    if (v) v->follow = args[1] == "on";
    std::printf("scribe follow %d\n", v && v->follow ? 1 : 0);
  } else if (c == "correct" && args.size() > 1 && v) {
    // the Correct panel: "correct page <0..3>", "correct set <centre|drift|target|skip|ref|grid|strength|joined|even|cents|ms> <value>";
    // opening and Apply / Cancel go through the pointer (atitem "Correct...", "Apply", "Cancel")
    CorrectPanel& cp = v->cp;
    if (args[1] == "page" && args.size() > 2) cp.page = std::clamp(std::atoi(args[2].c_str()), 0, 3);
    if (args[1] == "set" && args.size() > 3 && cp.open) {
      const std::string& k = args[2];
      const double x = std::atof(args[3].c_str());
      if (k == "centre") cp.centre = static_cast<float>(x);
      else if (k == "drift") cp.drift = static_cast<float>(x);
      else if (k == "target") cp.target = std::clamp(static_cast<int>(x), 0, 2);
      else if (k == "skip") cp.skipEdited = x != 0;
      else if (k == "ref") cp.ref = x;
      else if (k == "grid") cp.grid = gl::clampSafe(static_cast<int>(x), static_cast<int>(TSBeat), static_cast<int>(TS8T));
      else if (k == "strength") cp.strength = static_cast<float>(x);
      else if (k == "joined") cp.keepJoined = x != 0;
      else if (k == "even") cp.even = static_cast<float>(x);
      else if (k == "cents") cp.humCents = static_cast<float>(x);
      else if (k == "ms") cp.humMs = static_cast<float>(x);
      cp.dirty = true;
    }
    std::printf("scribe correct open %d page %d centre %.2f drift %.2f target %d skip %d ref %.1f grid %d strength %.2f even %.2f cents %.1f ms %.1f notes %d preview %.1f ms\n",
                cp.open ? 1 : 0, cp.page, static_cast<double>(cp.centre), static_cast<double>(cp.drift), cp.target, cp.skipEdited ? 1 : 0, cp.ref, cp.grid,
                static_cast<double>(cp.strength), static_cast<double>(cp.even), static_cast<double>(cp.humCents), static_cast<double>(cp.humMs),
                static_cast<int>(cp.ids.size()), cp.previewMs);
  } else if (c == "ref" && args.size() > 1) {
    // "ref <hz|singer>": the tuning the canvas reads against, as the status line's menu sets it (one undo step)
    pendingRef() = args[1] == "singer" ? -1.0 : std::atof(args[1].c_str());
    std::printf("scribe ref %s\n", v ? args[1].c_str() : "(no view)");
  } else if (c == "fit") {
    if (v) v->fitted = false;
    std::printf("scribe fit %s\n", v ? "set" : "(no view)");
  } else if (c == "probe") {
    // "probe [tag]": what the pointer meets on the last frame (place, cursor, note under it, handle, drag, the
    // status line), the view, and every note drawn (its id and body in screen px, in time order)
    const ImGuiIO& io = ImGui::GetIO();
    if (v) {
      std::printf("scribe probe %s pointer %.1f %.1f cursor %d hover %s handle %d drag %d moved %d label \"%s\" status \"%s\" sel %d x0 %.4f pps %.2f top %.3f row %.2f ref %.1f\n",
                  args.size() > 1 ? args[1].c_str() : "-", static_cast<double>(io.MousePos.x), static_cast<double>(io.MousePos.y),
                  v->cursor, v->hover.empty() ? "-" : v->hover.c_str(), v->handle.kind, v->drag.kind, v->drag.moved ? 1 : 0,
                  v->pitchLabel.c_str(), v->statusShown.c_str(), static_cast<int>(v->sel.size()), v->x0, v->pps, v->top, static_cast<double>(v->row),
                  440.0 * std::pow(2.0, gRefOff / 12.0));
      std::printf("scribe probe %s more keylabels %d curveout %d playmark %d undo %d blocker %s cutx %.1f ghost %.1f parses %d\n",
                  args.size() > 1 ? args[1].c_str() : "-", v->keyLabels, v->curveOut, v->playMark, v->undoOn ? 1 : 0,
                  v->blocker.empty() ? "-" : v->blocker.c_str(), static_cast<double>(v->cutX), static_cast<double>(v->ghostDy), devParseCount());
      for (const View::Drawn& d : v->drawn)
        std::printf("scribe drawn %s %.1f %.1f %.1f %.1f%s name \"%s\" rowdy %.1f\n", d.id.c_str(), static_cast<double>(d.r.x), static_cast<double>(d.r.y),
                    static_cast<double>(d.r.z), static_cast<double>(d.r.w), inSel(*v, d.id) ? " sel" : "", d.name.c_str(), static_cast<double>(d.rowDy));
    } else {
      std::printf("scribe probe (no view)\n");
    }
  } else if (c == "canvas") {
    for (const auto& [k, vw] : gViews)
      if (vw.frame >= ImGui::GetFrameCount() - 3)
        std::printf("scribe canvas %s tool %s snap %s sel %d x0 %.3f pps %.1f top %.2f row %.1f rect %.0f %.0f %.0f %.0f\n", k.c_str(), kTools[vw.tool].id,
                    ed::snapName(vw.snap), static_cast<int>(vw.sel.size()), vw.x0, vw.pps, vw.top, static_cast<double>(vw.row),
                    static_cast<double>(vw.c0.x), static_cast<double>(vw.c0.y), static_cast<double>(vw.c1.x), static_cast<double>(vw.c1.y));
    for (const auto& [k, vw] : gViews)  // cleanup-079: the options row (screen px) and the keys
      if (vw.frame >= ImGui::GetFrameCount() - 3)
        std::printf("scribe toolbar %s end %.1f view %.1f folds %d keys %.0f gutter %.0f\n", k.c_str(), static_cast<double>(vw.toolbarEnd),
                    static_cast<double>(vw.toolbarView), vw.toolbarFolds, static_cast<double>(kKeysW), static_cast<double>(kKeysGutter));
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::packs::scribe
