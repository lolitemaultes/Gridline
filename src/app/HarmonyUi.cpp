// Gridline — K-102: the song's chord lane in the interface (see HarmonyUi.h).
#include "HarmonyUi.h"
#include "../../third_party/imgui/imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include "../core/ChordTools.h"
#include "../core/Motion.h"
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "../core/MidiFile.h"
#include "../core/NoteTools.h"
#include "../core/SongTools.h"
#include "App.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "CursorAnchor.h"
#include "ExportUi.h"
#include "GsfLive.h"
#include "J31Ui.h"
#include "MelodyUi.h"
#include "../core/ChordRead.h"
#include <cmath>
#include "../core/Params.h"
#include "../core/ClipRate.h"
#include "../engine/Sample.h"
#include "Theme.h"
#include "Keys.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::harmonyui {

namespace hm = gl::harmony;

namespace {

// ------------------------------------------------------------------ state (local to this computer)
struct Drag {
  enum Kind { None = 0, Move, Left, Right, Band } kind = None;
  ObjectId id = kNoId;     // the chord pressed (Move / edges)
  float x0 = 0;            // press x
  Tick at0 = 0;            // press tick
  bool moved = false;
  Tick delta = 0;          // Move: snapped tick offset
  Tick start = 0, len = 0; // edges: the chord's new span
  Tick bandA = 0, bandB = 0;
  bool additive = false;
  bool out = false;        // Move: dragged out of the lane: a GL_CHORD drag (a Notes page takes it), no move
};

struct Typing {
  bool open = false, focus = false;
  ImVec2 at{0, 0};
  Tick start = 0, each = 0;
  ObjectId replace = kNoId;  // retyping one chord (its span is kept)
  char buf[256] = {};
  std::string err;
};

struct Pop {
  bool open = false;
  ObjectId id = kNoId;
  ImVec2 at{0, 0};
  ImVec2 min{0, 0}, max{0, 0};  // last frame's window rect
};

struct KeyEd {
  bool open = false, place = false;
  ImVec2 at{0, 0};
  Tick pos = 0;
  int root = 0, scale = 1;
};

struct PillRect {
  ObjectId id = kNoId;
  int index = 0;
  ImVec2 min{0, 0}, max{0, 0};
  std::string state;
};

struct State {
  std::vector<ObjectId> sel;
  ImVec2 rootBtn[12][2] = {};  // (dev) the popover's root buttons, last drawn
  int rootFrame = -10;
  const char* why = "";  // (dev) what closed the popover last
  bool focus = false;       // the lane has the keyboard (the last click was in it)
  bool tookClick = false;   // this frame
  Drag drag;
  Typing typing;
  Pop pop;
  KeyEd key;
  std::vector<harmony::ChordSpell> clipboard;  // copied chords (spellings) with their lengths below
  std::vector<Tick> clipLen, clipOff;
  // last frame's geometry (dev reports, the popover's anchor)
  ImVec2 laneMin{0, 0}, laneMax{0, 0};
  bool laneDrawn = false;
  std::vector<PillRect> pills;
  float originX = 0, pxPerTick = 1;
  // audition
  ObjectId auditionChan = kNoId;
  std::vector<int> auditionHeld;
  int menuFor = 0;  // 0 none, 1 chord, 2 empty
  ObjectId menuChord = kNoId;
  Tick menuAt = 0;
  // K-477 H6: suggestions for the next chord (the "+" after the last chord, or the lane's menu)
  struct Suggest {
    bool open = false, plusShown = false, raise = false;
    ImVec2 at{0, 0}, plusMin{0, 0}, plusMax{0, 0}, min{0, 0}, max{0, 0};
    std::vector<ops::ChordSuggestion> list;
    Tick start = 0, length = 0;
    ImVec2 rowMin[3] = {}, rowMax[3] = {};
  } sug;
};
State S;

// K-477 H6: opens the next-chord suggestions at `at` (screen); nothing when the lane has no chord.
void openSuggest(App& a, ImVec2 at) {
  S.sug.list = ops::suggestNextChords(a.doc.song(), &S.sug.start, &S.sug.length);
  S.sug.open = !S.sug.list.empty();
  S.sug.raise = S.sug.open;  // in front of every window, the frame it opens
  S.sug.at = at;
}
// (dev) the Tracker's chord column and order-list keys, as last drawn
struct DevTrk {
  int frame = -10;
  float x0 = 0, x1 = 0, body0 = 0, rowH = 1;
  int firstRow = 0, chords = 0;
  int cut = 0;  // c080-hype-bugs: texts the column drew cut with an ellipsis (head and chords)
  std::string head;
  int keyFrame = -10;
  std::vector<std::string> keys;
  int nextRow = -1, nextFrame = -10;  // K-477 H6: the row whose chord cell is outlined as the next chord
} gDevTrk;

bool has(const std::vector<ObjectId>& v, ObjectId id) { return std::find(v.begin(), v.end(), id) != v.end(); }

const HarmonyChord* findChord(const Song& s, ObjectId id) {
  for (const HarmonyChord& c : s.harmony.chords)
    if (c.id == id) return &c;
  return nullptr;
}

void dropGone(const Song& s) {
  S.sel.erase(std::remove_if(S.sel.begin(), S.sel.end(), [&](ObjectId id) { return !findChord(s, id); }), S.sel.end());
  if (S.pop.open && !findChord(s, S.pop.id)) S.pop.open = false;
}

ImU32 selectCol(float a = 1.0f) { return theme::litRole(theme::role::kSelect, a); }

// The channel chords are auditioned on: the selected channel, else the first one.
ObjectId auditionChannel(App& a) {
  const Song& s = a.doc.song();
  if (a.selChannel != kNoId && s.channel(a.selChannel)) return a.selChannel;
  return s.channels.empty() ? kNoId : s.channels.front().id;
}

void auditionOff(App& a) {
  for (int p : S.auditionHeld) a.engine.noteOff(S.auditionChan, p);
  S.auditionHeld.clear();
}

void auditionOn(App& a, const hm::ChordSpell& sp) {
  auditionOff(a);
  if (!!a.settings.getBool("harmony.noAudition")) return;
  S.auditionChan = auditionChannel(a);
  if (S.auditionChan == kNoId) return;
  const int root = 48 + sp.root;
  for (int t : hm::tones(sp)) {
    const int p = root + t;
    a.engine.noteOn(S.auditionChan, p, 0.72f);
    S.auditionHeld.push_back(p);
  }
  if (sp.bass >= 0) {
    const int b = 36 + sp.bass;
    a.engine.noteOn(S.auditionChan, b, 0.72f);
    S.auditionHeld.push_back(b);
  }
}

std::string barText(const Song& s, Tick t) {
  const MeterMap mm(s);
  return std::to_string(mm.toBbt(t).bar + 1);
}


}  // namespace

// ------------------------------------------------------------------ text helpers

std::string keyText(const Song& s, Tick at) {
  const ops::KeyAt k = ops::keyAt(s, at);
  if (!k.found()) return "";
  HarmonyKey hk;
  hk.root = k.root;
  hk.scale = k.scale;
  return hm::keyName(hk, hm::keyUsesFlats(k.root, k.scale));
}

std::string numeral(const Song& s, const HarmonyChord& c) {
  const ops::KeyAt k = ops::keyAt(s, c.start);
  if (!k.found() || k.scale <= 0) return "";
  return chord::romanName(hm::chordOf(c.spell), k.root, k.scale);
}

// ------------------------------------------------------------------ qualities

const std::vector<Quality>& qualities() {
  static const std::vector<Quality> q = {
      {"Triads", "Major", "C"},          {"Triads", "Minor", "Cm"},       {"Triads", "Diminished", "Cdim"},
      {"Triads", "Augmented", "Caug"},   {"Triads", "Suspended 2", "Csus2"}, {"Triads", "Suspended 4", "Csus4"},
      {"Triads", "Power (fifth)", "C5"}, {"Sixths", "Sixth", "C6"},       {"Sixths", "Minor sixth", "Cm6"},
      {"Sixths", "Six nine", "C69"},     {"Sixths", "Minor six nine", "Cm69"}, {"Sevenths", "Dominant seventh", "C7"},
      {"Sevenths", "Major seventh", "Cmaj7"}, {"Sevenths", "Minor seventh", "Cm7"}, {"Sevenths", "Half-diminished", "Cm7b5"},
      {"Sevenths", "Diminished seventh", "Cdim7"}, {"Sevenths", "Minor major seventh", "CmMaj7"},
      {"Sevenths", "Seventh suspended 4", "C7sus4"}, {"Extended", "Ninth", "C9"}, {"Extended", "Major ninth", "Cmaj9"},
      {"Extended", "Minor ninth", "Cm9"},  {"Extended", "Eleventh", "C11"}, {"Extended", "Minor eleventh", "Cm11"},
      {"Extended", "Thirteenth", "C13"},   {"Extended", "Major thirteenth", "Cmaj13"}, {"Extended", "Minor thirteenth", "Cm13"},
      {"Altered", "Seventh flat nine", "C7(b9)"}, {"Altered", "Seventh sharp nine", "C7(#9)"},
      {"Altered", "Seventh sharp eleven", "C7(#11)"}, {"Altered", "Seventh flat thirteen", "C7(b13)"},
      {"Altered", "Altered dominant", "C7alt"}, {"Altered", "Augmented seventh", "Caug7"},
  };
  return q;
}

namespace {
hm::ChordSpell templateOf(int q) {
  hm::ChordSpell t;
  const auto& qs = qualities();
  if (q >= 0 && q < static_cast<int>(qs.size())) hm::parse(qs[static_cast<size_t>(q)].symbol, t);
  return t;
}
}  // namespace

int qualityIndex(const hm::ChordSpell& s) {
  for (int q = 0; q < static_cast<int>(qualities().size()); ++q) {
    const hm::ChordSpell t = templateOf(q);
    if (t.triad == s.triad && t.seventh == s.seventh && t.top == s.top && t.alter == s.alter) return q;
  }
  return -1;
}

hm::ChordSpell withQuality(const hm::ChordSpell& s, int q) {
  const hm::ChordSpell t = templateOf(q);
  hm::ChordSpell o = s;
  o.triad = t.triad;
  o.seventh = t.seventh;
  o.top = t.top;
  o.alter = t.alter;
  o.add = static_cast<uint16_t>(o.add | t.add);
  return hm::normalized(o);
}

// ------------------------------------------------------------------ edits

void setSpell(App& a, ObjectId id, const hm::ChordSpell& sp, const char* label) {
  a.doc.editHarmony(label, [&](Harmony& h, Song&) { hm::setChordSpell(h, id, hm::normalized(sp)); });
}

void transpose(App& a, const std::vector<ObjectId>& ids, int semitones) {
  if (ids.empty() || semitones == 0) return;
  a.doc.editHarmony(semitones > 0 ? "transpose chords up" : "transpose chords down", [&](Harmony& h, Song&) {
    for (HarmonyChord& c : h.chords)
      if (has(ids, c.id)) {
        c.spell.root = ((c.spell.root + semitones) % 12 + 12) % 12;
        if (c.spell.bass >= 0) c.spell.bass = ((c.spell.bass + semitones) % 12 + 12) % 12;
        c.spell = hm::normalized(c.spell);
      }
  });
}

void respell(App& a, const std::vector<ObjectId>& ids) {
  if (ids.empty()) return;
  a.doc.editHarmony("respell chords", [&](Harmony& h, Song&) {
    for (HarmonyChord& c : h.chords)
      if (has(ids, c.id)) {
        c.spell.flat = !c.spell.flat;
        c.spell = hm::normalized(c.spell);
      }
  });
}

void removeChords(App& a, const std::vector<ObjectId>& ids) {
  if (ids.empty()) return;
  a.doc.editHarmony(ids.size() > 1 ? "delete chords" : "delete chord", [&](Harmony& h, Song&) {
    for (ObjectId id : ids) hm::removeChord(h, id);
  });
}

const std::vector<ObjectId>& selection() { return S.sel; }
void select(const std::vector<ObjectId>& ids) { S.sel = ids; }
void clearSelection() {
  S.sel.clear();
  S.pop.open = false, S.why = "clearSelection";
}
bool tookClick() { return S.tookClick; }

std::vector<hm::ChordSpell> alternatives(const Song& s, ObjectId id, size_t max) {
  std::vector<hm::ChordSpell> out;
  const HarmonyChord* c = findChord(s, id);
  if (!c) return out;
  const ops::KeyAt k = ops::keyAt(s, c->start);
  const int key = k.found() ? k.root : c->spell.root, scale = k.found() && k.scale > 0 ? k.scale : 1;
  chord::ChordProgression p;
  p.key = key;
  p.scale = scale;
  p.chords.push_back(hm::chordOf(c->spell));
  p.chords.back().length = std::max<Tick>(1, c->length);
  std::set<std::string> seen{c->symbol()};
  for (const chord::Chord& alt : chord::alternatives(p, 0, max * 3)) {
    hm::ChordSpell sp = hm::spellOf(alt, key, scale);
    const std::string t = hm::format(sp);
    if (!seen.insert(t).second) continue;
    out.push_back(sp);
    if (out.size() >= max) break;
  }
  return out;
}

// ------------------------------------------------------------------ menus for one chord

void rootMenu(App& a, ObjectId id) {
  const HarmonyChord* c = findChord(a.doc.song(), id);
  if (!c) return;
  for (int k = 0; k < 12; ++k) {
    const std::string n = hm::noteName(k, c->spell.flat);
    if (ImGui::MenuItem(n.c_str(), nullptr, c->spell.root == k)) {
      hm::ChordSpell sp = c->spell;
      if (sp.bass >= 0) sp.bass = ((sp.bass + k - sp.root) % 12 + 12) % 12;
      sp.root = k;
      setSpell(a, id, sp, "set chord root");
      return;
    }
  }
}

void qualityMenu(App& a, ObjectId id) {
  const HarmonyChord* c = findChord(a.doc.song(), id);
  if (!c) return;
  const int cur = qualityIndex(c->spell);
  const char* group = nullptr;
  bool open = false;
  for (int q = 0; q < static_cast<int>(qualities().size()); ++q) {
    const Quality& Q = qualities()[static_cast<size_t>(q)];
    if (!group || std::strcmp(group, Q.group) != 0) {
      if (open) ImGui::EndMenu();
      group = Q.group;
      open = ImGui::BeginMenu(i18n::tr(Q.group));
    }
    if (!open) continue;
    hm::ChordSpell sp = withQuality(c->spell, q);
    const std::string row = std::string(i18n::tr(Q.label)) + "  ·  " + hm::format(sp);
    if (ImGui::MenuItem(row.c_str(), nullptr, q == cur)) setSpell(a, id, sp, "set chord quality");
  }
  if (open) ImGui::EndMenu();
}

void bassMenu(App& a, ObjectId id) {
  const HarmonyChord* c = findChord(a.doc.song(), id);
  if (!c) return;
  hm::ChordSpell sp = c->spell;
  if (ImGui::MenuItem(i18n::tr("The root (no slash bass)"), nullptr, sp.bass < 0)) {
    sp.bass = -1;
    setSpell(a, id, sp, "set chord bass");
    return;
  }
  ImGui::Separator();
  ImGui::TextDisabled("%s", i18n::tr("Chord tones"));
  std::set<int> inChord;
  for (int t : hm::tones(c->spell)) inChord.insert((c->spell.root + t) % 12);
  for (int pc : inChord) {
    if (pc == c->spell.root) continue;
    const std::string n = hm::noteName(pc, c->spell.flat) + " ##ct";  // (the space: a sharp name must not run into the "##")
    if (ImGui::MenuItem(n.c_str(), nullptr, sp.bass == pc)) {
      sp.bass = pc;
      setSpell(a, id, sp, "set chord bass");
      return;
    }
  }
  if (ImGui::BeginMenu(i18n::tr("Other notes"))) {
    for (int pc = 0; pc < 12; ++pc) {
      if (inChord.count(pc)) continue;
      if (ImGui::MenuItem(hm::noteName(pc, c->spell.flat).c_str(), nullptr, sp.bass == pc)) {
        sp.bass = pc;
        setSpell(a, id, sp, "set chord bass");
      }
    }
    ImGui::EndMenu();
  }
}

namespace {
struct ExtDef {
  const char* label;
  int kind;  // 0 alter, 1 add, 2 omit
  uint16_t bit;
  bool needsSeventh;
};
const ExtDef kExt[] = {{"b9", 0, hm::kFlat9, true},   {"#9", 0, hm::kSharp9, true},  {"#11", 0, hm::kSharp11, true},
                       {"b13", 0, hm::kFlat13, true}, {"add9", 1, hm::kAdd9, false}, {"add11", 1, hm::kAdd11, false},
                       {"no3", 2, hm::kNo3, false},   {"no5", 2, hm::kNo5, false}};
constexpr int kExtCount = static_cast<int>(sizeof(kExt) / sizeof(kExt[0]));

bool extOn(const hm::ChordSpell& s, const ExtDef& e) {
  return e.kind == 0 ? (s.alter & e.bit) != 0 : e.kind == 1 ? (s.add & e.bit) != 0 : (s.omit & e.bit) != 0;
}
bool extAllowed(const hm::ChordSpell& s, const ExtDef& e) {
  if (e.needsSeventh && (s.seventh == hm::Seventh::None || s.seventh == hm::Seventh::Sixth)) return false;
  if (e.kind == 2 && e.bit == hm::kNo3 && (s.triad == hm::Triad::Sus2 || s.triad == hm::Triad::Sus4 || s.triad == hm::Triad::Power)) return false;
  return true;
}
hm::ChordSpell extToggled(const hm::ChordSpell& s, const ExtDef& e) {
  hm::ChordSpell o = s;
  if (e.kind == 0) o.alter = static_cast<uint16_t>(o.alter ^ e.bit);
  else if (e.kind == 1) o.add = static_cast<uint16_t>(o.add ^ e.bit);
  else o.omit = static_cast<uint8_t>(o.omit ^ e.bit);
  return hm::normalized(o);
}
}  // namespace

void extensionMenu(App& a, ObjectId id) {
  const HarmonyChord* c = findChord(a.doc.song(), id);
  if (!c) return;
  for (const ExtDef& e : kExt) {
    if (ImGui::MenuItem(e.label, nullptr, extOn(c->spell, e), extAllowed(c->spell, e))) setSpell(a, id, extToggled(c->spell, e), "set chord extension");
  }
}

// ------------------------------------------------------------------ lane

bool folded(const App& a) { return a.settings.getBool("view.chordLaneFolded"); }

float laneHeight(const App& a, const Song& s) {
  if (!s.harmony.showsLane() && !a.settings.getBool("view.chordLane")) return 0.0f;
  return folded(a) ? kFoldedH : kLaneH;
}

void openTyping(App& a, Tick at, Tick each, const std::string& text) {
  const Song& s = a.doc.song();
  const MeterMap mm(s);
  S.typing = Typing{};
  S.typing.open = true;
  S.typing.focus = true;
  S.typing.at = ImGui::GetIO().MousePos;
  S.typing.start = mm.barStartAt(std::max<Tick>(0, at));
  S.typing.each = each > 0 ? each : mm.barLenAt(S.typing.start);
  std::snprintf(S.typing.buf, sizeof S.typing.buf, "%s", text.c_str());
}

void openKeyEditor(App& a, Tick at) {
  const Song& s = a.doc.song();
  const MeterMap mm(s);
  S.key = KeyEd{};
  S.key.open = true;
  S.key.place = true;
  S.key.at = ImGui::GetIO().MousePos;
  S.key.pos = mm.barStartAt(std::max<Tick>(0, at));
  const ops::KeyAt k = ops::keyAt(s, S.key.pos);
  S.key.root = k.found() ? k.root : 0;
  S.key.scale = k.found() && k.scale > 0 ? k.scale : 1;
}

namespace {

void openPopover(ObjectId id, ImVec2 at) {
  S.pop.open = true;
  S.pop.id = id;
  S.pop.at = at;
}

void copySelection(const Song& s) {
  S.clipboard.clear();
  S.clipLen.clear();
  S.clipOff.clear();
  Tick first = -1;
  for (const HarmonyChord& c : s.harmony.chords)
    if (has(S.sel, c.id)) {
      if (first < 0) first = c.start;
      S.clipboard.push_back(c.spell);
      S.clipLen.push_back(c.length);
      S.clipOff.push_back(c.start - first);
    }
}

void paste(App& a, Tick at) {
  if (S.clipboard.empty()) return;
  std::vector<ObjectId> made;
  a.doc.editHarmony("paste chords", [&](Harmony& h, Song& ids) {
    for (size_t i = 0; i < S.clipboard.size(); ++i) made.push_back(hm::placeChord(h, ids, at + S.clipOff[i], S.clipLen[i], S.clipboard[i]));
  });
  S.sel = made;
}

void duplicateSel(App& a) {
  const Song& s = a.doc.song();
  if (S.sel.empty()) return;
  Tick lo = -1, hi = 0;
  for (const HarmonyChord& c : s.harmony.chords)
    if (has(S.sel, c.id)) {
      if (lo < 0) lo = c.start;
      hi = std::max(hi, c.end());
    }
  copySelection(s);
  paste(a, hi);
  (void)lo;
}

// One chord's menu (right-click on a pill).
void chordMenuBody(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const HarmonyChord* c = findChord(s, id);
  if (!c) return;
  if (!has(S.sel, id)) S.sel = {id};
  const std::string head = c->symbol() + "  ·  " + i18n::tr("bar") + " " + barText(s, c->start);
  ImGui::TextDisabled("%s", head.c_str());
  if (ImGui::MenuItem(i18n::tr("Edit chord..."))) openPopover(id, ImGui::GetIO().MousePos);
  if (ImGui::MenuItem(i18n::tr("Type over this chord..."))) {
    openTyping(a, c->start, c->length, c->symbol());
    S.typing.replace = id;
    S.typing.start = c->start;
    S.typing.each = c->length;
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Root"))) {
    rootMenu(a, id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr(C_("chord", "Quality")))) {
    qualityMenu(a, id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Bass"))) {
    bassMenu(a, id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Extensions"))) {
    extensionMenu(a, id);
    ImGui::EndMenu();
  }
  const auto alts = alternatives(s, id, 6);
  if (ImGui::BeginMenu(i18n::tr("Replace with"), !alts.empty())) {
    for (const hm::ChordSpell& sp : alts)
      if (ImGui::MenuItem(hm::format(sp).c_str())) setSpell(a, id, sp, "replace chord");
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Transpose up a semitone"), "Up")) transpose(a, S.sel, 1);
  if (ImGui::MenuItem(i18n::tr("Transpose down a semitone"), "Down")) transpose(a, S.sel, -1);
  if (ImGui::MenuItem(c->spell.flat ? i18n::tr("Spell with sharps") : i18n::tr("Spell with flats"), "Shift+Up")) respell(a, S.sel);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Copy"))) copySelection(s);
  if (ImGui::MenuItem(i18n::tr("Paste after it"), nullptr, false, !S.clipboard.empty())) paste(a, c->end());
  if (ImGui::MenuItem(i18n::tr("Duplicate"))) duplicateSel(a);
  if (ImGui::MenuItem(i18n::tr("Delete"), "Delete")) {
    removeChords(a, S.sel);
    S.sel.clear();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Set key here..."))) openKeyEditor(a, c->start);
  if (ImGui::MenuItem(i18n::tr("Open in the chord tool"))) {
    j31::openChordEditorOnLane(a, c->start);
  }
}

void emptyMenuBody(App& a, Tick at) {
  const Song& s = a.doc.song();
  const MeterMap mm(s);
  const Tick bar = mm.barStartAt(std::max<Tick>(0, at));
  const std::string head = std::string(i18n::tr("Chord lane")) + "  ·  " + i18n::tr("bar") + " " + barText(s, bar);
  ImGui::TextDisabled("%s", head.c_str());
  if (ImGui::MenuItem(i18n::tr("Type chords here..."), "K")) openTyping(a, bar);
  if (ImGui::MenuItem(i18n::tr("Suggest a next chord..."), nullptr, false, !s.harmony.chords.empty()))  // K-477 H6
    openSuggest(a, S.sug.plusShown ? ImVec2(S.sug.plusMin.x, S.sug.plusMax.y + 4) : ImGui::GetMousePos());
  if (ImGui::MenuItem(i18n::tr("Paste"), nullptr, false, !S.clipboard.empty())) paste(a, bar);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Set key here..."))) openKeyEditor(a, bar);
  const HarmonyKey* k = hm::keyAt(s.harmony, at);
  if (k && ImGui::MenuItem(i18n::tr("Remove this key change"))) {
    const ObjectId kid = k->id;
    a.doc.editHarmony("remove key change", [kid](Harmony& h, Song&) { hm::removeKey(h, kid); });
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Open the chord tool"))) {
    j31::openChordEditorOnLane(a, bar);
  }
  if (ImGui::MenuItem(i18n::tr("Read chords from the selected clips"), nullptr, false, !a.playlist.selected.empty())) readFromSelection(a);
  ui::Hint("Pattern clips: the chords their notes make; audio clips: the chords heard in them (a guess to check)");
  if (ImGui::MenuItem(i18n::tr("Select every chord"), nullptr, false, !s.harmony.chords.empty())) {
    S.sel.clear();
    for (const HarmonyChord& c : s.harmony.chords) S.sel.push_back(c.id);
  }
  bool f = folded(a);
  if (ImGui::MenuItem(i18n::tr("Fold the lane"), nullptr, &f)) a.settings.set("view.chordLaneFolded", f);
  bool aud = !a.settings.getBool("harmony.noAudition");
  if (ImGui::MenuItem(i18n::tr("Play chords when clicked"), nullptr, &aud)) a.settings.set("harmony.noAudition", !aud);
}

}  // namespace

NextChord nextChord(App& a) {
  NextChord r;
  const Song& s = a.doc.song();
  if (!a.settings.getBool("view.nextChord") || !a.engine.playing() || a.engine.mode() != PlayMode::Song || s.harmony.chords.empty()) return r;
  const double pos = a.engine.position();
  const Tick beat = std::max<Tick>(1, MeterMap(s).beatLenAt(static_cast<Tick>(pos)));
  const HarmonyChord* now = hm::chordAt(s.harmony, static_cast<Tick>(pos));
  for (const hm::Span& sp : hm::resolvedChords(s.harmony)) {
    if (static_cast<double>(sp.start) <= pos) continue;
    const double left = static_cast<double>(sp.start) - pos;
    if (left <= static_cast<double>(beat) && (!now || sp.chord->id != now->id)) {
      r.id = sp.chord->id;
      r.start = sp.start;
      r.progress = static_cast<float>(std::clamp(1.0 - left / static_cast<double>(beat), 0.0, 1.0));
    }
    break;
  }
  return r;
}

bool lane(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, float originX, float pxPerTick, bool hovered, Tick snapTicks) {
  const auto& P = theme::pal();
  const Song& s = a.doc.song();
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  S.tookClick = false;
  dropGone(s);
  S.laneMin = p0;
  S.laneMax = p1;
  S.laneDrawn = true;
  S.originX = originX;
  S.pxPerTick = std::max(1e-6f, pxPerTick);
  S.pills.clear();
  const MeterMap mm(s);
  const bool in = hovered && m.x >= p0.x && m.x < p1.x && m.y >= p0.y && m.y < p1.y;
  auto xOf = [&](Tick t) { return std::round(originX + static_cast<float>(t) * pxPerTick); };
  auto tickAt = [&](float x) { return static_cast<Tick>(std::floor((x - originX) / S.pxPerTick)); };
  auto snapT = [&](Tick t) {
    t = std::max<Tick>(0, t);
    if (io.KeyAlt) return t;
    const Tick beat = mm.beatLenAt(t);
    if (snapTicks > 0 && snapTicks < beat) return (t + snapTicks / 2) / snapTicks * snapTicks;
    return mm.nearestBeat(t);
  };
  const float h = p1.y - p0.y;
  canchor::publish(canchor::ChordLane, 0, 0, ImVec2(originX, p0.y), ImVec2(S.pxPerTick, h), p0, p1);  // collaborators' pointers

  dl->PushClipRect(p0, p1, true);
  dl->AddRectFilled(p0, p1, P.dark ? P.surface900 : P.surface800);
  dl->AddLine(ImVec2(p0.x, p1.y - 0.5f), ImVec2(p1.x, p1.y - 0.5f), theme::withAlpha(P.line, 0.8f));

  // Folded: chord starts as ticks only.
  if (folded(a)) {
    for (const hm::Span& sp : hm::resolvedChords(s.harmony)) {
      const float x = xOf(sp.start);
      if (x < p0.x - 2 || x > p1.x) continue;
      dl->AddRectFilled(ImVec2(x, p0.y + 1), ImVec2(x + 1, p1.y - 1), P.textDim);
    }
    dl->PopClipRect();
    if (in) {
      a.setHint(i18n::tr("Chord lane (folded): double-click to unfold it"));
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.settings.set("view.chordLaneFolded", false);
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) S.tookClick = true;
    }
    return in;
  }

  // The sounding chord (song mode, playing).
  ObjectId sounding = kNoId;
  if (a.engine.playing() && a.engine.mode() == PlayMode::Song)
    if (const HarmonyChord* c = hm::chordAt(s.harmony, static_cast<Tick>(a.engine.position()))) sounding = c->id;
  // Collaborators on the lane: the chord under their pointer.
  std::vector<std::pair<ObjectId, uint32_t>> peers;
  for (const collabui::PeerLane& pl : collabui::peerLanePointers(a))
    if (const HarmonyChord* c = hm::chordAt(s.harmony, static_cast<Tick>(pl.tick))) peers.push_back({c->id, pl.color});

  // K-477 H6: the next chord, in the last beat before it starts (song mode, playing; View > Chord lane > Show
  // next chord). Its pill gets a thin outline that does not move: it fades in over the beat, or with reduced
  // motion it is steady from that beat.
  const NextChord next = nextChord(a);
  // Hover target.
  ObjectId hoverId = kNoId;
  int hoverEdge = 0;  // -1 left, 1 right
  const auto spans = hm::resolvedChords(s.harmony);
  if (in && S.drag.kind == Drag::None) {
    for (const hm::Span& sp : spans) {
      const float x0 = xOf(sp.start), x1 = xOf(sp.end);
      if (m.x < x0 || m.x >= x1) continue;
      hoverId = sp.chord->id;
      if (x1 - x0 > 18) {
        if (m.x < x0 + 4 && sp.start == sp.chord->start) hoverEdge = -1;
        else if (m.x >= x1 - 4 && sp.end == sp.chord->end()) hoverEdge = 1;
      }
    }
  }

  // Pills.
  const float fs = theme::kFontLabel + 0.5f;
  int index = 0;
  for (const hm::Span& sp : spans) {
    const HarmonyChord& c = *sp.chord;
    Tick a0 = sp.start, a1 = sp.end;
    const bool dragged = S.drag.moved && ((S.drag.kind == Drag::Move && has(S.sel, c.id)) || ((S.drag.kind == Drag::Left || S.drag.kind == Drag::Right) && S.drag.id == c.id));
    if (dragged) {
      if (S.drag.kind == Drag::Move) a0 += S.drag.delta, a1 += S.drag.delta;
      else a0 = S.drag.start, a1 = S.drag.start + S.drag.len;
    }
    const float x0 = xOf(a0), x1 = xOf(a1);
    PillRect pr;
    pr.id = c.id;
    pr.index = index++;
    pr.min = ImVec2(x0 + 1, p0.y + 2);
    pr.max = ImVec2(x1 - 1, p1.y - 2);
    const bool sel = has(S.sel, c.id);
    const bool hov = hoverId == c.id;
    pr.state = sel ? "selected" : hov ? "hover" : c.id == next.id ? "next" : "rest";
    S.pills.push_back(pr);
    if (x1 < p0.x || x0 > p1.x) continue;
    ImU32 fill, ink;
    if (sel) {
      fill = theme::mix(P.surface800, selectCol(), P.dark ? 0.30f : 0.22f);
      ink = P.text;
    } else if (hov || dragged) {
      fill = P.dark ? P.surface700 : P.surface950;
      ink = P.text;
    } else {
      fill = P.dark ? P.surface800 : theme::mix(P.surface800, P.surface950, 0.4f);
      ink = P.textDim;
    }
    if (c.id == sounding && !sel) {  // K-542: the current-state look (the soft accent tint, label in the accent), no underline
      fill = theme::onTint(P, 0, fill);
      ink = theme::accentInk(P, 0, {fill});
    }
    dl->AddRectFilled(pr.min, pr.max, fill, 3.0f);
    if (sel) dl->AddRect(pr.min, pr.max, selectCol(0.85f), 3.0f);
    else if (hov) dl->AddRect(pr.min, pr.max, P.lineStrong, 3.0f);
    for (const auto& [pid, col] : peers)
      if (pid == c.id) dl->AddRect(ImVec2(pr.min.x - 0.5f, pr.min.y - 0.5f), ImVec2(pr.max.x + 0.5f, pr.max.y + 0.5f), theme::rgb(col), 3.0f, 0, 1.5f);
    if (c.id == next.id && !sel && !hov)
      dl->AddRect(pr.min, pr.max, theme::withAlpha(theme::lit(P.hot), motion::animationsOn() ? 0.35f + 0.65f * next.progress : 1.0f), 3.0f, 0, 1.0f);
    // the symbol, then (hover, room enough) the numeral; a key change at the chord's start as a faint tag
    const std::string sym = c.symbol();
    dl->PushClipRect(ImVec2(pr.min.x + 2, pr.min.y), ImVec2(pr.max.x - 2, pr.max.y), true);
    const float ty = std::round(p0.y + (h - fs) * 0.5f) - 0.5f;
    dl->AddText(sel ? a.fontBold : a.fontRegular, fs, ImVec2(pr.min.x + 7, ty), ink, sym.c_str());
    float tx = pr.min.x + 7 + (sel ? a.fontBold : a.fontRegular)->CalcTextSizeA(fs, 1e9f, 0, sym.c_str()).x;
    if ((hov || sel) && x1 - x0 > 60) {
      const std::string rn = numeral(s, c);
      const float rw = a.fontMono->CalcTextSizeA(theme::kFontLabel - 1, 1e9f, 0, rn.c_str()).x;
      if (!rn.empty() && tx + 10 + rw < pr.max.x - 6) {
        dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(tx + 10, ty + 1), P.textFaint, rn.c_str());
        tx += 10 + rw;
      }
    }
    dl->PopClipRect();
    if (hov || sel) {
      const ImU32 hc = sel ? selectCol(0.95f) : P.textDim;
      if (sp.start == c.start) dl->AddRectFilled(ImVec2(pr.min.x, pr.min.y + 3), ImVec2(pr.min.x + 2, pr.max.y - 3), hc, 1.0f);
      if (sp.end == c.end()) dl->AddRectFilled(ImVec2(pr.max.x - 2, pr.min.y + 3), ImVec2(pr.max.x, pr.max.y - 3), hc, 1.0f);
    }
  }
  // Key changes: a faint tag at the bar (right-aligned to the lane's top edge when a chord starts there).
  for (const HarmonyKey& k : s.harmony.keys) {
    const float x = xOf(k.pos);
    if (x < p0.x - 80 || x > p1.x) continue;
    const std::string kt = hm::keyName(k, hm::keyUsesFlats(k.root, k.scale));
    const float kw = a.fontRegular->CalcTextSizeA(theme::kFontLabel - 1, 1e9f, 0, kt.c_str()).x;
    // drawn at the right end of the bar so it never sits on the chord symbol at the bar's start
    const float bx1 = xOf(mm.nextBar(k.pos));
    const float tx = std::max(x + 4, bx1 - kw - 8);
    dl->AddRectFilled(ImVec2(x, p0.y + 1), ImVec2(x + 2, p1.y - 1), theme::litRole(theme::role::kSnap, 0.85f));
    if (bx1 - x > kw + 60) dl->AddText(a.fontRegular, theme::kFontLabel - 1, ImVec2(tx, std::round(p0.y + (h - theme::kFontLabel + 1) * 0.5f)), P.textFaint, kt.c_str());
  }
  // K-477 H6: after the last chord, on hover, a faint "+" (suggest a next chord); nothing is suggested unasked.
  bool plusHot = false;
  S.sug.plusShown = false;
  if (!spans.empty() && S.drag.kind == Drag::None) {
    const float xe = xOf(spans.back().end), ph = std::min(16.0f, h - 6.0f);
    S.sug.plusMin = ImVec2(xe + 6, std::round(p0.y + (h - ph) * 0.5f));
    S.sug.plusMax = ImVec2(S.sug.plusMin.x + ph, S.sug.plusMin.y + ph);
    if (in && m.x >= xe && S.sug.plusMax.x < p1.x) {
      S.sug.plusShown = true;
      plusHot = m.x >= S.sug.plusMin.x && m.x < S.sug.plusMax.x && m.y >= S.sug.plusMin.y && m.y < S.sug.plusMax.y;
      const ImVec2 c((S.sug.plusMin.x + S.sug.plusMax.x) * 0.5f, (S.sug.plusMin.y + S.sug.plusMax.y) * 0.5f);
      const ImU32 col = plusHot ? P.text : theme::withAlpha(P.textFaint, 0.7f);
      if (plusHot) dl->AddRect(S.sug.plusMin, S.sug.plusMax, P.lineStrong, 3.0f);
      const float r = std::round(ph * 0.28f);
      dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r + 1, c.y), col, 1.0f);
      dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r + 1), col, 1.0f);
    }
  }
  // Band selection.
  if (S.drag.kind == Drag::Band && S.drag.moved) {
    const float bx0 = xOf(std::min(S.drag.bandA, S.drag.bandB)), bx1 = xOf(std::max(S.drag.bandA, S.drag.bandB));
    dl->AddRectFilled(ImVec2(bx0, p0.y + 1), ImVec2(bx1, p1.y - 1), theme::withAlpha(selectCol(), 0.16f));
    dl->AddRect(ImVec2(bx0, p0.y + 1), ImVec2(bx1, p1.y - 1), selectCol(0.7f));
  }
  dl->PopClipRect();

  // ---- pointer ----
  const Tick mt = std::max<Tick>(0, tickAt(m.x));
  if (in) {
    if (hoverEdge != 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (hoverId != kNoId) {
      const HarmonyChord* c = findChord(s, hoverId);
      char buf[200];
      std::snprintf(buf, sizeof buf, "%s", i18n::tr("Chord: click to edit, drag to move, drag an edge to resize, right-click for more"));
      if (c) {
        const std::string rn = numeral(s, *c);
        std::string t = c->symbol() + (rn.empty() ? "" : "  (" + rn + ")") + "  ·  " + buf;
        a.setHint(t);
      }
    } else {
      a.setHint(i18n::tr("Chord lane: double-click (or K) to type chords, drag to select, right-click for more"));
    }
    const bool l = ImGui::IsMouseClicked(ImGuiMouseButton_Left), r = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (l || r) {
      S.tookClick = true;
      S.focus = true;
    }
    if (plusHot) a.setHint(i18n::tr("Suggest a next chord: three chords that could come next, each with a word on what it does"));
    if (plusHot && l) {
      openSuggest(a, ImVec2(S.sug.plusMin.x, S.sug.plusMax.y + 4));
    } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (hoverId != kNoId) {
        if (const HarmonyChord* c = findChord(s, hoverId)) {
          openTyping(a, c->start, c->length, c->symbol());
          S.typing.replace = c->id;
          S.typing.start = c->start;
          S.typing.each = c->length;
        }
      } else {
        openTyping(a, mt);
      }
      S.drag = Drag{};
    } else if (l) {
      S.drag = Drag{};
      S.drag.x0 = m.x;
      S.drag.at0 = mt;
      S.drag.additive = io.KeyShift || io.KeyCtrl;
      if (hoverId != kNoId) {
        const HarmonyChord* c = findChord(s, hoverId);
        S.drag.id = hoverId;
        S.drag.kind = hoverEdge < 0 ? Drag::Left : hoverEdge > 0 ? Drag::Right : Drag::Move;
        if (c) S.drag.start = c->start, S.drag.len = c->length;
        if (S.drag.additive) {
          if (has(S.sel, hoverId)) S.sel.erase(std::find(S.sel.begin(), S.sel.end(), hoverId));
          else S.sel.push_back(hoverId);
        } else if (!has(S.sel, hoverId)) {
          S.sel = {hoverId};
        }
        if (c) auditionOn(a, c->spell);
      } else {
        S.drag.kind = Drag::Band;
        S.drag.bandA = S.drag.bandB = mt;
        if (!S.drag.additive) S.sel.clear();
        S.pop.open = false, S.why = "band";
      }
    } else if (r) {
      S.menuFor = hoverId != kNoId ? 1 : 2;
      S.menuChord = hoverId;
      S.menuAt = mt;
      ImGui::OpenPopup("##chordlanemenu");
    }
  }
  // Drags (snapped to beats, or the playlist's finer grid; Alt: free).
  if (S.drag.kind != Drag::None) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (!S.drag.moved && std::fabs(m.x - S.drag.x0) > 3.0f) S.drag.moved = true;
      if (S.drag.moved) {
        const HarmonyChord* c = findChord(s, S.drag.id);
        // dragged well off the lane: the chord travels as a reference ("GL_CHORD": a Notes page makes a chip)
        if (S.drag.kind == Drag::Move && c && (m.y < S.laneMin.y - 8 || m.y > S.laneMax.y + 8)) S.drag.out = true;
        if (S.drag.kind == Drag::Move && c && S.drag.out) {
          S.drag.delta = 0;
          if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern)) {
            const ObjectId id = c->id;
            ImGui::SetDragDropPayload("GL_CHORD", &id, sizeof id);
            ImGui::TextUnformatted(c->symbol().c_str());
            ImGui::EndDragDropSource();
          }
        } else if (S.drag.kind == Drag::Move && c) {
          Tick lo = c->start;
          for (const HarmonyChord& k : s.harmony.chords)
            if (has(S.sel, k.id)) lo = std::min(lo, k.start);
          const Tick want = snapT(c->start + (mt - S.drag.at0));
          S.drag.delta = std::max(want - c->start, -lo);
          ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
          a.setHint(i18n::tr("Moving chords (snaps to beats; Alt: free)"));
        } else if (S.drag.kind == Drag::Left && c) {
          const Tick minLen = std::max<Tick>(1, s.ppq / 4);
          const Tick st = std::min(snapT(mt), c->end() - minLen);
          S.drag.start = std::max<Tick>(0, st);
          S.drag.len = c->end() - S.drag.start;
          ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        } else if (S.drag.kind == Drag::Right && c) {
          const Tick minLen = std::max<Tick>(1, s.ppq / 4);
          S.drag.start = c->start;
          S.drag.len = std::max(minLen, snapT(mt) - c->start);
          ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        } else if (S.drag.kind == Drag::Band) {
          S.drag.bandB = mt;
        }
      }
    } else {
      auditionOff(a);
      const Drag d = S.drag;
      S.drag = Drag{};
      if (d.moved) {
        if (d.kind == Drag::Move && d.delta != 0) {
          const std::vector<ObjectId> ids = S.sel;
          const Tick delta = d.delta;
          a.doc.editHarmony(ids.size() > 1 ? "move chords" : "move chord", [&](Harmony& hh, Song&) {
            std::vector<HarmonyChord> moving;
            for (const HarmonyChord& c : hh.chords)
              if (has(ids, c.id)) moving.push_back(c);
            // the moved chords leave first, then land (trimming what they land on)
            for (const HarmonyChord& c : moving) hm::removeChord(hh, c.id);
            for (HarmonyChord c : moving) {
              const Tick st = std::max<Tick>(0, c.start + delta);
              // clear the room the chord lands on, then insert it with its own id
              HarmonyChord probe = c;
              probe.start = st;
              std::vector<HarmonyChord> keep;
              for (const HarmonyChord& o : hh.chords) {
                if (o.end() <= st || o.start >= st + c.length) {
                  keep.push_back(o);
                  continue;
                }
                if (o.start < st) {
                  HarmonyChord head = o;
                  head.length = st - o.start;
                  keep.push_back(head);
                } else if (o.end() > st + c.length) {
                  HarmonyChord tail = o;
                  tail.start = st + c.length;
                  tail.length = o.end() - tail.start;
                  keep.push_back(tail);
                }
              }
              keep.push_back(probe);
              hh.chords = std::move(keep);
              hm::normalize(hh);
            }
          });
        } else if ((d.kind == Drag::Left || d.kind == Drag::Right) && d.len > 0) {
          const ObjectId id = d.id;
          const Tick st = d.start, ln = d.len;
          a.doc.editHarmony("resize chord", [&](Harmony& hh, Song&) { hm::moveChord(hh, id, st, ln); });
        } else if (d.kind == Drag::Band) {
          const Tick b0 = std::min(d.bandA, d.bandB), b1 = std::max(d.bandA, d.bandB);
          for (const HarmonyChord& c : s.harmony.chords)
            if (c.end() > b0 && c.start < b1 && !has(S.sel, c.id)) S.sel.push_back(c.id);
        }
      } else if (d.id != kNoId && !d.additive && d.kind != Drag::Band) {
        // a click: the inspector (popover) for that chord
        S.sel = {d.id};
        for (const PillRect& pr : S.pills)
          if (pr.id == d.id) openPopover(d.id, ImVec2(pr.min.x, pr.max.y + 6));
      }
    }
  }
  if (ImGui::BeginPopup("##chordlanemenu")) {
    if (S.menuFor == 1) chordMenuBody(a, S.menuChord);
    else emptyMenuBody(a, S.menuAt);
    ImGui::EndPopup();
  }
  // A click elsewhere in the playlist takes the keyboard from the lane.
  if (!in && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) && hovered) {
    const bool inPop = S.pop.open && m.x >= S.pop.min.x && m.x < S.pop.max.x && m.y >= S.pop.min.y && m.y < S.pop.max.y;
    if (!inPop) {
      S.focus = false;
      S.sel.clear();
      S.pop.open = false, S.why = "playlist click";
    }
  }
  return in;
}

void header(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool hovered) {
  const auto& P = theme::pal();
  ImGuiIO& io = ImGui::GetIO();
  dl->AddRectFilled(p0, p1, P.dark ? P.surface900 : P.surface800);
  dl->AddLine(ImVec2(p0.x, p1.y - 0.5f), ImVec2(p1.x, p1.y - 0.5f), theme::withAlpha(P.line, 0.8f));
  const bool f = folded(a);
  if (f) return;
  const bool in = hovered && io.MousePos.x >= p0.x && io.MousePos.x < p1.x && io.MousePos.y >= p0.y && io.MousePos.y < p1.y;
  const float cy = std::round((p0.y + p1.y) * 0.5f);
  const ImU32 ink = in ? P.text : P.textDim;
  // fold chevron (down = open)
  const float cx = p0.x + 12;
  dl->AddLine(ImVec2(cx - 3.5f, cy - 1.5f), ImVec2(cx, cy + 2.0f), ink, 1.3f);
  dl->AddLine(ImVec2(cx, cy + 2.0f), ImVec2(cx + 3.5f, cy - 1.5f), ink, 1.3f);
  dl->AddText(a.fontBold, theme::kFontLabel, ImVec2(p0.x + 22, std::round(cy - theme::kFontLabel * 0.5f) - 1), ink, i18n::tr("Chords"));
  const std::string kt = keyText(a.doc.song(), static_cast<Tick>(a.engine.position()));
  if (!kt.empty()) {
    const float kw = a.fontRegular->CalcTextSizeA(theme::kFontLabel - 1, 1e9f, 0, kt.c_str()).x;
    const float tw = a.fontBold->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, i18n::tr("Chords")).x;
    if (p0.x + 22 + tw + 12 + kw < p1.x - 8)
      dl->AddText(a.fontRegular, theme::kFontLabel - 1, ImVec2(p1.x - 8 - kw, std::round(cy - (theme::kFontLabel - 1) * 0.5f) - 1), P.textFaint, kt.c_str());
  }
  if (in) {
    a.setHint(i18n::tr("Chord lane: click to fold it, right-click for more"));
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      a.settings.set("view.chordLaneFolded", true);
      S.tookClick = true;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      S.menuFor = 2;
      S.menuAt = static_cast<Tick>(a.engine.position());
      ImGui::OpenPopup("##chordheadmenu");
    }
  }
  if (ImGui::BeginPopup("##chordheadmenu")) {
    emptyMenuBody(a, S.menuAt);
    ImGui::EndPopup();
  }
}

bool handleKeys(App& a) {
  if (!S.focus) return false;
  ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput) return false;
  const Song& s = a.doc.song();
  dropGone(s);
  if (ImGui::IsKeyPressed(ImGuiKey_K, false) && !io.KeyCtrl && !io.KeyAlt) {
    openTyping(a, S.sel.empty() ? static_cast<Tick>(a.engine.position()) : findChord(s, S.sel.front())->start);
    return true;
  }
  if (S.sel.empty()) return false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    clearSelection();
    return true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
    removeChords(a, S.sel);
    S.sel.clear();
    S.pop.open = false, S.why = "delete";
    return true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
    const bool up = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    if (io.KeyShift) respell(a, S.sel);
    else transpose(a, S.sel, up ? 1 : -1);
    return true;
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
    copySelection(s);
    return true;
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
    Tick end = 0;
    for (const HarmonyChord& c : s.harmony.chords)
      if (has(S.sel, c.id)) end = std::max(end, c.end());
    paste(a, end);
    return true;
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
    duplicateSel(a);
    return true;
  }
  return true;  // the lane has the keyboard while it has a selection
}

// ------------------------------------------------------------------ floating parts

namespace {

void drawTyping(App& a) {
  Typing& T = S.typing;
  if (!T.open) return;
  const auto& P = theme::pal();
  ImGui::SetNextWindowPos(ImVec2(T.at.x - 12, T.at.y + 12), ImGuiCond_Appearing);
  ImGui::SetNextWindowSize(ImVec2(360, 0));
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;
  if (!ImGui::Begin(ui::windowTitle("Type chords###chordtyping").c_str(), &T.open, fl)) {
    ImGui::End();
    return;
  }
  const Song& s = a.doc.song();
  ImGui::TextUnformatted(T.replace != kNoId ? i18n::tr("Retype the chord") : i18n::tr("Type chords"));
  ImGui::SameLine();
  ImGui::TextDisabled("%s %s", i18n::tr("from bar"), barText(s, T.start).c_str());
  if (T.focus) {
    ImGui::SetKeyboardFocusHere();
    T.focus = false;
  }
  ImGui::SetNextItemWidth(-1);
  const bool enter = ImGui::InputTextWithHint("##chords", "Am7 D9 G | Cmaj7", T.buf, sizeof T.buf, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(T.err.empty() ? P.textFaint : P.danger));
  ImGui::TextWrapped("%s", T.err.empty() ? i18n::tr("One chord a bar (the dragged length when retyping); - or % repeats the last chord") : T.err.c_str());
  ImGui::PopStyleColor();
  const bool ok = ui::PrimaryButton(i18n::tr(C_("put in", "Place")), 96.0f);
  ImGui::SameLine();
  const bool cancel = ui::TextButton(i18n::tr("Cancel"), false, 96.0f) || ::gl::keys::escapePressed();
  if ((enter || ok) && T.buf[0]) {
    std::string bad;
    bool done = false;
    std::vector<ObjectId> before;
    for (const HarmonyChord& c : s.harmony.chords) before.push_back(c.id);
    const ObjectId rep = T.replace;
    const Tick start = T.start, each = T.each;
    const std::string text = T.buf;
    // a dry run first: a wrong word is named and nothing changes
    {
      Harmony probe = s.harmony;
      Song ids;
      if (!hm::typeChords(probe, ids, start, each, text, &bad)) bad = bad.empty() ? text : bad;
      else bad.clear();
    }
    if (!bad.empty()) {
      T.err = std::string(i18n::tr("Not a chord:")) + " " + bad;
    } else {
      done = a.doc.editHarmony(rep != kNoId ? "retype chord" : "type chords", [&](Harmony& h, Song& ids) {
        if (rep != kNoId) hm::removeChord(h, rep);
        hm::typeChords(h, ids, start, each, text);
      });
      S.sel.clear();
      for (const HarmonyChord& c : a.doc.song().harmony.chords)
        if (!has(before, c.id)) S.sel.push_back(c.id);
      S.focus = true;
      T.open = false;
      (void)done;
    }
  }
  if (cancel) T.open = false;
  ImGui::End();
}

// One row of the inspector: caption, then the control.
void caption(const char* text, const char* right = nullptr) {
  const auto& P = theme::pal();
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
  if (right) {
    ImGui::SameLine();
    const float w = ImGui::CalcTextSize(right).x;
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - w);
    ImGui::TextDisabled("%s", right);
  }
}

void drawPopover(App& a) {
  Pop& Pp = S.pop;
  if (!Pp.open) return;
  const Song& s = a.doc.song();
  const HarmonyChord* c = findChord(s, Pp.id);
  if (!c) {
    Pp.open = false;
    return;
  }
  const auto& P = theme::pal();
  const float W = 284.0f;
  ImGui::SetNextWindowPos(Pp.at, ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(W, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove;
  bool keep = true;
  if (ImGui::Begin(ui::windowTitle("Chord###chordpopover").c_str(), &keep, fl)) {
    ui::KeepWindowInViewport();
    const hm::ChordSpell sp = c->spell;
    const ObjectId id = c->id;
    // title: the symbol, where it is and its numeral
    ImGui::PushFont(a.fontLarge, 0.0f);
    ImGui::TextUnformatted(c->symbol().c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    {
      const std::string rn = numeral(s, *c), kt = keyText(s, c->start);
      std::string sub = std::string(i18n::tr("bar")) + " " + barText(s, c->start);
      if (!rn.empty()) sub += "  ·  " + rn + " " + i18n::tr("in") + " " + kt;
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4);
      ImGui::TextDisabled("%s", sub.c_str());
    }
    ImGui::SameLine(W - 14 - 22);
    if (ui::IconButton("##close", ui::Icon::Close, false, 20.0f, i18n::tr("Close"))) keep = false, S.why = "close button";
    ImGui::Separator();
    const float cw = ImGui::GetContentRegionAvail().x;
    // Root: twelve keys in a row
    caption(i18n::tr("Root"), hm::noteName(sp.root, sp.flat).c_str());
    {
      const float kw = std::floor((cw - 5 * 4) / 6.0f);  // two rows of six (a sharp or flat name fits whole)
      for (int k = 0; k < 12; ++k) {
        if (k % 6) ImGui::SameLine(0, 4);
        ImGui::PushID(k);  // (an ID of its own: "C#" + "##root" would read as "C###root" and lose its sharp)
        const std::string lbl = hm::noteName(k, sp.flat);
        const bool rootHit = ui::TextButton(lbl.c_str(), sp.root == k, kw);
        S.rootBtn[k][0] = ImGui::GetItemRectMin(), S.rootBtn[k][1] = ImGui::GetItemRectMax(), S.rootFrame = ImGui::GetFrameCount();
        if (rootHit) {
          hm::ChordSpell o = sp;
          if (o.bass >= 0) o.bass = ((o.bass + k - o.root) % 12 + 12) % 12;
          o.root = k;
          setSpell(a, id, o, "set chord root");
        }
        if (ImGui::BeginPopupContextItem()) {
          if (ImGui::MenuItem(i18n::tr("Transpose the selected chords here"), nullptr, false, S.sel.size() > 1)) transpose(a, S.sel, k - sp.root);
          if (ImGui::MenuItem(c->spell.flat ? i18n::tr("Spell with sharps") : i18n::tr("Spell with flats"))) respell(a, {id});
          ImGui::EndPopup();
        }
        ImGui::PopID();
      }
    }
    // Quality
    caption(i18n::tr(C_("chord", "Quality")));
    {
      const int qi = qualityIndex(sp);
      const std::string prev = qi >= 0 ? i18n::tr(qualities()[static_cast<size_t>(qi)].label) : hm::qualityText(sp);
      if (ui::BeginCombo("##quality", prev.c_str(), cw)) {
        qualityMenu(a, id);
        ImGui::EndCombo();
      }
      if (ImGui::BeginPopupContextItem("##qualityctx")) {
        if (ImGui::MenuItem(i18n::tr("Reset to the triad"))) setSpell(a, id, withQuality(sp, (sp.triad == hm::Triad::Minor || sp.triad == hm::Triad::Diminished) ? 1 : 0), "set chord quality");
        if (ImGui::MenuItem(i18n::tr("Apply to the selected chords"), nullptr, false, S.sel.size() > 1 && qi >= 0)) {
          const std::vector<ObjectId> ids = S.sel;
          a.doc.editHarmony("set chord quality", [&](Harmony& h, Song&) {
            for (HarmonyChord& k : h.chords)
              if (has(ids, k.id)) k.spell = withQuality(k.spell, qi);
          });
        }
        ImGui::EndPopup();
      }
    }
    // Bass
    caption(i18n::tr("Bass"));
    {
      std::string prev = sp.bass < 0 ? std::string(i18n::tr("The root")) : hm::noteName(sp.bass, sp.flat);
      if (sp.bass >= 0) {
        for (int t : hm::tones(sp))
          if ((sp.root + t) % 12 == sp.bass) {
            prev += t == 3 || t == 4 ? std::string(" (") + i18n::tr("the third") + ")" : t == 7 ? std::string(" (") + i18n::tr("the fifth") + ")" :
                    t == 10 || t == 11 ? std::string(" (") + i18n::tr("the seventh") + ")" : "";
            break;
          }
      }
      if (ui::BeginCombo("##bass", prev.c_str(), cw)) {
        bassMenu(a, id);
        ImGui::EndCombo();
      }
      if (ImGui::BeginPopupContextItem("##bassctx")) {
        if (ImGui::MenuItem(i18n::tr("Reset to the root"), nullptr, false, sp.bass >= 0)) {
          hm::ChordSpell o = sp;
          o.bass = -1;
          setSpell(a, id, o, "set chord bass");
        }
        ImGui::EndPopup();
      }
    }
    // Extensions: two rows of four
    caption(i18n::tr("Extensions"));
    {
      const float ew = std::floor((cw - 3 * 6) / 4.0f);
      for (int i = 0; i < kExtCount; ++i) {
        if (i % 4) ImGui::SameLine(0, 6);
        const ExtDef& e = kExt[i];
        const bool allowed = extAllowed(sp, e);
        ImGui::BeginDisabled(!allowed);
        const std::string lbl = std::string(e.label) + "##ext";
        if (ui::TextButton(lbl.c_str(), extOn(sp, e), ew)) setSpell(a, id, extToggled(sp, e), "set chord extension");
        ImGui::EndDisabled();
        if (ImGui::BeginPopupContextItem()) {
          if (ImGui::MenuItem(i18n::tr("Clear every extension"))) {
            hm::ChordSpell o = sp;
            o.alter = 0;
            o.add = 0;
            o.omit = 0;
            setSpell(a, id, o, "clear chord extensions");
          }
          ImGui::EndPopup();
        }
      }
    }
    // Alternatives
    const auto alts = alternatives(s, id, 4);
    caption(i18n::tr("Alternatives"));
    if (alts.empty()) {
      ImGui::TextDisabled("%s", i18n::tr("None in this key"));
    } else {
      const float aw = std::floor((cw - 3 * 6) / 4.0f);
      for (size_t i = 0; i < alts.size(); ++i) {
        if (i) ImGui::SameLine(0, 6);
        ImGui::PushID(static_cast<int>(i));  // (an ID of its own: a name ending in "#" would swallow a "##" suffix)
        const std::string lbl = hm::format(alts[i]);
        if (ui::TextButton(lbl.c_str(), false, aw)) setSpell(a, id, alts[i], "replace chord");
        if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Replace the chord with this one (it shares notes with it)"));
        if (ImGui::BeginPopupContextItem()) {
          if (ImGui::MenuItem(i18n::tr("Replace the chord"))) setSpell(a, id, alts[i], "replace chord");
          if (ImGui::MenuItem(i18n::tr("Hear it"))) auditionOn(a, alts[i]);
          ImGui::EndPopup();
        }
        ImGui::PopID();
      }
    }
    ImGui::Dummy(ImVec2(0, 2));
    if (ui::TextButton(i18n::tr("Open in the chord tool"), false, cw)) {
      j31::openChordEditorOnLane(a, c->start);
    }
    Pp.min = ImGui::GetWindowPos();
    Pp.max = ImVec2(Pp.min.x + ImGui::GetWindowSize().x, Pp.min.y + ImGui::GetWindowSize().y);
    // a click outside (not on the lane or a menu of the popover) closes it
    ImGuiIO& io = ImGui::GetIO();
    // (its own button pressed is an active item: still over it; the rect too)
    const bool overMe = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) ||
                        (io.MousePos.x >= Pp.min.x && io.MousePos.x < Pp.max.x && io.MousePos.y >= Pp.min.y && io.MousePos.y < Pp.max.y);
    const bool overLane = io.MousePos.x >= S.laneMin.x && io.MousePos.x < S.laneMax.x && io.MousePos.y >= S.laneMin.y && io.MousePos.y < S.laneMax.y;
    if (!overMe && !overLane && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
      keep = false, S.why = "click outside";
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !io.WantTextInput) keep = false, S.why = "escape";
    (void)P;
  }
  ImGui::End();
  ImGui::PopStyleVar(3);
  if (!keep) Pp.open = false;
}

void drawKeyEditor(App& a) {
  KeyEd& K = S.key;
  if (!K.open) return;
  if (K.place) {
    ImGui::SetNextWindowPos(ImVec2(K.at.x - 20, K.at.y + 12), ImGuiCond_Always);
    K.place = false;
  }
  ImGui::SetNextWindowSize(ImVec2(300, 0));
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;
  if (!ImGui::Begin(ui::windowTitle("Key###chordkey").c_str(), &K.open, fl)) {
    ImGui::End();
    return;
  }
  const Song& s = a.doc.song();
  ImGui::TextDisabled("%s %s", i18n::tr("From bar"), barText(s, K.pos).c_str());
  const float cw = ImGui::GetContentRegionAvail().x;
  caption(i18n::tr("Root"));
  const bool fl2 = hm::keyUsesFlats(K.root, K.scale);
  if (ui::BeginCombo("##kroot", hm::noteName(K.root, fl2).c_str(), cw)) {
    for (int k = 0; k < 12; ++k)
      if (ImGui::Selectable(hm::noteName(k, hm::keyUsesFlats(k, K.scale)).c_str(), K.root == k)) K.root = k;
    ImGui::EndCombo();
  }
  caption(i18n::tr("Scale"));
  const auto& sc = tools::scales();
  if (ui::BeginCombo("##kscale", i18n::tr(sc[static_cast<size_t>(gl::clampSafe(K.scale, 1, static_cast<int>(sc.size()) - 1))].name), cw)) {
    for (size_t i = 1; i < sc.size(); ++i)
      if (ImGui::Selectable(i18n::tr(sc[i].name), K.scale == static_cast<int>(i))) K.scale = static_cast<int>(i);
    ImGui::EndCombo();
  }
  if (ui::TextButton(i18n::tr("Detect from the chords"), false, cw)) {
    // the key whose scale holds most of the chord tones from here to the next key change
    double best = -1;
    for (int r = 0; r < 12; ++r)
      for (int scl : {1, 2}) {
        double score = 0;
        for (const HarmonyChord& c : s.harmony.chords) {
          if (c.end() <= K.pos) continue;
          for (int t : hm::tones(c.spell)) score += tools::inScale(c.spell.root + t, r, scl) ? static_cast<double>(c.length) : -static_cast<double>(c.length);
          if (c.spell.root == r) score += static_cast<double>(c.length);  // the tonic as a chord
        }
        if (score > best) best = score, K.root = r, K.scale = scl;
      }
  }
  ImGui::Dummy(ImVec2(0, 4));
  if (ui::PrimaryButton(i18n::tr("Set key"), 120.0f)) {
    const Tick pos = K.pos;
    const int root = K.root, scale = K.scale;
    a.doc.editHarmony("set key", [&](Harmony& h, Song& ids) { hm::setKey(h, ids, pos, root, scale); });
    K.open = false;
  }
  ImGui::SameLine();
  if (ui::TextButton(i18n::tr("Cancel"), false, 120.0f)) K.open = false;
  ImGui::End();
}

}  // namespace

// K-477 H6: the three suggestions: the chord (bold) and its plain line; a click writes it after the last chord.
void drawSuggest(App& a) {
  if (!S.sug.open) return;
  const auto& P = theme::pal();
  if (S.sug.raise) ImGui::OpenPopup("##nextchord"), S.sug.raise = false;  // a popup: in front of every window
  ImGui::SetNextWindowPos(S.sug.at, ImGuiCond_Always);
  ImGui::SetNextWindowSizeConstraints(ImVec2(240, 0), ImVec2(420, 400));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, P.surface900);
  if (ImGui::BeginPopup("##nextchord", ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav)) {
    gsf::live::Scope scope("nextChord");
    ImGui::TextDisabled("%s", i18n::tr("Next chord"));
    gsf::live::itemAbs("nextChord/title");
    const float w = std::max(220.0f, ImGui::GetContentRegionAvail().x);
    for (size_t i = 0; i < S.sug.list.size() && i < 3; ++i) {
      const ops::ChordSuggestion& c = S.sug.list[i];
      const std::string sym = hm::format(c.spell);
      ImGui::PushID(static_cast<int>(i));
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      const float rh = ImGui::GetTextLineHeight() + 10;
      if (ImGui::InvisibleButton("##row", ImVec2(w, rh))) {
        const Tick st = S.sug.start, len = S.sug.length;
        const hm::ChordSpell sp = c.spell;
        ObjectId made = kNoId;
        a.doc.editHarmony("suggested chord", [&](Harmony& h, Song& ids) { made = hm::placeChord(h, ids, st, len, sp); });
        if (made != kNoId) S.sel = {made};
        S.sug.open = false;
        ImGui::CloseCurrentPopup();
      }
      char path[32];
      std::snprintf(path, sizeof path, "nextChord/option%zu", i + 1);
      gsf::live::itemAbs(path);
      const bool hov = ImGui::IsItemHovered();
      S.sug.rowMin[i] = p0, S.sug.rowMax[i] = ImVec2(p0.x + w, p0.y + rh);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      if (hov) dl->AddRectFilled(p0, S.sug.rowMax[i], P.surface700, 3.0f);
      const float ty = std::round(p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f);
      dl->AddText(a.fontBold, ImGui::GetFontSize(), ImVec2(p0.x + 6, ty), P.text, sym.c_str());
      dl->AddText(a.fontRegular, ImGui::GetFontSize(), ImVec2(p0.x + 70, ty), P.textDim, i18n::tr(c.line));
      if (hov) a.setHint(std::string(i18n::tr("Write")) + " " + sym + " " + i18n::tr("after the last chord"));
      ImGui::PopID();
    }
    S.sug.min = ImGui::GetWindowPos();
    S.sug.max = ImVec2(S.sug.min.x + ImGui::GetWindowSize().x, S.sug.min.y + ImGui::GetWindowSize().y);
    ImGui::EndPopup();
  } else {
    S.sug.open = false;  // closed (Esc, a click outside)
  }
  ImGui::PopStyleColor();
}

void drawWindows(App& a) {
  drawSuggest(a);
  drawTyping(a);
  drawPopover(a);
  drawKeyEditor(a);
}

// ------------------------------------------------------------------ menus

void rulerItems(App& a, Tick at) {
  if (ImGui::MenuItem(i18n::tr("Add chords here..."))) openTyping(a, at);
  if (ImGui::MenuItem(i18n::tr("Set key here..."))) openKeyEditor(a, at);
}

// K-102 (2d): the chords of the selected clips into the lane, one undo step. Pattern clips: their notes
// (every channel, where the clip plays them); audio clips: the chroma reader over their sound, mapped
// onto the song by the clip's place and playback speed at the song's tempo (marked as guesses: the
// lane's chords from audio want a look). Returns the chords written.
int readFromSelection(App& a) {
  const Song& s = a.doc.song();
  std::vector<hm::ReadNote> notes;
  Tick from = -1, to = -1;
  std::vector<std::pair<const Clip*, SamplePtr>> audio;
  for (ObjectId id : a.playlist.selected) {
    const Clip* c = s.clip(id);
    if (!c) continue;
    const Tick len = c->length > 0 ? c->length : 0;
    if (c->kind == ClipKind::Pattern) {
      const Pattern* p = s.pattern(c->pattern);
      if (!p) continue;
      const Tick plen = std::max<Tick>(1, s.patternLength(*p));
      const Tick end = c->start + (len > 0 ? len : plen);
      for (const auto& [cid, ns] : p->notes) {
        (void)cid;
        // a looping clip plays the pattern again: each pass
        for (Tick pass = c->start - c->offset; pass < end; pass += plen)
          for (const Note& n : ns) {
            const Tick a0 = std::max(c->start, pass + n.start), a1 = std::min(end, pass + n.start + n.length);
            if (a1 > a0 && !n.muted) notes.push_back({a0, a1 - a0, n.pitch, n.velocity});
          }
      }
      from = from < 0 ? c->start : std::min(from, c->start);
      to = std::max(to, end);
    } else if (c->kind == ClipKind::Audio) {
      const Channel* ch = s.channel(c->source);
      if (!ch || ch->plugin.data.empty()) continue;
      SamplePtr smp = sampleCache().get(ch->plugin.data);
      if (!smp || smp->frames() == 0) continue;
      audio.push_back({c, smp});
      from = from < 0 ? c->start : std::min(from, c->start);
      // (no length of its own: the rest of its sound at its speed)
      const double rest = std::max(0.0, (c->audioEnd > 0 ? c->audioEnd : smp->seconds()) - c->audioStart) / std::max(1e-3, clipPlaybackSpeed(*ch, *c));
      to = std::max(to, c->start + (len > 0 ? len : static_cast<Tick>(rest * s.tempo / 60.0 * s.ppq)));
    }
  }
  if (from < 0 || to <= from) {
    a.notify(i18n::tr("Select pattern or audio clips to read their chords"), true);
    return 0;
  }
  hm::ReadOptions o;
  o.ppq = s.ppq;
  o.window = std::max<Tick>(1, s.beatTicks());
  o.minLength = o.window;
  const ops::KeyAt k = ops::keyAt(s, from);
  if (k.found()) o.keyRoot = k.root, o.keyScale = std::max(1, k.scale);
  std::vector<hm::ChordReading> got = notes.empty() ? std::vector<hm::ChordReading>{} : hm::readNotes(notes, from, to, o);
  if (notes.empty()) {
    o.window = std::max<Tick>(1, s.barTicks() / 2);
    o.minLength = o.window;
    const double tps = s.tempo / 60.0 * s.ppq;
    for (const auto& [c, smp] : audio) {
      const Channel* ch = s.channel(c->source);
      const double speed = ch ? std::max(1e-3, clipPlaybackSpeed(*ch, *c)) : 1.0;
      std::vector<float> mono(smp->left.begin(), smp->left.end());
      if (!smp->mono())
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (mono[i] + smp->right[i]);
      const hm::Chroma cr = hm::chromaOf(mono.data(), static_cast<int64_t>(mono.size()), smp->sampleRate);
      const double sr = smp->sampleRate, a0 = c->audioStart;
      const Tick cs = c->start;
      auto tickOf = [&](double sample) { return static_cast<double>(cs) + (sample / sr - a0) / speed * tps; };
      auto r = hm::readChroma(cr, tickOf, c->start, to, o);
      got.insert(got.end(), r.begin(), r.end());
    }
  }
  if (got.empty()) {
    a.notify(i18n::tr("No chords found in the selection"), true);
    return 0;
  }
  a.doc.editHarmony("read chords", [&](Harmony& h, Song& ids) {
    for (const hm::ChordReading& r : got) hm::placeChord(h, ids, r.start, r.length, r.spell);
  });
  char b[96];
  std::snprintf(b, sizeof b, "%s", i18n::pluralf(static_cast<long>(got.size()), "%zu chord read into the chord lane%s", "%zu chords read into the chord lane%s", got.size(), notes.empty() ? i18n::tr(" (from audio: check them)") : "").c_str());
  a.notify(b);
  return static_cast<int>(got.size());
}

bool chordTonesAt(const Song& s, Tick songTick, bool tones[12]) {
  const HarmonyChord* c = hm::chordAt(s.harmony, songTick);
  if (!c) return false;
  const auto pcs = hm::pitchClasses(c->spell);
  for (size_t i = 0; i < 12; ++i) tones[i] = pcs[i];
  return true;
}

Tick patternAt(App& a, ObjectId pattern) {
  return ops::patternSongPosition(a.doc.song(), pattern, a.pianoFromClip, static_cast<Tick>(a.engine.position()));
}

Tick patternOrigin(App& a, ObjectId pattern) {
  return ops::patternOrigin(a.doc.song(), pattern, a.pianoFromClip, static_cast<Tick>(a.engine.position()));
}

void pianoItems(App& a) {
  const bool has = !a.doc.song().harmony.chords.empty();
  bool t = a.settings.getBool("piano.chordTones");
  if (ImGui::MenuItem(i18n::tr("Show chord tones"), nullptr, &t, has)) a.settings.set("piano.chordTones", t);
  ui::Hint("Tint the rows of the tones of the song's chord over them (the chord lane)");
  bool sn = a.settings.getBool("piano.snapChordTones");
  if (ImGui::MenuItem(i18n::tr("Snap to chord tones"), nullptr, &sn, has)) a.settings.set("piano.snapChordTones", sn);
  ui::Hint("Drawn, moved and played notes land on the nearest tone of the chord over them");
  if (ImGui::MenuItem(i18n::tr("Melody..."), nullptr, false, a.doc.song().pattern(a.curPattern) && a.doc.song().channel(a.selChannel))) melodyui::open(a);
  ui::Hint("Write a melody over the song's chords: try ideas as ghost notes, Keep the one you like");
}

int snapToChordTone(const Song& s, Tick songTick, int pitch) {
  bool t[12];
  if (!chordTonesAt(s, songTick, t)) return pitch;
  for (int d = 0; d <= 6; ++d)
    for (int q : {pitch - d, pitch + d})
      if (q >= 0 && q <= 127 && t[q % 12]) return q;
  return pitch;
}

void contextMenu(App& a, Tick at) {
  if (const HarmonyChord* c = hm::chordAt(a.doc.song().harmony, at)) {
    const ObjectId id = c->id;
    if (std::find(S.sel.begin(), S.sel.end(), id) == S.sel.end()) S.sel = {id};
    chordMenuBody(a, id);
  } else {
    emptyMenuBody(a, at);
  }
}

void viewItems(App& a) {
  // one row in View (the menu fits a 900 px tall screen): the lane's show and fold choices in a submenu
  ImGui::Separator();
  if (!ImGui::BeginMenu(i18n::tr("Chord lane"))) return;
  bool shown = a.settings.getBool("view.chordLane") || a.doc.song().harmony.showsLane();
  if (ImGui::MenuItem(i18n::tr("Show the chord lane"), nullptr, &shown, !a.doc.song().harmony.showsLane())) a.settings.set("view.chordLane", shown);
  ui::Hint("The song's chords under the ruler (always shown once the song has a chord)");
  bool nx = a.settings.getBool("view.nextChord");
  if (ImGui::MenuItem(i18n::tr("Show next chord"), nullptr, &nx)) a.settings.set("view.nextChord", nx);
  ui::Hint("While the song plays, outline the next chord in its last beat (and its tones on the piano keyboard)");
  bool f = folded(a);
  if (ImGui::MenuItem(i18n::tr("Fold the chord lane"), nullptr, &f, laneHeight(a, a.doc.song()) > 0)) a.settings.set("view.chordLaneFolded", f);
  ImGui::EndMenu();
}

void keyMarkerItems(App& a, Tick at) {
  const Song& s = a.doc.song();
  if (ImGui::MenuItem(i18n::tr("Set key here..."))) openKeyEditor(a, at);
  int markers = 0;
  for (const Marker& m : s.markers)
    if (m.isKey()) ++markers;
  if (markers > 0 && ImGui::MenuItem(i18n::tr("Move key markers to the key track"))) {
    a.doc.beginGroup("move key markers to the key track");
    std::vector<std::pair<Tick, std::pair<int, int>>> moved;
    for (const Marker& m : s.markers) {
      if (m.isKey()) moved.push_back({m.pos, {m.keyRoot, std::max(1, m.keyScale)}});
    }
    a.doc.editHarmony("move key markers to the key track", [&](Harmony& h, Song& ids) {
      for (const auto& [pos, rs] : moved) hm::setKey(h, ids, pos, rs.first, rs.second);
    });
    a.doc.editSong("move key markers to the key track", [](Song& x) {
      x.markers.erase(std::remove_if(x.markers.begin(), x.markers.end(), [](const Marker& m) { return m.isKey() && m.name.empty(); }), x.markers.end());
      for (Marker& m : x.markers)
        if (m.isKey()) m.keyRoot = -1, m.keyScale = 0;
    });
    a.doc.endGroup();
    a.notify(i18n::tr("The key markers are now the song's key track"));
  }
}

void exportItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Chord track as MIDI file..."), nullptr, false, a.doc.song().harmony.showsLane())) exportui::exportMidiDialog(a, 3);
}

// ------------------------------------------------------------------ dev

std::string devReport(App& a) {
  const Song& s = a.doc.song();
  char buf[256];
  std::string r;
  std::snprintf(buf, sizeof buf, "harmony: chords %zu keys %zu undo %zu lane %d folded %d focus %d sel %zu popover %d typing %d keyeditor %d\n",
                s.harmony.chords.size(), s.harmony.keys.size(), a.doc.history().position(), S.laneDrawn ? 1 : 0, folded(a) ? 1 : 0,
                S.focus ? 1 : 0, S.sel.size(), S.pop.open ? 1 : 0, S.typing.open ? 1 : 0, S.key.open ? 1 : 0);
  r += buf;
  {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    std::snprintf(buf, sizeof buf, "  pointer %.1f %.1f closed-by \"%s\" over \"%s\"\n", ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y, S.why,
                  g.HoveredWindow ? g.HoveredWindow->Name : "");
    r += buf;
  }
  if (ImGui::GetFrameCount() - gDevTrk.frame <= 2) {
    std::snprintf(buf, sizeof buf, "  trackercol 1 chords %d width %.1f cut %d head \"%s\"\n", gDevTrk.chords, gDevTrk.x1 - gDevTrk.x0, gDevTrk.cut,
                  gDevTrk.head.c_str());
    r += buf;
    if (ImGui::GetFrameCount() - gDevTrk.nextFrame <= 2) {  // K-477 H6
      std::snprintf(buf, sizeof buf, "  trackernext %d\n", gDevTrk.nextRow);
      r += buf;
    }
  }
  if (ImGui::GetFrameCount() - gDevTrk.keyFrame <= 2)
    for (const std::string& k : gDevTrk.keys) r += "  orderkey " + k + "\n";
  if (S.laneDrawn) {
    std::snprintf(buf, sizeof buf, "  lane %.1f %.1f %.1f %.1f\n", S.laneMin.x, S.laneMin.y, S.laneMax.x, S.laneMax.y);
    r += buf;
  }
  if (S.pop.open) {
    std::snprintf(buf, sizeof buf, "  popover %.1f %.1f %.1f %.1f\n", S.pop.min.x, S.pop.min.y, S.pop.max.x, S.pop.max.y);
    r += buf;
  }
  if (S.sug.plusShown) {  // K-477 H6
    std::snprintf(buf, sizeof buf, "  plus %.1f %.1f %.1f %.1f\n", S.sug.plusMin.x, S.sug.plusMin.y, S.sug.plusMax.x, S.sug.plusMax.y);
    r += buf;
  }
  if (S.sug.open) {
    std::snprintf(buf, sizeof buf, "  suggest %.1f %.1f %.1f %.1f", S.sug.min.x, S.sug.min.y, S.sug.max.x, S.sug.max.y);
    r += buf;
    for (size_t i = 0; i < S.sug.list.size(); ++i) r += std::string(" | ") + hm::format(S.sug.list[i].spell) + ": " + S.sug.list[i].line;
    r += "\n";
  }
  int i = 0;
  for (const HarmonyChord& c : s.harmony.chords) {
    const PillRect* pr = nullptr;
    for (const PillRect& p : S.pills)
      if (p.id == c.id) pr = &p;
    std::snprintf(buf, sizeof buf, "  chord %d %s start %lld len %lld sel %d", i++, c.symbol().c_str(), static_cast<long long>(c.start),
                  static_cast<long long>(c.length), has(S.sel, c.id) ? 1 : 0);
    r += buf;
    if (pr) {
      std::snprintf(buf, sizeof buf, " at %.1f %.1f %.1f %.1f %s", pr->min.x, pr->min.y, pr->max.x, pr->max.y, pr->state.c_str());
      r += buf;
    }
    r += "\n";
  }
  for (const HarmonyKey& k : s.harmony.keys) {
    std::snprintf(buf, sizeof buf, "  key %s pos %lld\n", hm::keyName(k).c_str(), static_cast<long long>(k.pos));
    r += buf;
  }
  S.laneDrawn = false;
  return r;
}

void devTrackerNext(int row) {
  gDevTrk.nextRow = row;
  gDevTrk.nextFrame = ImGui::GetFrameCount();
}

void devTrackerColumn(float x0, float x1, float body0, float rowH, int firstRow, int chords, int cut, const std::string& head) {
  gDevTrk.frame = ImGui::GetFrameCount();
  gDevTrk.x0 = x0, gDevTrk.x1 = x1, gDevTrk.body0 = body0, gDevTrk.rowH = rowH, gDevTrk.firstRow = firstRow, gDevTrk.chords = chords;
  gDevTrk.cut = cut;
  gDevTrk.head = head;
}

void devOrderKey(const std::string& key) {
  if (gDevTrk.keyFrame != ImGui::GetFrameCount()) gDevTrk.keys.clear();
  gDevTrk.keyFrame = ImGui::GetFrameCount();
  gDevTrk.keys.push_back(key);
}

bool trackerChordPoint(int row, ImVec2& out) {
  if (ImGui::GetFrameCount() - gDevTrk.frame > 2) return false;
  out = ImVec2(std::round((gDevTrk.x0 + gDevTrk.x1) * 0.5f), std::round(gDevTrk.body0 + (static_cast<float>(row - gDevTrk.firstRow) + 0.5f) * gDevTrk.rowH));
  return true;
}

bool plusCentre(ImVec2& out) {  // K-477 H6 (dev)
  if (!S.sug.plusShown) return false;
  out = ImVec2((S.sug.plusMin.x + S.sug.plusMax.x) * 0.5f, (S.sug.plusMin.y + S.sug.plusMax.y) * 0.5f);
  return true;
}
bool suggestRowCentre(int i, ImVec2& out) {  // K-477 H6 (dev): option i (1-based)
  if (!S.sug.open || i < 1 || i > static_cast<int>(S.sug.list.size()) || i > 3) return false;
  out = ImVec2((S.sug.rowMin[i - 1].x + S.sug.rowMax[i - 1].x) * 0.5f, (S.sug.rowMin[i - 1].y + S.sug.rowMax[i - 1].y) * 0.5f);
  return true;
}

bool popRootCentre(int pc, ImVec2& out) {
  if (pc < 0 || pc > 11 || !S.pop.open || ImGui::GetFrameCount() - S.rootFrame > 2) return false;
  out = ImVec2((S.rootBtn[pc][0].x + S.rootBtn[pc][1].x) * 0.5f, (S.rootBtn[pc][0].y + S.rootBtn[pc][1].y) * 0.5f);
  return true;
}

bool pillCentre(int index, ImVec2& out, ImVec2* size) {
  for (const PillRect& p : S.pills)
    if (p.index == index) {
      out = ImVec2((p.min.x + p.max.x) * 0.5f, (p.min.y + p.max.y) * 0.5f);
      if (size) *size = ImVec2(p.max.x - p.min.x, p.max.y - p.min.y);
      return true;
    }
  return false;
}

bool lanePoint(double tick, ImVec2& out) {
  if (S.laneMax.x <= S.laneMin.x) return false;
  out = ImVec2(std::round(S.originX + static_cast<float>(tick) * S.pxPerTick) + 0.5f, std::round((S.laneMin.y + S.laneMax.y) * 0.5f));
  return out.x >= S.laneMin.x && out.x < S.laneMax.x;
}

bool laneRect(ImVec2& p0, ImVec2& p1) {
  p0 = S.laneMin;
  p1 = S.laneMax;
  return S.laneMax.x > S.laneMin.x;
}

}  // namespace gl::harmonyui
