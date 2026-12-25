// Gridline — K-128: the Score editor (Grand / Treble / Bass staff, vector notation, interactive editing).
// K-534: moved unchanged out of the Smooth panels (homes row N15: a part in every layout).
// Strictly theme-role driven (Theme.h): zero hard-coded light neutral colour literals.
#include "ScorePanel.h"
#include "HarmonyUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/MenuOpsExtra.h"
#include "../core/Meter.h"
#include "../core/Params.h"
#include "../core/Project.h"
#include "../core/SmoothScore.h"
#include "../core/SongTools.h"
#include "../core/NoteSpelling.h"
#include "../core/StepNotes.h"
#include "../core/TrackerGrid.h"
#include "App.h"
#include "LayoutParts.h"
#include "../core/Harmony.h"
#include "Theme.h"
#include "Widgets.h"
#include "WrittenFor.h"
#include "NoteEdit.h"
#include "NoteRefs.h"
#include "CollabUi.h"
#include "UndoUi.h"
#include "../packs/utility/utility_widgets.h"
#include "../core/ClampSafe.h"
#include "../core/Grouping.h"
#include "../core/DrumStaff.h"
#include "../core/Plate.h"
#include "../core/ScorePart.h"
#include "../core/ScoreWords.h"
#include "../core/SingWords.h"
#include "PixelGrid.h"
#include "ScoreGlyphs.h"
#include "SheetMusicUi.h"
#include "ScrollBarUi.h"
#include "ContextMenus.h"
#include "EditTools.h"
#include "J31Ui.h"
#include "A11yKeys.h"
#include "A11yTree.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "TrackerView.h"
#include "Windows.h"
#include <functional>

namespace gl::scorepanel {

using theme::pal;
using namespace smoothscore;
using namespace scorepart;

namespace {

// ---- Shared active pattern / channel & selection sync with Piano Roll ----

struct ActiveTarget {
  const Pattern* pat = nullptr;
  const Channel* ch = nullptr;
  ObjectId patId = kNoId;
  ObjectId chId = kNoId;
};

ActiveTarget resolveTarget(App& a) {
  ActiveTarget t;
  const Song& s = a.doc.song();
  t.pat = s.pattern(a.curPattern);
  if (!t.pat && !s.patterns.empty()) t.pat = &s.patterns[0];
  t.ch = s.channel(a.selChannel);
  if (!t.ch && !s.channels.empty()) t.ch = &s.channels[0];
  if (t.pat) t.patId = t.pat->id;
  if (t.ch) t.chId = t.ch->id;
  return t;
}

void syncSelectionContext(App& a, ObjectId patId, ObjectId chId) {
  if (a.piano.selPattern != patId || a.piano.selChannel != chId) {
    a.piano.selected.clear();
    a.piano.selPattern = patId;
    a.piano.selChannel = chId;
  }
}

// K-560: the piano roll's list (notes and channel rack steps): the shared selection holds places in it.
std::vector<Note> notesCopy(const App& a, ObjectId patId, ObjectId chId) { return stepnotes::view(a.doc.song(), patId, chId); }

// Writes the list as the piano roll does (the first edit moves rack steps in) and selects `chosen` where they are now.
bool writeNotes(App& a, ObjectId patId, ObjectId chId, std::vector<Note> list, const std::vector<Note>& chosen, const char* label, uint64_t key = 0) {
  if (!stepnotes::write(a.doc, patId, chId, std::move(list), label, key)) return false;
  a.piano.selected = stepnotes::places(stepnotes::view(a.doc.song(), patId, chId), chosen);
  return true;
}

void deleteSelectedNotes(App& a, ObjectId patId, ObjectId chId) {
  const Pattern* pat = a.doc.song().pattern(patId);
  if (!pat || chId == kNoId) return;
  syncSelectionContext(a, patId, chId);
  if (a.piano.selected.empty()) return;
  const auto ns = notesCopy(a, patId, chId);
  std::vector<Note> kept;
  kept.reserve(ns.size());
  for (size_t i = 0; i < ns.size(); ++i)
    if (!a.piano.selected.count(i)) kept.push_back(ns[i]);
  if (kept.size() == ns.size()) return;
  writeNotes(a, patId, chId, std::move(kept), {}, "delete notes");
}

// ============================================================================
// 3. SCORE EDITOR
// ============================================================================

// One row of the music in the window: all of it in the line view, some bars in the page view.
struct PageRow {
  float x0 = 0, len = 0;    // where its music starts on the plate and how long it is, in staff spaces
  float header = 0;         // from the view's left edge to its music, in px
  float strip = 0;          // the top of its bar numbers, and its first staff's top line: from the page's top, in px
  float top = 0, end = 0;   // and where all of it ends
};

struct ScoreState {
  int clefMode = static_cast<int>(ClefMode::Grand);  // 0 Treble, 1 Bass, 2 Grand
  notation::DrumKit kit;  // of the channel shown (kitOf), as the project was at `kitAt`
  uint64_t kitAt = ~0ull;
  int written = 0;       // Channel::scoreWritten of the channel shown (drums: 0)
  int autoClef = 0;      // what the notes asked for when the channel or the pattern was opened
  std::map<ObjectId, int> devClef;  // (dev) a clef without an edit of the project
  int quantIdx = 2;      // the finest value written, 0: 1/4, 1: 1/8, 2: 1/16, 3: 1/32
  bool autoFinest = true;  // it is chosen from the notes
  bool triplets = true;  // beats played in three are read as triplets
  bool exact = false;    // short gaps and overlaps are written as they are
  int tool = 0;          // 0 Select, 1 Draw, 2 Erase
  int value = 3;         // a new note's: 0 whole .. 4 sixteenth
  bool dotted = false, triplet = false;
  float sp = 8.0f;       // the staff space in px: the zoom
  float scrollX = 0.0f;
  float scrollY = 0.0f;  // K-560: for notes far above or below the staff
  ObjectId lastPat = kNoId;
  ObjectId lastCh = kNoId;
  int lastClef = -1;
  int bringX = 0, bringY = 0;  // K-560: frames in which the view still goes to the notes (a window settles in a few)
  float broughtY = 0.0f, broughtH = 0.0f;  // where it went to, and the height the music had then
  // Dragging a note vertically (pitch) or horizontally (position).
  bool dragging = false;
  float dragGrabY = 0.0f;   // the pointer less the head, at the press
  float dragStartX = 0.0f;  // in the music (the view may scroll meanwhile)
  float dragGrabX = 0.0f;   // the pointer less the head's place, in staff spaces
  int dragOctave = 0;       // octaves it is written nearer to the staff
  Tick dragHeadAt = 0;      // the pressed head's own start (a tied note has several)
  notation::Plate dragPlate;  // the page at the press
  std::vector<PageRow> dragRows;  // and where its rows were
  size_t dragRow = 0;       // the pressed head's
  bool scrubbing = false;   // pressed in the ruler: the position follows the pointer
  Note dragBaseNote;               // the note under the pointer, as it was at the press
  std::vector<Note> dragBase;      // every note that moves, as it was; and as it is now (found again by value, so
  std::vector<Note> dragOriginals;  // (copying: dragBase are the copies, these the notes they are of)
  std::vector<Note> dragNow;       // what others change during the drag stays)
  stepnotes::Snapshot dragSnap;    // the channel at the press: dragged back, the steps are steps again
  std::vector<Note> dragSnapList;  // its list
  Tick dragTicks = 0;              // how far they are now
  int dragSteps = 0;               // staff steps in the key
  bool dragCopy = false;           // Shift: copies go, made when they first move; the notes stay
  int dragPreviewPitch = -1;
  ObjectId dragPreviewCh = kNoId;
  bool dragChanged = false;
  // The selection box: from where it was pressed (in the music: the view may scroll meanwhile), and what stays chosen.
  bool boxing = false;
  ImVec2 boxFrom;
  std::set<size_t> boxKept;
  Tick stepAt = -1;         // step record's cursor in the frame before: when it moves it comes into view
  a11y::NoteCursor cursor;  // the keyboard's place on the page while it has the keyboard focus, and for which notes it is
  ObjectId cursorPat = kNoId, cursorCh = kNoId;
  // Erasing: the notes passed since the press. They go when the button is let go, in one step: until then the page stays
  // as it is under the pointer and they are drawn faint.
  int eraseButton = -1;
  ImVec2 eraseAt;
  std::vector<Note> erased;
  scrollbarui::Drag bar;
  int lastRenderedNotes = 0;
  // The page view: what stood at the view's top, so that it stays there when the rows change (a zoom, a new width).
  bool page = false;
  float rowSp = 0, rowLen = 0;
  size_t topBar = 0;
  float topOff = 0;
  ObjectId picked = kNoId;  // the channel a click on its staves chose, and the note of it that was clicked (-1: none)
  int pick = -1;
  int devZoom = 0;        // (dev) as a press of a zoom button
  bool devHeads = false;  // (dev) print each head's note and place on the next frame
};

ScoreState gScore;

// ---- Lines and spaces: the key's notes, or the drums of a kit ----

// The kit of the channel shown while its staff is a drum staff, else none.
const notation::DrumKit* drumKit() { return gScore.clefMode == static_cast<int>(ClefMode::Drums) ? &gScore.kit : nullptr; }

// The key a line or space stands for and the other way round; a key some steps on; how far all of them can go.
// On the drum staff a step is from one drum to the next. Everywhere here a pitch is the one that sounds; a transposed part is written
// gScore.written semitones higher, and `fifths` is the key as written.
int pitchOn(int step, int fifths) { return drumKit() ? drumKit()->keyOn(step) : diatonicToMidi(step, fifths) - gScore.written; }
int stepOf(int pitch, Tick at, int fifths, uint8_t writtenAs = 0);  // (the line or space the page writes it on, under the chord there)
int movedOn(int pitch, Tick at, int steps, int fifths, uint8_t writtenAs = 0);
struct Placed {
  int pitch;
  Tick at;
  uint8_t writtenAs = 0;
};
int clampOn(const std::vector<Placed>& notes, int steps, int fifths);
// A note's name: its pitch as the page writes it under the chord there, or its drum.
std::string nameOf(int pitch, Tick at, uint8_t writtenAs = 0);
std::string drumNameOf(int pitch) {
  if (const std::string& own = drumKit()->ownName(pitch); !own.empty()) return own;
  const char* name = notation::drumName(drumKit()->drum(pitch));
  return name ? std::string(i18n::tr(name)) : formatPitch(pitch);
}

// Copies of the notes at these places, every property kept; grouped ones are a new group.
std::vector<Note> copiesOf(std::vector<Note> list, const std::set<size_t>& at) {
  std::vector<bool> sel(list.size(), false);
  for (size_t i : at)
    if (i < sel.size()) sel[i] = true;
  const size_t had = list.size();
  tools::cloneNotes(list, sel);
  return {list.begin() + static_cast<std::ptrdiff_t>(std::min(had, list.size())), list.end()};
}

// Moves the dragged notes, or their copies, to `ticks` and `steps` (staff steps in the key) from where they were, all by
// the same amount. Copies back on their notes are none: nobody would see that they are there.
void dragTo(App& a, ObjectId patId, ObjectId chId, Tick ticks, int steps, int keyFifths) {
  ScoreState& g = gScore;
  std::vector<Placed> placed;
  for (const Note& n : g.dragBase) {
    ticks = std::max(ticks, -n.start);
    placed.push_back({n.pitch, n.start, n.writtenAs});
  }
  steps = clampOn(placed, steps, keyFifths);
  if (ticks == g.dragTicks && steps == g.dragSteps) return;
  constexpr uint64_t kKey = 0x5C0AE00100000000ull;
  std::vector<Note> list = notesCopy(a, patId, chId);
  std::vector<Note> next = g.dragCopy && ticks == 0 && steps == 0 ? std::vector<Note>{} : g.dragBase;
  const std::set<size_t> at = stepnotes::places(list, g.dragNow);
  std::vector<Note> kept;
  kept.reserve(list.size());
  for (size_t i = 0; i < list.size(); ++i)
    if (!at.count(i)) kept.push_back(list[i]);
  if (!g.dragCopy && at.size() != next.size()) {  // somebody deleted some of them meanwhile: those stay deleted
    std::vector<Note> base, now;
    for (size_t i = 0; i < g.dragNow.size(); ++i)
      if (stepnotes::place(list, g.dragNow[i]) != stepnotes::npos) base.push_back(g.dragBase[i]), now.push_back(g.dragNow[i]);
    g.dragBase = base;
    next = std::move(base);
  }
  for (Note& n : next) n.pitch = movedOn(n.pitch, n.start, steps, keyFifths, n.writtenAs), n.start += ticks;
  kept.insert(kept.end(), next.begin(), next.end());
  g.dragNow = next;
  g.dragTicks = ticks;
  g.dragSteps = steps;
  g.dragChanged = true;
  const char* const label = g.dragCopy ? "copy notes" : "move score note";
  if (g.dragCopy && next.empty()) next = g.dragOriginals;  // (selected again)
  std::vector<Note> base = g.dragSnapList;
  auto order = [](const Note& x, const Note& y) { return x.start != y.start ? x.start < y.start : x.pitch < y.pitch; };
  std::vector<Note> sorted = kept;
  std::stable_sort(sorted.begin(), sorted.end(), order);
  if (g.dragSnap.hadRow && ticks == 0 && steps == 0 && stepnotes::places(sorted, base).size() == base.size() && sorted.size() == base.size()) {
    stepnotes::restore(a.doc, g.dragSnap, label, kKey);
    a.piano.selected = stepnotes::places(notesCopy(a, patId, chId), next);
    return;
  }
  writeNotes(a, patId, chId, std::move(kept), next, label, kKey);
}

void stopScorePreview(App& a) {
  if (gScore.dragPreviewPitch >= 0 && gScore.dragPreviewCh != kNoId) {
    a.engine.noteOff(gScore.dragPreviewCh, gScore.dragPreviewPitch);
  }
  gScore.dragPreviewPitch = -1;
  gScore.dragPreviewCh = kNoId;
}

void startScorePreview(App& a, ObjectId chId, int pitch, int vel) {
  if (a.engine.playing()) return;
  if (gScore.dragPreviewPitch == pitch && gScore.dragPreviewCh == chId) return;
  stopScorePreview(a);
  a.engine.noteOn(chId, pitch, std::clamp(vel, 1, 127) / 127.0f);
  gScore.dragPreviewPitch = pitch;
  gScore.dragPreviewCh = chId;
}

// ---- The page ----

// One channel's staves on the page.
struct Part {
  ObjectId ch = kNoId;
  std::string name;
  int fifths = 0;
  size_t first = 0, count = 1;  // its staves
  std::vector<Note> notes;      // (the edited one's are the sheet's)
  std::vector<notation::WordPlace> places;  // the words under its first staff
  std::vector<notation::WordMark> marks;
  bool words = false;           // there is a line of them (or one is being typed)
  float wordsAt = 0;            // its middle, in staff spaces from that staff's top line; layStaves sets it
  bool has(size_t st) const { return st >= first && st < first + count; }
};

// Typing the words: the field stands at one moment of the channel's notes and goes from there to the next.
struct Typing {
  bool on = false;
  ObjectId pat = kNoId, ch = kNoId;
  Tick at = 0;
  size_t staff = 0;      // of the channel: the way goes along its notes
  std::string text;      // in the field
  std::string stored;    // as the project has it: another one there (an undo, somebody else) comes into the field
  bool load = true;      // the field takes the word at `at`
  bool all = true;       // and all of it is selected, else the text cursor stands after it
  int focus = 0;         // frames in which it still asks for the keyboard
  bool active = false;   // it had the keyboard in the frame before,
  int cursor = 0;        // with its text cursor here
  bool marked = false;   // and some of its text selected
  bool held = false;     // the note before was just held: the space after a "-" is its own
  uint64_t visit = 0;    // what is typed at one moment is one undo step
};
Typing gTyping;
constexpr float kWordFont = theme::kFontCaption, kWordH = 19.0f;  // the words, and their field's height, in px
constexpr float kFieldPad = 5.0f, kFieldLeast = 8.0f;             // the same room left of its text and right of its text cursor

// The channel as written music, kept until something it is made from changes.
struct Sheet {
  uint64_t revision = ~0ull;
  ObjectId pat = kNoId, ch = kNoId;
  int clef = -1, finest = -1, fifths = 99;
  bool triplets = true, exact = false;
  int written = 0;
  Tick songAt = 0, upTo = 0;
  bool typing = false;  // a word,
  Tick typedAt = 0;     // there
  notation::Meter meter;
  int keyRoot = 0, keyScale = 1;
  struct Chord {
    Tick start, end;
    notation::ChordNames names;
  };
  std::vector<Chord> chords;  // the song's over this pattern, from its start
  std::vector<Note> notes;  // the piano roll's list
  notation::Page page;
  notation::Plate plate;
  notation::Plate rows;  // the same in rows (the page view), for this much room
  float rowFirst = -1, rowRest = -1;
  float textSp = 0;                  // the staff space the texts are measured for: they have one size on the screen, the music is zoomed
  float textFor = -1, textRoom = -1;  // that zoom was found for this chosen one and this much room
  float top = 0, bottom = 4;  // how far the staves reach, in staff spaces from the first one's top line
  // The channels on the page, in the Channel rack's order: the one that is edited, and with "All channels" the pattern's others.
  std::vector<Part> parts;
  size_t own = 0;  // the edited one's
  bool all = false;
  std::vector<float> reachTop, reachBottom;  // of each staff, from its own top line
  std::vector<float> at;                     // each staff's top line, from the first one's; layStaves sets them
};
Sheet gSheet;
notation::ChordNames chordOver(const std::vector<Sheet::Chord>& chords, Tick t) {
  const auto it = std::upper_bound(chords.begin(), chords.end(), t, [](Tick v, const Sheet::Chord& x) { return v < x.start; });
  return it == chords.begin() || (it - 1)->end <= t ? notation::ChordNames() : (it - 1)->names;
}
int stepOf(int pitch, Tick at, int fifths, uint8_t writtenAs) {
  if (drumKit()) return drumKit()->place(pitch).step;
  if (spelling::counts(writtenAs, pitch)) {
    const spelling::Name own = spelling::name(writtenAs);
    return notation::spellAs(pitch + gScore.written, own.letter, own.accidental, soundingFifths(gSheet.keyRoot, gSheet.keyScale), gScore.written, fifths).step;
  }
  return notation::spellTransposed(pitch + gScore.written, soundingFifths(gSheet.keyRoot, gSheet.keyScale), chordOver(gSheet.chords, at), gScore.written, fifths).step;
}
int movedOn(int pitch, Tick at, int steps, int fifths, uint8_t writtenAs) {
  if (drumKit()) return drumKit()->moved(pitch, steps);
  return steps == 0 ? pitch : diatonicToMidi(stepOf(pitch, at, fifths, writtenAs) + steps, fifths) - gScore.written;
}
int clampOn(const std::vector<Placed>& notes, int steps, int fifths) {
  if (drumKit()) {
    for (const Placed& n : notes) steps = clampSafe(steps, -drumKit()->position(n.pitch), drumKit()->keys() - 1 - drumKit()->position(n.pitch));
    return steps;
  }
  constexpr int kLowest = -7, kHighest = 67;  // C-1 = 0 and G9 = 127
  for (const Placed& n : notes) {
    const int on = stepOf(n.pitch, n.at, fifths, n.writtenAs);
    steps = clampSafe(steps, std::min(0, kLowest - on), std::max(0, kHighest - on));
  }
  auto inRange = [&](int by) { return std::all_of(notes.begin(), notes.end(), [&](const Placed& n) { const int to = movedOn(n.pitch, n.at, by, fifths, n.writtenAs); return to >= 0 && to <= 127; }); };
  while (steps != 0 && !inRange(steps)) steps += steps > 0 ? -1 : 1;  // (written in range, it may sound past the last key)
  return steps;
}
std::string nameOf(int pitch, Tick at, uint8_t writtenAs) {
  if (drumKit()) return drumNameOf(pitch);
  auto name = [](int p, int accidental) {
    std::string text = formatPitch(std::clamp(p - accidental, 0, 127)), signs;  // (the letter's own: "B4")
    for (int i = 0; i < std::abs(accidental); ++i) signs += accidental > 0 ? "\xE2\x99\xAF" : "\xE2\x99\xAD";
    return text.insert(1, signs);
  };
  pitch = std::clamp(pitch, 0, 127);
  const int from = soundingFifths(gSheet.keyRoot, gSheet.keyScale), by = gScore.written;
  const notation::ChordNames chord = chordOver(gSheet.chords, at);
  const bool chosen = spelling::counts(writtenAs, pitch);
  const spelling::Name own = spelling::name(writtenAs);
  const std::string sounds = name(pitch, chosen ? own.accidental : notation::spell(pitch, from, chord).accidental);
  if (by == 0) return sounds;
  const int fifths = writtenFifths(gSheet.keyRoot, gSheet.keyScale, by);  // a transposed part: as it is written, and as it sounds
  const notation::Written w = chosen ? notation::spellAs(pitch + by, own.letter, own.accidental, from, by, fifths) : notation::spellTransposed(pitch + by, from, chord, by, fifths);
  char text[64];
  std::snprintf(text, sizeof text, i18n::tr("%s (sounds %s)"), name(pitch + by, w.accidental).c_str(), sounds.c_str());
  return text;
}
const Part& ownPart() { return gSheet.parts[gSheet.own]; }
bool several() { return gSheet.parts.size() > 1; }

// The heads of the other channels' notes: no place in the edited list, so nothing here selects, moves or erases them.
constexpr size_t kOtherNotes = size_t{1} << 40;

// From one staff's top line to the next one's.
constexpr float kStaffApart = 13.5f;
using notation::kOctaveOff;
constexpr float kChordOver = 5.6f;  // the chord symbols' middle over the staff

const char* const kFinestNames[4] = {"1/4", "1/8", "1/16", "1/32"};

// The finest value to write: the chosen one, or 1/32 for music that is drawn on thirty-seconds and nowhere else.
int finestFor(const std::vector<Note>& notes, int ppq) { return gScore.autoFinest ? finestOf(notes, ppq) : std::clamp(gScore.quantIdx, 0, 3); }
int gFinest = 2;  // as the page shown is written

void finestMenu(bool items) {
  auto row = [&](const char* name, bool on) { return items ? ImGui::MenuItem(name, nullptr, on) : ImGui::Selectable(name, on); };
  if (row(i18n::tr("Auto"), gScore.autoFinest)) gScore.autoFinest = true, gScore.quantIdx = 2;
  ui::Hint("Sixteenths, or thirty-seconds where the notes are on them");
  for (int i = 0; i < 4; ++i)
    if (row(kFinestNames[i], !gScore.autoFinest && gScore.quantIdx == i)) gScore.quantIdx = i, gScore.autoFinest = false;
}

float staffTop(size_t st) { return st < gSheet.at.size() ? gSheet.at[st] : static_cast<float>(st) * kStaffApart; }

// How far the staves of these bars reach, in staff spaces from the first one's top line.
std::pair<float, float> reachOf(const notation::Plate& plate, size_t from, size_t to) {
  float top = 0, bottom = 4;
  for (size_t b = from; b < to && b < plate.bars.size(); ++b)
    for (size_t st = 0; st < plate.bars[b].staves.size(); ++st) {
      const auto& ps = plate.bars[b].staves[st];
      const float at = staffTop(st);
      top = std::min(top, at + (ps.octave > 0 ? std::min(ps.top, 0.0f) - kOctaveOff - 0.7f : ps.top));
      bottom = std::max(bottom, at + (ps.octave < 0 ? std::max(ps.bottom, 4.0f) + kOctaveOff + 0.7f : ps.bottom));
    }
  for (const Part& part : gSheet.parts)
    if (part.words) bottom = std::max(bottom, staffTop(part.first) + part.wordsAt + kWordH * 0.5f / gSheet.textSp);
  return {top, bottom};
}

// What the texts over the staves need (the chords' names; PageText), and the page laid out with it.
std::string chordName(const Sheet& k, const harmony::ChordSpell& c) {
  return withSigns(harmony::format(writtenChord(c, several() ? 0 : k.written, soundingFifths(k.keyRoot, k.keyScale), k.fifths)));
}
void layTexts(App& a, Sheet& k, float sp) {
  const Song& s = a.doc.song();
  k.textSp = sp;
  k.page.texts.clear();
  ImFont* const font = a.fontBold ? a.fontBold : a.fontRegular;
  for (const auto& span : harmony::resolvedChords(s.harmony)) {
    if (!span.chord || span.end <= k.songAt) continue;
    const float w = font->CalcTextSizeA(theme::kFontBody, 1e9f, 0, chordName(k, span.chord->spell).c_str()).x + std::max(0.0f, 6.0f - notation::kTextApart * sp);
    k.page.texts.push_back({std::max<Tick>(0, span.start - k.songAt), 0, notation::kHeadHalf, w / sp - notation::kHeadHalf});
  }
  // The words, each under the middle of its note's head; a syllable keeps room for its hyphen.
  auto overBar = [&](const Part& part, Tick at) {  // the next one is in a later bar: the hyphen stands clear of the bar line
    const auto& bars = k.page.staves[static_cast<size_t>(part.first)].bars;
    const auto bar = std::upper_bound(bars.begin(), bars.end(), at, [](Tick t, const auto& b) { return t < b.start; });
    return bar != bars.end() && std::none_of(part.places.begin(), part.places.end(), [&](const auto& q) { return q.at > at && q.at < bar->start && !q.word.text.empty() && !q.holds(); });
  };
  for (size_t i = 0; i < k.parts.size(); ++i) {
    const Part& part = k.parts[i];
    const float apart = std::max(0.0f, kFieldPad - notation::kTextApart * sp);
    for (const auto& p : part.places) {
      const bool field = k.typing && i == k.own && p.at == gTyping.at;
      if (!field && (p.word.text.empty() || p.holds())) continue;
      float half = a.fontRegular->CalcTextSizeA(kWordFont, 1e9f, 0, p.word.text.c_str()).x * 0.5f;
      if (field) half = std::max(half, kFieldLeast * 0.5f) + kFieldPad + 1.0f;
      k.page.texts.push_back({p.at, 1 + static_cast<int>(i), half / sp, (half + apart + (!p.word.goesOn ? 0.0f : overBar(part, p.at) ? 12.0f : 7.0f)) / sp});
    }
  }
  std::stable_sort(k.page.texts.begin(), k.page.texts.end(), [](const notation::PageText& x, const notation::PageText& y) { return x.at < y.at; });
  k.plate = notation::plate(k.page, s.ppq);
  k.rowFirst = k.rowRest = -1;
  k.reachTop.assign(k.page.staves.size(), 0.0f), k.reachBottom.assign(k.page.staves.size(), 4.0f);
  for (const auto& bar : k.plate.bars)
    for (size_t st = 0; st < bar.staves.size(); ++st) {
      const auto& ps = bar.staves[st];
      k.reachTop[st] = std::min(k.reachTop[st], ps.octave > 0 ? std::min(ps.top, 0.0f) - kOctaveOff - 0.7f : ps.top);
      k.reachBottom[st] = std::max(k.reachBottom[st], ps.octave < 0 ? std::max(ps.bottom, 4.0f) + kOctaveOff + 0.7f : ps.bottom);
    }
}

const Sheet& sheetOf(App& a, const Pattern& pat, ObjectId ch, ClefMode clef, int fifths, int keyRoot, int keyScale) {
  const Song& s = a.doc.song();
  Sheet& k = gSheet;
  const bool all = a.settings.getBool("score.allChannels");
  const Tick upTo = a.stepRecord && !a.engine.playing() ? a.stepRecorder.cursor + a.stepRecorder.pendingLength() : 0;  // (the page goes on as far as its cursor)
  const Tick songAt = s.harmony.chords.empty() ? 0 : harmonyui::patternOrigin(a, pat.id);  // K-477 H0 (A9)
  const notation::Meter meter{s.patternMeterNum(pat), s.patternMeterDen(pat)};
  const bool typing = gTyping.on && gTyping.pat == pat.id && gTyping.ch == ch;
  if (k.typing != typing || (typing && k.typedAt != gTyping.at)) k.revision = ~0ull;
  k.typing = typing, k.typedAt = gTyping.at;
  if (k.revision == a.doc.revision() && k.pat == pat.id && k.ch == ch && k.clef == static_cast<int>(clef) && k.finest == (gScore.autoFinest ? -2 : gScore.quantIdx) && k.fifths == fifths &&
      k.all == all && k.keyRoot == keyRoot && k.keyScale == keyScale && k.triplets == gScore.triplets && k.exact == gScore.exact && k.written == gScore.written && k.upTo == upTo && k.songAt == songAt && k.meter.num == meter.num && k.meter.den == meter.den)
    return k;
  k.revision = a.doc.revision(), k.pat = pat.id, k.ch = ch, k.clef = static_cast<int>(clef), k.finest = gScore.autoFinest ? -2 : gScore.quantIdx, k.fifths = fifths;
  k.all = all, k.keyRoot = keyRoot, k.keyScale = keyScale;
  k.triplets = gScore.triplets, k.exact = gScore.exact, k.written = gScore.written, k.upTo = upTo, k.songAt = songAt, k.meter = meter;
  k.notes = notesCopy(a, pat.id, ch);
  k.parts.clear();
  for (const Channel& c : s.channels) {
    if (c.id != ch && !all) continue;
    Part part;
    part.ch = c.id, part.name = c.name;
    if (c.id != ch) {
      part.notes = notesCopy(a, pat.id, c.id);
      if (part.notes.empty()) continue;
    } else {
      k.own = k.parts.size();
    }
    k.parts.push_back(std::move(part));
  }
  // The pattern, and always an empty bar after its last note: there is somewhere to write on.
  const Tick barT = std::max<Tick>(1, s.patternBarTicks(pat));
  Tick end = upTo;
  for (const Note& n : k.notes) end = std::max(end, n.start + n.length);
  for (const Part& part : k.parts)
    for (const Note& n : part.notes) end = std::max(end, n.start + n.length);
  const Tick length = std::max<Tick>({barT * 2, s.patternContentLength(pat), (end + barT - 1) / barT * barT + barT});
  gFinest = finestFor(k.notes, s.ppq);
  for (const Part& part : k.parts)
    if (!part.notes.empty()) gFinest = std::max(gFinest, finestFor(part.notes, s.ppq));
  k.chords.clear();
  for (const harmony::Span& x : harmony::resolvedChords(s.harmony))
    if (x.chord) k.chords.push_back({x.start - songAt, x.end - songAt, chordNames(x.chord->spell)});
  k.page = {};
  k.page.meter = meter;
  for (size_t i = 0; i < k.parts.size(); ++i) {
    Part& part = k.parts[i];
    const bool mine = i == k.own;
    const Channel* c = s.channel(part.ch);
    const ClefMode how = mine ? clef : static_cast<ClefMode>(clefFor(c, part.notes));
    const int by = writtenOf(c, static_cast<int>(how));
    part.fifths = mine ? fifths : how == ClefMode::Drums ? 0 : writtenFifths(keyRoot, keyScale, by);
    notation::Layout l;
    if (how == ClefMode::Treble) l.staves = {notation::Clef::Treble};
    if (how == ClefMode::Bass) l.staves = {notation::Clef::Bass};
    if (how == ClefMode::Alto) l.staves = {notation::Clef::Alto};
    if (how == ClefMode::Tenor) l.staves = {notation::Clef::Tenor};
    if (how == ClefMode::Drums) l.staves = {notation::Clef::Drums}, l.kit = mine || !c ? gScore.kit : kitOf(*c);
    l.fifths = part.fifths;
    l.reading.finest = static_cast<notation::Value>(static_cast<int>(notation::Value::Quarter) + gFinest);
    l.reading.triplets = gScore.triplets;
    l.reading.exactLengths = gScore.exact;
    l.by = by, l.soundingFifths = soundingFifths(keyRoot, keyScale);
    l.chordAt = [chords = &k.chords](Tick t) { return chordOver(*chords, t); };
    std::vector<Note> written = mine ? k.notes : part.notes;
    for (Note& n : written) n.pitch = std::clamp(n.pitch + by, 0, 127);
    notation::Page page = notation::engrave(written, meter, s.ppq, length, l);
    part.first = k.page.staves.size(), part.count = page.staves.size();
    for (auto& st : page.staves) {
      if (!mine)
        for (auto& b : st.bars)
          for (auto& e : b.events)
            for (auto& h : e.heads) h.note += kOtherNotes * (i + 1);
      k.page.staves.push_back(std::move(st));
    }
    part.places = notation::wordPlaces(k.page, part.first, part.count, mine ? k.notes : part.notes, mine ? 0 : kOtherNotes * (i + 1));
    part.marks = notation::wordMarks(part.places);
    part.words = !part.marks.empty() || (mine && typing);
  }
  layTexts(a, k, gScore.sp);
  k.textFor = -1;
  k.at.clear();
  return k;
}

// Where the staves stand at this size: a grand staff's two as far apart as ever, the channels under each other with room
// for the notes between them and for the lower one's name.
constexpr float kNameH = 14.0f;  // px
constexpr float kWordClear = 0.5f;  // between the words' line and what is over and under it
void layStaves(float sp) {
  Sheet& k = gSheet;
  k.at.assign(k.page.staves.size(), 0.0f);
  float y = 0;
  for (size_t i = 0; i < k.parts.size(); ++i) {
    Part& part = k.parts[i];
    if (i > 0) {
      const size_t over = part.first - 1;
      const Part& before = k.parts[i - 1];
      const float words = before.words && before.first == over ? before.wordsAt + kWordH * 0.5f / sp : 0.0f;
      y = k.at[over] + std::max({4.0f, k.reachBottom[over], words}) + std::max(4.6f, 1.6f + kNameH / sp - std::min(-1.6f, k.reachTop[part.first]));
    }
    // The words are under its first staff: a grand staff's two make room for them where their notes need it.
    const float half = kWordH * 0.5f / sp;
    part.wordsAt = std::max(4.0f, k.reachBottom[part.first]) + kWordClear + half;
    float apart = kStaffApart;
    if (part.words && part.count > 1) apart = std::max(apart, part.wordsAt + half + kWordClear - std::min(0.0f, k.reachTop[part.first + 1]));
    for (size_t st = part.first; st < part.first + part.count; ++st) k.at[st] = y + static_cast<float>(st - part.first) * apart;
  }
  std::tie(k.top, k.bottom) = reachOf(k.plate, 0, k.plate.bars.size());
}

// The page in rows with this much room for their music (in staff spaces).
const notation::Plate& rowsOf(float first, float rest, int ppq) {
  Sheet& k = gSheet;
  if (k.rowFirst != first || k.rowRest != rest) k.rows = notation::plateRows(k.page, ppq, first, rest), k.rowFirst = first, k.rowRest = rest;
  return k.rows;
}

// ---- The toolbar ----

// Narrower than these the rarer choices are only in the menu: first the clef and the finest value, then the values become
// a list, then the dot, the triplet and the accidentals. In a very narrow window the zoom goes (keys, wheel and the View menu
// have it), then the page view, last the list of values; while step recording the tools instead of it.
constexpr float kWideAt = 880.0f, kValuesAt = 620.0f, kMarksAt = 540.0f;

const char* const kPageHint = i18n::N_("Page view: the music in rows down the page, not in one long line");
constexpr int kClefs = 6;  // ClefMode's
const char* const kClefNames[kClefs] = {C_("clef", "Treble"), C_("clef", "Bass"), C_("clef", "Grand"), C_("clef", "Alto"), C_("clef", "Tenor"), C_("clef", "Drums")};
const char* const kValueNames[5] = {i18n::N_("Whole note"), i18n::N_("Half note"), i18n::N_("Quarter note"), i18n::N_("Eighth note"), i18n::N_("Sixteenth note")};
const char* const kAccidentalNames[3] = {C_("accidental", "Sharp"), C_("accidental", "Flat"), i18n::N_("Natural sign")};
constexpr int kAccidentals[3] = {1, -1, 0};

// A joined row of buttons that draw their own face. Returns the pressed one, or -1.
int signRow(const char* id, int count, float each, const std::function<bool(int)>& on, const std::function<const char*(int)>& hint,
            const std::function<void(int, ImDrawList*, ImVec2, ImU32)>& face, bool enabled = true) {
  const auto& P = pal();
  const float h = ImGui::GetFrameHeight();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p1(p0.x + each * static_cast<float>(count) + 4.0f, p0.y + h);
  dl->AddRectFilled(p0, p1, theme::trackFill(P), theme::radius());
  if (const ImU32 edge = theme::trackEdge(P)) dl->AddRect(p0, p1, edge, theme::radius());
  int pressed = -1;
  ImGui::PushID(id);
  ImGui::BeginGroup();
  for (int i = 0; i < count; ++i) {
    ImGui::PushID(i);
    const ImVec2 q(p0.x + 2.0f + each * static_cast<float>(i), p0.y + 2.0f);
    ImGui::SetCursorScreenPos(q);
    if (ImGui::InvisibleButton("##b", ImVec2(each, h - 4.0f)) && enabled) pressed = i;
    {  // (its English name for the item hooks: the dev "atitem" and the accessibility tree find it by it)
      ImGuiContext& g = *ImGui::GetCurrentContext();
      IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, hint(i), g.LastItemData.StatusFlags);
    }
    const theme::FaceLook look = theme::segmentLook(P, enabled && on(i), enabled && ImGui::IsItemHovered(), enabled && ImGui::IsItemActive());
    if (look.face) dl->AddRectFilled(q, ImVec2(q.x + each, q.y + h - 4.0f), look.face, std::max(0.0f, theme::radius() - 1.0f));
    face(i, dl, ImVec2(std::round(q.x + each * 0.5f), std::round(p0.y + h * 0.5f)), enabled ? look.text : theme::withAlpha(look.text, 0.45f));
    ui::Hint(hint(i));
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::Dummy(ImVec2(p1.x - p0.x, h));
  ImGui::EndGroup();
  ImGui::PopID();
  return pressed;
}

// The new note's values as pictures (0 whole .. 4 sixteenth), and the box they are drawn in.
constexpr ui::Icon kValueIcons[5] = {ui::Icon::NoteWhole, ui::Icon::NoteHalf, ui::Icon::NoteQuarter, ui::Icon::NoteEighth, ui::Icon::NoteSixteenth};
constexpr float kSignBox = 18.0f;

// The length a new note gets, in ticks.
Tick writtenLength(const Song& s) {
  const Tick t = notation::ticksOf(static_cast<notation::Value>(gScore.value), gScore.dotted ? 1 : 0, s.ppq);
  return std::max<Tick>(1, gScore.triplet ? t * 2 / 3 : t);
}
// The grid a click or a drag lands on.
Tick writtenGrid(const Song& s) {
  const Tick fine = std::max<Tick>(1, static_cast<Tick>(s.ppq) >> std::max(gScore.quantIdx, gFinest));
  return gScore.triplet ? std::max<Tick>(1, notation::ticksOf(static_cast<notation::Value>(gScore.value), 0, s.ppq) * 2 / 3) : fine;
}

// Where a note written at `x` (staff spaces) starts: on the beat, or on its own value's place in the beat, in the bar the
// pointer is in; `fine`: on the finest grid.
Tick landing(const Song& s, const Pattern& pat, const notation::Plate& plate, float x, bool fine) {
  const Tick grid = fine || gScore.triplet ? writtenGrid(s)
                                           : std::max<Tick>(1, std::min(notation::ticksOf(static_cast<notation::Value>(gScore.value), 0, s.ppq), s.patternBeatTicks(pat)));
  if (plate.bars.empty()) return 0;
  const auto& bar = plate.bars[plate.barAtX(x)];
  const Tick last = std::max<Tick>(0, (bar.length + grid - 1) / grid - 1);
  const double k = (plate.tickAt(x) - static_cast<double>(bar.start)) / static_cast<double>(grid);
  return bar.start + gl::clampSafe<Tick>(static_cast<Tick>(std::llround(k)), 0, last) * grid;
}

// A length as the toolbar's buttons say it: the nearest plain, dotted or triplet value.
struct Length {
  int value = 2;
  bool dotted = false, triplet = false;
  bool exact = false;
  Tick ticks(int ppq) const {
    const Tick t = notation::ticksOf(static_cast<notation::Value>(value), dotted ? 1 : 0, ppq);
    return std::max<Tick>(1, triplet ? t * 2 / 3 : t);
  }
};
Length lengthOf(Tick t, int ppq) {
  Length best;
  Tick off = -1;
  for (int v = 0; v < 5; ++v)
    for (int k = 0; k < 3; ++k) {
      Length l{v, k == 1, k == 2, false};
      const Tick d = std::abs(l.ticks(ppq) - t);
      if (off < 0 || d < off) best = l, off = d;
    }
  best.exact = off == 0;
  return best;
}

// The selected notes changed by `fn`, in one undo step.
void changeSelected(App& a, const ActiveTarget& tgt, const char* label, const std::function<void(size_t, Note&)>& fn) {
  std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId), moved;
  bool any = false;
  for (size_t i : a.piano.selected) {
    if (i >= list.size()) continue;
    const Note was = list[i];
    fn(i, list[i]);
    any = any || was.length != list[i].length || was.pitch != list[i].pitch || was.muted != list[i].muted || was.writtenAs != list[i].writtenAs;
    moved.push_back(list[i]);
  }
  if (any) writeNotes(a, tgt.patId, tgt.chId, std::move(list), moved, label);
}

// The toolbar's and the menu's value, dot and triplet: for the next note, and for the selected ones.
void chooseValue(App& a, const ActiveTarget& tgt, int value) {
  gScore.value = value;
  const Tick length = writtenLength(a.doc.song());
  changeSelected(a, tgt, "change note length", [length](size_t, Note& n) { n.length = length; });
}
void chooseMark(App& a, const ActiveTarget& tgt, bool triplet) {
  bool& on = triplet ? gScore.triplet : gScore.dotted;
  on = !on;
  (triplet ? gScore.dotted : gScore.triplet) = false;
  const int ppq = a.doc.song().ppq;
  changeSelected(a, tgt, "change note length", [ppq](size_t, Note& n) {
    Length l = lengthOf(n.length, ppq);
    l.dotted = gScore.dotted, l.triplet = gScore.triplet;
    n.length = l.ticks(ppq);
  });
}

// How the selected notes are written: their line or space and sign (a tied note's first head).
std::map<size_t, notation::Written> writtenSelected(const App& a) {
  std::map<size_t, notation::Written> out;
  for (const auto& st : gSheet.page.staves)
    for (const auto& b : st.bars)
      for (const auto& e : b.events)
        for (const auto& hd : e.heads)
          if (a.piano.selected.count(hd.note)) out.emplace(hd.note, hd.written);
  return out;
}
// A sharp, flat or natural for the selected notes, on the line or space each stands on.
void chooseAccidental(App& a, const ActiveTarget& tgt, int accidental) {
  const auto written = writtenSelected(a);
  changeSelected(a, tgt, "change accidental", [&](size_t i, Note& n) {
    const auto w = written.find(i);
    if (w == written.end()) return;
    n.pitch = std::clamp(diatonicToMidi(w->second.step, 0) + accidental - gScore.written, 0, 127);
    // K-657: and it stays written that way.
    spelling::Name own;
    const bool named = notation::soundingName({w->second.step, accidental}, soundingFifths(gSheet.keyRoot, gSheet.keyScale), gScore.written,
                                              writtenFifths(gSheet.keyRoot, gSheet.keyScale, gScore.written), own.letter, own.accidental);
    n.writtenAs = named ? spelling::code(own) : uint8_t{0};
    if (!spelling::counts(n)) n.writtenAs = 0;
  });
}

// The selected notes higher or lower: by semitones, or by steps in the key as the page writes it. All of them or none, so
// that a chord stays the chord.
void moveInKey(App& a, const ActiveTarget& tgt, int steps);
void transposeSelected(App& a, const ActiveTarget& tgt, int by) {
  if (drumKit()) return std::abs(by) == 1 ? moveInKey(a, tgt, by) : void();  // (to the next drum; an octave is none)
  const std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId);
  for (size_t i : a.piano.selected)
    if (i < list.size() && (list[i].pitch + by < 0 || list[i].pitch + by > 127)) return;
  changeSelected(a, tgt, "transpose notes", [by](size_t, Note& n) { n.pitch += by; });
}
void moveInKey(App& a, const ActiveTarget& tgt, int steps) {
  const int fifths = writtenFifths(gSheet.keyRoot, gSheet.keyScale, gScore.written);
  const std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId);
  std::vector<Placed> placed;
  for (size_t i : a.piano.selected)
    if (i < list.size()) placed.push_back({list[i].pitch, list[i].start, list[i].writtenAs});
  if (placed.empty() || clampOn(placed, steps, fifths) != steps) return;
  changeSelected(a, tgt, "transpose notes", [&](size_t, Note& n) { n.pitch = movedOn(n.pitch, n.start, steps, fifths, n.writtenAs); });
}

// The clef a channel is written with: the one chosen for it, else its notes' (the drum staff for Gridline's own kits).
int autoClefOf(App& a, const ActiveTarget& tgt) {
  const Channel* c = a.doc.song().channel(tgt.chId);
  return static_cast<int>(c && ownKit(*c) ? ClefMode::Drums : autoClefForNotes(notesCopy(a, tgt.patId, tgt.chId)));
}
int clefOfChannel(App& a, ObjectId ch) {
  if (const auto dev = gScore.devClef.find(ch); dev != gScore.devClef.end()) return dev->second;
  const Channel* c = a.doc.song().channel(ch);
  return c && c->scoreClef >= 0 ? c->scoreClef : gScore.autoClef;
}
void chooseClef(App& a, const ActiveTarget& tgt, int clef) {  // -1: automatic
  gScore.devClef.erase(tgt.chId);
  if (clef < 0) gScore.autoClef = autoClefOf(a, tgt);
  if (const Channel* c = a.doc.song().channel(tgt.chId); c && c->scoreClef != clef) a.doc.editChannel(tgt.chId, "choose the clef", [&](Channel& ch) { ch.scoreClef = clef; });
}
// The clefs to choose from; the first row leaves it to the notes.
template <class Row>
void clefRows(App& a, const ActiveTarget& tgt, Row row) {
  const Channel* c = a.doc.song().channel(tgt.chId);
  const int chosen = c ? c->scoreClef : -1;
  if (row(i18n::tr("Auto"), chosen < 0)) chooseClef(a, tgt, -1);
  for (int i = 0; i < kClefs; ++i)
    if (row(i18n::tr(kClefNames[i]), chosen == i)) chooseClef(a, tgt, i);
}

// The piano roll's keys, with the same commands, on the notes shown here (they are its notes and its selection). Returns
// a zoom asked for.
float editKeys(App& a, const ActiveTarget& tgt) {
  if (gScore.dragging || gScore.boxing || gScore.eraseButton >= 0) return 1.0f;
  a.editFocus = App::EditFocus::Piano;  // (the Edit menu's commands too)
  a.piano.scoreInFront = true;          // (and the View menu's zoom)
  a.piano.editSel.clear();              // (the piano roll may edit more channels at once: only this one's are in view)
  const Song& s = a.doc.song();
  auto change = [&](const char* label, const std::function<void(Note&)>& fn) {
    if (a.piano.selected.empty()) return;
    std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId), moved;
    for (size_t i : a.piano.selected)
      if (i < list.size()) fn(list[i]), moved.push_back(list[i]);
    writeNotes(a, tgt.patId, tgt.chId, std::move(list), moved, label);
  };
  const bool any = !a.piano.selected.empty();
  if (keys::pressed("piano.delete")) deleteSelectedNotes(a, tgt.patId, tgt.chId);
  if (keys::pressed("piano.selectAll")) menus::editSelectAll(a);
  if (keys::pressed("piano.deselect")) a.piano.selected.clear();
  if (keys::pressed("piano.copy") && any) menus::editCopy(a);
  if (keys::pressed("piano.cut") && any) menus::editCut(a);
  if (keys::pressed("piano.paste")) menus::editPaste(a);
  if (keys::pressed("piano.transposeUp")) transposeSelected(a, tgt, 1);
  if (keys::pressed("piano.transposeDown")) transposeSelected(a, tgt, -1);
  if (keys::pressed("piano.octaveUp")) transposeSelected(a, tgt, 12);
  if (keys::pressed("piano.octaveDown")) transposeSelected(a, tgt, -12);
  if (!a.stepRecord || a.engine.playing()) {  // (GitHub #71: step recording has Left and Right)
    const Tick grid = writtenGrid(s);
    auto shift = [&](Tick by) {
      const std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId);
      for (size_t i : a.piano.selected)
        if (i < list.size()) by = std::max(by, -list[i].start);
      if (by != 0) change("move notes", [by](Note& n) { n.start += by; });
    };
    if (keys::pressed("piano.moveRight")) shift(grid);
    if (keys::pressed("piano.moveLeft")) shift(-grid);
  }
  if (keys::pressed("piano.quickQuantize")) {
    const Tick grid = writtenGrid(s);
    if (!any) menus::editSelectAll(a);
    change("quantize notes", [grid](Note& n) { n.start = (n.start + grid / 2) / grid * grid; });
    if (!any) a.piano.selected.clear();
  }
  // K-707: the command search opens the piano roll for these, and it may be drawn in this very frame: they run once.
  // (The tools and the zoom are each window's own, and reach both.)
  keys::injectedDone({"piano.delete", "piano.selectAll", "piano.deselect", "piano.copy", "piano.cut", "piano.paste", "piano.transposeUp", "piano.transposeDown",
                      "piano.octaveUp", "piano.octaveDown", "piano.moveRight", "piano.moveLeft", "piano.quickQuantize"});
  if (keys::pressed("piano.toolSelect")) gScore.tool = 0;
  if (keys::pressed("piano.toolDraw")) gScore.tool = 1;
  if (keys::pressed("piano.toolDelete")) gScore.tool = 2;
  float zoom = 1.0f;
  if (keys::pressed("piano.zoomIn")) zoom *= 1.2f;
  if (keys::pressed("piano.zoomOut")) zoom /= 1.2f;
  if (keys::pressed("piano.zoomFit")) gScore.bringX = gScore.bringY = 3, zoom = 8.0f / gScore.sp;
  return zoom;
}

// Typing the words begins at the first selected note, else at the first one; or at the place given.
void startWords(App& a, const ActiveTarget& tgt, int place = -1) {
  if (gSheet.parts.empty() || tgt.pat == nullptr) return;
  const auto& places = ownPart().places;
  size_t staff = 0;
  for (size_t i = 0; i < places.size() && place < 0; ++i)
    for (size_t n = 0; n < places[i].notes.size() && place < 0; ++n)
      if (a.piano.selected.count(places[i].notes[n])) place = static_cast<int>(i), staff = places[i].on[n];
  if (place < 0 && !places.empty()) place = 0;
  if (place < 0 || place >= static_cast<int>(places.size())) return;
  const auto& p = places[static_cast<size_t>(place)];
  if (!(p.staves >> staff & 1u)) staff = p.on.front();
  const uint64_t visit = gTyping.visit + 1;
  gTyping = {};
  gTyping.on = true, gTyping.pat = tgt.patId, gTyping.ch = tgt.chId, gTyping.at = p.at, gTyping.staff = staff, gTyping.visit = visit;
  gTyping.focus = 10;
}
void stopWords() {
  gTyping.on = false;
}

void scoreMenu(App& a, const ActiveTarget& tgt) {
  if (ImGui::MenuItem(i18n::tr("Select notes"), nullptr, gScore.tool == 0)) gScore.tool = 0;
  if (ImGui::MenuItem(i18n::tr("Write notes"), nullptr, gScore.tool == 1)) gScore.tool = 1;
  if (ImGui::MenuItem(i18n::tr("Erase notes"), nullptr, gScore.tool == 2)) gScore.tool = 2;
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("New note's value"))) {
    for (int i = 0; i < 5; ++i)
      if (ImGui::MenuItem(i18n::tr(kValueNames[i]), nullptr, gScore.value == i)) chooseValue(a, tgt, i);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Dotted"), nullptr, gScore.dotted)) chooseMark(a, tgt, false);
    if (ImGui::MenuItem(i18n::tr("Triplet"), nullptr, gScore.triplet)) chooseMark(a, tgt, true);
    ImGui::EndMenu();
  }
  ImGui::MenuItem(i18n::tr("Step record"), nullptr, &a.stepRecord);
  ui::Hint("While stopped, the notes you play are written at the red cursor, as long as the chosen value. The right arrow leaves a rest");
  if (ImGui::BeginMenu(i18n::tr("Accidental"), !drumKit() && !a.piano.selected.empty())) {
    for (int i = 0; i < 3; ++i)
      if (ImGui::MenuItem(i18n::tr(kAccidentalNames[i]))) chooseAccidental(a, tgt, kAccidentals[i]);
    ImGui::EndMenu();
  }
  const bool some = tgt.pat && !a.piano.selected.empty();
  if (ImGui::BeginMenu(i18n::tr("Transpose"), some)) {
    if (ImGui::MenuItem(i18n::tr("Up a step in the key"), nullptr, false, !drumKit())) moveInKey(a, tgt, 1);
    if (ImGui::MenuItem(i18n::tr("Down a step in the key"), nullptr, false, !drumKit())) moveInKey(a, tgt, -1);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Transpose up"), keys::label("piano.transposeUp"))) transposeSelected(a, tgt, 1);
    if (ImGui::MenuItem(i18n::tr("Transpose down"), keys::label("piano.transposeDown"))) transposeSelected(a, tgt, -1);
    if (ImGui::MenuItem(i18n::tr("Octave up"), keys::label("piano.octaveUp"), false, !drumKit())) transposeSelected(a, tgt, 12);
    if (ImGui::MenuItem(i18n::tr("Octave down"), keys::label("piano.octaveDown"), false, !drumKit())) transposeSelected(a, tgt, -12);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Mute"), some)) {
    if (ImGui::MenuItem(i18n::tr("Mute"))) changeSelected(a, tgt, "mute notes", [](size_t, Note& n) { n.muted = true; });
    if (ImGui::MenuItem(i18n::tr("Unmute"))) changeSelected(a, tgt, "unmute notes", [](size_t, Note& n) { n.muted = false; });
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Words"), nullptr, gSheet.typing, tgt.pat && !gSheet.notes.empty())) gSheet.typing ? stopWords() : startWords(a, tgt);
  ui::Hint("Type the words of the song under the notes: a space goes to the next note, \"-\" to the next syllable");
  if (ImGui::MenuItem(i18n::tr("Note properties..."), keys::label("piano.properties"), false, some)) {
    a.piano.editSel.clear();  // (only this channel's notes are in view)
    openNoteTool(a, NoteTool::Properties);
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Clef"))) {
    clefRows(a, tgt, [](const char* name, bool on) { return ImGui::MenuItem(name, nullptr, on); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Written for"), !drumKit())) {
    for (size_t i = 0; i < std::size(kWrittenFor); ++i) {
      const WrittenFor& w = kWrittenFor[i];
      if (i == 1 || i == 6) ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr(w.name), nullptr, gScore.written == w.semitones) && gScore.written != w.semitones)
        a.doc.editChannel(tgt.chId, "choose how the notes are written", [&](Channel& ch) { ch.scoreWritten = w.semitones; });
    }
    ImGui::EndMenu();
  }
  ui::Hint("An instrument that reads its part higher or lower than it sounds. Only the writing changes, not the notes.");
  if (ImGui::BeginMenu(i18n::tr("Finest value"))) {
    finestMenu(true);
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Read triplets"), nullptr, gScore.triplets)) gScore.triplets = !gScore.triplets;
    if (ImGui::MenuItem(i18n::tr("Exact lengths"), nullptr, gScore.exact)) gScore.exact = !gScore.exact;
    ui::Hint("Off: short gaps between notes are left out of the writing");
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("All channels"), nullptr, gSheet.all)) a.settings.set("score.allChannels", !gSheet.all);
  ui::Hint("Shows every channel with notes in this pattern, one under the other. Click a channel's staff to edit it.");
  if (ImGui::MenuItem(i18n::tr("Page view"), nullptr, gScore.page)) a.settings.set("score.pageView", !gScore.page);
  ui::Hint(kPageHint);
  const bool follow = a.settings.getBool("ui.autoScrollPattern");
  if (ImGui::MenuItem(i18n::tr("Follow playback"), nullptr, follow)) a.settings.set("ui.autoScrollPattern", !follow);
  if (ImGui::MenuItem(i18n::tr("Open the piano roll"), keys::label("view.pianoRoll"), false, tgt.ch != nullptr)) {
    if (layoutui::active() == layout::Preset::Tracker) trackerview::showPage(a, "Piano roll");
    else a.openPianoRoll(tgt.chId);
  }
  devRackItem("score.openpiano");
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Select all"), keys::label("piano.selectAll"), false, tgt.pat && !gSheet.notes.empty())) {
    a.piano.selected.clear();
    for (size_t i = 0; i < gSheet.notes.size(); ++i) a.piano.selected.insert(i);
  }
  if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("piano.delete"), false, tgt.pat && !a.piano.selected.empty())) deleteSelectedNotes(a, tgt.patId, tgt.chId);
}

// The row of tools. Returns the zoom asked for (1: none).
float toolbar(App& a, const ActiveTarget& tgt) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const float fh = ImGui::GetFrameHeight(), W = ImGui::GetContentRegionAvail().x, right = ImGui::GetCursorPosX() + W;
  const bool wide = W >= kWideAt, values = W >= kValuesAt, marks = W >= kMarksAt;
  float zoomBy = 1.0f;
  menuButton("scmenu", "Score menu: tools, values, clef, reading, view", [&]() { scoreMenu(a, tgt); });
  ImGui::SameLine(0, 4);
  constexpr float kTools = 8.0f + 88.0f, kList = 8.0f + 58.0f, kPage = 8.0f + 32.0f, kZoom = 8.0f + 60.0f, kName = 76.0f;  // each with the gap before it
  const float room = right - ImGui::GetCursorPosX() - kTools - kName;
  const bool page = room >= kList + kPage, zoom = room >= kList + kPage + kZoom;
  const bool tools = room >= kList || !a.stepRecord, list = room >= kList || !tools;  // (step recording needs the value for every note: the tools go for it)
  // The channel, as in the piano roll.
  {
    const float left = kName + room + (tools ? 0.0f : kTools) - (list ? kList : 0.0f) - (page ? kPage : 0.0f) - (zoom ? kZoom : 0.0f);
    const float w = wide || marks ? std::clamp(wide ? W * 0.14f : values ? W - 544.0f : W - 464.0f, kName, 136.0f) : std::clamp(left, 40.0f, 104.0f);  // (what the buttons at this width leave)
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool press = ImGui::InvisibleButton("##scchan", ImVec2(w, fh));  // (a click, Enter, Space or a screen reader's press, as on every list)
    const char* const shown = tgt.ch ? tgt.ch->name.c_str() : i18n::tr("No channel");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, "", shown);
    const bool hov = ImGui::IsItemHovered(), open = ImGui::IsPopupOpen("##scchanpop");
    if (press) ImGui::OpenPopup("##scchanpop");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::RenderFrame(p, ImVec2(p.x + w, p.y + fh), ImGui::GetColorU32(open || hov ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), true, ImGui::GetStyle().FrameRounding);  // (as a combo)
    if (tgt.ch) dl->AddRectFilled(ImVec2(p.x + 6, p.y + 6), ImVec2(p.x + 10, p.y + fh - 6), theme::rgb(tgt.ch->color), 2);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + 16, p.y + ImGui::GetStyle().FramePadding.y), w - 36, P.text, shown);
    ui::drawIcon(dl, ui::Icon::ChevronDown, ImVec2(std::round(p.x + w - 12), std::round(p.y + fh * 0.5f)), 10, P.textDim);
    ui::Hint("The channel shown here and in the piano roll");
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y + fh + 2));
    if (ImGui::BeginPopup("##scchanpop")) {
      for (const auto& c : s.channels) {
        ImGui::PushID(static_cast<int>(c.id));
        const ImVec2 q = ImGui::GetCursorScreenPos();
        const float lh = ImGui::GetTextLineHeight();
        const bool on = c.id == tgt.chId;
        if (ImGui::Selectable("##c", on, 0, ImVec2(std::max(200.0f, w), 0))) a.selectChannel(c.id);
        if (a11ytree::collecting()) a11ytree::node(a11y::Role::ListItem, c.name);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x + 2, q.y + 2), ImVec2(q.x + 6, q.y + lh - 2), theme::rgb(c.color), 2);
        ImGui::GetWindowDrawList()->AddText(ImVec2(q.x + 14, q.y), on ? P.hot : P.text, c.name.c_str());
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
  }
  if (tools) {
    ImGui::SameLine(0, 8);
    constexpr ui::Icon icons[3] = {ui::Icon::ToolSelect, ui::Icon::ToolDraw, ui::Icon::ToolDelete};
    const char* const hints[3] = {i18n::N_("Select and drag notes"), i18n::N_("Write notes: a click on the staff"), i18n::N_("Erase notes: a click on a note")};
    const int k = signRow("tool", 3, 28.0f, [](int i) { return gScore.tool == i; }, [&](int i) { return hints[i]; },
                          [&](int i, ImDrawList* dl, ImVec2 c, ImU32 ink) { ui::drawIcon(dl, icons[i], c, 16, ink); });
    if (k >= 0) gScore.tool = k;
  }
  if (values || list) ImGui::SameLine(0, 8);
  if (values) {
    const int k = signRow("value", 5, 26.0f, [](int i) { return gScore.value == i; }, [](int i) { return kValueNames[i]; },
                          [](int i, ImDrawList* dl, ImVec2 c, ImU32 ink) { ui::drawIconBox(dl, kValueIcons[i], c, kSignBox, ink); });
    if (k >= 0) chooseValue(a, tgt, k);
  } else if (list) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ui::BeginCombo("##scvalue", "", 58)) {
      for (int i = 0; i < 5; ++i)
        if (ImGui::Selectable(i18n::tr(kValueNames[i]), gScore.value == i)) chooseValue(a, tgt, i);
      ImGui::EndCombo();
    }
    ui::Hint(kValueNames[gScore.value]);
    ui::drawIconBox(ImGui::GetWindowDrawList(), kValueIcons[std::clamp(gScore.value, 0, 4)], ImVec2(p.x + 18.0f, std::round(p.y + fh * 0.5f)), kSignBox, P.text);
  }
  if (marks) {
    ImGui::SameLine(0, 8);
    const int m = signRow("mark", 2, 28.0f, [](int i) { return i ? gScore.triplet : gScore.dotted; },
                          [](int i) { return i ? i18n::N_("Write triplets") : i18n::N_("Write dotted notes"); },
                          [](int i, ImDrawList* dl, ImVec2 c, ImU32 ink) { ui::drawIconBox(dl, i ? ui::Icon::NoteTriplet : ui::Icon::NoteDotted, c, kSignBox, ink); });
    if (m >= 0) chooseMark(a, tgt, m == 1);
    ImGui::SameLine(0, 8);
    constexpr ui::Icon signs[3] = {ui::Icon::NoteSharp, ui::Icon::NoteFlat, ui::Icon::NoteNatural};
    const char* const hints[3] = {i18n::N_("Make the selected notes sharp"), i18n::N_("Make the selected notes flat"), i18n::N_("Make the selected notes natural")};
    const auto written = writtenSelected(a);
    auto all = [&](int i) { return std::all_of(written.begin(), written.end(), [&](const auto& w) { return w.second.accidental == kAccidentals[i]; }); };
    const int c = signRow("accidental", 3, 26.0f, all, [&](int i) { return hints[i]; },
                          [&](int i, ImDrawList* dl, ImVec2 at, ImU32 ink) { ui::drawIconBox(dl, signs[i], at, kSignBox, ink); }, !written.empty() && !drumKit());
    if (c >= 0) chooseAccidental(a, tgt, kAccidentals[c]);
  }
  if (wide) {
    ImGui::SameLine(0, 8);
    if (ui::BeginCombo("##scclef", i18n::tr(kClefNames[std::clamp(gScore.clefMode, 0, kClefs - 1)]), 92)) {
      clefRows(a, tgt, [](const char* name, bool on) { return ImGui::Selectable(name, on); });
      ImGui::EndCombo();
    }
    if (tgt.ch && tgt.ch->scoreClef < 0) ui::Hint("Clef of this channel. It is on Auto: chosen from the notes.");
    else ui::Hint("Clef of this channel: treble, bass, a grand staff with both, alto, tenor, or a drum staff");
    ImGui::SameLine(0, 8);
    char finest[64];
    std::snprintf(finest, sizeof finest, i18n::tr("Finest %s"), gScore.autoFinest ? i18n::tr("auto") : kFinestNames[std::clamp(gScore.quantIdx, 0, 3)]);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, FLT_MAX));  // (every row shown)
    if (ui::BeginCombo("##scquant", finest, 116)) {
      finestMenu(false);
      ImGui::Separator();
      ImGui::Checkbox(i18n::tr("Read triplets"), &gScore.triplets);
      ImGui::Checkbox(i18n::tr("Exact lengths"), &gScore.exact);
      ui::Hint("Off: short gaps between notes are left out of the writing");
      ImGui::EndCombo();
    }
    ui::Hint("The shortest value written. Changes the page only, never the notes or the sound");
  }
  if (page) {
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - kPage + 8.0f - (zoom ? kZoom : 0.0f)));
  }
  if (page && signRow("view", 1, 28.0f, [](int) { return gScore.page; }, [](int) { return kPageHint; },
              [](int, ImDrawList* dl, ImVec2 c, ImU32 ink) { ui::drawIcon(dl, ui::Icon::ViewPage, c, 16, ink); }) == 0)
    a.settings.set("score.pageView", !gScore.page);
  if (zoom) {
    ImGui::SameLine(0, 8);
    const int k = signRow("zoom", 2, 28.0f, [](int) { return false; }, [](int i) { return i ? i18n::N_("Zoom in (Ctrl+wheel)") : i18n::N_("Zoom out (Ctrl+wheel)"); },
                          [](int i, ImDrawList* dl, ImVec2 c, ImU32 ink) { ui::drawIcon(dl, i ? ui::Icon::Plus : ui::Icon::Minus, c, 14, ink); });
    if (k >= 0) zoomBy = k ? 1.2f : 1.0f / 1.2f;
  }
  if (gScore.devHeads) std::printf("score toolbar %.1f of %.1f tools %d values %d\n", ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x, right, tools, values || list);
  if (const int z = std::exchange(gScore.devZoom, 0); z != 0) zoomBy = z > 0 ? 1.2f : 1.0f / 1.2f;
  return zoomBy;
}

// ---- The status line ----

std::string valueName(notation::Value v, int dots, bool triplet) {
  const char* const names[6] = {i18n::N_("whole"), i18n::N_("half"), i18n::N_("quarter"), i18n::N_("eighth"), i18n::N_("sixteenth"), i18n::N_("thirty-second")};
  char out[96];
  std::snprintf(out, sizeof out, triplet ? i18n::tr("triplet %s") : dots ? i18n::tr("dotted %s") : "%s", i18n::tr(names[static_cast<size_t>(v)]));
  return out;
}

std::string gStatus;  // what it says (the dev script's "score status")
float gStatusWide[2] = {};  // how wide that is, and the room for it
void statusLine(App& a, const Sheet& sheet, const Pattern& pat, float h) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, fs = theme::kFontLabel, y = theme::textTop(a.fontRegular, fs, p.y, h);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  size_t count = 0;
  size_t only = 0;
  for (size_t i : a.piano.selected)
    if (i < sheet.notes.size()) ++count, only = i;
  std::string left;
  std::string laneKey;  // the key as the chord lane names it, where that is another name than the one here
  float keyWidth = 0;
  if (count == 1) {
    const Note& n = sheet.notes[only];
    const Tick bar = std::max<Tick>(1, s.patternBarTicks(pat)), beat = std::max<Tick>(1, s.patternBeatTicks(pat));
    std::string len;  // as written: one value, or for a tied note its beats
    int pieces = 0;
    for (const auto& st : sheet.page.staves)
      for (const auto& b : st.bars)
        for (const auto& e : b.events)
          for (const auto& hd : e.heads)
            if (hd.note == only && ++pieces == 1) len = valueName(e.value, e.dots, e.tuplet >= 0);
    char buf[64];
    if (pieces != 1) {
      std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(n.length) / static_cast<double>(beat));
      std::string num = buf;
      while (num.back() == '0') num.pop_back();
      if (num.back() == '.') num.pop_back();
      std::snprintf(buf, sizeof buf, i18n::tr("%s beats"), num.c_str());
      len = buf;
    }
    char out[256];
    std::snprintf(out, sizeof out, i18n::tr("Bar %d, beat %d: %s, %s, velocity %d"), static_cast<int>(n.start / bar) + 1, static_cast<int>(n.start % bar / beat) + 1,
                  nameOf(n.pitch, n.start, n.writtenAs).c_str(), len.c_str(), n.velocity);
    left = out;
  } else {
    std::string key = drumKit() ? std::string(i18n::tr("Drums")) : writtenKeyName(sheet.keyRoot, sheet.keyScale, gScore.written);
    if (!drumKit() && key != keySignatureLabel(sheet.keyRoot, sheet.keyScale)) laneKey = keySigns(harmonyui::keyText(s, harmonyui::patternAt(a, pat.id)));
    if (!drumKit()) key = keySigns(key);
    keyWidth = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, key.c_str()).x;
    left = key + "  \xC2\xB7  " + std::to_string(sheet.meter.num) + "/" + std::to_string(sheet.meter.den);
    if (gScore.written > 0) left += "  \xC2\xB7  " + i18n::plural(gScore.written, "sounds %d semitone lower than written", "sounds %d semitones lower than written");
    if (gScore.written < 0) left += "  \xC2\xB7  " + i18n::plural(-gScore.written, "sounds %d semitone higher than written", "sounds %d semitones higher than written");
  }
  float rw = 0;
  const char* const wordKeys = i18n::tr("Space: next note    - : next syllable    Esc: done");
  if (const float need = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, wordKeys).x + 16.0f; sheet.typing && need < w) {
    rw = need;
    if (a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, left.c_str()).x > w - rw - 12.0f) left.clear();  // (narrow: the keys are what one needs now)
    dl->AddText(a.fontRegular, fs, ImVec2(std::round(p.x + w - rw + 16.0f - 4.0f), y), P.textDim, wordKeys);
  } else if (count > 0) {
    const std::string r = i18n::plural(static_cast<long>(count), "%d note selected", "%d notes selected");
    rw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, r.c_str()).x + 16.0f;
    if (count == 1 && a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, left.c_str()).x > w - rw - 12.0f) rw = 0;  // (narrow: what the note is says it already)
    else dl->AddText(a.fontRegular, fs, ImVec2(std::round(p.x + w - rw + 16.0f - 4.0f), y), P.textDim, r.c_str());
  }
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + 4.0f, y), std::max(20.0f, w - rw - 12.0f), P.textDim, left.c_str());
  gStatus = left;
  gStatusWide[0] = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, left.c_str()).x, gStatusWide[1] = w - rw - 12.0f;
  ImGui::Dummy(ImVec2(w, h));
  if (!laneKey.empty() && ImGui::GetIO().MousePos.x < p.x + 4.0f + keyWidth) {
    char tip[256];
    std::snprintf(tip, sizeof tip, i18n::tr("Key in the chord lane: %s"), laneKey.c_str());
    ui::Tooltip(tip);
  }
}

// ---- Drawing the page ----

struct Inks {
  ImU32 staff, bar, sign, chosen, muted, halo, gone, ghost;
};
std::set<size_t> gErased;  // the notes a sweep of the eraser has passed: faint until the button is let go

// Level and upright lines as filled boxes on whole device pixels, so every one is as dark and as wide as the next at any
// interface scale. `at`: the line's middle. The upright one returns its left side.
void level(ImDrawList* dl, float x0, float x1, float at, ImU32 col, float width) {
  const float dpp = pixelgrid::frameScale(), w = pixelgrid::whole(width, dpp), y = pixelgrid::edge(at - w * 0.5f, dpp);
  dl->AddRectFilled(ImVec2(pixelgrid::edge(x0, dpp), y), ImVec2(pixelgrid::edge(x1, dpp), y + w), col);
}
float upright(ImDrawList* dl, float at, float y0, float y1, ImU32 col, float width) {
  const float dpp = pixelgrid::frameScale(), w = pixelgrid::whole(width, dpp), x = pixelgrid::edge(at - w * 0.5f, dpp);
  dl->AddRectFilled(ImVec2(x, pixelgrid::edge(std::min(y0, y1), dpp)), ImVec2(x + w, pixelgrid::edge(std::max(y0, y1), dpp)), col);
  return x;
}
// Their widths beside a staff of this size: the staff's lines, the short lines off it, stems, bar lines.
float staffWidth(float sp) { return std::max(1.0f, sp * 0.11f); }
float ledgerWidth(float sp) { return std::max(1.0f, sp * 0.16f); }
float stemWidth(float sp) { return std::max(1.0f, sp * 0.13f); }
float barWidth(float sp) { return std::max(1.0f, sp * 0.16f); }

// A line whose middle is at exactly these places (ImGui adds half a pixel to a line's).
void line(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float width = 1.0f) {
  dl->AddLine(ImVec2(a.x - 0.5f, a.y - 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), col, width);
}

float tupletFont(float sp) { return std::max(theme::kFontCaption, std::round(sp * 1.45f)); }

// The marks' texts beside a staff of this size (a digit of Inter is 0.62 of its size wide and 0.73 high; two whole pixels
// of room, as text and lines are rounded to whole ones).
notation::MarkText markText(float sp) {
  const float fs = tupletFont(sp) / sp;
  return {0.31f * fs, 0.364f * fs, 0.364f * theme::kFontLabel / sp, std::max(0.25f, 2.6f / sp)};
}

bool mutedNote(const Sheet& sheet, size_t note) {
  if (note < sheet.notes.size()) return sheet.notes[note].muted;
  const size_t part = note / kOtherNotes, at = note % kOtherNotes;
  return part > 0 && part <= sheet.parts.size() && at < sheet.parts[part - 1].notes.size() && sheet.parts[part - 1].notes[at].muted;
}

// One bar of one staff. `at`: the bar line's x and the staff's top line.
void drawBar(App& a, ImDrawList* dl, const Sheet& sheet, const notation::PlateStaff& st, ImVec2 at, float sp, const Inks& ink) {
  namespace sg = scoreglyphs;
  auto X = [&](float x) { return at.x + x * sp; };
  auto Y = [&](float y) { return at.y + y * sp; };
  const float dpp = pixelgrid::frameScale(), stem = pixelgrid::whole(stemWidth(sp), dpp);
  auto stemLeft = [&](float x) { return pixelgrid::edge(X(x) - stem * 0.5f, dpp); };  // (as upright() puts it)
  auto chosen = [&](size_t note) { return a.piano.selected.count(note) > 0; };
  auto inkOf = [&](size_t note) { return gErased.count(note) ? ink.gone : chosen(note) ? ink.chosen : mutedNote(sheet, note) ? ink.muted : ink.sign; };
  const float thin = std::max(1.0f, sp * 0.13f);
  // The short lines off the staff: one for all the heads of a moment that need it (drawn twice it would be darker).
  for (size_t k = 0; k < st.heads.size();) {
    std::map<int, std::pair<float, float>> lines;
    const Tick start = st.heads[k].start;
    auto grow = [&](int l, const notation::HeadMark& h) {
      const float half = (h.value == notation::Value::Whole ? notation::kWholeHalf : notation::kHeadHalf) + 0.42f;
      auto& w = lines.emplace(l, std::make_pair(h.x - half, h.x + half)).first->second;
      w.first = std::min(w.first, h.x - half), w.second = std::max(w.second, h.x + half);
    };
    for (; k < st.heads.size() && st.heads[k].start == start; ++k) {
      const auto& h = st.heads[k];
      for (int l = -1; static_cast<float>(l) >= h.y - 0.01f; --l) grow(l, h);
      for (int l = 5; static_cast<float>(l) <= h.y + 0.01f; ++l) grow(l, h);
    }
    for (size_t j = k; j-- > 0 && st.heads[j].start == start;)  // (a line starts right of the accidental it would run into)
      if (const auto& h = st.heads[j]; h.accidental != notation::kNoAccidental)
        for (auto& [l, w] : lines)
          if (std::fabs(h.y - static_cast<float>(l)) < 1.6f && h.accidentalX < w.first + 0.5f) w.first = std::max(w.first, h.accidentalX + 0.5f + std::max(1.5f / sp, 0.12f));
    for (const auto& [l, w] : lines) level(dl, X(w.first), X(w.second), Y(static_cast<float>(l)), ink.staff, ledgerWidth(sp));
  }
  for (const auto& h : st.heads)
    if (chosen(h.note) && !gErased.count(h.note)) dl->AddCircleFilled(ImVec2(X(h.x), Y(h.y)), sp * 1.15f, ink.halo);
  for (const auto& h : st.heads) {
    const ImU32 c = inkOf(h.note);
    sg::draw(dl, sg::headOf(h.value, h.shape), ImVec2(X(h.x), Y(h.y)), sp, c);
    if (h.accidental != notation::kNoAccidental) sg::draw(dl, sg::accidentalOf(h.accidental), ImVec2(X(h.accidentalX), Y(h.y)), sp, c);
    for (int d = 0; d < h.dots; ++d) dl->AddCircleFilled(ImVec2(X(h.dotX + 0.5f * static_cast<float>(d)), Y(h.dotY)), sp * 0.2f, c);
  }
  auto stemInk = [&](const notation::StemMark& m) {
    for (size_t k = m.head; k < m.head + m.heads && k < st.heads.size(); ++k)
      if (!chosen(st.heads[k].note)) return inkOf(st.heads[k].note);
    return ink.chosen;
  };
  for (const auto& m : st.stems) {
    const ImU32 c = stemInk(m);
    const float dir = m.up ? 1.0f : -1.0f;
    const float left = upright(dl, X(m.x), Y(m.y0 - 0.1f * dir), Y(m.y1), c, stemWidth(sp));
    sg::flags(dl, m.up, m.flags, ImVec2(left, Y(m.y1)), sp, c);
  }
  for (const auto& m : st.beams) {
    bool all = true, none = true;  // of its notes: chosen; being erased (a half beam goes with its own)
    for (size_t k = 0, n = 0; k < st.stems.size() && n < m.stems; ++k)
      if (k >= m.stem) all = all && stemInk(st.stems[k]) == ink.chosen, none = none && stemInk(st.stems[k]) == ink.gone, ++n;
    if (m.stub && m.own < st.stems.size()) none = stemInk(st.stems[m.own]) == ink.gone;
    const float t = (m.up ? 1.0f : -1.0f) * notation::kBeamThick, x0 = stemLeft(m.x0), x1 = stemLeft(m.x1) + stem;
    const ImVec2 q[4] = {ImVec2(x0, Y(m.y0)), ImVec2(x1, Y(m.y1)), ImVec2(x1, Y(m.y1 + t)), ImVec2(x0, Y(m.y0 + t))};
    const ImVec2 r[4] = {q[3], q[2], q[1], q[0]};
    dl->AddConvexPolyFilled(m.up ? q : r, 4, none ? ink.gone : all ? ink.chosen : ink.sign);
  }
  for (const auto& r : st.rests) {
    const float from = r.value == notation::Value::Whole ? r.y - 1.0f : r.y;  // a whole or half rest off the staff keeps a line
    if (r.value <= notation::Value::Half && (from < 0.0f || from > 4.0f)) level(dl, X(r.x - 1.05f), X(r.x + 1.05f), Y(from), ink.staff, ledgerWidth(sp));
    sg::draw(dl, sg::restOf(r.value), ImVec2(X(r.x), Y(r.y)), sp, ink.sign);
    for (int d = 0; d < r.dots; ++d) dl->AddCircleFilled(ImVec2(X(r.x + 1.0f + 0.5f * static_cast<float>(d)), Y(r.y - 0.5f)), sp * 0.2f, ink.sign);
  }
  for (const auto& t : st.ties) sg::tie(dl, X(t.x0), X(t.x1), Y(t.y), t.up, sp, inkOf(t.note));
  const notation::MarkText texts = markText(sp);
  for (const auto& t : st.tuplets) {
    char num[8];
    std::snprintf(num, sizeof num, "%d", t.number);
    const float fs = tupletFont(sp), m = X((t.x0 + t.x1) * 0.5f), y = Y(notation::tupletY(t, texts));
    const float nw = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, num).x;
    dl->AddText(a.fontBold, fs, ImVec2(std::round(m - nw * 0.5f), theme::textTop(a.fontBold, fs, y - sp, 2.0f * sp)), ink.sign, num);
    if (!t.bracket) continue;
    const float d = (t.up ? 0.6f : -0.6f) * sp, gap = nw * 0.5f + 3.0f;
    const float bw = pixelgrid::whole(thin, dpp), xa = pixelgrid::edge(X(t.x0) - bw * 0.5f, dpp), xb = pixelgrid::edge(X(t.x1) - bw * 0.5f, dpp) + bw;  // (its ends' outer sides)
    const float ya = pixelgrid::edge(y - bw * 0.5f, dpp), yb = ya + (d > 0 ? bw : 0.0f);
    dl->AddRectFilled(ImVec2(xa, std::min(yb, yb + d)), ImVec2(xa + bw, std::max(yb, yb + d)), ink.sign);
    dl->AddRectFilled(ImVec2(xb - bw, std::min(yb, yb + d)), ImVec2(xb, std::max(yb, yb + d)), ink.sign);
    if (m - gap > xa) dl->AddRectFilled(ImVec2(xa, ya), ImVec2(pixelgrid::edge(m - gap, dpp), ya + bw), ink.sign);
    if (m + gap < xb) dl->AddRectFilled(ImVec2(pixelgrid::edge(m + gap, dpp), ya), ImVec2(xb, ya + bw), ink.sign);
  }
}

// The keyboard's cursor on the page while the keyboard focus is on it (K-475: Ctrl+F6 to the window, Tab to the notes):
// left and right by the chosen value, up and down by lines and spaces in the key, the rest as in the piano roll. The
// screen reader says what is there. `draw` gets its height in staff spaces from the first staff's top line.
void keyboardCursor(App& a, const ActiveTarget& tgt, int fifths, const std::function<notation::Clef(size_t)>& clefOf, const std::function<void(Tick, float)>& reveal,
                    const std::function<void(const a11y::NoteCursor&, float)>& draw) {
  const ImGuiID id = ImGui::GetItemID();
  const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
  const a11ykeys::GridInput kb = a11ykeys::gridKeys(id, mn, mx, true);
  a11ytree::nodeAt(id, mn, mx, a11y::Role::Grid, i18n::tr(C_("musical notes", "Notes")));
  if (!kb.focused) return;
  const Song& s = a.doc.song();
  const Pattern& pat = *s.pattern(tgt.patId);
  a11y::NoteCursor& c = gScore.cursor;
  const auto& plate = gScore.page ? gSheet.rows : gSheet.plate;
  if (gScore.cursorPat != tgt.patId || gScore.cursorCh != tgt.chId) {  // other notes: at the first one, else in the staff's middle
    gScore.cursorPat = tgt.patId, gScore.cursorCh = tgt.chId;
    c = {0, pitchOn(notation::middleLine(clefOf(ownPart().first)), fifths)};
    if (!gSheet.notes.empty()) {
      const Note& n = *std::min_element(gSheet.notes.begin(), gSheet.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
      c = {n.start, n.pitch};
    }
  }
  const Tick grid = std::max<Tick>(1, gScore.triplet ? writtenGrid(s) : std::min(writtenLength(s), s.patternBeatTicks(pat)));
  if (kb.has) {
    using K = a11y::GridKey;
    if (kb.key == K::Up || kb.key == K::Down) {
      c.pitch = std::clamp(movedOn(c.pitch, c.tick, kb.key == K::Up ? 1 : -1, fifths), 0, 127);
    } else {
      std::vector<Note> list = gSheet.notes;
      const Tick end = plate.bars.empty() ? 0 : plate.bars.back().start + plate.bars.back().length;
      const a11y::GridEdit e = a11y::pianoKey(list, c, kb.key, grid, writtenLength(s), std::clamp(a.piano.lastVelocity, 1, 127), end);
      if (e.changed) {
        const std::vector<Note> chosen = e.select >= 0 ? std::vector<Note>{list[static_cast<size_t>(e.select)]} : std::vector<Note>{};
        writeNotes(a, tgt.patId, tgt.chId, std::move(list), chosen, e.label.c_str());
      } else if (e.select >= 0) {
        a.piano.selected = {static_cast<size_t>(e.select)};
      }
    }
  }
  // Its height: on the staff its note is written on, as the bar's octave line writes it.
  const int step = stepOf(c.pitch, c.tick, fifths);
  const size_t bar = plate.barAt(c.tick), st = ownPart().first + (ownPart().count > 1 && step < 28 ? 1 : 0);
  const int octave = plate.bars.empty() ? 0 : plate.bars[bar].staves[st].octave;
  const float y = staffTop(st) + static_cast<float>(notation::middleLine(clefOf(st)) + 4 + 7 * octave - step) * 0.5f;
  if (kb.has) reveal(c.tick, y);
  a11ykeys::setGridSummary(a11y::describeNote(notesCopy(a, tgt.patId, tgt.chId), c, s.ppq, std::max(1, static_cast<int>(s.patternBarTicks(pat) / std::max(1, s.ppq)))));
  draw(c, y);
}

// The field a word is typed in. Letters stay in it; a space goes to the next note, "-" ends a syllable (with nothing typed: the
// word before is held), Backspace at the start goes back. What comes in at once (a fast typist, a pasted line) goes from note
// to note in the same frame. Every change is in the project at once, one undo step for each word.
struct TypedWords {
  const std::vector<notation::WordPlace>* places = nullptr;
  int place = 0;
  bool pasted = false, done = false, end = false;  // end: typed on after the last note
  std::string queue;
  struct Set {
    int place;
    std::string text;
    bool goesOn;
  };
  std::vector<Set> sets;
};
int typedWords(ImGuiInputTextCallbackData* data) {
  TypedWords& t = *static_cast<TypedWords*>(data->UserData);
  Typing& w = gTyping;
  if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
    ImWchar c = data->EventChar == 0x3000 ? ' ' : data->EventChar;  // (the wide space)
    if (t.queue.empty() && c != ' ' && c != '-') return 0;
    char utf8[5] = {};
    ImTextCharToUtf8(utf8, c);
    t.queue += utf8;
    return 1;
  }
  const auto& places = *t.places;
  std::string text(data->Buf, static_cast<size_t>(data->BufTextLen));
  bool all = false, changed = false;
  auto go = [&](int to) {
    t.place = to;
    text = places[static_cast<size_t>(to)].word.text;
    all = changed = true;
  };
  if (w.load) go(t.place), all = w.all, w.load = false;
  const bool untouched = data->HasSelection() && data->SelectionStart != data->SelectionEnd && std::abs(data->SelectionEnd - data->SelectionStart) == data->BufTextLen;
  bool kept = untouched && !changed;  // only passed by: its hyphen stays too
  bool gap = false;
  for (size_t i = 0; i < t.queue.size() && !t.done; ++i) {
    const char c = t.queue[i];
    const bool again = std::exchange(gap, c == ' ') && c == ' ' && t.pasted;  // (a pasted line's double spaces and line ends)
    if (c == ' ' || c == '-') {
      if (c == ' ' && (std::exchange(w.held, false) || again)) continue;
      const bool hold = c == '-' && (text.empty() || text == "-");
      if (c == '-' || !(kept || all)) t.sets.push_back({t.place, hold ? "-" : text, c == '-'});
      w.held = hold;
      const int next = notation::wordPlaceNext(places, places[static_cast<size_t>(t.place)].at, w.staff, 1);
      if (next >= 0) go(next);
      else if (t.pasted || i + 1 < t.queue.size()) t.done = true;
      else t.end = true, text = hold ? "-" : text, changed = true;  // (the field stays: what is typed next is no shortcut)
      kept = false;
      if (t.done) t.queue.erase(0, i + 1);
      continue;
    }
    if (std::exchange(all, false)) text.clear();
    text += c, changed = true, w.held = false;
  }
  if (!t.done) t.queue.clear();
  if (changed) {
    while (text.size() > singing::kMaxText) text.pop_back();
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, text.c_str());
    data->CursorPos = data->BufTextLen;
    data->SelectionStart = data->SelectionEnd = data->CursorPos;
    if (all) data->SelectAll();
  }
  w.cursor = data->CursorPos, w.marked = data->HasSelection();
  return 0;
}

// `at`: where the middle of a moment's word is.
void typeWords(App& a, const ActiveTarget& tgt, ImDrawList* dl, const std::function<void(Tick, float)>& reveal, const std::function<ImVec2(Tick)>& at, bool dev) {
  Typing& w = gTyping;
  if (!w.on) return;
  const auto& places = ownPart().places;
  TypedWords t;
  t.places = &places, t.place = -1;
  for (size_t i = 0; i < places.size(); ++i)
    if (places[i].at == w.at && (places[i].staves >> w.staff & 1u)) t.place = static_cast<int>(i);
  if (w.pat != tgt.patId || w.ch != tgt.chId || t.place < 0) return stopWords();
  const auto placeOf = [&](int i) -> const notation::WordPlace& { return places[static_cast<size_t>(i)]; };
  if (!w.load && placeOf(t.place).word.text != w.stored) w.load = true, w.all = false;  // (undone, or somebody else wrote it)
  if (w.active) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return ImGui::ClearActiveID(), stopWords();
    if (keys::pressedOverText("edit.undo")) ++w.visit, undoui::undo(a);
    if (keys::pressedOverText("edit.redo")) ++w.visit, undoui::redo(a);
    if (w.cursor == 0 && !w.marked && ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
      if (const int to = notation::wordPlaceNext(places, w.at, w.staff, -1); to >= 0) t.place = to, w.load = true, w.all = false;
    const ImGuiIO& io = ImGui::GetIO();
    t.pasted = io.KeyCtrl || io.KeySuper || (io.KeyShift && ImGui::IsKeyDown(ImGuiKey_Insert));
  }
  const int from = t.place;

  auto wide = [&](const char* text) { return a.fontRegular->CalcTextSizeA(kWordFont, 1e9f, 0, text).x; };
  char buf[singing::kMaxText + 1];
  std::snprintf(buf, sizeof buf, "%s", w.text.c_str());
  const ImVec2 mid = at(w.at);
  const float x0 = std::round(mid.x - std::max(wide(buf), kFieldLeast) * 0.5f) - kFieldPad, y0 = mid.y - std::floor(kWordH * 0.5f);
  dl->ChannelsSplit(2);
  dl->ChannelsSetCurrent(1);
  ImGui::PushFont(a.fontRegular, kWordFont);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kFieldPad, theme::textTop(a.fontRegular, kWordFont, mid.y - 10.0f, 20.0f) - y0));  // (on one line with the words beside it)
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  for (const ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_NavCursor, ImGuiCol_InputTextCursor}) ImGui::PushStyleColor(c, 0);
  ImGui::SetCursorScreenPos(ImVec2(x0, y0));
  ImGui::SetNextItemWidth(wide(buf) + 2.0f * kFieldPad + 60.0f);  // (room for what is typed next: the field drawn is as wide as its text)
  if (w.focus > 0) ImGui::SetKeyboardFocusHere();
  ImGui::InputText("##word", buf, sizeof buf, ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_NoUndoRedo, typedWords, &t);
  a11ytree::node(a11y::Role::TextField, i18n::tr("Words"), buf);
  const bool active = ImGui::IsItemActive();
  ImGui::PopStyleColor(5);
  ImGui::PopStyleVar(2);
  ImGui::PopFont();
  // Its text cursor stands clear of the letter before it.
  if (const ImGuiInputTextState* st = ImGui::GetInputTextState(ImGui::GetItemID()); active && st && st->CursorAnim <= 0.8f + 1.2f * std::floor(std::max(0.0f, st->CursorAnim) / 1.2f)) {
    const std::string before(buf, std::min<size_t>(static_cast<size_t>(std::max(0, w.cursor)), std::strlen(buf)));
    const float cx = x0 + kFieldPad + (before.empty() ? (buf[0] ? -1.0f : 0.0f) : std::ceil(wide(before.c_str())));
    dl->AddRectFilled(ImVec2(cx, y0 + 4.0f), ImVec2(cx + 1.0f, y0 + kWordH - 4.0f), ImGui::GetColorU32(ImGuiCol_InputTextCursor));
  }
  // The field as all others look, exactly round its text and the text cursor.
  const ImRect box(x0, y0, x0 + 2.0f * kFieldPad + std::max(std::ceil(wide(buf)) + 1.0f, kFieldLeast), y0 + kWordH);
  dl->ChannelsSetCurrent(0);
  dl->AddRectFilled(box.Min, box.Max, pal().field, ImGui::GetStyle().FrameRounding);
  ImGui::SetLastItemData(ImGui::GetItemID(), ImGui::GetItemFlags(), ImGui::GetItemStatusFlags(), box);
  ui::FocusRing();
  dl->ChannelsMerge();
  if (dev) std::printf("score field %.1f %.1f %.1f %.1f text %.1f %.1f active %d \"%s\"\n", box.Min.x, box.Min.y, box.Max.x, box.Max.y, x0 + kFieldPad, x0 + kFieldPad + wide(buf), active ? 1 : 0, buf);
  w.text = buf;

  // What was typed, into the project.
  if (active && !w.load) {
    std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId);
    if (list.size() != gSheet.notes.size()) return;
    const std::vector<Note> was = list;
    for (const auto& set : t.sets) notation::setWord(list, placeOf(set.place), set.text, set.goesOn);
    if (!t.done && w.text != placeOf(t.place).word.text) notation::setWord(list, placeOf(t.place), w.text, placeOf(t.place).word.goesOn);
    const bool moved = t.place != from || w.at != placeOf(t.place).at;
    std::vector<Note> chosen;
    for (size_t i : placeOf(t.place).notes) chosen.push_back(list[i]);
    if (list != was) writeNotes(a, tgt.patId, tgt.chId, std::move(list), chosen, "write words", 0x776f726400000000ull + w.visit);
    else if (moved || w.focus > 0) a.piano.selected = {placeOf(t.place).notes.begin(), placeOf(t.place).notes.end()};
    w.stored = w.text;
    if (moved || w.focus > 0) w.at = placeOf(t.place).at, reveal(w.at, staffTop(ownPart().first) + ownPart().wordsAt);
    if (moved || !t.sets.empty()) ++w.visit;
  }
  if (t.done) {
    int left = 0;
    for (size_t i = 0; i < t.queue.size(); ++i) left += t.queue[i] != ' ' && t.queue[i] != '-' && (i == 0 || t.queue[i - 1] == ' ');
    if (left > 0) a.warn(i18n::pluralf(left, "No note left for %d word", "No note left for %d words", left));
    ImGui::ClearActiveID();
    return stopWords();
  }
  if (t.end) a.setHint(i18n::tr("This is the last note"));
  if (active) w.active = true, w.focus = 0;
  else if (w.active || --w.focus <= 0) stopWords();  // (a click elsewhere, Enter)
}

void drawScoreImpl(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const ActiveTarget tgt = resolveTarget(a);

  if (tgt.pat && tgt.chId != kNoId) {
    syncSelectionContext(a, tgt.patId, tgt.chId);
    if (gScore.lastPat != tgt.patId || gScore.lastCh != tgt.chId) {
      gScore.lastPat = tgt.patId;
      gScore.lastCh = tgt.chId;
      if (gScore.picked != tgt.chId) gScore.bringX = gScore.bringY = 3;
      else if (gScore.pick >= 0) a.piano.selected = {static_cast<size_t>(gScore.pick)};
      gScore.kitAt = ~0ull;
      gScore.autoClef = autoClefOf(a, tgt);
      if (std::exchange(gScore.picked, kNoId) == tgt.chId) gScore.lastClef = clefOfChannel(a, tgt.chId);  // (another clef does not move the view either)
    }
    gScore.clefMode = clefOfChannel(a, tgt.chId);
    gScore.written = writtenOf(s.channel(tgt.chId), gScore.clefMode);
  }

  float zoomBy = toolbar(a, tgt);  // from the buttons and the keys: around the middle of the view
  ImGui::Dummy(ImVec2(0, 2));

  if (!tgt.pat || tgt.chId == kNoId) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 100.0f)), "No active pattern",
                   "Select a track and pattern to view its score");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 100.0f)));
    return;
  }

  a.piano.scoreValue = writtenLength(s);
  if (const Channel* c = s.channel(tgt.chId); c && drumKit() && gScore.kitAt != a.doc.revision()) {
    gScore.kitAt = a.doc.revision();
    if (notation::DrumKit k = kitOf(*c); !(k == gScore.kit)) gScore.kit = std::move(k), gSheet.revision = ~0ull;
  }
  const float zoomKeys = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput ? editKeys(a, tgt) : 1.0f;

  // The key of the song here, or the piano roll's scale.
  int keyRoot = a.piano.scaleRoot, keyScale = a.piano.scale;
  if (const ops::KeyAt ka = ops::keyAt(s, harmonyui::patternAt(a, tgt.patId)); ka.found()) keyRoot = ka.root, keyScale = ka.scale;  // K-477 H0 (A9)
  const int keyFifths = drumKit() ? 0 : writtenFifths(keyRoot, keyScale, gScore.written);  // (drums have no key)
  const ClefMode clef = static_cast<ClefMode>(std::clamp(gScore.clefMode, 0, kClefs - 1));
  const Sheet& sheet = sheetOf(a, *s.pattern(tgt.patId), tgt.chId, clef, keyFifths, keyRoot, keyScale);
  const std::vector<Note>& rawNotes = sheet.notes;
  gScore.lastRenderedNotes = static_cast<int>(rawNotes.size());

  const float statusH = 22.0f;
  const ImVec2 canvasAvail = ImGui::GetContentRegionAvail();
  if (const bool now = a.settings.getBool("score.pageView"); now != gScore.page) gScore.page = now, gScore.scrollX = gScore.scrollY = 0, gScore.bringX = gScore.bringY = 3;
  const bool page = gScore.page;
  const float viewW = std::max(120.0f, canvasAvail.x);
  const float canvasW = page ? viewW - scrollbarui::kBarW - 2.0f : viewW;  // (its scrollbar stands beside it)
  const float childH = std::max(110.0f, canvasAvail.y - statusH - ImGui::GetStyle().ItemSpacing.y);
  const float canvasH = page ? childH : childH - scrollbarui::kBarH;  // (the line's scrollbar is under the music)
  const float rulerH = 22.0f;
  const size_t staves = sheet.page.staves.size(), ownFirst = ownPart().first;
  const bool twoStaves = ownPart().count > 1;  // (the edited channel's)
  const float leftW = 26.0f;  // to the staves' left end, in px
  int nKeyAcc = 0;
  for (const Part& part : sheet.parts) nKeyAcc = std::max(nKeyAcc, std::abs(part.fifths));
  const float meterHalf = 0.5f * std::max(scoreglyphs::digitsWidth(sheet.meter.num), scoreglyphs::digitsWidth(sheet.meter.den));
  const float keyAt = 5.1f, meterAt = keyAt + static_cast<float>(nKeyAcc) * 1.05f + 0.36f + meterHalf, headLen = meterAt + meterHalf + 0.66f;

  // K-560: a zoom keeps the music at `x` (in the view) where it is.
  auto headerOf = [&](float sp) { return std::round(leftW + headLen * sp); };
  auto zoomAround = [&](float factor, float x) {
    const float was = gScore.sp;
    gScore.sp = std::clamp(was * factor, 5.0f, 16.0f);
    if (page) return;  // (its rows change: the one at the top stays there)
    gScore.scrollX = (gScore.scrollX + x - headerOf(was)) * (gScore.sp / was) - (x - headerOf(gScore.sp));
    gScore.scrollY *= gScore.sp / was;
  };
  zoomBy *= zoomKeys * std::exchange(a.piano.scoreZoom, 1.0f);  // (the last: the View menu's)
  if (std::exchange(a.piano.scoreFit, false)) gScore.bringX = gScore.bringY = 3, zoomBy = 8.0f / gScore.sp;
  // In rows the widest bar has to fit: the music is never drawn larger than that.
  const float headRest = keyAt + static_cast<float>(nKeyAcc) * 1.05f, rowRight = 16.0f;
  auto mostNow = [&] { return page ? std::max(3.0f, (canvasW - leftW - rowRight - 1.0f) / (headLen + notation::widestBar(sheet.plate))) : 1e9f; };
  float most = mostNow();
  if (zoomBy != 1.0f) gScore.sp = std::min(gScore.sp, std::max(5.0f, most)), zoomAround(zoomBy, (canvasW + headerOf(gScore.sp)) * 0.5f);
  float sp = std::min(gScore.sp, most);
  if (!sheet.page.texts.empty()) {  // (the smaller the music, the wider its texts are beside it)
    const bool known = sheet.textFor == gScore.sp && sheet.textRoom == canvasW;
    if (known) sp = sheet.textSp;
    for (int i = 0; i < 12 && !known; ++i) {
      if (gSheet.textSp != sp) layTexts(a, gSheet, sp);
      most = mostNow();
      if (sp <= most) break;
      sp = most;
    }
    gSheet.textFor = gScore.sp, gSheet.textRoom = canvasW;
  }
  const float headerW = headerOf(sp);
  const bool chords = !s.harmony.chords.empty();
  const float rowLen = (canvasW - leftW - rowRight) / sp;
  const notation::Plate& plate = page ? rowsOf(rowLen - headLen, rowLen - headRest, s.ppq) : sheet.plate;

  // Where the first staff rests, and how far the view scrolls up and down: as the notes and the staves reach.
  layStaves(sp);
  const float sysH = staffTop(staves - 1) + 4.0f;  // in staff spaces, as what follows
  const float nameH = several() ? kNameH / sp + 0.4f : 0.0f;
  const float chordAt = std::min(-kChordOver, sheet.top - 1.6f);
  const float topMost = -nameH + std::min(sheet.top, -1.6f) + (chords ? std::min(0.0f, chordAt - 1.4f - std::min(sheet.top, -1.6f)) : 0.0f);
  const float bottomMost = std::max(sheet.bottom, sysH) + 1.0f;
  const float yRest = std::round(rulerH + std::max(((chords ? kChordOver + 1.2f : 2.6f) + nameH) * sp, (canvasH - rulerH - sysH * sp) * 0.5f));
  float minScrollY = std::min(0.0f, yRest + topMost * sp - rulerH), maxScrollY = std::max(0.0f, yRest + bottomMost * sp - canvasH);
  // The rows. In the page view each has its bar numbers over it (a click there plays, as in the ruler) and as much room
  // as its notes need.
  std::vector<PageRow> rows;
  if (page) {
    float y = 2.0f;
    for (size_t k = 0; k < plate.rows.size(); ++k) {
      const auto [top, bottom] = reachOf(plate, plate.rows[k], plate.rowEnd(k));
      const float over = std::max({2.6f, -top + 0.8f, chords ? std::max(kChordOver, 1.6f - top) + 1.4f : 0.0f, several() ? 1.6f : 0.0f}) + nameH;
      PageRow w;
      w.x0 = plate.rowX(k), w.len = plate.rowWidth(k);
      w.header = k ? std::round(leftW + headRest * sp) : headerW;
      w.strip = y, w.top = std::round(y + rulerH + over * sp);
      y = w.end = std::round(w.top + (std::max(bottom, sysH) + 0.8f) * sp + 8.0f);
      rows.push_back(w);
    }
    minScrollY = 0.0f, maxScrollY = std::max(0.0f, y + 8.0f - canvasH);
    // Other rows than in the frame before: what stood at the top stays there.
    if ((gScore.rowSp != sp || gScore.rowLen != rowLen) && gScore.rowSp > 0 && !rows.empty())
      gScore.scrollY = rows[std::min(plate.rowOf(gScore.topBar), rows.size() - 1)].strip + gScore.topOff * sp / gScore.rowSp;
    gScore.rowSp = sp, gScore.rowLen = rowLen;
  } else {
    rows.push_back({0.0f, plate.width(), headerW, 0.0f, yRest, 0.0f});
  }
  const float contentW = headerW + plate.width() * sp + 24.0f;
  const float maxScroll = page ? 0.0f : std::max(0.0f, contentW - canvasW);

  // K-560: a pattern, channel or clef just chosen: the notes are in view, as in the piano roll. All of them when they
  // fit, else the bar the first one is in, else that note; the staff stays where it rests when that is enough.
  if (gScore.lastClef != gScore.clefMode) gScore.lastClef = gScore.clefMode, gScore.bringY = 3;
  // (a window made higher or lower meanwhile: as if it had opened so, unless the view has been moved since)
  if (!page && gScore.broughtH != canvasH && gScore.scrollY == gScore.broughtY) gScore.bringY = std::max(gScore.bringY, 1);
  const bool brings = gScore.bringY > 0;
  if ((gScore.bringX > 0 || gScore.bringY > 0) && !rawNotes.empty()) {
    size_t firstBar = plate.bars.size(), lastBar = 0;
    for (size_t b = 0; b < plate.bars.size(); ++b)
      for (size_t st = ownFirst; st < ownFirst + ownPart().count && st < plate.bars[b].staves.size(); ++st)
        if (!plate.bars[b].staves[st].heads.empty()) firstBar = std::min(firstBar, b), lastBar = std::max(lastBar, b);
    if (page) {
      if (firstBar < plate.bars.size()) gScore.scrollY = plate.rowOf(firstBar) == 0 || rows[plate.rowOf(lastBar)].end <= canvasH ? 0.0f : rows[plate.rowOf(firstBar)].strip;
    } else if (firstBar < plate.bars.size()) {
      if (gScore.bringX > 0) {
        const auto& last = plate.bars[lastBar];
        gScore.scrollX = headerW + (last.x + last.width) * sp <= canvasW ? 0.0f : plate.bars[firstBar].x * sp;
      }
      if (gScore.bringY > 0) {
        size_t lead = firstBar;  // the first bar with notes from the view's left edge on
        while (lead < lastBar && plate.bars[lead].x * sp < gScore.scrollX - 1.0f) ++lead;
        const notation::HeadMark* first = nullptr;
        float firstAt = 0;
        for (int part = 0; part < 3; ++part) {
          float top = 1e9f, bottom = -1e9f;
          for (size_t b = part ? lead : 0; b < (part ? lead + 1 : plate.bars.size()); ++b)
            for (size_t st = ownFirst; st < ownFirst + ownPart().count && st < plate.bars[b].staves.size(); ++st) {
              const float at = staffTop(st);
              const auto& ps = plate.bars[b].staves[st];
              if (ps.heads.empty()) continue;
              if (part < 2) top = std::min(top, at + ps.top), bottom = std::max(bottom, at + ps.bottom);
              if (part < 2 && ownPart().words) bottom = std::max(bottom, staffTop(ownFirst) + ownPart().wordsAt + kWordH * 0.5f / sp);
              for (const auto& h : ps.heads)
                if (part == 2 && (!first || h.start < first->start)) first = &h, firstAt = at;
            }
          if (part == 2 && first) top = firstAt + first->y - 1.5f, bottom = firstAt + first->y + 1.5f;
          if (top > bottom) continue;
          const float y0 = yRest + top * sp, y1 = yRest + bottom * sp;
          if (part < 2 && y1 - y0 > canvasH - rulerH) continue;
          gScore.scrollY = gl::clampSafe(0.0f, y1 - canvasH, std::max(y1 - canvasH, y0 - rulerH));
          break;
        }
      }
    }
  }
  gScore.bringX = std::max(0, gScore.bringX - 1), gScore.bringY = std::max(0, gScore.bringY - 1);
  gScore.scrollY = gl::clampSafe(gScore.scrollY, minScrollY, maxScrollY);
  if (brings) gScore.broughtY = gScore.scrollY, gScore.broughtH = canvasH;

  // The pattern's own place where the song plays it, as in the piano roll (-1: it does not play now); the view goes along.
  const PlayMode mode = a.engine.mode();
  const double playTick = mode == PlayMode::Live ? -1.0
                                                 : trk::patternPlayPos(s, tgt.patId, mode == PlayMode::Song, a.engine.pattern(), a.engine.position());
  // The play line stands just left of the notes it is about to play.
  auto playX = [&](double tick) { return plate.lineOf(tick) * sp; };
  if (playTick >= 0 && a.engine.playing() && a.settings.getBool("ui.autoScrollPattern") && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (page) {  // the page turns: the row that plays goes to the top once it is not all in view
      const PageRow& w = rows[std::min(plate.rowOf(plate.barAtX(plate.lineOf(playTick))), rows.size() - 1)];
      if (w.strip < gScore.scrollY - 0.5f || w.end > gScore.scrollY + canvasH) gScore.scrollY = gl::clampSafe(w.strip, minScrollY, maxScrollY);
    } else {
      gScore.scrollX = ops::followScroll(gScore.scrollX, playX(playTick), canvasW - headerW);
    }
  }
  gScore.scrollX = gl::clampSafe(gScore.scrollX, 0.0f, maxScroll);

  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.well));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  if (ImGui::BeginChild("##scorecanvas", ImVec2(viewW, childH), ImGuiChildFlags_Borders,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + canvasW, p0.y + canvasH);
    // A row's places: where the plate's x = 0 would be for it, its first staff's top line, its bar numbers' top.
    auto musicOf = [&](const PageRow& w) { return p0.x + w.header - std::round(gScore.scrollX) - w.x0 * sp; };
    auto topOf = [&](const PageRow& w) { return p0.y + w.top - std::round(gScore.scrollY) + 0.5f; };
    auto stripOf = [&](const PageRow& w) { return page ? p0.y + w.strip - std::round(gScore.scrollY) : p0.y; };
    auto rowOfBar = [&](size_t bar) -> const PageRow& { return rows[page ? std::min(plate.rowOf(bar), rows.size() - 1) : 0]; };
    auto clefOf = [&](size_t st) { return st < sheet.page.staves.size() ? sheet.page.staves[st].clef : notation::Clef::Treble; };

    if (ImGui::IsWindowHovered() && (ImGui::GetIO().MouseWheel != 0.0f || ImGui::GetIO().MouseWheelH != 0.0f)) {
      gScore.bringX = gScore.bringY = 0;
      const ImGuiIO& io = ImGui::GetIO();
      const float wx = io.MouseWheelH, wy = io.MouseWheel;
      const bool overRuler = io.MousePos.y < p0.y + rulerH;
      if (page && wy != 0.0f && !io.KeyCtrl && !io.KeySuper) gScore.scrollY = gl::clampSafe(gScore.scrollY - wy * 60.0f, minScrollY, maxScrollY);
      else if (wx != 0.0f) gScore.scrollX -= wx * 48.0f;
      else if (wy != 0.0f && (io.KeyCtrl || io.KeySuper)) zoomAround(wy > 0 ? 1.12f : 0.89f, std::max(headerW, io.MousePos.x - p0.x));
      else if (wy != 0.0f && !io.KeyShift && !overRuler && maxScrollY - minScrollY > 2.0f * sp) gScore.scrollY = gl::clampSafe(gScore.scrollY - wy * 40.0f, minScrollY, maxScrollY);
      else if (wy != 0.0f) gScore.scrollX -= wy * 40.0f;  // (next to nothing above or below to see, over the ruler, or Shift)
      gScore.scrollX = std::max(0.0f, gScore.scrollX);
    }

    Inks ink;
    ink.staff = theme::mix(P.well, P.text, P.dark ? 0.52f : 0.58f);  // (solid: where lines cross nothing is darker)
    ink.bar = theme::mix(P.well, P.text, 0.80f);
    ink.sign = P.text;
    ink.chosen = theme::accentInk(P, P.hot, {P.well});
    ink.muted = P.textFaint;
    ink.halo = theme::withAlpha(ink.chosen, 0.22f);
    ink.gone = theme::mix(P.well, P.text, 0.25f);
    ink.ghost = theme::mix(P.well, P.text, 0.52f);
    Inks other = ink;  // the channels that are not edited, a little paler
    other.sign = theme::mix(P.well, P.text, P.dark ? 0.66f : 0.70f);
    gErased = stepnotes::places(rawNotes, gScore.erased);
    dl->AddRectFilled(p0, p1, P.well);
    if (!page) dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + rulerH), P.surface900);
    const bool devHeads = std::exchange(gScore.devHeads, false);
    float lineX = -1.0f, endAt = -1.0f;
    const float musicTop = page ? p0.y : p0.y + rulerH;  // (the page's rows go to the view's top)

    // Scrolls so that a moment (and a height on it, in staff spaces from the first staff; 1e9: none) is in view from the next frame on.
    auto reveal = [&](Tick tick, float y) {
      gScore.bringX = gScore.bringY = 0;
      const float x = plate.lineOf(static_cast<double>(tick)) * sp, room = canvasW - headerW;
      const PageRow& w = rowOfBar(plate.barAt(tick));
      if (page) {
        if (w.strip < gScore.scrollY) gScore.scrollY = w.strip;
        else if (w.end > gScore.scrollY + canvasH) gScore.scrollY = std::min(w.strip, w.end - canvasH);
        return;
      }
      if (x < gScore.scrollX || x > gScore.scrollX + room - 6.0f * sp) gScore.scrollX = gl::clampSafe(x - room * 0.3f, 0.0f, maxScroll);
      if (y > 1e8f) return;
      const float at = yRest + y * sp;
      if (at - 2.0f * sp < gScore.scrollY + rulerH) gScore.scrollY = at - 2.0f * sp - rulerH;
      else if (at + 2.0f * sp > gScore.scrollY + canvasH) gScore.scrollY = at + 2.0f * sp - canvasH;
    };

    for (size_t row = 0; row < rows.size(); ++row) {
    const PageRow& at = rows[row];
    const float musicX0 = musicOf(at), yTop = topOf(at), stripY = stripOf(at);
    if (page && !devHeads && (yTop - at.top + at.end < p0.y || stripY > p1.y)) continue;  // (not in view)
    auto staffY = [&](size_t st) { return yTop + staffTop(st) * sp; };
    const size_t rowFirst = page ? plate.rows[row] : 0, rowEnd = page ? plate.rowEnd(row) : plate.bars.size();

    // The bar lines meet the outer sides of the staff's outer lines.
    const float dpp = pixelgrid::frameScale(), staffW = pixelgrid::whole(staffWidth(sp), dpp), sysTop = pixelgrid::edge(yTop - staffW * 0.5f, dpp);
    const float sysBottom = staffY(staves - 1) + 4.0f * sp;
    const float sysEnd = pixelgrid::edge(sysBottom - staffW * 0.5f, dpp) + staffW;
    auto partEnds = [&](const Part& part) {  // (bar lines are drawn through each channel's staves, not from one channel to the next)
      const float bottom = staffY(part.first + part.count - 1) + 4.0f * sp;
      return std::make_pair(pixelgrid::edge(staffY(part.first) - staffW * 0.5f, dpp), pixelgrid::edge(bottom - staffW * 0.5f, dpp) + staffW);
    };
    const float musicEnd = std::floor(musicX0 + (at.x0 + at.len) * sp) + 1.0f;
    auto staffLines = [&](size_t st, float x0, float x1) {
      for (int l = 0; l < 5; ++l) level(dl, x0, x1, staffY(st) + static_cast<float>(l) * sp, ink.staff, staffWidth(sp));
    };

    // The music, right of the clefs and below the ruler; only the bars in view. Where it goes on past an edge it fades
    // out (edgeFade, which draws the staff's lines there).
    const float viewX = pixelgrid::edge(p0.x + at.header, dpp), fadeW = pixelgrid::whole(3.0f * sp, dpp);
    const bool fadeLeft = gScore.scrollX > 0.5f, fadeRight = !page && musicEnd > p1.x + 0.5f;
    dl->PushClipRect(ImVec2(page ? p0.x : viewX, musicTop), p1, true);
    for (size_t st = 0; st < staves; ++st) {  // (past the clip: no faded end at the clefs)
      staffLines(st, fadeLeft ? viewX + fadeW : viewX - 4.0f, fadeRight ? p1.x - fadeW : musicEnd);
    }
    const size_t from = page ? rowFirst : plate.barAtX((viewX - musicX0) / sp - 2.0f), to = page ? rowEnd - 1 : plate.barAtX((p1.x - musicX0) / sp + 2.0f);
    const size_t drawFrom = from > rowFirst ? from - 1 : from;
    for (size_t b = drawFrom; b < plate.bars.size() && b <= to; ++b) {
      const auto& bar = plate.bars[b];
      const float x0 = musicX0 + bar.x * sp, x1 = std::floor(x0 + bar.width * sp + 0.01f) + 0.5f;
      for (size_t st = 0; st < bar.staves.size(); ++st) {
        drawBar(a, dl, sheet, bar.staves[st], ImVec2(x0, staffY(st)), sp, ownPart().has(st) ? ink : other);
        const ImU32 marks = ownPart().has(st) ? ink.sign : other.sign;
        // Written nearer: "8va" or "15ma" and a dashed line over it, "8vb" or "15mb" under it, over all its bars in one.
        if (bar.staves[st].octave == 0) continue;
        const notation::OctaveLine o = notation::octaveLine(plate, st, b, rowFirst, rowEnd, markText(sp));
        if (b != o.first && b != drawFrom) continue;  // (drawn with its first bar in view)
        const auto& heads = plate.bars[o.first].staves[st].heads;
        const float y = std::floor(staffY(st) + o.y * sp) + 0.5f, fs = theme::kFontLabel;
        const char* text = o.octaves == 1 ? "8va" : o.octaves == 2 ? "15ma" : o.octaves == -1 ? "8vb" : "15mb";
        float x = std::round(musicX0 + (plate.bars[o.first].x + (heads.empty() ? 0.4f : heads.front().x - notation::kHeadHalf)) * sp);
        dl->AddText(a.fontBold, fs, ImVec2(x, theme::textTop(a.fontBold, fs, y - 10.0f, 20.0f)), marks, text);
        x += a.fontBold->CalcTextSizeA(fs, 1e9f, 0, text).x + 4.0f;
        const float xe = std::floor(musicX0 + (plate.bars[o.last].x + plate.bars[o.last].width - 0.5f) * sp) + 0.5f;
        if (xe < x + 3.0f) continue;
        for (float d = x + 7.0f * std::max(0.0f, std::floor((p0.x - x) / 7.0f)); d < std::min(xe, p1.x); d += 7.0f)
          line(dl, ImVec2(d, y), ImVec2(std::min(d + 4.0f, xe), y), marks, 1.2f);
        line(dl, ImVec2(xe, y), ImVec2(xe, y + (o.octaves > 0 ? 0.8f : -0.8f) * sp), marks, 1.2f);
      }
      if (b + 1 == plate.bars.size()) {  // the end
        const float right = pixelgrid::edge(x1 + 0.5f, dpp), thick = pixelgrid::whole(0.5f * sp, dpp, 2.0f), gap = pixelgrid::whole(0.4f * sp, dpp, 2.0f);
        const float thin = pixelgrid::whole(barWidth(sp), dpp);
        for (const Part& part : sheet.parts) {
          const auto [y0, y1] = partEnds(part);
          dl->AddRectFilled(ImVec2(right - thick, y0), ImVec2(right, y1), ink.bar);
          dl->AddRectFilled(ImVec2(right - thick - gap - thin, y0), ImVec2(right - thick - gap, y1), ink.bar);
        }
      } else {
        for (const Part& part : sheet.parts) upright(dl, x1, partEnds(part).first, partEnds(part).second, ink.bar, barWidth(sp));
      }
    }
    // K-102: the song's chords over the staff, as a lead sheet writes them (a symbol is cut where the next one starts).
    if (chords) {
      ImFont* cf = a.fontBold ? a.fontBold : a.fontRegular;
      const float cfs = theme::kFontBody;
      const float over = page ? std::min(-kChordOver, reachOf(plate, rowFirst, rowEnd).first - 1.6f) : chordAt;
      const float cy = theme::textTop(cf, cfs, yTop + over * sp - 10.0f, 20.0f);
      const Tick begin = plate.bars.empty() ? 0 : plate.bars[rowFirst].start, end = plate.bars.empty() ? 0 : plate.bars[rowEnd - 1].start + plate.bars[rowEnd - 1].length;
      const auto spans = harmony::resolvedChords(s.harmony);
      for (size_t c = 0; c < spans.size(); ++c) {
        const auto& span = spans[c];
        const Tick t0 = span.start - sheet.songAt, t1 = span.end - sheet.songAt;
        if (t1 <= 0 || t0 >= end || (row > 0 && t0 < begin)) continue;  // (a chord is written where it starts)
        const float x0 = std::round(musicX0 + (plate.xOf(static_cast<double>(std::max<Tick>(0, t0))) - notation::kHeadHalf) * sp);
        const Tick until = c + 1 < spans.size() ? spans[c + 1].start - sheet.songAt : end;  // (the name may stand on after its chord's end)
        const float x1 = until >= end ? musicEnd + 60.0f : musicX0 + (plate.xOf(static_cast<double>(until)) - notation::kHeadHalf) * sp - 4.0f;
        if (x1 < viewX || x0 > p1.x || x1 - x0 < 8) continue;
        const std::string sym = chordName(sheet, span.chord->spell);
        if (devHeads) std::printf("score chord %s x %.1f wide %.1f of %.1f\n", sym.c_str(), x0, cf->CalcTextSizeA(cfs, 1e9f, 0, sym.c_str()).x, x1 - x0);
        ImGui::PushClipRect(ImVec2(std::max(x0, viewX), cy - 2), ImVec2(x1, cy + cfs + 6), true);
        dl->AddText(cf, cfs, ImVec2(x0, cy), P.text, sym.c_str());
        ImGui::PopClipRect();
      }
    }
    // The words, each under its note, with what goes on after it: hyphens to the next syllable, or a line under the notes it is held over.
    const Tick rowStart = plate.bars.empty() ? 0 : plate.bars[rowFirst].start, rowStop = plate.bars.empty() ? 0 : plate.bars[rowEnd - 1].start + plate.bars[rowEnd - 1].length;
    for (const Part& part : sheet.parts) {
      if (!part.words) continue;
      const bool mine = part.has(ownFirst);
      const float mid = std::round(staffY(part.first) + part.wordsAt * sp), base = mid + 5.0f;
      auto xAt = [&](int place) { return musicX0 + plate.xOf(static_cast<double>(part.places[static_cast<size_t>(place)].at)) * sp; };
      auto halfOf = [&](int place) {
        const auto& p = part.places[static_cast<size_t>(place)];
        const float half = a.fontRegular->CalcTextSizeA(kWordFont, 1e9f, 0, p.word.text.c_str()).x * 0.5f;
        return mine && sheet.typing && p.at == gTyping.at ? std::max(half, kFieldLeast * 0.5f) + kFieldPad : half;
      };
      for (const auto& m : part.marks) {
        const auto& p = part.places[m.place];
        const Tick until = m.to >= 0 ? part.places[static_cast<size_t>(m.to)].at : p.at;
        if (p.at >= rowStop || until < rowStart) continue;
        const ImU32 ci = p.muted ? ink.muted : mine ? ink.sign : other.sign;
        const bool here = p.at >= rowStart;
        const float half = halfOf(static_cast<int>(m.place)), left = std::round(xAt(static_cast<int>(m.place)) - half);
        if (here && !(mine && sheet.typing && p.at == gTyping.at)) dl->AddText(a.fontRegular, kWordFont, ImVec2(left, theme::textTop(a.fontRegular, kWordFont, mid - 10.0f, 20.0f)), ci, m.text.c_str());
        if (here && devHeads) std::printf("score word %s part %s x %.1f %.1f y %.1f muted %d\n", m.text.c_str(), part.name.c_str(), left, left + 2.0f * half, mid, p.muted ? 1 : 0);
        if (m.after == notation::WordMark::After::None) continue;
        const bool ends = until < rowStop;  // in this row
        const float x0 = here ? left + 2.0f * half + 3.0f : musicX0 + at.x0 * sp + 2.0f;
        if (m.after == notation::WordMark::After::Line) {
          const float x1 = ends ? xAt(m.to) + notation::kHeadHalf * sp : musicEnd - 0.5f * sp;
          if (x1 < x0 + 4.0f) continue;
          level(dl, x0, x1, base, ci, 1.0f);
          if (devHeads) std::printf("score held %s x %.1f %.1f y %.1f\n", m.text.c_str(), x0, x1, base);
          continue;
        }
        constexpr float kHyphen = 4.0f, kHyphenOff = 7.0f, kHyphens = 72.0f;  // its width, and how far they are from each other where there is much room
        const float x1 = m.to < 0 ? x0 + kHyphen : ends ? xAt(m.to) - halfOf(m.to) - 3.0f : musicEnd - 0.5f * sp;
        if (x1 < x0 + kHyphen - 0.5f) continue;
        const int n = std::max(1, static_cast<int>((x1 - x0) / kHyphens));
        for (int k = 0; k < n; ++k) {
          float c = x0 + (x1 - x0) * (static_cast<float>(k) + 0.5f) / static_cast<float>(n), line = -1.0f;
          // Beside a bar line, not on it or touching it: on the side with more room.
          for (size_t b = rowFirst; b < rowEnd; ++b)
            if (const float lx = musicX0 + plate.bars[b].x * sp; lx > x0 && lx < x1 && std::fabs(lx - c) < kHyphenOff) line = lx;
          if (line >= 0) c = line - x0 > x1 - line ? std::max((x0 + line) * 0.5f, line - kHyphenOff) : std::min((line + x1) * 0.5f, line + kHyphenOff);
          c = std::round(c);
          level(dl, c - kHyphen * 0.5f, c + kHyphen * 0.5f, mid + 1.0f, ci, 1.0f);
          if (devHeads) std::printf("score hyphen %s x %.1f in %.1f %.1f line %.1f\n", m.text.c_str(), c, x0, x1, line);
        }
      }
    }
    // Music that goes on past an edge fades out there: a sign cut in two reads as a fault. The staff's lines go on.
    auto edgeFade = [&](float edge, float in) {
      const ImU32 solid = P.well | IM_COL32_A_MASK, clear = P.well & ~IM_COL32_A_MASK;
      const float x0 = pixelgrid::edge(std::min(edge, in), dpp), x1 = pixelgrid::edge(std::max(edge, in), dpp);
      dl->AddRectFilledMultiColor(ImVec2(x0, musicTop + 1.0f), ImVec2(x1, p1.y), edge < in ? solid : clear, edge < in ? clear : solid, edge < in ? clear : solid, edge < in ? solid : clear);
      dl->PushClipRect(ImVec2(x0 - 1.0f, p0.y + rulerH), ImVec2(x1 + 1.0f, p1.y), true);  // (a clip may end a device pixel early)
      for (size_t st = 0; st < staves; ++st) staffLines(st, x0 - 4.0f, x1 + 4.0f);
      dl->PopClipRect();
    };
    if (fadeLeft) edgeFade(viewX, viewX + fadeW);
    if (fadeRight) edgeFade(p1.x, p1.x - fadeW);
    dl->PopClipRect();

    // The clefs, the key and the metre stay at the left.
    dl->PushClipRect(ImVec2(p0.x, musicTop), ImVec2(viewX + 1.0f, p1.y), true);  // (as above: the staff's lines go on without a gap)
    if (!page) dl->AddRectFilled(ImVec2(p0.x, p0.y + rulerH), ImVec2(viewX, p1.y), P.well);
    const float hx = p0.x + leftW;
    for (size_t st = 0; st < staves; ++st) {
      const float y = staffY(st);
      staffLines(st, hx, viewX + 4.0f);
      struct ClefAt {
        scoreglyphs::Sign sign;
        float x, y;
      };
      static constexpr ClefAt kClefAt[5] = {{scoreglyphs::Sign::TrebleClef, 2.3f, 3.0f}, {scoreglyphs::Sign::BassClef, 2.2f, 1.0f}, {scoreglyphs::Sign::MiddleClef, 2.3f, 2.0f},
                                            {scoreglyphs::Sign::MiddleClef, 2.3f, 1.0f}, {scoreglyphs::Sign::DrumClef, 2.0f, 2.0f}};  // notation::Clef's
      const ClefAt& ca = kClefAt[static_cast<size_t>(clefOf(st))];
      scoreglyphs::draw(dl, ca.sign, ImVec2(hx + ca.x * sp, y + ca.y * sp), sp, ink.sign);
      const int fifthsHere = std::find_if(sheet.parts.begin(), sheet.parts.end(), [&](const Part& part) { return part.has(st); })->fifths;
      if (fifthsHere != 0) {
        const auto steps = notation::signatureSteps(clefOf(st), fifthsHere);
        const int top = notation::middleLine(clefOf(st)) + 4;
        for (size_t k = 0; k < steps.size(); ++k)
          scoreglyphs::draw(dl, fifthsHere > 0 ? scoreglyphs::Sign::Sharp : scoreglyphs::Sign::Flat,
                            ImVec2(hx + (keyAt + static_cast<float>(k) * 1.05f) * sp, y + static_cast<float>(top - steps[k]) * 0.5f * sp), sp, ink.sign);
      }
      // The metre: two figures from the outer lines towards the middle one, which shows between them with a little air.
      const float dpp = pixelgrid::frameScale();
      // (Half a figure is a whole number of pixels, and the two stand as far from that line: no edge falls between two pixels.)
      const float mid = y + 2.0f * sp, air = pixelgrid::whole(staffWidth(sp), dpp) * 0.5f + pixelgrid::whole(std::max(1.0f, sp * 0.12f), dpp);
      const float size = std::floor((sp - air * 0.5f) * dpp) / dpp;
      for (int k = 0; k < 2 && row == 0; ++k)  // (the first row only: it holds on)
        scoreglyphs::digits(dl, k ? sheet.meter.den : sheet.meter.num, ImVec2(hx + meterAt * sp, mid + (k ? 1.0f : -1.0f) * (air + size)), size, ink.sign, a.fontBold);
    }
    upright(dl, hx + 0.5f, sysTop, sysEnd, ink.bar, barWidth(sp));
    for (const Part& part : sheet.parts)
      if (part.count > 1) scoreglyphs::brace(dl, hx - 5.0f, staffY(part.first), staffY(part.first + part.count - 1) + 4.0f * sp, sp, ink.sign);
    dl->PopClipRect();
    // Whose staves they are, over each channel's first one.
    if (several()) {
      const float rowTop = page ? reachOf(plate, rowFirst, rowEnd).first : sheet.top;
      dl->PushClipRect(ImVec2(p0.x, musicTop), p1, true);
      for (const Part& part : sheet.parts) {
        const bool mine = part.has(ownFirst);
        const float over = part.first ? std::min(-1.6f, sheet.reachTop[part.first]) : chords ? std::min(-kChordOver, rowTop - 1.6f) - 1.0f : std::min(-1.6f, rowTop);
        const float y = std::round(staffY(part.first) + (over - 0.4f) * sp - kNameH);
        const float nameX = hx + 6.0f;  // (clear of the line at the staves' left end)
        ImFont* font = mine ? a.fontBold : a.fontRegular;
        dl->AddText(font, theme::kFontLabel, ImVec2(nameX, theme::textTop(font, theme::kFontLabel, y, kNameH)), mine ? P.text : P.textDim, part.name.c_str());
        if (devHeads) std::printf("score part %s own %d y %.1f staff %.1f x %.1f line %.1f\n", part.name.c_str(), mine ? 1 : 0, y, staffY(part.first), nameX, hx + 0.5f);
      }
      dl->PopClipRect();
    }

    // The ruler: bar numbers, and the line under it all the way.
    if (!page) line(dl, ImVec2(p0.x, p0.y + rulerH + 0.5f), ImVec2(p1.x, p0.y + rulerH + 0.5f), P.lineStrong);
    dl->PushClipRect(ImVec2(page ? p0.x : viewX, p0.y), p1, true);
    for (size_t b = from; b < plate.bars.size() && b <= to; ++b) {
      const float x = std::floor(musicX0 + plate.bars[b].x * sp) + 0.5f;
      if (b > 0 && !page) line(dl, ImVec2(x, p0.y + rulerH - 8.0f), ImVec2(x, p0.y + rulerH), P.lineStrong);
      const std::string n = std::to_string(b + 1);
      dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(x + 5.0f, theme::textTop(a.fontRegular, theme::kFontLabel, stripY, rulerH - 6.0f)), P.textDim, n.c_str());  // (clear of the play mark)
    }
    // Where the pattern ends, as in the piano roll's ruler.
    const Tick patEnd = s.patternContentLength(*s.pattern(tgt.patId));
    float endX = plate.width();
    for (const auto& bar : plate.bars)
      if (patEnd >= bar.start && patEnd < bar.start + bar.length) endX = patEnd == bar.start ? bar.x : plate.lineOf(static_cast<double>(patEnd));
    // (Where a row ends and the next one starts it is the first one's.)
    auto inRow = [&](float x) { return !page || (x >= at.x0 && (x < at.x0 + at.len || row + 1 == rows.size())); };
    const bool endHere = !page || (endX > at.x0 && endX <= at.x0 + at.len + 0.01f);
    endX = std::floor(musicX0 + endX * sp) + 0.5f;
    if (endHere) endAt = endX;
    if (endHere && endX >= viewX && endX <= p1.x) dl->AddTriangleFilled(ImVec2(endX - 5.0f, stripY + rulerH - 8.0f), ImVec2(endX + 5.0f, stripY + rulerH - 8.0f), ImVec2(endX, stripY + rulerH - 1.0f), P.textFaint);
    if (playTick >= 0 && inRow(plate.lineOf(playTick))) {
      const float px = std::round(musicX0 + playX(playTick)) + 0.5f;
      if (px >= viewX && px <= p1.x) {
        lineX = px;
        line(dl, ImVec2(px, stripY + rulerH), ImVec2(px, page ? yTop - at.top + at.end - 6.0f : p1.y), P.playhead, 1.8f);
        dl->AddTriangleFilled(ImVec2(px - 5.0f, stripY + rulerH - 7.0f), ImVec2(px + 5.0f, stripY + rulerH - 7.0f), ImVec2(px, stripY + rulerH + 1.0f), P.playhead);
      }
    }
    dl->PopClipRect();
    if (devHeads && page) std::printf("score row %zu bars %zu %zu x %.1f %.1f strip %.1f top %.1f end %.1f\n", row, rowFirst, rowEnd, musicX0 + at.x0 * sp, musicEnd, stripY, yTop, yTop - at.top + at.end);
    }  // (rows)

    // Step record: the place the next note goes to, as wide as it will be (red, as in the piano roll).
    const bool stepping = a.stepRecord && !a.engine.playing();
    if (stepping && !plate.bars.empty()) {
      const Tick from = a.stepRecorder.cursor, to = from + a.stepRecordGrid() * (1 + a.stepRecorder.extraSteps());
      const size_t bar = plate.barAt(from);
      const PageRow& w = rowOfBar(bar);
      const float x0 = std::round(musicOf(w) + plate.lineOf(static_cast<double>(from)) * sp);
      const size_t past = plate.barAt(to);  // (a step to a bar's end goes to its bar line)
      const float ends = plate.bars[past].start == to && past > bar ? plate.bars[past].x : plate.lineOf(static_cast<double>(to));
      const float x1 = musicOf(w) + std::min(w.x0 + w.len, ends) * sp;
      const float y0 = stripOf(w) + rulerH, y1 = page ? topOf(w) - w.top + w.end - 6.0f : p1.y;
      dl->PushClipRect(ImVec2(p0.x + w.header, p0.y), p1, true);
      dl->AddRectFilled(ImVec2(x0, y0), ImVec2(std::max(x0 + 2.0f, x1), y1), theme::withAlpha(P.danger, 0.10f));
      dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + 2.0f, y1), theme::withAlpha(P.danger, 0.9f));
      const ImVec2 flag[4] = {ImVec2(x0, y0 - 13.0f), ImVec2(x0 + 9.0f, y0 - 13.0f), ImVec2(x0 + 9.0f, y0 - 5.0f), ImVec2(x0, y0)};
      dl->AddConvexPolyFilled(flag, 4, P.danger);
      dl->PopClipRect();
      if (devHeads) std::printf("score step %lld to %lld x %.1f %.1f y %.1f %.1f line %.1f\n", static_cast<long long>(from), static_cast<long long>(to), x0, x1, y0, y1, musicOf(w) + (plate.bars[bar].x + plate.bars[bar].width) * sp);
      if (gScore.stepAt != from) reveal(from, 1e9f);
    }
    gScore.stepAt = stepping ? a.stepRecorder.cursor : -1;

    // Rows that go on past the top or the bottom fade out there, as the line does at its sides.
    if (page) {
      const ImU32 solid = P.well | IM_COL32_A_MASK, clear = P.well & ~IM_COL32_A_MASK;
      const float by = std::min(28.0f, canvasH * 0.15f);
      if (gScore.scrollY > minScrollY + 0.5f) dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + by), solid, solid, clear, clear);
      if (gScore.scrollY < maxScrollY - 0.5f) dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - by), p1, clear, clear, solid, solid);
    }

    // The row a height belongs to: up to half way between two rows' staves.
    auto rowAtY = [&](float y) {
      size_t k = 0;
      while (k + 1 < rows.size() && y > (topOf(rows[k]) + sysH * sp + topOf(rows[k + 1])) * 0.5f) ++k;
      return k;
    };
    // The pointer's row (during a drag as it was at the press: the page is laid out anew as the notes move).
    const ImVec2 mp = ImGui::GetIO().MousePos;
    if (page && gScore.dragging && !gScore.dragRows.empty()) rows.swap(gScore.dragRows);
    size_t mouseRow = rowAtY(mp.y);
    for (size_t k = 0; page && !gScore.dragging && k < rows.size(); ++k)
      if (mp.y >= stripOf(rows[k]) && mp.y < stripOf(rows[k]) + rulerH) mouseRow = k;  // (its bar numbers are its own)
    const PageRow here = rows[mouseRow];
    if (page && gScore.dragging && !gScore.dragRows.empty()) rows.swap(gScore.dragRows);
    const float musicX0 = musicOf(here), yTop = topOf(here), viewX = p0.x + here.header;
    auto staffY = [&](size_t st) { return yTop + staffTop(st) * sp; };
    // A place in that row, in staff spaces (past its ends it is still this row's).
    auto plateX = [&](float x) { return page ? gl::clampSafe((x - musicX0) / sp, here.x0, here.x0 + std::max(0.0f, here.len - 0.01f)) : (x - musicX0) / sp; };
    bool onStrip = mp.y < p0.y + rulerH;  // the ruler, or a row's bar numbers
    if (page) onStrip = std::any_of(rows.begin(), rows.end(), [&](const PageRow& w) { return mp.y >= stripOf(w) && mp.y < stripOf(w) + rulerH; });

    auto X = [&](const notation::PlateBar& bar, float x) { return musicOf(rowOfBar(static_cast<size_t>(&bar - plate.bars.data()))) + (bar.x + x) * sp; };
    auto Y = [&](const notation::PlateBar& bar, size_t st, float y) { return topOf(rowOfBar(static_cast<size_t>(&bar - plate.bars.data()))) + (staffTop(st) + y) * sp; };
    if (devHeads) {
      for (const auto& bar : plate.bars)
        for (size_t st = 0; st < bar.staves.size(); ++st)
          for (const auto& h : bar.staves[st].heads) {
            if (h.note >= rawNotes.size()) {
              std::printf("score other x %.1f y %.1f sp %.2f at %lld\n", X(bar, h.x), Y(bar, st, h.y), sp, static_cast<long long>(h.start));
              continue;
            }
            const Note& n = rawNotes[h.note];
            std::printf("score head start %lld pitch %d sel %d x %.1f y %.1f sp %.2f at %lld shape %d muted %d\n", static_cast<long long>(n.start), n.pitch, a.piano.selected.count(h.note) ? 1 : 0,
                        X(bar, h.x), Y(bar, st, h.y), sp, static_cast<long long>(h.start), static_cast<int>(h.shape), n.muted ? 1 : 0);
          }
      for (const auto& bar : plate.bars)
        for (size_t st = 0; st < bar.staves.size(); ++st)
          for (const auto& m : bar.staves[st].tuplets) {
            const notation::MarkText texts = markText(sp);
            std::printf("score tuplet %d up %d x %.1f half %.1f y %.1f sp %.2f\n", m.number, m.up ? 1 : 0, X(bar, (m.x0 + m.x1) * 0.5f), texts.digit * sp, Y(bar, st, notation::tupletY(m, texts)), sp);
          }
      if (!plate.bars.empty()) {
        const Tick end = plate.bars.back().start + plate.bars.back().length, step = std::max<Tick>(1, s.ppq / 4);
        for (Tick t = 0; t < end; t += step) {
          const float x = plate.xOf(static_cast<double>(t)), l = plate.lineOf(static_cast<double>(t));
          std::printf("score place %lld x %.1f line %.1f\n", static_cast<long long>(t), musicOf(rowOfBar(plate.barAtX(x))) + x * sp, musicOf(rowOfBar(plate.barAtX(l))) + l * sp);
        }
      }
      std::printf("score view music %.1f y %.1f %.1f x1 %.1f scroll %.1f %.1f of %.1f %.1f play %.1f mode %d pos %.0f clef %d key %s\n", static_cast<double>(musicOf(rows[0])), p0.y, p1.y, p1.x,
                  gScore.scrollX, gScore.scrollY, minScrollY, maxScrollY, lineX, static_cast<int>(mode), a.engine.position(), gScore.clefMode, writtenKeyLabel(keyRoot, keyScale, gScore.written).c_str());
      std::printf("score status %s\nscore line wide %.1f of %.1f\n", gStatus.c_str(), static_cast<double>(gStatusWide[0]), static_cast<double>(gStatusWide[1]));
      std::printf("score staff top %.1f\n", staffY(0));
      std::printf("score end %.1f\n", endAt);
      std::fflush(stdout);
    }

    typeWords(a, tgt, dl, reveal, [&](Tick tick) {
      const PageRow& w = rowOfBar(plate.barAt(tick));
      return ImVec2(musicOf(w) + plate.xOf(static_cast<double>(tick)) * sp, std::round(topOf(w) + (staffTop(ownFirst) + ownPart().wordsAt) * sp));
    }, devHeads);

    // ---- The pointer ----
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##scorehit", ImVec2(canvasW, canvasH));
    const bool hovered = ImGui::IsItemHovered();
    keyboardCursor(a, tgt, keyFifths, clefOf, reveal, [&](const a11y::NoteCursor& c, float y) {
      const PageRow& w = rowOfBar(plate.barAt(c.tick));
      const float x = musicOf(w) + plate.xOf(static_cast<double>(c.tick)) * sp, at = topOf(w) + y * sp;
      dl->PushClipRect(ImVec2(p0.x + w.header, musicTop), p1, true);
      dl->AddRect(ImVec2(std::round(x - 1.1f * sp), std::round(at - 0.9f * sp)), ImVec2(std::round(x + 1.1f * sp), std::round(at + 0.9f * sp)), P.focus, 2.0f, 0, 2.0f);
      dl->PopClipRect();
    });

    struct Hit {
      const notation::HeadMark* head = nullptr;
      size_t bar = 0, staff = 0;
      ImVec2 at;
    };
    auto hitTest = [&](ImVec2 pos, float reachY = 1e9f, bool ownOnly = true) {  // `reachY`: no further up or down than this
      Hit best;
      float bestDist = (sp * 0.7f + 6.0f) * (sp * 0.7f + 6.0f);
      const size_t mid = plate.barAtX(plateX(pos.x));
      for (size_t b = mid > 0 ? mid - 1 : 0; b < plate.bars.size() && b <= mid + 1; ++b)
        for (size_t st = 0; st < plate.bars[b].staves.size(); ++st)
          for (const auto& h : plate.bars[b].staves[st].heads) {
            const ImVec2 at(X(plate.bars[b], h.x), Y(plate.bars[b], st, h.y));
            const float d = (pos.x - at.x) * (pos.x - at.x) + (pos.y - at.y) * (pos.y - at.y);
            if ((h.note < rawNotes.size()) == ownOnly && d <= bestDist && std::fabs(pos.y - at.y) <= reachY) bestDist = d, best = {&h, b, st, at};
          }
      return best;
    };
    // The staff and step under a height, as written there (an 8va bar taken off).
    auto staffAt = [&](float y) { return twoStaves && y > (staffY(ownFirst) + 4.0f * sp + staffY(ownFirst + 1)) * 0.5f ? ownFirst + 1 : ownFirst; };
    // The channel whose staves a height is at: up to half way between two channels'.
    auto partAt = [&](float y) {
      size_t k = 0;
      while (k + 1 < sheet.parts.size() && y > (staffY(sheet.parts[k + 1].first - 1) + 4.0f * sp + staffY(sheet.parts[k + 1].first)) * 0.5f) ++k;
      return k;
    };
    auto octaveOf = [&](size_t bar, size_t st) { return bar < plate.bars.size() && st < plate.bars[bar].staves.size() ? plate.bars[bar].staves[st].octave : 0; };
    auto stepAt = [&](float y, size_t st, int oct) {
      return static_cast<float>(notation::middleLine(clefOf(st)) + 4 + 7 * oct) - (y - staffY(st)) / (sp * 0.5f);
    };
    auto snap = [&](double t, Tick grid) { return std::max<Tick>(0, static_cast<Tick>(std::llround(t / static_cast<double>(grid))) * grid); };

    const size_t overPart = partAt(mp.y);
    const bool onOther = !gScore.dragging && !gScore.boxing && gScore.eraseButton < 0 && overPart != sheet.own;
    const bool overMusic = hovered && mp.x >= viewX && !onStrip && !onOther;
    // The heads the eraser touches: those the pointer is on (not the nearest one, as for a click that selects).
    auto erasePast = [&](ImVec2 at) {
      const PageRow& w = rows[rowAtY(at.y)];
      const size_t mid = plate.barAtX(page ? gl::clampSafe((at.x - musicOf(w)) / sp, w.x0, w.x0 + std::max(0.0f, w.len - 0.01f)) : (at.x - musicX0) / sp);
      for (size_t b = mid > 0 ? mid - 1 : 0; b < plate.bars.size() && b <= mid + 1; ++b)
        for (size_t st = 0; st < plate.bars[b].staves.size(); ++st)
          for (const auto& h : plate.bars[b].staves[st].heads) {
            const float dx = std::fabs(at.x - X(plate.bars[b], h.x)), dy = std::fabs(at.y - Y(plate.bars[b], st, h.y));
            const float half = h.value == notation::Value::Whole ? notation::kWholeHalf : notation::kHeadHalf;
            if (dx > half * sp + 2.0f || dy > 0.5f * sp + 0.5f || h.note >= rawNotes.size() || gErased.count(h.note)) continue;
            gErased.insert(h.note);
            gScore.erased.push_back(rawNotes[h.note]);
          }
    };
    // The word under the pointer, for the Select tool.
    auto overWord = [&]() -> int {
      const Part& part = ownPart();
      if (!overMusic || gScore.tool != 0 || gScore.dragging || gScore.boxing || std::fabs(mp.y - (staffY(part.first) + part.wordsAt * sp)) > kWordH * 0.5f) return -1;
      for (const auto& m : part.marks) {
        const Tick t = part.places[m.place].at;
        if (&rowOfBar(plate.barAt(t)) != &rowOfBar(plate.barAtX(plateX(mp.x)))) continue;
        const float half = a.fontRegular->CalcTextSizeA(kWordFont, 1e9f, 0, m.text.c_str()).x * 0.5f;
        if (std::fabs(mp.x - (musicX0 + plate.xOf(static_cast<double>(t)) * sp)) <= half + 2.0f) return static_cast<int>(m.place);
      }
      return -1;
    };
    const bool rightErase = overMusic && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Left);  // (as in the piano roll)
    if (rightErase || (overMusic && gScore.tool == 2 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && gScore.eraseButton < 0)) {
      gScore.eraseButton = rightErase ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
      gScore.eraseAt = mp;
      gScore.erased.clear(), gErased.clear();
    }
    if (gScore.eraseButton >= 0) {
      const ImVec2 was = gScore.eraseAt;
      const int steps = 1 + static_cast<int>(std::max(std::fabs(mp.x - was.x), std::fabs(mp.y - was.y)) / (sp * 0.4f));  // (a quick sweep passes a note between two frames)
      for (int k = 1; k <= std::min(steps, 2000); ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(steps);
        erasePast(ImVec2(was.x + (mp.x - was.x) * t, was.y + (mp.y - was.y) * t));
      }
      gScore.eraseAt = mp;
      if (keys::pressedHeld("piano.cancelDrag")) {
        gScore.eraseButton = -1;
        gScore.erased.clear();
        a.setHint(i18n::tr("Drag cancelled"));
      } else if (!ImGui::IsMouseDown(gScore.eraseButton)) {
        const std::vector<Note> list = notesCopy(a, tgt.patId, tgt.chId);
        const std::set<size_t> gone = stepnotes::places(list, gScore.erased);
        std::vector<Note> kept, chosen;
        for (size_t i = 0; i < list.size(); ++i) {
          if (gone.count(i)) continue;
          kept.push_back(list[i]);
          if (a.piano.selected.count(i)) chosen.push_back(list[i]);
        }
        if (!gone.empty()) writeNotes(a, tgt.patId, tgt.chId, std::move(kept), chosen, "delete notes");
        gScore.eraseButton = -1;
        gScore.erased.clear();
      }
    } else if (hovered && onOther && !onStrip && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      // Another channel's staves: from now on that one is edited, with the note under the pointer selected. The view stays.
      const Hit hit = hitTest(mp, 1e9f, false);
      gScore.pick = hit.head && sheet.parts[overPart].has(hit.staff) ? static_cast<int>(hit.head->note % kOtherNotes) : -1;
      gScore.picked = sheet.parts[overPart].ch;
      a.selectChannel(gScore.picked);
    } else if (const int word = overWord(); word >= 0) {
      // A click on a word selects its notes, a double click types there.
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) a.piano.selected = {ownPart().places[static_cast<size_t>(word)].notes.begin(), ownPart().places[static_cast<size_t>(word)].notes.end()};
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) startWords(a, tgt, word);
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      if (onStrip && mp.x >= viewX) {
        // As the piano roll's ruler: it plays the pattern itself from there.
        if (mode != PlayMode::Pattern) {
          a.engine.setMode(PlayMode::Pattern);
          a.rackReveal.quietSwitch(PlayMode::Pattern);
        }
        gScore.scrubbing = true;
      } else if (mp.x >= viewX || (page && gScore.tool == 0 && !onStrip)) {  // (a box may start beside the clefs: the rows' music does not start at one place)
        const Hit hit = hitTest(mp, gScore.tool == 1 ? sp * 0.25f : 1e9f);  // (writing: only the head itself, the next step up or down is a chord's)
        if (hit.head && hit.head->note < rawNotes.size()) {
          const size_t note = hit.head->note;
          const bool multi = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper;
          if (multi) {
            if (!a.piano.selected.erase(note)) a.piano.selected.insert(note);
          } else if (!a.piano.selected.count(note)) {
            a.piano.selected = {note};
          }
          if (a.piano.selected.count(note)) j31::expandNoteGroups(a);  // (as in the piano roll: grouped notes go together)
          if (const Length l = lengthOf(rawNotes[note].length, s.ppq); l.exact) gScore.value = l.value, gScore.dotted = l.dotted, gScore.triplet = l.triplet;  // (the next note is as long, as in the piano roll)
          gScore.dragPlate = plate;  // (the page is laid out anew as the notes move: places are read from this one)
          gScore.dragRows = rows, gScore.dragRow = mouseRow;
          gScore.dragStartX = mp.x + gScore.scrollX;
          gScore.dragGrabX = plateX(mp.x) - plate.xOf(static_cast<double>(rawNotes[note].start));
          if (hit.head->start != rawNotes[note].start) gScore.dragGrabX = plateX(mp.x) - plate.xOf(static_cast<double>(hit.head->start));
          gScore.dragHeadAt = hit.head->start;
          gScore.dragOctave = plate.bars[hit.bar].staves[hit.staff].octave;
          gScore.dragGrabY = mp.y - hit.at.y;
          gScore.dragBaseNote = rawNotes[note];
          gScore.dragBase.clear();
          for (size_t i : a.piano.selected)
            if (i < rawNotes.size()) gScore.dragBase.push_back(rawNotes[i]);
          gScore.dragging = !gScore.dragBase.empty() && a.piano.selected.count(note);  // (Ctrl+click took the note out of the selection)
          gScore.dragOriginals = gScore.dragBase;
          gScore.dragCopy = ImGui::GetIO().KeyShift && !multi;  // (as in the piano roll and the Playlist)
          if (gScore.dragCopy) gScore.dragBase = copiesOf(rawNotes, a.piano.selected);
          gScore.dragNow = gScore.dragCopy ? std::vector<Note>{} : gScore.dragBase;
          gScore.dragSnap = stepnotes::capture(s, tgt.patId, tgt.chId);
          gScore.dragSnapList = rawNotes;
          gScore.dragTicks = 0;
          gScore.dragSteps = 0;
          gScore.dragChanged = false;
          if (gScore.dragging) startScorePreview(a, tgt.chId, gScore.dragBaseNote.pitch, gScore.dragBaseNote.velocity);
        } else if ((gScore.tool == 1 && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeySuper) || (gScore.tool == 0 && mp.x >= viewX && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))) {
          const float x = plateX(mp.x);
          const size_t st = staffAt(mp.y);
          const int step = static_cast<int>(std::lround(stepAt(mp.y, st, octaveOf(plate.barAtX(x), st))));
          const int midiPitch = pitchOn(step, keyFifths);
          auto ns = rawNotes;
          const Note added(landing(s, *s.pattern(tgt.patId), plate, x, ImGui::GetIO().KeyAlt), writtenLength(s), midiPitch, std::clamp(a.piano.lastVelocity, 1, 127));
          ns.push_back(added);
          writeNotes(a, tgt.patId, tgt.chId, std::move(ns), {added}, "add score note");
          startScorePreview(a, tgt.chId, midiPitch, std::clamp(a.piano.lastVelocity, 1, 127));
        } else {  // (as in the piano roll: Shift adds to the selection)
          if (!ImGui::GetIO().KeyShift) a.piano.selected.clear();
          gScore.boxing = true;
          gScore.boxFrom = ImVec2(mp.x + gScore.scrollX, mp.y + gScore.scrollY);
          gScore.boxKept = a.piano.selected;
        }
      }
    }

    if (gScore.boxing) {
      const ImVec2 from_(gScore.boxFrom.x - gScore.scrollX, gScore.boxFrom.y - gScore.scrollY);
      const ImVec2 lo(std::min(from_.x, mp.x), std::min(from_.y, mp.y)), hi(std::max(from_.x, mp.x), std::max(from_.y, mp.y));
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        gScore.boxing = false;
      } else if (hi.x - lo.x > 3.0f || hi.y - lo.y > 3.0f) {
        a.piano.selected = gScore.boxKept;
        for (const auto& bar : plate.bars)
          for (size_t st = 0; st < bar.staves.size(); ++st)
            for (const auto& h : bar.staves[st].heads) {
              const float x = X(bar, h.x), y = Y(bar, st, h.y);
              if (x + notation::kHeadHalf * sp >= lo.x && x - notation::kHeadHalf * sp <= hi.x && y + 0.5f * sp >= lo.y && y - 0.5f * sp <= hi.y) {
                if (h.note < rawNotes.size()) a.piano.selected.insert(h.note);
              }
            }
        dl->PushClipRect(ImVec2(page ? p0.x : viewX, musicTop), p1, true);
        dl->AddRectFilled(lo, hi, theme::withAlpha(P.accent, 0.12f));
        dl->AddRect(lo, hi, P.accent, 0, 1.5f, 0);
        dl->PopClipRect();
      }
    }

    if (gScore.scrubbing) {
      const double free = plate.tickAtLine(plateX(mp.x));
      if (stepping && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // (GitHub #71: the step cursor goes along, on its grid)
        const Tick g = a.stepRecordGrid();
        a.stepRecorder.cursor = std::max<Tick>(0, static_cast<Tick>(free) / g * g);
      }
      if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) a.engine.setPosition(ImGui::GetIO().KeyAlt ? std::floor(free) : static_cast<double>(snap(free, writtenGrid(s))));
      else gScore.scrubbing = false;
    }

    if (gScore.dragging && ImGui::IsMouseDown(ImGuiMouseButton_Left) && (keys::pressedHeld("piano.cancelDrag") || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
      // As in the piano roll: Esc or a right-click during a drag puts the notes back.
      stopScorePreview(a);
      if (gScore.dragChanged) {
        a.doc.endGesture();
        a.doc.undo();
        a.piano.selected = stepnotes::places(notesCopy(a, tgt.patId, tgt.chId), gScore.dragOriginals);
      }
      gScore.dragging = gScore.dragChanged = false;
      a.setHint(i18n::tr("Drag cancelled"));
    }
    if (gScore.dragging) {
      if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && tgt.patId == gScore.dragSnap.pattern && tgt.chId == gScore.dragSnap.channel) {
        // The head follows the pointer: to the staff step under it, in the key.
        const float y = mp.y - gScore.dragGrabY;
        const size_t st = staffAt(y);
        float at = stepAt(y, st, gScore.dragOctave);  // (as at the press: a bracket may come and go meanwhile)
        if (twoStaves) at = st != ownFirst ? std::min(at, 27.0f) : std::max(at, 28.0f);  // (B3 and C4: between the staves the nearer one's end)
        int steps = static_cast<int>(std::lround(at - static_cast<float>(stepOf(gScore.dragBaseNote.pitch, gScore.dragBaseNote.start, keyFifths, gScore.dragBaseNote.writtenAs))));
        if (drumKit() && steps != 0) steps = drumKit()->position(drumKit()->keyOn(static_cast<int>(std::lround(at)))) - drumKit()->position(gScore.dragBaseNote.pitch);
        Tick tickDelta = 0;
        if (std::fabs(mp.x + gScore.scrollX - gScore.dragStartX) > 10.0f || (page && mouseRow != gScore.dragRow)) {
          const Tick grid = ImGui::GetIO().KeyAlt ? 1 : writtenGrid(s);
          const double t = gScore.dragPlate.tickAt(plateX(mp.x) - gScore.dragGrabX) - static_cast<double>(gScore.dragHeadAt);
          tickDelta = static_cast<Tick>(std::llround(t / static_cast<double>(grid))) * grid;
        }
        dragTo(a, tgt.patId, tgt.chId, tickDelta, steps, keyFifths);
        const int pitch = movedOn(gScore.dragBaseNote.pitch, gScore.dragBaseNote.start, gScore.dragSteps, keyFifths, gScore.dragBaseNote.writtenAs);
        if (pitch != gScore.dragPreviewPitch) startScorePreview(a, tgt.chId, pitch, gScore.dragBaseNote.velocity);
      } else {
        stopScorePreview(a);
        if (gScore.dragChanged) a.doc.endGesture();
        gScore.dragging = false;
        gScore.dragChanged = false;
      }
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && gScore.dragPreviewPitch >= 0) {
      stopScorePreview(a);
    }

    if (hovered && onOther && !onStrip) {
      char hint[256];
      std::snprintf(hint, sizeof hint, i18n::tr("%s: click to edit this channel"), sheet.parts[overPart].name.c_str());
      a.setHint(hint);
    }
    // Under the pointer: pitch and place.
    if (overMusic) {
      const float x = plateX(mp.x);
      const size_t st = staffAt(mp.y);
      int step = static_cast<int>(std::lround(stepAt(mp.y, st, octaveOf(plate.barAtX(x), st))));
      const int p = pitchOn(step, keyFifths);
      const Tick to = gScore.tool == 1 ? landing(s, *s.pattern(tgt.patId), plate, x, ImGui::GetIO().KeyAlt) : static_cast<Tick>(plate.tickAt(x));
      const auto* over = gScore.dragging ? nullptr : hitTest(mp, sp * 0.25f).head;  // (a note there: its own name, not its line's)
      std::string hint = (over ? nameOf(rawNotes[over->note].pitch, rawNotes[over->note].start, rawNotes[over->note].writtenAs) : nameOf(p, to)) + "  ·  " + formatBbtPos(s, to, s.pattern(tgt.patId));
      if (gScore.dragging || (gScore.tool != 2 && hitTest(mp, gScore.tool == 1 ? sp * 0.25f : 1e9f).head))  // (as in the piano roll)
        hint += "   " + std::string(i18n::tr("(drag: move · Shift+drag: copy · Esc / right-click while dragging: cancel · Alt: no snap)"));
      a.setHint(hint);
      // The Write tool: the note as a click would put it there; not while the song plays or a button is down.
      const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle);
      const bool taken = std::any_of(rawNotes.begin(), rawNotes.end(), [&](const Note& n) { return n.start == to && n.pitch == p; });
      if (gScore.tool == 1 && !a.engine.playing() && !down && !gScore.dragging && !taken && !hitTest(mp, sp * 0.25f).head && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeySuper) {
        const auto value = static_cast<notation::Value>(gScore.value);
        const int middle = notation::middleLine(clefOf(st)) + 7 * octaveOf(plate.barAtX(x), st);
        if (drumKit()) step = drumKit()->place(p).step;  // (the nearest drum's)
        const float hy = 2.0f - static_cast<float>(step - middle) * 0.5f;
        const ImVec2 at(musicX0 + plate.xOf(static_cast<double>(to)) * sp, staffY(st) + hy * sp);
        const float half = value == notation::Value::Whole ? notation::kWholeHalf : notation::kHeadHalf;
        dl->PushClipRect(ImVec2(page ? p0.x : viewX, musicTop), p1, true);
        for (int l = -1; static_cast<float>(l) >= hy - 0.01f; --l) level(dl, at.x - (half + 0.42f) * sp, at.x + (half + 0.42f) * sp, staffY(st) + static_cast<float>(l) * sp, ink.ghost, ledgerWidth(sp));
        for (int l = 5; static_cast<float>(l) <= hy + 0.01f; ++l) level(dl, at.x - (half + 0.42f) * sp, at.x + (half + 0.42f) * sp, staffY(st) + static_cast<float>(l) * sp, ink.ghost, ledgerWidth(sp));
        if (value != notation::Value::Whole) {
          const bool up = drumKit() ? !drumKit()->place(p).foot : step < middle;
          const notation::DrumHead shape = drumKit() ? drumKit()->place(p).head : notation::DrumHead::Round;
          const float out = shape == notation::DrumHead::Round ? notation::kHeadHalf * sp - stemWidth(sp) * 0.5f : notation::stemOut(shape) * sp;
          const float tip = at.y + (up ? -3.5f : 3.5f) * sp, sx = at.x + (up ? out : -out);
          const float left = upright(dl, sx, at.y + (shape == notation::DrumHead::Round ? (up ? -0.1f : 0.1f) : notation::stemFrom(shape, up)) * sp, tip, ink.ghost, stemWidth(sp));
          scoreglyphs::flags(dl, up, std::max(0, gScore.value - 2), ImVec2(left, tip), sp, ink.ghost);
        }
        scoreglyphs::draw(dl, scoreglyphs::headOf(value, drumKit() ? drumKit()->place(p).head : notation::DrumHead::Round), at, sp, ink.ghost);
        if (gScore.dotted) dl->AddCircleFilled(ImVec2(at.x + (half + 0.6f) * sp, at.y - ((step - middle) % 2 == 0 ? 0.5f * sp : 0.0f)), sp * 0.2f, ink.ghost);
        dl->PopClipRect();
        if (devHeads) std::printf("score ghost at %lld pitch %d x %.1f y %.1f\n", static_cast<long long>(to), p, at.x, at.y), std::fflush(stdout);
      }
    }

    // The page's: down its side. (Its ends do not zoom: the rows change with the zoom, so an end would not stay under the pointer.)
    if (page) {
      using scrollbarui::Part;
      for (const PageRow& w : rows)
        if (w.end > gScore.scrollY || &w == &rows.back()) {
          gScore.topBar = plate.rows[static_cast<size_t>(&w - rows.data())], gScore.topOff = gScore.scrollY - w.strip;
          break;
        }
      if (maxScrollY > 0.5f || gScore.bar.held()) {
        scrollbarui::Layout L = scrollbarui::layout(ImVec2(p1.x, p0.y + 1.0f), ImVec2(p1.x + scrollbarui::kBarW, p1.y - 1.0f), true, canvasH, canvasH + maxScrollY, gScore.scrollY, scrollbarui::kThumbMinV);
        L.cap = 0.0f;
        ImGui::SetCursorScreenPos(ImVec2(p1.x, p0.y));
        ImGui::InvisibleButton("##scorebar", ImVec2(scrollbarui::kBarW + 2.0f, canvasH));
        const Part over = ImGui::IsItemHovered() && !gScore.bar.held() ? scrollbarui::hit(L, mp) : Part::None;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) gScore.bar = {};
        if (gScore.bar.part == Part::Thumb) gScore.scrollY = scrollbarui::thumbScroll(gScore.bar, L, mp);
        if (over != Part::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
          gScore.bringX = gScore.bringY = 0;
          if (const int by = scrollbarui::press(gScore.bar, L, over, mp, sp, gScore.scrollY)) gScore.scrollY = gl::clampSafe(gScore.scrollY + static_cast<float>(by) * canvasH * 0.9f, minScrollY, maxScrollY);
        }
        scrollbarui::draw(dl, L, false, Part::None, true);
        if (over != Part::None || gScore.bar.held()) dl->AddRectFilled(ImVec2(L.p0.x + 2.0f, L.t0), ImVec2(L.p1.x, L.t1), theme::mix(P.lineStrong, P.text, 0.25f), 3.0f);
        if (devHeads) std::printf("score bar %.1f %.1f x %.1f\n", L.t0, L.t1, (L.p0.x + L.p1.x) * 0.5f), std::fflush(stdout);
      }
    }
    // The line's: the piano roll's, under the music. Its row stays when all of the music is in view.
    if (!page && (maxScroll > 0.5f || gScore.bar.held())) {
      using scrollbarui::Part;
      const float view = canvasW - headerW;
      const scrollbarui::Layout L = scrollbarui::layout(ImVec2(p0.x + 1.0f, p1.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y + scrollbarui::kBarH - 1.0f), false, view, view + maxScroll, gScore.scrollX, scrollbarui::kThumbMinH);
      ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
      ImGui::InvisibleButton("##scorebar", ImVec2(canvasW, scrollbarui::kBarH));
      const Part over = ImGui::IsItemHovered() && !gScore.bar.held() ? scrollbarui::hit(L, mp) : Part::None;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) gScore.bar = {};
      if (gScore.bar.part == Part::Thumb) gScore.scrollX = scrollbarui::thumbScroll(gScore.bar, L, mp);
      if (gScore.bar.zooming()) {
        gScore.sp = static_cast<float>(std::clamp(scrollbarui::endZoom(gScore.bar, mp, scrollbarui::kThumbMinH, L.railLen()), 5.0, 16.0));
        gScore.scrollX = std::max(0.0f, static_cast<float>(gScore.bar.edgeUnits * gScore.sp) - gScore.bar.edgePx);
      }
      if (over != Part::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        gScore.bringX = gScore.bringY = 0;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.piano.scoreFit = true, gScore.bar = {};
        else if (const int page = scrollbarui::press(gScore.bar, L, over, mp, sp, gScore.scrollX)) gScore.scrollX = gl::clampSafe(gScore.scrollX + static_cast<float>(page) * view * 0.9f, 0.0f, maxScroll);
      }
      scrollbarui::draw(dl, L, over != Part::None || gScore.bar.held(), gScore.bar.zooming() ? gScore.bar.part : gScore.bar.held() ? Part::None : over, true);
      if (devHeads) std::printf("score bar %.1f %.1f y %.1f of %.1f %.1f\n", L.t0, L.t1, (L.p0.y + L.p1.y) * 0.5f, L.p0.x, L.p1.x), std::fflush(stdout);
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (const Pattern* pat = s.pattern(tgt.patId)) statusLine(a, gSheet, *pat, statusH);
}

}  // namespace

void drawScore(App& a) { drawScoreImpl(a); }

void open(App& a) {
  if (layoutui::active() == layout::Preset::Tracker) return trackerview::showPage(a, "Score");
  a.showScore = true;
  a.focusWindow = "Score";
}

void drawWindow(App& a) {
  if (!a.showScore) return;
  if (ui::BeginDockWindow("Score", &a.showScore, ImVec2(900, 320))) drawScoreImpl(a);
  ui::EndDockWindow();
}

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.size() < 2) return false;
  if (args[0] == "score") {
    if (args[1] == "clef" && args.size() >= 3) {
      if (args[2] == "treble" || args[2] == "0") gScore.clefMode = 0;
      else if (args[2] == "bass" || args[2] == "1") gScore.clefMode = 1;
      else if (args[2] == "alto") gScore.clefMode = 3;
      else if (args[2] == "tenor") gScore.clefMode = 4;
      else if (args[2] == "drums") gScore.clefMode = 5, gScore.kitAt = ~0ull;
      else gScore.clefMode = 2;
      gScore.devClef[a.selChannel] = gScore.clefMode;
    } else if (args[1] == "quant" && args.size() >= 3) {
      gScore.autoFinest = false;
      if (args[2] == "4" || args[2] == "0") gScore.quantIdx = 0;
      else if (args[2] == "8" || args[2] == "1") gScore.quantIdx = 1;
      else if (args[2] == "32" || args[2] == "3") gScore.quantIdx = 3;
      else gScore.quantIdx = 2;
    } else if (args[1] == "tool" && args.size() >= 3) {
      gScore.tool = (args[2] == "draw" || args[2] == "1") ? 1 : args[2] == "erase" ? 2 : 0;
    } else if (args[1] == "triplets" && args.size() >= 3) {
      gScore.triplets = args[2] == "on";
    } else if (args[1] == "exact" && args.size() >= 3) {
      gScore.exact = args[2] == "on";
    } else if (args[1] == "zoom" && args.size() >= 3) {
      gScore.devZoom = args[2] == "in" ? 1 : -1;
#ifndef GRIDLINE_PLUGIN_SHELL
    } else if (args[1] == "sheet") {  // K-560: the Sheet music window (SheetMusicUi.h)
      return sheetmusicui::devCommand(a, std::vector<std::string>(args.begin() + 2, args.end()));
#endif
    } else if (args[1] == "heads") {  // K-560: where each note's head is, for pointer tests
      gScore.devHeads = true;
    } else if (args[1] == "state") {
      std::printf("score clef %d quant %d tool %d rendered %d sel %zu\n", gScore.clefMode, gScore.quantIdx, gScore.tool,
                  gScore.lastRenderedNotes, a.piano.selected.size());
    }
    return true;
  }
  return false;
}

}  // namespace gl::scorepanel
