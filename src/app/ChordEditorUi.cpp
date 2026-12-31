// Gridline — chord progression editor window (J-31). See ChordEditorUi.h.
//
// Layout follows the reference tool's grouping: a top strip (target, key,
// scale, octave, names, chord count and length, undo / redo), the generator
// row (adventure, generate, analyze, preview, what gets written), the chord
// lane (one block per chord; click, drag to swap, drag the right edge to
// resize, right-click for the chord menu), then performance and preset
// panels. Edits write into the pattern as they happen, merged into one undo
// step; Accept keeps them, Cancel puts the pattern back.
#include "../core/KeyCaps.h"
#include "../core/I18n.h"
#include "HarmonyUi.h"
#include "ChordEditorUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <set>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/ChordTools.h"
#include "../core/NoteTools.h"
#include "../core/StepNotes.h"
#include "../core/Harmony.h"
#include "../core/Meter.h"
#include "../core/SongTools.h"
#include "App.h"
#include "ContextMenus.h"
#include "UndoUi.h"
#include "J31Ui.h"
#include "LayoutShellUi.h"
#include "RunLatch.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::j31 {

namespace ch = gl::chord;
using theme::pal;

namespace {

struct Session {
  bool open = false;
  ObjectId pat = kNoId, chan = kNoId;
  std::vector<Note> base;  // the pattern's notes before the editor wrote (unlinked chords baked in)
  std::vector<Note> written;  // the notes as the editor last left them (edits made elsewhere since are kept: J-36)
  stepnotes::Snapshot origin;  // K-22: the channel when the session began (its rack steps too)
  uint64_t key = 0;
  bool changed = false;
  ch::ChordProgression prog;
  std::vector<ch::ChordProgression> undo, redo;
  std::set<size_t> sel;
  bool roman = false;
  double adventure = 0.35;
  uint32_t seed = 1;
  int newLen = 2;  // 0 beat, 1 two beats, 2 bar, 3 two bars
  int snap = 1;    // chord length snap: 0 step, 1 beat, 2 bar
  ch::NonChordMode mode = ch::NonChordMode::Keep;
  bool withMain = true, withBass = true;
  bool live = true;
  int startBar = 0;
  std::vector<ch::Chord> clip;
  int preset = 0;
  char text[256] = {};
  bool learn = false, autoLearn = false;
  std::set<int> held;
  std::vector<int> learned;  // the most notes held at once since the last release of all
  // Preview: progression playback and the chord held by a click.
  RunLatch pv;  // J-110: Stop / panic / focus loss end the preview (the engine released its notes)
  double pvT0 = 0;
  Tick pvFrom = 0;
  int pvChord = -1;
  std::vector<int> pvHeld, pressHeld;
  int altFor = -1;
  std::vector<ch::Chord> alts;
  int drag = -1, dragKind = 0;  // 0 move, 1 resize
  float dragX = 0;
  Tick dragLen = 0;
  bool dragging = false;
  int typeFor = -1;
  // K-102: what the progression is written into: 0 the pattern (as before), 1 the song's chord lane
  // (from bar startBar of the song). Lane: the lane as the session found it (Cancel puts it back) and
  // the chords the session placed (each write replaces them).
  int target = 0;
  Harmony laneOrigin;
  size_t lanePos = 0;  // the undo position the session began at
  std::vector<ObjectId> laneIds;
  bool listen = true;  // clicks on chords and palette chords sound them
};
Session S;
uint64_t sessionCounter = 0;

// K-193: the progression is written into a pattern: pattern time, the pattern's own meter (a
// pattern that follows the song: the song's meter at the start, as before).
Tick patBeat(const Song& s) {
  const Pattern* p = S.target == 1 ? nullptr : s.pattern(S.pat);  // (K-102: the lane: the song's meter)
  return std::max<Tick>(1, p ? s.patternBeatTicks(*p) : s.beatTicks());
}
Tick patBar(const Song& s) {
  const Pattern* p = S.target == 1 ? nullptr : s.pattern(S.pat);
  return std::max<Tick>(1, p ? s.patternBarTicks(*p) : s.barTicks());
}

Tick lenTicks(const Song& s, int k) {
  switch (k) {
    case 0: return patBeat(s);
    case 1: return 2 * patBeat(s);
    case 3: return 2 * patBar(s);
    default: return patBar(s);
  }
}
Tick snapTicks(const Song& s) { return S.snap == 0 ? std::max<Tick>(1, s.ppq / 4) : S.snap == 2 ? patBar(s) : patBeat(s); }
Tick startTick(const Song& s) { return S.target == 1 ? MeterMap(s).barStart(S.startBar) : patBar(s) * S.startBar; }

std::string chordLabel(const ch::Chord& c) {
  return S.roman ? ch::romanName(c, S.prog.key, S.prog.scale) : ch::chordName(c, false);
}

// ------------------------------------------------------------------ writing

// K-102: the lane target. The session's chords come out, the lane's own chords they had replaced come
// back (those the new progression does not cover again), then the progression goes in from its bar:
// every write of a session merges into one undo step (the session's key).
void laneRestore(Harmony& h) {
  for (ObjectId id : S.laneIds) harmony::removeChord(h, id);
  S.laneIds.clear();
  for (const HarmonyChord& c : S.laneOrigin.chords) {
    bool there = false;
    for (HarmonyChord& d : h.chords)
      if (d.id == c.id) {
        there = true;
        if (d.spell == c.spell) d.start = c.start, d.length = c.length;  // trimmed by a placement: whole again
      }
    if (!there) h.chords.push_back(c);
  }
  harmony::normalize(h);
}

void writeLane(App& a, bool place) {
  const Tick at = startTick(a.doc.song());
  const ch::ChordProgression prog = S.prog;
  a.doc.editHarmony(place ? "chord progression in the lane" : "cancel chord progression", [&](Harmony& h, Song& ids) {
    laneRestore(h);
    if (place) S.laneIds = harmony::placeProgression(h, ids, prog, at);
  }, S.key);
  S.changed = place;
}

void writeNow(App& a) {
  if (!S.live) return;
  if (S.target == 1) {
    writeLane(a, true);
    return;
  }
  const Song& s = a.doc.song();
  const Pattern* p = s.pattern(S.pat);
  if (!p || !s.channel(S.chan)) return;
  ch::WriteOpts o;
  o.start = startTick(s);
  o.mode = S.mode;
  o.withMain = S.withMain;
  o.withBass = S.withBass;
  const std::vector<Note> cur = stepnotes::view(s, *p, S.chan);  // K-22: rack steps as step notes
  S.base = ch::rebase(S.base, S.written, cur);  // notes drawn / scripted / undone meanwhile stay
  std::vector<Note> notes = ch::write(S.base, S.prog, o);
  if (notes != cur) {
    stepnotes::write(a.doc, S.pat, S.chan, notes, "chord progression", S.key);
    S.changed = true;
  }
  S.written = notes;
}

// One editor edit: remembered for the editor's own undo, then written.
void edit(App& a, const std::function<void(ch::ChordProgression&)>& fn) {
  ch::ChordProgression before = S.prog;
  fn(S.prog);
  if (S.prog == before) return;
  S.undo.push_back(std::move(before));
  if (S.undo.size() > 200) S.undo.erase(S.undo.begin());
  S.redo.clear();
  for (auto it = S.sel.begin(); it != S.sel.end();) it = *it >= S.prog.chords.size() ? S.sel.erase(it) : std::next(it);
  S.alts.clear();
  S.altFor = -1;
  writeNow(a);
}

// Edits every selected chord (or chord i when it is not selected).
void editChords(App& a, size_t i, const std::function<void(ch::Chord&)>& fn) {
  edit(a, [&](ch::ChordProgression& p) {
    if (S.sel.count(i)) {
      for (size_t k : S.sel)
        if (k < p.chords.size()) fn(p.chords[k]);
    } else if (i < p.chords.size()) {
      fn(p.chords[i]);
    }
  });
}

// Unlinked chords leave their notes behind as ordinary notes.
void setLinked(App& a, size_t i, bool link) {
  std::vector<size_t> which;
  if (S.sel.count(i))
    which.assign(S.sel.begin(), S.sel.end());
  else
    which.push_back(i);
  const Song& s = a.doc.song();
  if (!link) {
    // Bake: the current pattern minus the notes the still-linked chords render.
    const Pattern* p = s.pattern(S.pat);
    std::vector<Note> cur;
    if (p) cur = stepnotes::view(s, *p, S.chan);
    ch::ChordProgression after = S.prog;
    for (size_t k : which)
      if (k < after.chords.size()) after.chords[k].linked = false;
    for (size_t k = 0; k < after.chords.size(); ++k) {
      if (!after.chords[k].linked) continue;
      for (const Note& n : ch::renderChord(after, k, startTick(s), S.withMain, S.withBass)) {
        auto f = std::find_if(cur.begin(), cur.end(), [&](const Note& q) { return q.start == n.start && q.pitch == n.pitch && q.length == n.length; });
        if (f != cur.end()) cur.erase(f);
      }
    }
    S.base = cur;
  }
  edit(a, [&](ch::ChordProgression& p) {
    for (size_t k : which)
      if (k < p.chords.size()) p.chords[k].linked = link;
  });
}

// ------------------------------------------------------------------ preview

void releaseHeld(App& a, std::vector<int>& held) {
  for (int p : held) a.engine.noteOff(S.chan, p);
  held.clear();
}

// own: the progression preview (J-112: plugin playback, which Play stops
// while the transport is stopped); otherwise a chord held by a click.
void soundChord(App& a, size_t i, std::vector<int>& held, bool own = false) {
  releaseHeld(a, held);
  if (i >= S.prog.chords.size()) return;
  const auto v = ch::voice(S.prog, i);
  const ch::Chord& c = S.prog.chords[i];
  std::vector<int> ps;
  if (c.main && S.withMain) ps = v.main;
  if (c.bass && S.withBass && v.bass >= 0) ps.push_back(v.bass);
  for (int p : ps) {
    const float vel = static_cast<float>(S.prog.perf.velocity) / 127.0f;
    if (own) a.engine.ownNoteOn(S.chan, p, vel, AudioEngine::OwnPlay::ChordPreview);
    else a.engine.noteOn(S.chan, p, vel);
    held.push_back(p);
  }
}

void startPreview(App& a, size_t from) {
  S.pv.start(a.engine);
  S.pvT0 = a.now;
  S.pvFrom = ch::chordStart(S.prog, from);
  S.pvChord = -1;
}

void stopPreview(App& a) {
  S.pv.stop();
  S.pvChord = -1;
  releaseHeld(a, S.pvHeld);
}

void tickPreview(App& a) {
  if (S.pv.sync(a.engine, true) != RunLatch::End::None) {  // stopped from outside: its notes are already released
    S.pvChord = -1;
    S.pvHeld.clear();
    return;
  }
  if (!S.pv.on) return;
  const Song& s = a.doc.song();
  const double ticks = (a.now - S.pvT0) * s.tempo * s.ppq / 60.0 + static_cast<double>(S.pvFrom);
  const int i = ch::chordAt(S.prog, static_cast<Tick>(ticks));
  if (i < 0) {
    stopPreview(a);
    return;
  }
  if (i != S.pvChord) {
    S.pvChord = i;
    soundChord(a, static_cast<size_t>(i), S.pvHeld, true);
  }
}

// ------------------------------------------------------------------ session

void closeEditor(App& a, bool keep) {
  stopPreview(a);
  releaseHeld(a, S.pressHeld);
  if (S.target == 1) {
    // K-102: a lane session is one undo step (Accept) or none (Cancel), however many writes and gestures it took:
    // its steps are undone back to where it began, then the result is written once (ids keep counting up)
    a.doc.endGesture();
    const Harmony fin = a.doc.song().harmony;
    const auto nid = a.doc.song().nextId;
    while (a.doc.history().position() > S.lanePos && a.doc.undo()) {
    }
    a.doc.dropRedo();
    if (keep && !(fin == a.doc.song().harmony))
      a.doc.editHarmony("chord progression in the lane", [&](Harmony& h, Song& ids) {
        h = fin;
        ids.nextId = std::max(ids.nextId, nid);
      });
    a.doc.endGesture();
    a.syncEngine();
    S.open = false;
    S.changed = false;
    return;
  }
  if (!keep && S.changed) {
    std::vector<Note> cur;
    if (const Pattern* p = a.doc.song().pattern(S.pat)) cur = stepnotes::view(a.doc.song(), *p, S.chan);
    std::vector<Note> back = ch::rebase(S.base, S.written, cur);
    if (back == S.base) stepnotes::restore(a.doc, S.origin, "cancel chord progression", S.key);  // K-22: rack steps come back
    else stepnotes::write(a.doc, S.pat, S.chan, std::move(back), "cancel chord progression", S.key);
  }
  a.doc.endGesture();
  S.open = false;
  S.changed = false;
}

void beginSession(App& a) {
  const Song& s = a.doc.song();
  S.pat = a.curPattern;
  S.chan = a.selChannel;
  S.laneOrigin = s.harmony;  // K-102 (the lane target's Cancel)
  S.lanePos = a.doc.history().position();
  S.laneIds.clear();
  S.base.clear();
  if (const Pattern* p = s.pattern(S.pat)) S.base = stepnotes::view(s, *p, S.chan);  // K-22
  S.origin = stepnotes::capture(s, S.pat, S.chan);
  S.written = S.base;
  S.key = 0x43485244ull ^ (++sessionCounter << 20);
  S.changed = false;
  S.undo.clear();
  S.redo.clear();
  S.sel.clear();
  S.alts.clear();
  S.altFor = -1;
  if (S.prog.chords.empty() || S.prog.chordLength <= 0) {
    const int key = S.target == 1 ? S.prog.key : a.piano.scale > 0 ? a.piano.scaleRoot : 0;  // (K-102: the lane: its key)
    const int scale = S.target == 1 ? std::max(1, S.prog.scale) : a.piano.scale > 0 ? a.piano.scale : 1;
    S.prog = ch::generate(key, scale, 4, lenTicks(s, S.newLen), 0.0, 1);
    for (auto& c : S.prog.chords) c = ch::diatonicChord(key, scale, 1);
    const int deg[4] = {1, 5, 6, 4};
    for (size_t k = 0; k < 4; ++k) S.prog.chords[k] = ch::diatonicChord(key, scale, deg[k]);
  } else {
    for (auto& c : S.prog.chords) c.linked = true;
  }
  S.prog.chordLength = std::max<Tick>(1, S.prog.chordLength);
  S.open = true;
}

// ------------------------------------------------------------------ menus

void chordMenu(App& a, size_t i) {
  const bool multi = S.sel.size() > 1 && S.sel.count(i);
  ch::Chord& c = S.prog.chords[i];
  if (multi) ImGui::TextDisabled("%s", i18n::plural(static_cast<long>(S.sel.size()), "%d chord selected", "%d chords selected").c_str());
  else ImGui::TextDisabled("%s", chordLabel(c).c_str());
  ImGui::Separator();
  if (!multi) {
    if (ImGui::MenuItem(i18n::tr("Preview"))) {
      soundChord(a, i, S.pressHeld);
      S.pvT0 = a.now;
    }
    if (ImGui::MenuItem(i18n::tr("Play from this chord"))) startPreview(a, i);
  }
  if (ImGui::MenuItem(multi ? i18n::tr("Lock") : (c.locked ? i18n::tr("Unlock") : i18n::tr("Lock")))) {
    const bool to = multi ? true : !c.locked;
    editChords(a, i, [to](ch::Chord& x) { x.locked = to; });
  }
  if (multi && ImGui::MenuItem(i18n::tr("Unlock"))) editChords(a, i, [](ch::Chord& x) { x.locked = false; });
  if (ImGui::BeginMenu(i18n::tr("Main notes"))) {
    if (ImGui::MenuItem(i18n::tr("On"), nullptr, c.main)) editChords(a, i, [](ch::Chord& x) { x.main = true; });
    if (ImGui::MenuItem(i18n::tr("Off"), nullptr, !c.main)) editChords(a, i, [](ch::Chord& x) { x.main = false; });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Bass note"))) {
    if (ImGui::MenuItem(i18n::tr("On"), nullptr, c.bass)) editChords(a, i, [](ch::Chord& x) { x.bass = true; });
    if (ImGui::MenuItem(i18n::tr("Off"), nullptr, !c.bass)) editChords(a, i, [](ch::Chord& x) { x.bass = false; });
    ImGui::EndMenu();
  }
  ui::Label("CHANGE CHORD");
  if (ImGui::MenuItem(i18n::tr("Regenerate"))) {
    std::vector<size_t> which = multi ? std::vector<size_t>(S.sel.begin(), S.sel.end()) : std::vector<size_t>{i};
    S.seed = S.seed * 1664525u + 1013904223u;
    edit(a, [&](ch::ChordProgression& p) { ch::regenerate(p, which, S.adventure, S.seed); });
  }
  if (!multi) {
    if (ImGui::MenuItem(i18n::tr("Show other chords that fit..."))) {
      S.altFor = static_cast<int>(i);
      S.alts = ch::alternatives(S.prog, i);
    }
    if (ImGui::MenuItem(i18n::tr("Add a passing chord after it"), nullptr, false, ch::chordLength(S.prog, i) >= 2 * patBeat(a.doc.song())))
      edit(a, [&](ch::ChordProgression& p) { ch::addPassingChord(p, i, patBeat(a.doc.song())); });
    if (ImGui::BeginMenu(i18n::tr("Choose the chord"))) {
      ui::Label("ROOT NOTE");
      for (int k = 0; k < 12; ++k) {
        if (k % 6) ImGui::SameLine();
        if (ui::TextButton(ch::noteName(k).c_str(), c.root == k, 30)) editChords(a, i, [k](ch::Chord& x) { ch::setRoot(x, k); });
      }
      ui::Label("CHORD");
      const auto& q = ch::qualities();
      for (size_t k = 0; k < q.size(); ++k) {
        if (std::string(q[k].symbol) == "(8va)") continue;
        const std::string l = ch::noteName(c.root) + q[k].symbol + "  " + q[k].name;
        if (ImGui::MenuItem(l.c_str(), nullptr, c.quality == static_cast<int>(k))) editChords(a, i, [k](ch::Chord& x) { x.quality = static_cast<int>(k); });
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Type the chord name..."))) S.typeFor = static_cast<int>(i);
    if (ImGui::MenuItem(i18n::tr("Learn from MIDI input"), nullptr, S.learn)) {
      S.learn = !S.learn;
      S.sel = {i};
      S.learned.clear();
    }
  }
  ui::Label("CHANGE NOTES");
  if (ImGui::BeginMenu(i18n::tr(C_("chord inversion", "Invert")))) {
    if (ImGui::MenuItem(i18n::tr("Up"))) editChords(a, i, [](ch::Chord& x) { ch::invert(x, 1); });
    if (ImGui::MenuItem(i18n::tr("Down"))) editChords(a, i, [](ch::Chord& x) { ch::invert(x, -1); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Transpose"))) {
    if (ImGui::MenuItem(i18n::tr("A semitone up"))) editChords(a, i, [](ch::Chord& x) { ch::transpose(x, 1); });
    if (ImGui::MenuItem(i18n::tr("A semitone down"))) editChords(a, i, [](ch::Chord& x) { ch::transpose(x, -1); });
    if (ImGui::MenuItem(i18n::tr("An octave up"))) editChords(a, i, [](ch::Chord& x) { x.octave += 1; });
    if (ImGui::MenuItem(i18n::tr("An octave down"))) editChords(a, i, [](ch::Chord& x) { x.octave -= 1; });
    if (ImGui::MenuItem(i18n::tr("Bass an octave up"))) editChords(a, i, [](ch::Chord& x) { x.bassOctave += 1; });
    if (ImGui::MenuItem(i18n::tr("Bass an octave down"))) editChords(a, i, [](ch::Chord& x) { x.bassOctave -= 1; });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Fixed bass"))) {
    if (ImGui::MenuItem(i18n::tr("The chord's root"), nullptr, c.fixedBass < 0)) editChords(a, i, [](ch::Chord& x) { x.fixedBass = -1; });
    for (int k = 0; k < 12; ++k)
      if (ImGui::MenuItem(ch::noteName(k).c_str(), nullptr, c.fixedBass == k)) editChords(a, i, [k](ch::Chord& x) { x.fixedBass = k; });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Extra notes"))) {
    if (ImGui::MenuItem(i18n::tr("Leave one note out"), nullptr, c.extra < 0)) editChords(a, i, [](ch::Chord& x) { x.extra = -1; });
    static const char* const n[] = {"None", i18n::N_("One note"), i18n::N_("Two notes"), i18n::N_("Three notes")};
    for (int k = 0; k < 4; ++k)
      if (ImGui::MenuItem(i18n::tr(n[k]), nullptr, c.extra == k)) editChords(a, i, [k](ch::Chord& x) { x.extra = k; });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Voicing"))) {
    // K-545: ("Close" and "Open" are not the window's commands here; the order of ch::Voicing)
    static const char* const kVoicings[] = {C_("voicing", "Close"), C_("voicing", "Open"), C_("voicing", "Drop 2"), C_("voicing", "Spread"), C_("voicing", "Smooth")};
    static_assert(sizeof kVoicings / sizeof kVoicings[0] == static_cast<size_t>(ch::Voicing::Count), "a name per voicing");
    for (int k = 0; k < static_cast<int>(ch::Voicing::Count); ++k)
      if (ImGui::MenuItem(i18n::tr(kVoicings[k]), nullptr, static_cast<int>(c.voicing) == k))
        editChords(a, i, [k](ch::Chord& x) { x.voicing = static_cast<ch::Voicing>(k); });
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Colour"))) {
    for (int k = 0; k < kNoteColors; ++k)
      if (ImGui::MenuItem(std::to_string(k + 1).c_str(), nullptr, c.color == k)) editChords(a, i, [k](ch::Chord& x) { x.color = k; });
    ImGui::EndMenu();
  }
  ui::Label("PIANO ROLL NOTES");
  if (ImGui::MenuItem(i18n::tr("Snap the pattern's notes to the chords"))) {
    std::vector<Note> b = S.base;
    if (ch::snapNotes(b, S.prog, startTick(a.doc.song())) > 0) {
      S.base = b;
      writeNow(a);
    }
  }
  if (ImGui::BeginMenu(i18n::tr("Note linking"))) {
    if (ImGui::MenuItem(i18n::tr("Write the chord again (replace)"))) setLinked(a, i, true);
    if (ImGui::MenuItem(i18n::tr("Link"), nullptr, c.linked)) setLinked(a, i, true);
    if (ImGui::MenuItem(i18n::tr("Unlink (keep its notes as they are)"), nullptr, !c.linked)) setLinked(a, i, false);
    ImGui::EndMenu();
  }
  ui::Label("CHORD ACTIONS");
  if (ImGui::MenuItem(i18n::tr("Copy"))) {
    S.clip.clear();
    if (multi)
      for (size_t k : S.sel) S.clip.push_back(S.prog.chords[k]);
    else
      S.clip.push_back(c);
  }
  if (ImGui::MenuItem(i18n::tr("Paste after it"), nullptr, false, !S.clip.empty()))
    edit(a, [&](ch::ChordProgression& p) {
      int at = static_cast<int>(i) + 1;
      for (const auto& k : S.clip) ch::addChord(p, k, at++);
    });
  if (!multi && ImGui::BeginMenu(i18n::tr("Swap with"))) {
    if (ImGui::MenuItem(i18n::tr("The chord on the left"), nullptr, false, i > 0)) edit(a, [&](ch::ChordProgression& p) { ch::swapChords(p, i, i - 1); });
    if (ImGui::MenuItem(i18n::tr("The chord on the right"), nullptr, false, i + 1 < S.prog.chords.size()))
      edit(a, [&](ch::ChordProgression& p) { ch::swapChords(p, i, i + 1); });
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Delete"), nullptr, false, S.prog.chords.size() > 1)) {
    std::vector<size_t> which = multi ? std::vector<size_t>(S.sel.begin(), S.sel.end()) : std::vector<size_t>{i};
    std::sort(which.rbegin(), which.rend());
    edit(a, [&](ch::ChordProgression& p) {
      for (size_t k : which)
        if (p.chords.size() > 1) ch::removeChord(p, k);
    });
    S.sel.clear();
  }
}

void genModeMenu() {
  ui::Label("NOTES WRITTEN");
  ImGui::MenuItem(i18n::tr("Chord notes"), nullptr, &S.withMain);
  ImGui::MenuItem(i18n::tr("Bass notes"), nullptr, &S.withBass);
  ui::Label("NOTES ALREADY IN THE PATTERN");
  for (int k = 0; k < static_cast<int>(ch::NonChordMode::Count); ++k)
    if (ImGui::MenuItem(i18n::tr(ch::nonChordModeName(static_cast<ch::NonChordMode>(k))), nullptr, static_cast<int>(S.mode) == k))
      S.mode = static_cast<ch::NonChordMode>(k);
}

// ------------------------------------------------------------------ the chord lane

void chordLane(App& a, float height) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float W = std::max(200.0f, ImGui::GetContentRegionAvail().x);
  ImGui::InvisibleButton("##lane", ImVec2(W, height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  const ImVec2 p1(p0.x + W, p0.y + height);
  dl->AddRectFilled(p0, p1, P.well, theme::radius());
  const Tick total = std::max<Tick>(1, ch::totalLength(S.prog));
  const Tick viewLen = std::max<Tick>(total, 4 * patBar(s));
  const float pxPerTick = (W - 8) / static_cast<float>(viewLen);
  auto xOf = [&](Tick t) { return p0.x + 4 + static_cast<float>(t) * pxPerTick; };
  // Beat / bar lines.
  for (Tick t = 0; t <= viewLen; t += patBeat(s))
    dl->AddLine(ImVec2(std::round(xOf(t)), p0.y + 2), ImVec2(std::round(xOf(t)), p1.y - 2), t % patBar(s) == 0 ? P.gridBar : P.gridBeat);
  const ImGuiIO& io = ImGui::GetIO();
  int hoverChord = -1;
  bool hoverEdge = false;
  const int playing = S.pv.on ? S.pvChord : -1;
  for (size_t i = 0; i < S.prog.chords.size(); ++i) {
    const ch::Chord& c = S.prog.chords[i];
    const float x0 = xOf(ch::chordStart(S.prog, i)) + 1, x1 = xOf(ch::chordStart(S.prog, i) + ch::chordLength(S.prog, i)) - 1;
    const ImVec2 a0(x0, p0.y + 6), a1(x1, p1.y - 6);
    const bool sel = S.sel.count(i) > 0;
    const ImU32 tint = theme::lit(theme::rgb(theme::role::kStamp));
    dl->AddRectFilled(a0, a1, sel ? theme::withAlpha(tint, 0.38f) : P.surface700, theme::radiusLg());
    if (static_cast<int>(i) == playing) dl->AddRectFilled(a0, a1, theme::withAlpha(P.playhead, 0.25f), theme::radiusLg());
    dl->AddRect(a0, a1, sel ? tint : P.lineStrong, theme::radiusLg(), 0, sel ? 1.5f : 1.0f);
    // Colour group stripe.
    static const uint32_t stripe[16] = {0x6E9F4B, 0x5A8FD8, 0xD8A25A, 0xC0504D, 0x8064A2, 0x4BACC6, 0xF79646, 0x9BBB59,
                                        0x2C4D75, 0x772C2A, 0x5F7530, 0x4D3B62, 0x276A7C, 0xB65708, 0x7F7F7F, 0xD99694};
    dl->AddRectFilled(a0, ImVec2(a1.x, a0.y + 3), theme::rgb(stripe[std::clamp(c.color, 0, 15)]), theme::radiusLg());
    // Name, second name, notes.
    const std::string name = chordLabel(c);
    const std::string other = S.roman ? ch::chordName(c) : ch::romanName(c, S.prog.key, S.prog.scale);
    const float bw = x1 - x0;
    ImFont* big = a.fontBold;
    dl->PushClipRect(a0, a1, true);
    dl->AddText(big, theme::kFontTitle, ImVec2(x0 + 6, a0.y + 8), c.linked ? P.text : P.textDim, name.c_str());
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x0 + 6, a0.y + 28), P.textDim, other.c_str());
    // Mini keyboard dots: one row per voiced note (bass in its own colour).
    const auto v = ch::voice(S.prog, i);
    const float ky0 = a0.y + 46, ky1 = a1.y - 6;
    if (ky1 > ky0 + 8) {
      auto yOf = [&](int pitch) { return ky1 - (static_cast<float>(pitch - 36) / 60.0f) * (ky1 - ky0); };
      if (c.main)
        for (int pitch : v.main) dl->AddRectFilled(ImVec2(x0 + 6, yOf(pitch) - 1.5f), ImVec2(x0 + std::min(bw - 6, 40.0f), yOf(pitch) + 1.5f), theme::lit(theme::rgb(theme::role::kDraw)), 1);
      if (c.bass && v.bass >= 0)
        dl->AddRectFilled(ImVec2(x0 + 6, yOf(v.bass) - 1.5f), ImVec2(x0 + std::min(bw - 6, 40.0f), yOf(v.bass) + 1.5f), theme::lit(theme::rgb(theme::role::kGraph)), 1);
    }
    if (c.locked) ui::drawIcon(dl, ui::Icon::Lock, ImVec2(x1 - 10, a0.y + 14), 11, P.textDim);
    if (!c.linked) dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(x0 + 6, a1.y - 16), P.textFaint, i18n::tr("unlinked"));
    dl->PopClipRect();
    if (hovered && io.MousePos.x >= a0.x && io.MousePos.x < a1.x + 3) {
      hoverChord = static_cast<int>(i);
      hoverEdge = io.MousePos.x > a1.x - 6;
    }
  }
  if (hovered) {
    if (hoverEdge) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    a.setHint(hoverChord >= 0 ? "Click: select (Ctrl adds) · drag: swap places · drag the right edge: length · double-click: type a name · right-click: chord menu"
                              : "Right-click: add a chord");
  }
  // Mouse.
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && hoverChord >= 0) {
    const size_t i = static_cast<size_t>(hoverChord);
    if (io.KeyCtrl || io.KeySuper) {
      if (!S.sel.erase(i)) S.sel.insert(i);
    } else if (io.KeyShift && !S.sel.empty()) {
      const size_t a0 = std::min(i, *S.sel.begin()), a1 = std::max(i, *S.sel.rbegin());
      for (size_t k = a0; k <= a1; ++k) S.sel.insert(k);
    } else if (!S.sel.count(i)) {
      S.sel = {i};
    }
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) S.typeFor = hoverChord;
    S.drag = hoverChord;
    S.dragKind = hoverEdge ? 1 : 0;
    S.dragX = io.MousePos.x;
    S.dragLen = ch::chordLength(S.prog, i);
    S.dragging = false;
    soundChord(a, i, S.pressHeld);
  }
  if (S.drag >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    const float dx = io.MousePos.x - S.dragX;
    if (std::fabs(dx) > 3 && !S.dragging) {
      S.dragging = true;
      if (S.dragKind == 1) {  // the whole resize drag is one editor step
        S.undo.push_back(S.prog);
        S.redo.clear();
      }
    }
    if (S.dragging && S.dragKind == 1) {
      const Tick g = snapTicks(s);
      Tick len = S.dragLen + static_cast<Tick>(std::llround(dx / pxPerTick / static_cast<float>(g))) * g;
      len = std::max(g, len);
      const size_t i = static_cast<size_t>(S.drag);
      if (i < S.prog.chords.size() && len != ch::chordLength(S.prog, i)) {
        S.prog.chords[i].length = len;
        writeNow(a);
      }
    }
  }
  if (S.drag >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    if (S.dragging && S.dragKind == 0 && hoverChord >= 0 && hoverChord != S.drag) {
      const size_t from = static_cast<size_t>(S.drag), to = static_cast<size_t>(hoverChord);
      edit(a, [&](ch::ChordProgression& p) { ch::swapChords(p, from, to); });
      S.sel = {to};
    }
    S.drag = -1;
    releaseHeld(a, S.pressHeld);
  }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    if (hoverChord >= 0 && !S.sel.count(static_cast<size_t>(hoverChord))) S.sel = {static_cast<size_t>(hoverChord)};
    ImGui::OpenPopup(hoverChord >= 0 ? "##chordmenu" : "##newchord");
    S.typeFor = -1;
    S.drag = -1;
    if (hoverChord >= 0) ImGui::GetStateStorage()->SetInt(ImGui::GetID("##menuchord"), hoverChord);
  }
  if (ImGui::BeginPopup("##chordmenu")) {
    const int i = ImGui::GetStateStorage()->GetInt(ImGui::GetID("##menuchord"), -1);
    if (i >= 0 && static_cast<size_t>(i) < S.prog.chords.size()) chordMenu(a, static_cast<size_t>(i));
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##newchord")) {
    if (ImGui::MenuItem(i18n::tr("Add a chord at the end")))
      edit(a, [&](ch::ChordProgression& p) {
        ch::Chord c = p.chords.empty() ? ch::diatonicChord(p.key, p.scale, 1) : p.chords.back();
        c.length = lenTicks(s, S.newLen);
        c.locked = false;
        ch::addChord(p, c, -1);
      });
    if (ImGui::MenuItem(i18n::tr("Paste at the end"), nullptr, false, !S.clip.empty()))
      edit(a, [&](ch::ChordProgression& p) {
        for (const auto& k : S.clip) ch::addChord(p, k, -1);
      });
    ImGui::EndPopup();
  }
}

// ------------------------------------------------------------------ panels

// The toolbar rows flow: each group of controls (a label and what it names, a stepper, a pair of
// buttons) goes on the current row while it fits the window, else it starts a new row, so no button
// is ever cut off at the right edge (a narrow window or a 200 % interface gets more rows). A group's
// width is the one it had last frame (the first frame lays everything on one row).
struct FlowGroup {
  const char* name;
  float x0, x1, y0;  // as drawn last, screen px
};
struct FlowState {
  std::map<ImGuiID, float> width;  // per group, as drawn last frame
  std::vector<FlowGroup> drawn;    // this frame's groups (dev "chordtool")
  float right = 0;                 // the window's content right edge this frame
  int frame = -1;
};
FlowState& flow() {
  static FlowState f;
  return f;
}
const char* gFlowName = nullptr;
// Starts a group: `first` at the start of a row function (the row's own start), else after `gap` px on
// the current row when the group fits there, else on a new row.
void flowBegin(const char* name, bool first, float gap) {
  FlowState& f = flow();
  if (f.frame != ImGui::GetFrameCount()) {
    f.frame = ImGui::GetFrameCount();
    f.drawn.clear();
  }
  f.right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
  if (!first) {
    ImGui::SameLine(0, gap);
    const auto it = f.width.find(ImGui::GetID(name));
    const float w = it == f.width.end() ? 0.0f : it->second;
    if (ImGui::GetCursorScreenPos().x + w > f.right + 0.5f) ImGui::NewLine();
  }
  gFlowName = name;
  ImGui::BeginGroup();
}
// Whether a group fits on the current row, by the width it had when last drawn.
bool flowFits(const char* name, float gap) {
  const FlowState& f = flow();
  const auto it = f.width.find(ImGui::GetID(name));
  return it == f.width.end() || ImGui::GetItemRectMax().x + gap + it->second <= f.right + 0.5f;
}
// A group at the right end of the current row (or of a row of its own where it does not fit).
void flowRight(const char* name, float gap) {
  const FlowState& f = flow();
  const auto it = f.width.find(ImGui::GetID(name));
  const float x = f.right - (it == f.width.end() ? 0.0f : it->second);
  ImGui::SameLine(0, gap);
  if (ImGui::GetCursorScreenPos().x > x + 0.5f) ImGui::NewLine();
  ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
  gFlowName = name;
  ImGui::BeginGroup();
}
void flowEnd() {
  ImGui::EndGroup();
  FlowState& f = flow();
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  f.width[ImGui::GetID(gFlowName)] = r1.x - r0.x;
  f.drawn.push_back({gFlowName, r0.x, r1.x, r0.y});
}

// A horizontal slider with a thin handle line and a soft fill up to the value; the value stands right of the track,
// as at every slider (K-570 g). Same behaviour as ImGui's slider (drag, Ctrl+click to type).
struct SliderSeen {
  std::string id, text;
  float x0, x1, handle, textX0, textX1;
};
std::vector<SliderSeen>& slidersSeen() {
  static std::vector<SliderSeen> v;
  return v;
}
template <class T, class F>
bool readableSlider(const char* id, T* v, T lo, T hi, const char* fmt, float width, F&& slider) {
  const auto& P = pal();
  const ImGuiStyle& st = ImGui::GetStyle();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 bg = ImGui::GetColorU32(ImGuiCol_FrameBg), bgHov = ImGui::GetColorU32(ImGuiCol_FrameBgHovered),
              bgAct = ImGui::GetColorU32(ImGuiCol_FrameBgActive);
  dl->ChannelsSplit(2);
  dl->ChannelsSetCurrent(1);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0u);
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0u);
  ImGui::PushStyleColor(ImGuiCol_SliderGrab, 0u);
  ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, 0u);
  ImGui::SetNextItemWidth(width);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool changed = slider(id, v, lo, hi, fmt);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  ImGui::PopStyleColor(5);
  // under the text: the field, the fill up to the value and the handle (where ImGui's grab would be centred)
  dl->ChannelsSetCurrent(0);
  const float h = ImGui::GetFrameHeight();
  const float track = GImGuiGridlineSliderTrack.Max.x - at.x;  // K-570 g: the number stands right of the track
  const ImVec2 f0(at.x, ImGui::GetItemRectMin().y), f1(at.x + track, ImGui::GetItemRectMin().y + h);
  dl->AddRectFilled(f0, f1, act ? bgAct : hov ? bgHov : bg, st.FrameRounding);
  const float n = hi > lo ? std::clamp(static_cast<float>(*v - lo) / static_cast<float>(hi - lo), 0.0f, 1.0f) : 0.0f;
  const float pad = 2.0f, grab = st.GrabMinSize;
  const float hx = std::round(f0.x + pad + grab * 0.5f + n * (track - 2 * pad - grab));
  dl->AddRectFilled(f0, ImVec2(std::max(f0.x + 2.0f, hx), f1.y), theme::withAlpha(P.text, act ? 0.12f : 0.07f), st.FrameRounding,
                    ImDrawFlags_RoundCornersLeft);
  dl->AddRectFilled(ImVec2(f0.x + 1.0f, f1.y - 3.0f), ImVec2(std::max(f0.x + 2.0f, hx), f1.y - 1.0f), P.accent, 1.0f);
  dl->AddLine(ImVec2(hx, f0.y + 3.0f), ImVec2(hx, f1.y - 1.0f), act ? P.hot : (P.dark ? P.paper : P.text), 2.0f);
  dl->ChannelsMerge();
  char txt[64];
  std::snprintf(txt, sizeof txt, fmt, *v);
  const float tw = ImGui::CalcTextSize(txt).x;
  slidersSeen().push_back({id, txt, f0.x, f1.x, hx, f1.x + 8.0f, f1.x + 8.0f + tw});
  return changed;
}
// The width a slider needs for its handle to travel `travel` px beside its number, `widest` being its longest one (K-570 g).
float sliderWidth(float travel, const char* widest) {
  const float fs = ImGui::GetFontSize(), step = fs * 0.5f;
  const float number = std::ceil(ImGui::CalcTextSize(widest).x / step) * step + 8.0f;
  return travel + 4.0f + ImGui::GetStyle().GrabMinSize + number;
}
bool readableSliderFloat(const char* id, float* v, float lo, float hi, const char* fmt, float width) {
  return readableSlider(id, v, lo, hi, fmt, width, [](const char* i, float* x, float l, float u, const char* f) { return ImGui::SliderFloat(i, x, l, u, f); });
}
bool readableSliderInt(const char* id, int* v, int lo, int hi, const char* fmt, float width) {
  return readableSlider(id, v, lo, hi, fmt, width, [](const char* i, int* x, int l, int u, const char* f) { return ImGui::SliderInt(i, x, l, u, f); });
}

// "- value +" stepper; returns true when the value changed.
bool stepper(const char* id, int* v, int lo, int hi, const char* fmt) {
  ImGui::PushID(id);
  bool ch = false;
  // K-628: both signs as icons in one box size, 6 px beside the number
  auto sign = [&](const char* sid, ui::Icon icon) {
    const bool r = ui::TextButton(sid, false, 22);
    const ImVec2 q0 = ImGui::GetItemRectMin(), q1 = ImGui::GetItemRectMax();
    ui::drawIconBox(ImGui::GetWindowDrawList(), icon, ImVec2(std::round((q0.x + q1.x) * 0.5f), std::round((q0.y + q1.y) * 0.5f)), 14.0f, pal().text);
    return r;
  };
  if (sign("##minus", ui::Icon::Minus) && *v > lo) --*v, ch = true;
  ImGui::SameLine(0, 6.0f);
  char b[32];
  std::snprintf(b, sizeof b, fmt, *v);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(b);
  ImGui::SameLine(0, 6.0f);
  if (sign("##plus", ui::Icon::Plus) && *v < hi) ++*v, ch = true;
  ImGui::PopID();
  return ch;
}

// A list as wide as its longest name in this language (at least w), so its width stays when another is picked.
float comboRoom(const char* const* names, int n, float w) {
  for (int k = 0; k < n; ++k) w = std::max(w, std::ceil(ImGui::CalcTextSize(i18n::tr(names[k])).x) + theme::kS2 * 2 + 14);
  return w;
}
// A worded button at least w wide, wider where its text in this language needs it (K-545).
float wordButtonWidth(const char* label, float w) { return std::max(w, std::ceil(ImGui::CalcTextSize(i18n::tr(label)).x) + 16); }
float footerEnd = 0;  // (dev: "chordtool" prints where the bottom buttons end)
bool wordButton(const char* id, const char* label, float w, const char* hint, bool primary = false) {
  const char* const text = i18n::tr(label);
  const float need = std::ceil(ImGui::CalcTextSize(text).x) + 12;
  w = wordButtonWidth(label, w);
  ui::combofit::note(id, w, need, text);
  return primary ? ui::PrimaryButton(label, w, hint) : ui::TextButton(label, false, w, hint);
}
void helperCombo(const char* id, const char* preview, float w, const std::function<void()>& items) {
  if (!ui::BeginCombo(id, preview, w)) return;
  items();
  ImGui::EndCombo();
}

void switchTarget(App& a, int target);

// K-545: whether the undo buttons go below: longer words, or a narrow window, leave them no room at the end of the first row.
bool& undoBelow() {
  static bool b = false;
  return b;
}
// The window's own Undo / Redo: a group of the first row, or at the right end of the second.
void undoButtons(App& a, bool below) {
  if (below) flowRight("undo", theme::kS2);
  else flowBegin("undo", false, theme::kS2);
  // K-141: while this window is focused, the Undo / Redo shortcuts move its own history first.
  const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const bool keyUndo = focused && !S.undo.empty() && undoui::editorPressed(-1);
  const bool keyRedo = focused && !S.redo.empty() && undoui::editorPressed(1);
  if ((ui::IconButton("##undo", ui::Icon::Undo, false, theme::kControlH, "Undo the last chord edit") || keyUndo) && !S.undo.empty()) {
    S.redo.push_back(S.prog);
    S.prog = S.undo.back();
    S.undo.pop_back();
    writeNow(a);
  }
  ImGui::SameLine(0, theme::kS2);
  if ((ui::IconButton("##redo", ui::Icon::Redo, false, theme::kControlH, "Redo") || keyRedo) && !S.redo.empty()) {
    S.undo.push_back(S.prog);
    S.prog = S.redo.back();
    S.redo.pop_back();
    writeNow(a);
  }
  flowEnd();
}

void topStrip(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const Channel* c = s.channel(S.chan);
  const Pattern* pt = s.pattern(S.pat);
  // K-102: the target: the pattern's notes, or the song's chord lane
  static const char* const targets[] = {"Pattern", C_("chord lane", "Lane")};
  int tg = S.target;
  flowBegin("target", true, 0);
  if (ui::Segmented("##target", targets, 2, &tg, 116)) switchTarget(a, tg);
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##targetmenu");
  if (ImGui::BeginPopup("##targetmenu")) {
    if (ImGui::MenuItem(i18n::tr("Write into the pattern"), nullptr, S.target == 0)) switchTarget(a, 0);
    if (ImGui::MenuItem(i18n::tr("Write into the song's chord lane"), nullptr, S.target == 1)) switchTarget(a, 1);
    ImGui::EndPopup();
  }
  ui::Hint("Where the progression goes: the pattern's notes, or the song's chord lane (the chords every part follows)");
  ImGui::SameLine(0, theme::kS2);
  ImGui::AlignTextToFramePadding();
  if (S.target == 1) {
    ImGui::TextColored(theme::vec(P.textDim), i18n::tr("The song's chords from bar %d"), S.startBar + 1);
    ui::Hint("The progression is written into the chord lane from this bar (From bar moves it)");
  } else {
    ImGui::TextColored(theme::vec(P.textDim), "%s  ·  %s", c ? c->name.c_str() : "?", pt ? pt->name.c_str() : "?");
    ui::Hint("The channel and pattern the progression is written into (where the editor was opened)");
  }
  flowEnd();
  const float firstRow = flow().drawn.back().y0;
  flowBegin("key", false, theme::kS3);
  int key = S.prog.key, scale = S.prog.scale;
  helperCombo("##key", ch::noteName(key).c_str(), 52, [&] {
    for (int k = 0; k < 12; ++k)
      if (ImGui::Selectable(ch::noteName(k).c_str(), key == k)) key = k;
  });
  ui::Hint("Key of the progression (roman numerals and new chords follow it)");
  ImGui::SameLine(0, theme::kS2);
  const auto& sc = tools::scales();
  float scaleW = 130;  // K-545: room for the longest scale name
  for (size_t k = 1; k < sc.size(); ++k) scaleW = std::max(scaleW, std::ceil(ImGui::CalcTextSize(i18n::tr(sc[k].name)).x) + theme::kS2 * 2 + 16);
  helperCombo("##scale", i18n::tr(sc[static_cast<size_t>(gl::clampSafe(scale, 1, static_cast<int>(sc.size()) - 1))].name), scaleW, [&] {
    for (size_t k = 1; k < sc.size(); ++k)
      if (ImGui::Selectable(i18n::tr(sc[k].name), scale == static_cast<int>(k))) scale = static_cast<int>(k);
  });
  if (key != S.prog.key || scale != S.prog.scale) edit(a, [&](ch::ChordProgression& p) { p.key = key, p.scale = scale; });
  flowEnd();
  flowBegin("octave", false, theme::kS2);
  int oct = S.prog.octave;
  if (stepper("##oct", &oct, 1, 8, i18n::tr("Oct %d"))) edit(a, [oct](ch::ChordProgression& p) { p.octave = oct; });
  ui::Hint("Base octave of the progression (every chord moves with it)");
  flowEnd();
  flowBegin("names", false, theme::kS2);
  static const char* const names[] = {i18n::N_("Names"), i18n::N_("Numerals")};
  int r = S.roman ? 1 : 0;
  if (ui::Segmented("##names", names, 2, &r, 66)) S.roman = r == 1;
  ui::Hint("Chord names: letter names, or numerals relative to the key");
  flowEnd();
  flowBegin("count", false, theme::kS2);
  // Chord count.
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Chords"));
  ImGui::SameLine(0, theme::kS2);
  int count = static_cast<int>(S.prog.chords.size());
  if (stepper("##count", &count, 1, 32, "%d")) {
    edit(a, [&](ch::ChordProgression& p) {
      while (static_cast<int>(p.chords.size()) < count) {
        ch::Chord c = p.chords.empty() ? ch::diatonicChord(p.key, p.scale, 1) : p.chords.back();
        c.length = lenTicks(s, S.newLen);
        c.locked = false;
        ch::addChord(p, c, -1);
      }
      while (static_cast<int>(p.chords.size()) > count) p.chords.pop_back();
    });
  }
  ImGui::SameLine(0, theme::kS2);
  static const char* const lens[] = {"Beat", "2 beats", "Bar", "2 bars"};
  helperCombo("##newlen", i18n::tr(lens[S.newLen]), comboRoom(lens, 4, 76), [&] {
    for (int k = 0; k < 4; ++k)
      if (ImGui::Selectable(i18n::tr(lens[k]), S.newLen == k)) S.newLen = k;
  });
  ui::Hint("Length of chords added to the progression");
  ImGui::SameLine(0, theme::kS2);
  const char* const fitText = i18n::tr(C_("chord lengths", "Fit"));
  const float fitNeed = std::ceil(ImGui::CalcTextSize(fitText).x) + 12, fitW = std::max(34.0f, fitNeed + 4);
  ui::combofit::note("##fitlen", fitW, fitNeed, fitText);
  if (ui::TextButton(C_("chord lengths", "Fit"), false, fitW)) edit(a, [&](ch::ChordProgression& p) {
    ch::rescale(p, lenTicks(s, S.newLen) * static_cast<Tick>(p.chords.size()), snapTicks(s));
  });
  ui::Hint("Rescale: every chord gets the chosen length (proportions kept)");
  flowEnd();
  flowBegin("snap", false, theme::kS2);
  static const char* const snaps[] = {i18n::N_("Snap step"), i18n::N_("Snap beat"), i18n::N_("Snap bar")};
  helperCombo("##snap", i18n::tr(snaps[S.snap]), comboRoom(snaps, 3, 86), [&] {
    for (int k = 0; k < 3; ++k)
      if (ImGui::Selectable(i18n::tr(snaps[k]), S.snap == k)) S.snap = k;
  });
  ui::Hint("Grid for resizing chords");
  flowEnd();
  // (where the row itself went on to a second one, they stand at that one's right end)
  undoBelow() = !flowFits("undo", theme::kS2);
  if (!undoBelow()) undoButtons(a, flow().drawn.back().y0 > firstRow + 1);
}

void generatorRow(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  flowBegin("adventure", true, 0);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Adventure"));
  ImGui::SameLine(0, theme::kS2);
  float adv = static_cast<float>(S.adventure);
  if (readableSliderFloat("##adv", &adv, 0.0f, 1.0f, "%.2f", sliderWidth(104, "1.00"))) S.adventure = adv;
  ui::Hint("How far generated chords stray from the usual moves of the key");
  flowEnd();
  flowBegin("generate", false, theme::kS2);
  if (wordButton("##gen", "Generate", 80, "New chords for every unlocked chord", true)) {
    S.seed = S.seed * 1664525u + 1013904223u;
    edit(a, [&](ch::ChordProgression& p) { ch::regenerate(p, {}, S.adventure, S.seed); });
  }
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##fromnotes", "From the notes", 104, "Read the chords the pattern's notes already form (one per chord slot)")) {
    const auto an = ch::analyze(S.base, S.prog.key, S.prog.scale, startTick(s), S.prog.chordLength, static_cast<int>(S.prog.chords.size()));
    edit(a, [&](ch::ChordProgression& p) {
      for (size_t k = 0; k < p.chords.size() && k < an.chords.size(); ++k) {
        if (p.chords[k].locked) continue;
        p.chords[k].root = an.chords[k].root;
        p.chords[k].quality = an.chords[k].quality;
        p.chords[k].fixedBass = an.chords[k].fixedBass;
      }
    });
  }
  flowEnd();
  flowBegin("preview", false, theme::kS3);
  if (ui::IconButton("##play", S.pv.on ? ui::Icon::Stop : ui::Icon::Play, S.pv.on, theme::kControlH,
                     S.pv.on ? "Stop the preview" : "Play the progression on the target channel")) {
    if (S.pv.on)
      stopPreview(a);
    else
      startPreview(a, S.sel.empty() ? 0 : *S.sel.begin());
  }
  ImGui::SameLine(0, theme::kS3);
  if (wordButton("##notes", "Notes...", 70, "Which notes are written and what happens to notes already in the pattern")) ImGui::OpenPopup("##genmode");
  if (ImGui::BeginPopup("##genmode")) {
    const auto before = std::make_tuple(S.withMain, S.withBass, S.mode);
    genModeMenu();
    if (before != std::make_tuple(S.withMain, S.withBass, S.mode)) writeNow(a);
    ImGui::EndPopup();
  }
  flowEnd();
  flowBegin("from bar", false, theme::kS2);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("From bar"));
  ImGui::SameLine(0, theme::kS2);
  int sb = S.startBar + 1;
  if (stepper("##start", &sb, 1, 999, "%d")) {
    S.startBar = sb - 1;
    writeNow(a);
  }
  flowEnd();
  flowBegin("write while editing", false, theme::kS2);
  if (ImGui::Checkbox(i18n::tr("Write while editing"), &S.live) && S.live) writeNow(a);
  ui::Hint("Off: the pattern changes only when you press Accept");
  flowEnd();
  if (undoBelow()) undoButtons(a, true);
}

void alternativesRow(App& a) {
  if (S.altFor < 0 || static_cast<size_t>(S.altFor) >= S.prog.chords.size()) return;
  const auto& P = pal();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), i18n::tr("Instead of %s:"), chordLabel(S.prog.chords[static_cast<size_t>(S.altFor)]).c_str());
  for (size_t k = 0; k < S.alts.size(); ++k) {
    ImGui::SameLine(0, theme::kS2);
    ImGui::PushID(static_cast<int>(k));
    if (ui::TextButton(chordLabel(S.alts[k]).c_str(), false, 0, "Use this chord")) {
      const size_t i = static_cast<size_t>(S.altFor);
      const ch::Chord pick = S.alts[k];
      edit(a, [&](ch::ChordProgression& p) {
        p.chords[i].root = pick.root;
        p.chords[i].quality = pick.quality;
        p.chords[i].fixedBass = -1;
      });
      S.altFor = -1;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      // Right-click: hear the alternative.
      ch::ChordProgression tmp = S.prog;
      tmp.chords[static_cast<size_t>(S.altFor)].root = S.alts[k].root;
      tmp.chords[static_cast<size_t>(S.altFor)].quality = S.alts[k].quality;
      std::swap(tmp, S.prog);
      soundChord(a, static_cast<size_t>(S.altFor), S.pressHeld);
      std::swap(tmp, S.prog);
    }
    ImGui::PopID();
  }
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) releaseHeld(a, S.pressHeld);
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton("Close##alts", false, 50)) S.altFor = -1;
}

// K-102: the palette: the key's chords (I to vii) and chords borrowed from the parallel key, one click
// each (added at the end, or put in place of the one selected chord); a right-click opens its menu.
// Then Suggest (a next chord that fits), Listen (clicks sound chords) and the lane moves: Send to lane
// / From lane (the pattern target), one undo step each.
void soundOne(App& a, const ch::Chord& c) {
  ch::ChordProgression tmp = S.prog;
  tmp.chords.assign(1, c);
  std::swap(tmp, S.prog);
  soundChord(a, 0, S.pressHeld);
  std::swap(tmp, S.prog);
}

void usePalette(App& a, const ch::Chord& pick, bool replace) {
  const Song& s = a.doc.song();
  if (replace && S.sel.size() == 1) {
    const size_t i = *S.sel.begin();
    edit(a, [&](ch::ChordProgression& p) {
      if (i >= p.chords.size()) return;
      p.chords[i].root = pick.root;
      p.chords[i].quality = pick.quality;
      p.chords[i].fixedBass = -1;
    });
    return;
  }
  ch::Chord c = pick;
  c.length = lenTicks(s, S.newLen);
  edit(a, [&](ch::ChordProgression& p) { ch::addChord(p, c, -1); });
  S.sel = {S.prog.chords.size() - 1};
}

void paletteRow(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const int key = S.prog.key, scale = std::max(1, S.prog.scale);
  std::vector<std::pair<ch::Chord, bool>> chips;  // chord, borrowed
  for (int d = 1; d <= 7; ++d) chips.push_back({ch::diatonicChord(key, scale, d), false});
  const int parallel = scale == 1 ? 2 : scale == 2 ? 1 : 0;
  if (parallel > 0) {
    for (int d : {4, 6, 7, 3, 2, 5}) {
      const ch::Chord b = ch::diatonicChord(key, parallel, d);
      bool dup = false;
      for (const auto& c : chips) dup = dup || (c.first.root == b.root && c.first.quality == b.quality);
      if (!dup && chips.size() < 11) chips.push_back({b, true});
    }
  }
  flowBegin("key chords", true, 0);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Key chords"));
  static int menuFor = -1;
  const float chipW = 52;
  for (size_t k = 0; k < chips.size(); ++k) {
    if (k > 0 && chips[k].second && !chips[k - 1].second) {
      flowEnd();
      flowBegin("borrowed", false, theme::kS3);
    } else {
      ImGui::SameLine(0, theme::kS2);
    }
    if (k > 0 && chips[k].second && !chips[k - 1].second) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Borrowed"));
      ImGui::SameLine(0, theme::kS2);
    }
    ImGui::PushID(static_cast<int>(k) + 4000);
    const std::string label = chordLabel(chips[k].first);
    const bool pressed = ui::TextButton(label.c_str(), false, chipW,
                                        chips[k].second ? "From the parallel key: click adds it (or replaces the selected chord); right-click for more"
                                                        : "A chord of the key: click adds it (or replaces the selected chord); right-click for more");
    if (ImGui::IsItemActivated() && S.listen) soundOne(a, chips[k].first);
    if (ImGui::IsItemDeactivated()) releaseHeld(a, S.pressHeld);
    if (pressed) usePalette(a, chips[k].first, S.sel.size() == 1);
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      menuFor = static_cast<int>(k);
      ImGui::OpenPopup("##palmenu");
    }
    if (menuFor == static_cast<int>(k) && ImGui::BeginPopup("##palmenu")) {
      if (ImGui::MenuItem(i18n::tr("Add at the end"))) usePalette(a, chips[k].first, false);
      if (ImGui::MenuItem(i18n::tr("Put in place of the selected chord"), nullptr, false, S.sel.size() == 1)) usePalette(a, chips[k].first, true);
      if (ImGui::MenuItem(i18n::tr("Listen"))) soundOne(a, chips[k].first);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
  flowEnd();
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) releaseHeld(a, S.pressHeld);
  flowBegin("suggest", false, theme::kS3);
  if (wordButton("##suggest", "Suggest", 70, "Add a chord that fits after the last one (Adventure: how far it strays)")) {
    S.seed = S.seed * 1664525u + 1013904223u;
    edit(a, [&](ch::ChordProgression& p) {
      ch::Chord c = p.chords.empty() ? ch::diatonicChord(p.key, p.scale, 1) : p.chords.back();
      c.length = lenTicks(s, S.newLen);
      c.locked = false;
      const size_t i = ch::addChord(p, c, -1);
      ch::regenerate(p, {i}, std::max(0.15, S.adventure), S.seed);
    });
    S.sel = {S.prog.chords.size() - 1};
    if (S.listen) soundOne(a, S.prog.chords.back());
  }
  ImGui::SameLine(0, theme::kS2);
  ImGui::Checkbox(i18n::tr("Listen"), &S.listen);
  ui::Hint("Clicks on chords and palette chords sound them on the channel");
  flowEnd();
  if (S.target == 0) {
    flowBegin("lane", false, theme::kS3);
    const Tick songAt = harmonyui::patternOrigin(a, S.pat) + startTick(s), heardFrom = harmonyui::patternAt(a, S.pat);  // K-477 H0 (A9)
    if (wordButton("##tolane", "Send to lane", 92, "Write this progression into the song's chord lane where the pattern plays (one undo step)")) {
      const ch::ChordProgression prog = S.prog;
      a.doc.editHarmony("send the progression to the chord lane", [&](Harmony& h, Song& ids) { harmony::placeProgression(h, ids, prog, songAt, heardFrom); });
      a.notify(i18n::tr("The progression is in the chord lane"));
    }
    ImGui::SameLine(0, theme::kS2);
    if (wordButton("##fromlane", "From lane", 80, "Take the song's chords where the pattern plays (as many bars as the progression)")) {
      const Tick total = std::max<Tick>(ch::totalLength(S.prog), patBar(s));
      ch::ChordProgression got = harmony::progressionOf(s.harmony, songAt, songAt + total, S.prog.key, S.prog.scale);
      if (got.chords.empty()) {
        a.notify("The chord lane has no chords there", true);
      } else {
        for (const harmony::Span& sp : harmony::resolvedChords(s.harmony))
          if (sp.end > songAt) {  // a gap before the first chord goes to that chord, so the ones after it stay in place
            got.chords.front().length += std::max<Tick>(0, sp.start - songAt);
            break;
          }
        edit(a, [&](ch::ChordProgression& p) {
          p.chords = got.chords;
          p.chordLength = got.chordLength > 0 ? got.chordLength : p.chordLength;
        });
      }
    }
    flowEnd();
  }
}

// The Performance box's columns: Strum and Gate in the first, Top first and Velocity in the second, each slider's name
// beside it at the right, the second column where the longer first-column name ends (K-570 g: the sliders hold their
// numbers' column too, so their handles travel as far as when the number stood inside them).
struct PerformanceColumns {
  float slider, second, velocity, width;
  std::string beats;  // the strum's format, e.g. "%.2f beat"
};
PerformanceColumns performanceColumns() {
  PerformanceColumns c{};
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  auto nameW = [](const char* n) { return ImGui::CalcTextSize(n, nullptr, true).x; };
  c.beats = i18n::tr("%.2f beat");  // count-ok: a unit behind a decimal
  const float step = ImGui::GetFontSize() * 0.5f;
  float widest = 0;
  for (const double v : {0.0, 0.44, 1.0}) {  // (the digits differ in width)
    char beat[48];
    std::snprintf(beat, sizeof beat, c.beats.c_str(), v);
    widest = std::max(widest, ImGui::CalcTextSize(beat).x);
    c.slider = std::max(c.slider, sliderWidth(94, beat));
  }
  // the number's column is whole half letters wide: a text that fills it would stand against the slider's name
  if (std::ceil(widest / step) * step - widest < 2.0f) c.beats += ' ', c.slider += step;
  c.velocity = sliderWidth(74, "127");
  c.second = c.slider + gap + std::max(nameW(i18n::tr("Strum##st")), nameW(i18n::tr("Gate##gt"))) + theme::kS3;
  c.width = c.second + std::max(c.velocity + gap + nameW(i18n::tr("Velocity##vl")), ImGui::GetFrameHeight() + gap + nameW(i18n::tr("Top first")));
  return c;
}

void performancePanel(App& a) {
  const Song& s = a.doc.song();
  ui::BeginSection("PERFORMANCE", 0);
  ch::Performance pf = S.prog.perf;
  const auto& rs = ch::rhythms();
  helperCombo("##rhythm", i18n::tr(rs[static_cast<size_t>(gl::clampSafe(pf.rhythm, 0, static_cast<int>(rs.size()) - 1))].name), 160, [&] {
    for (size_t k = 0; k < rs.size(); ++k)
      if (ImGui::Selectable(i18n::tr(rs[k].name), pf.rhythm == static_cast<int>(k))) pf.rhythm = static_cast<int>(k);
  });
  ui::Hint("Rhythm the chords are played with");
  ImGui::SameLine(0, theme::kS2);
  static const char* const cyc[] = {i18n::N_("Per chord"), "Beat", "2 beats", "Bar", "2 bars"};
  const Tick cycTicks[] = {0, patBeat(s), 2 * patBeat(s), patBar(s), 2 * patBar(s)};
  int ci = 0;
  for (int k = 0; k < 5; ++k)
    if (pf.cycle == cycTicks[k]) ci = k;
  helperCombo("##cycle", i18n::tr(cyc[ci]), comboRoom(cyc, 5, 90), [&] {
    for (int k = 0; k < 5; ++k)
      if (ImGui::Selectable(i18n::tr(cyc[k]), ci == k)) pf.cycle = cycTicks[k];
  });
  ui::Hint("Length of one rhythm cycle (it restarts on every chord)");
  const PerformanceColumns cols = performanceColumns();
  const float col2 = ImGui::GetCursorScreenPos().x + cols.second;
  float strum = static_cast<float>(pf.strum) / static_cast<float>(std::max(1, s.ppq));
  if (readableSliderFloat(i18n::tr("Strum##st"), &strum, 0.0f, 1.0f, cols.beats.c_str(), cols.slider)) pf.strum = static_cast<Tick>(std::lround(strum * s.ppq));
  ImGui::SameLine(0, 0);
  ImGui::SetCursorScreenPos(ImVec2(col2, ImGui::GetCursorScreenPos().y));
  ImGui::Checkbox(i18n::tr("Top first"), &pf.strumDown);
  float gate = static_cast<float>(pf.gate);
  if (readableSliderFloat(i18n::tr("Gate##gt"), &gate, 0.05f, 1.0f, "%.2f", cols.slider)) pf.gate = gate;
  ImGui::SameLine(0, 0);
  ImGui::SetCursorScreenPos(ImVec2(col2, ImGui::GetCursorScreenPos().y));
  readableSliderInt(i18n::tr("Velocity##vl"), &pf.velocity, 1, 127, "%d", cols.velocity);
  ui::EndSection();
  static bool perfEditing = false;  // a slider drag is one editor step
  if (!(pf == S.prog.perf)) {
    if (!perfEditing) {
      S.undo.push_back(S.prog);
      S.redo.clear();
    }
    perfEditing = ImGui::IsAnyItemActive();
    S.prog.perf = pf;
    writeNow(a);
  } else if (!ImGui::IsAnyItemActive()) {
    perfEditing = false;
  }
}

void presetPanel(App& a) {
  const Song& s = a.doc.song();
  ui::BeginSection("PRESETS AND TEXT", 0);
  const auto& ps = ch::presets();
  helperCombo("##preset", ps[static_cast<size_t>(S.preset)].name, 150, [&] {
    for (size_t k = 0; k < ps.size(); ++k) {
      const std::string l = std::string(ps[k].name) + "   " + ps[k].text;
      if (ImGui::Selectable(l.c_str(), S.preset == static_cast<int>(k))) S.preset = static_cast<int>(k);
    }
  });
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##use", "Use", 40, "Replace the chords with the preset (in the editor's key)")) {
    const auto& pr = ps[static_cast<size_t>(S.preset)];
    edit(a, [&](ch::ChordProgression& p) {
      ch::ChordProgression n = p;
      if (pr.minor && ch::degreeOffset(p.scale, 2) != 3) n.scale = 2;
      if (!pr.minor && ch::degreeOffset(p.scale, 2) == 3) n.scale = 1;
      if (ch::parseProgression(pr.text, n.key, n.scale, lenTicks(s, S.newLen), n)) p = n;
    });
  }
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##random", "Random", 60, "A random preset")) {
    S.seed = S.seed * 1664525u + 1013904223u;
    S.preset = static_cast<int>((S.seed >> 8) % ps.size());
  }
  ImGui::SetNextItemWidth(260);
  ImGui::InputTextWithHint("##text", i18n::tr("C - Am - F - G   or   I V vi IV"), S.text, sizeof S.text);
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##read", "Read", 46, "Make the progression from the text (names or numerals, separated by spaces, commas or dashes)")) {
    int bad = 0;
    ch::ChordProgression n = S.prog;
    if (ch::parseProgression(S.text, S.prog.key, S.prog.scale, lenTicks(s, S.newLen), n, &bad)) {
      edit(a, [&](ch::ChordProgression& p) { p = n; });
      if (bad) a.notify(i18n::plural(bad, "%d word not read as chords", "%d words not read as chords"), true);
    } else {
      a.notify("No chords in the text", true);
    }
  }
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##writeout", "Write out", 64, "Put the progression into the text field")) {
    std::snprintf(S.text, sizeof S.text, "%s", ch::progressionText(S.prog, S.roman).c_str());
  }
  if (ImGui::Checkbox(i18n::tr("Learn chords from MIDI input"), &S.learn)) S.learned.clear();
  ui::Hint("Play a chord on a MIDI keyboard: it replaces the selected chord");
  ImGui::SameLine(0, theme::kS3);
  ImGui::Checkbox(i18n::tr("Then the next chord"), &S.autoLearn);
  ui::Hint("After each learned chord the selection moves on to the next one");
  ui::EndSection();
}

}  // namespace

// ================================================================ entry points

void closeChordEditor(App& a) {
  if (S.open) closeEditor(a, true);
}

void openChordEditor(App& a) {
  if (!a.doc.song().pattern(a.curPattern) || !a.doc.song().channel(a.selChannel)) {
    a.notify("Select a channel and a pattern first", true);
    return;
  }
  if (S.open) closeEditor(a, true);
  S.target = 0;
  beginSession(a);
  a.focusWindow = "Chord progression";
}

// K-102: the tool on the song's chord lane from `from` (its bar): the lane's chords there for four bars
// become the progression (none: I V vi IV in the key at `from`); edits write into the lane.
void openChordEditorOnLane(App& a, Tick from) {
  if (S.open) closeEditor(a, true);
  const Song& s = a.doc.song();
  const MeterMap mm(s);
  S.target = 1;
  S.startBar = std::max(0, static_cast<int>(mm.toBbt(std::max<Tick>(0, from)).bar));
  const Tick at = mm.barStart(S.startBar);
  const ops::KeyAt k = ops::keyAt(s, at);
  const int key = k.found() ? k.root : 0, scale = k.found() ? std::max(1, k.scale) : 1;
  Tick to = at;
  for (int b = 0; b < 4; ++b) to = mm.nextBar(to);
  ch::ChordProgression p = harmony::progressionOf(s.harmony, at, to, key, scale);
  if (!p.chords.empty()) {
    p.octave = S.prog.octave > 0 ? S.prog.octave : p.octave;
    p.perf = S.prog.perf;
    S.prog = p;
  } else {
    S.prog.chords.clear();
    S.prog.key = key;
    S.prog.scale = scale;
  }
  beginSession(a);
  S.prog.key = key, S.prog.scale = scale;
  a.focusWindow = "Chord progression";
}

namespace {
// The target switch: the progression moves (what the session wrote to the old target goes back).
void switchTarget(App& a, int target) {
  if (target == S.target) return;
  if (target == 0 && (!a.doc.song().pattern(a.curPattern) || !a.doc.song().channel(a.selChannel))) {
    a.notify("Select a channel and a pattern first", true);
    return;
  }
  const ch::ChordProgression keep = S.prog;
  closeEditor(a, false);
  S.target = target;
  S.prog = keep;
  beginSession(a);
  S.prog = keep;
  writeNow(a);
}
}  // namespace

void chordEditorNote(App& a, int pitch, bool on) {
  if (!S.open || !S.learn) return;
  if (on) {
    S.held.insert(pitch);
    if (S.held.size() >= S.learned.size()) S.learned.assign(S.held.begin(), S.held.end());
    return;
  }
  S.held.erase(pitch);
  if (!S.held.empty() || S.learned.size() < 2) return;
  // All keys up: the chord played becomes the selected chord.
  ch::Chord c;
  const std::vector<int> notes = S.learned;
  S.learned.clear();
  if (!ch::detect(notes, c)) {
    a.notify("Not a chord the editor knows", true);
    return;
  }
  const size_t i = S.sel.empty() ? 0 : *S.sel.begin();
  if (i >= S.prog.chords.size()) return;
  edit(a, [&](ch::ChordProgression& p) {
    ch::Chord& k = p.chords[i];
    k.root = c.root;
    k.quality = c.quality;
    k.inversion = c.inversion;
    k.fixedBass = -1;
  });
  if (S.autoLearn && i + 1 < S.prog.chords.size()) S.sel = {i + 1};
}

void drawChordEditor(App& a) {
  tickPreview(a);
  flow().drawn.clear();
  slidersSeen().clear();
  if (!S.open) return;
  // The target went away (pattern or channel deleted): end the session.
  if (S.target == 0 && (!a.doc.song().pattern(S.pat) || !a.doc.song().channel(S.chan))) {  // (K-102: the lane needs neither)
    S.open = false;
    stopPreview(a);
    return;
  }
  // (1200 wide: its toolbar on three rows at 100 %; a narrower window or a larger interface wraps it onto more)
  ui::PlaceNextDialog(ImVec2(1200, 500), ImGuiCond_FirstUseEver, ImVec2(820, 400));  // J-54: never wider / taller than the screen
  bool open = true;
  const std::string title = ui::windowTitle("Chord progression");
  if (!ImGui::Begin(title.c_str(), &open, layoutui::dockFlags(title.c_str(), ImGuiWindowFlags_NoCollapse))) {  // K-112: its region in a layout
    ImGui::End();
    if (!open) closeEditor(a, true);
    return;
  }
  ui::KeepWindowInViewport();
  topStrip(a);
  generatorRow(a);
  paletteRow(a);  // K-102
  ImGui::Dummy(ImVec2(0, 2));
  // J-54: the lane takes what the rows below it leave (measured last frame), so
  // the window never needs a scrollbar of its own.
  static float belowLane = 200.0f;
  const float laneH = std::clamp(ImGui::GetContentRegionAvail().y - belowLane, 96.0f, 280.0f);
  // measured from where the lane ends by its height (not from the cursor after it), so the
  // spacing under the lane counts too and the buttons end exactly at the bottom
  const float laneEnd = ImGui::GetCursorScreenPos().y + laneH;
  chordLane(a, laneH);
  alternativesRow(a);
  if (ImGui::BeginTable("##panels", 2, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn(i18n::tr("perf"), ImGuiTableColumnFlags_WidthFixed, std::max(340.0f, std::ceil(performanceColumns().width) + 17));
    // J-36: an explicit weight. With SizingStretchProp the stretch column takes its
    // auto-fit width as weight, 0 on the first frame: 0 / 0 gave NaN column widths.
    ImGui::TableSetupColumn(i18n::tr("presets"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableNextColumn();
    performancePanel(a);
    ImGui::TableNextColumn();
    presetPanel(a);
    ImGui::EndTable();
  }
  // Type in a chord name.
  if (S.typeFor >= 0) {
    const int i = S.typeFor;
    S.typeFor = -1;
    if (static_cast<size_t>(i) < S.prog.chords.size())
      menus::openPrompt("Chord name (e.g. Am7, F/C, IV, bVII)", ch::chordName(S.prog.chords[static_cast<size_t>(i)]), [&a, i](const std::string& t) {
        ch::Chord c = S.prog.chords[static_cast<size_t>(i)];
        if (!ch::parseChord(t, S.prog.key, S.prog.scale, c)) {
          a.notify(keycaps::fill(i18n::N_("Not a chord name: %s"), {t}), true);
          return;
        }
        edit(a, [&](ch::ChordProgression& p) {
          if (static_cast<size_t>(i) < p.chords.size()) p.chords[static_cast<size_t>(i)] = c;
        });
      });
  }
  // Keys: Delete removes the selected chords, Ctrl+Z / Ctrl+Y the editor's own history.
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !S.sel.empty() && S.prog.chords.size() > S.sel.size()) {
      std::vector<size_t> which(S.sel.rbegin(), S.sel.rend());
      edit(a, [&](ch::ChordProgression& p) {
        for (size_t k : which) ch::removeChord(p, k);
      });
      S.sel.clear();
    }
  }
  // J-54: one button width, kS2 apart, like the other dialogs; a longer word widens its own button
  ui::DialogFooter(wordButtonWidth("Accept", 88) + wordButtonWidth("Reset", 88) + wordButtonWidth("Cancel", 88) + theme::kS2 * 2);
  if (wordButton("##accept", "Accept", 88, "Keep the written chords (one undo step) and close", true)) {
    if (!S.live) {
      S.live = true;
      writeNow(a);
      S.live = false;
    }
    closeEditor(a, true);
  }
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##reset", "Reset", 88, "Put the pattern back as it was and start the progression again")) {
    if (S.changed) stepnotes::restore(a.doc, S.origin, "chord progression", S.key);  // K-22: rack steps too
    S.prog.chords.clear();
    S.undo.clear();
    S.redo.clear();
    beginSession(a);
  }
  ImGui::SameLine(0, theme::kS2);
  if (wordButton("##cancel", "Cancel", 88, "Put the pattern back as it was and close")) closeEditor(a, false);
  belowLane = ImGui::GetItemRectMax().y - laneEnd;
  footerEnd = ImGui::GetItemRectMax().x;
  ImGui::End();
  if (!open) closeEditor(a, true);
}

// Dev (UI checks): "chordtool" prints the toolbar groups as last drawn (rows, and how many end past the
// window's right edge) and the sliders (value text, where the handle is: drawn under the text).
void chordEditorDevCommand(App&, const std::vector<std::string>&, int frame) {
  const FlowState& f = flow();
  int outside = 0, rows = 0;
  float lastY = -1e9f;
  for (const FlowGroup& g : f.drawn) {
    outside += g.x1 > f.right + 0.5f;
    if (g.y0 > lastY + 1.0f) ++rows, lastY = g.y0;
  }
  std::printf("chordtool frame %d: open %d groups %zu rows %d outside %d right %.1f sliders %zu\n", frame, S.open ? 1 : 0, f.drawn.size(), rows, outside,
              static_cast<double>(f.right), slidersSeen().size());
  for (const FlowGroup& g : f.drawn)
    std::printf("  group \"%s\" x %.1f..%.1f y %.1f%s\n", g.name, static_cast<double>(g.x0), static_cast<double>(g.x1), static_cast<double>(g.y0),
                g.x1 > f.right + 0.5f ? " outside" : "");
  std::printf("  footer ends %.1f\n", static_cast<double>(footerEnd));
  for (const SliderSeen& v : slidersSeen())
    std::printf("  slider %s value \"%s\" x %.1f..%.1f handle %.1f text %.1f..%.1f handle-under-text 1\n", v.id.c_str(), v.text.c_str(), static_cast<double>(v.x0),
                static_cast<double>(v.x1), static_cast<double>(v.handle), static_cast<double>(v.textX0), static_cast<double>(v.textX1));
  std::fflush(stdout);
}

}  // namespace gl::j31
