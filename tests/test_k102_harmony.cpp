// Gridline — K-102: the song's harmony (core/Harmony.h) and chord symbols (core/ChordSymbol.h).
//  1. Chord symbols: the usual spellings parse to the right notes; every spelling formats and parses
//     back to itself (exhaustive over qualities and alterations, random over the rest); fuzzed text
//     never breaks the parser and whatever parses formats stably; wrong symbols are refused.
//  2. The chord tool's qualities all read as symbols with the same notes; progressions go into the
//     lane and come back.
//  3. The model: placing, trimming, splitting, typing chords; overlaps resolved; key changes.
//  4. The project file: no "harmony" key while empty (old projects save byte-identical), a full round
//     trip, old / short / newer-version objects, ids kept above the song's next id.
//  5. Undo / redo as one step, merged drags; the piano roll's key follows the key track.
//  6. MIDI export of the chord track (notes, symbols, keys) through the file writer and reader.
//  7. Collaboration: chords travel; concurrent edits of different chords and of different fields of
//     the same chord both survive; the same field converges; undo undoes only your own edit.
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/ChordTools.h"
#include "core/Document.h"
#include "core/Harmony.h"
#include "core/Json.h"
#include "core/MidiFile.h"
#include "core/Project.h"
#include "core/SongTools.h"

using namespace gl;
using namespace gl::harmony;
using namespace sim;

namespace {

std::set<int> pcsOf(const std::string& sym) {
  ChordSpell s;
  std::set<int> out;
  if (!parse(sym, s)) return {-1};
  const auto p = pitchClasses(s);
  for (int i = 0; i < 12; ++i)
    if (p[static_cast<size_t>(i)]) out.insert(i);
  return out;
}

std::string canon(const std::string& sym) {
  ChordSpell s;
  return parse(sym, s) ? format(s) : std::string("<refused>");
}

// ------------------------------------------------------------ 1. symbols ----
void testSymbols() {
  struct Case {
    const char* in;
    const char* canonical;
    std::set<int> pcs;
  };
  const std::vector<Case> cases = {
      {"C", "C", {0, 4, 7}},
      {"Cm7", "Cm7", {0, 3, 7, 10}},
      {"F#maj9/A", "F#maj9/A", {6, 10, 1, 5, 8, 9}},
      {"Bb7(b9)", "Bb7(b9)", {10, 2, 5, 8, 11}},
      {"Bb7b9", "Bb7(b9)", {10, 2, 5, 8, 11}},
      {"Gsus4", "Gsus4", {7, 0, 2}},
      {"Gsus", "Gsus4", {7, 0, 2}},
      {"Dsus2", "Dsus2", {2, 4, 9}},
      {"C7sus4", "C7sus4", {0, 5, 7, 10}},
      {"Cadd9", "Cadd9", {0, 4, 7, 2}},
      {"Cmadd9", "Cmadd9", {0, 3, 7, 2}},
      {"Cdim", "Cdim", {0, 3, 6}},
      {"C°", "Cdim", {0, 3, 6}},
      {"Co7", "Cdim7", {0, 3, 6, 9}},
      {"Cdim7", "Cdim7", {0, 3, 6, 9}},
      {"Caug", "Caug", {0, 4, 8}},
      {"C+", "Caug", {0, 4, 8}},
      {"C+7", "Caug7", {0, 4, 8, 10}},
      {"C7#5", "Caug7", {0, 4, 8, 10}},
      {"Cm7b5", "Cm7b5", {0, 3, 6, 10}},
      {"Cø", "Cm7b5", {0, 3, 6, 10}},
      {"Cø7", "Cm7b5", {0, 3, 6, 10}},
      {"C-7", "Cm7", {0, 3, 7, 10}},
      {"Cmin7", "Cm7", {0, 3, 7, 10}},
      {"Cmi7", "Cm7", {0, 3, 7, 10}},
      {"CM7", "Cmaj7", {0, 4, 7, 11}},
      {"CΔ", "Cmaj7", {0, 4, 7, 11}},
      {"CΔ7", "Cmaj7", {0, 4, 7, 11}},
      {"Cma7", "Cmaj7", {0, 4, 7, 11}},
      {"CMaj7", "Cmaj7", {0, 4, 7, 11}},
      {"CM", "C", {0, 4, 7}},
      {"Cmaj", "C", {0, 4, 7}},
      {"Cm(maj7)", "CmMaj7", {0, 3, 7, 11}},
      {"CmMaj7", "CmMaj7", {0, 3, 7, 11}},
      {"CmM7", "CmMaj7", {0, 3, 7, 11}},
      {"C6", "C6", {0, 4, 7, 9}},
      {"Cm6", "Cm6", {0, 3, 7, 9}},
      {"C6/9", "C69", {0, 4, 7, 9, 2}},
      {"C69", "C69", {0, 4, 7, 9, 2}},
      {"C9", "C9", {0, 4, 7, 10, 2}},
      {"C11", "C11", {0, 4, 7, 10, 2, 5}},
      {"C13", "C13", {0, 4, 7, 10, 2, 9}},
      {"Cm11", "Cm11", {0, 3, 7, 10, 2, 5}},
      {"Cmaj13", "Cmaj13", {0, 4, 7, 11, 2, 9}},
      {"C7(b9,#11)", "C7(b9,#11)", {0, 4, 7, 10, 1, 6}},
      {"C7(#9)", "C7(#9)", {0, 4, 7, 10, 3}},
      {"E7#9", "E7(#9)", {4, 8, 11, 2, 7}},
      {"C9(#11)", "C9(#11)", {0, 4, 7, 10, 2, 6}},
      {"C11(#11)", "C9(#11)", {0, 4, 7, 10, 2, 6}},
      {"C13b9", "C13(b9)", {0, 4, 7, 10, 1, 9}},
      {"C7alt", "C7alt", {0, 4, 6, 8, 10, 1, 3}},
      {"C7(b5,#5,b9,#9)", "C7alt", {0, 4, 6, 8, 10, 1, 3}},
      {"C5", "C5", {0, 7}},
      {"C7no3", "C7no3", {0, 7, 10}},
      {"C(omit5)", "Cno5", {0, 4}},
      {"Cmaj7#11", "Cmaj7(#11)", {0, 4, 7, 11, 6}},
      {"Cmaj7+5", "Caugmaj7", {}},  // placeholder (checked below)
      {"C/E", "C/E", {0, 4, 7}},
      {"C/Bb", "C/Bb", {0, 4, 7, 10}},
      {"Am/G", "Am/G", {9, 0, 4, 7}},
      {"G7/B", "G7/B", {7, 11, 2, 5}},
      {"Eb", "Eb", {3, 7, 10}},
      {"E♭maj7", "Ebmaj7", {3, 7, 10, 2}},
      {"F♯m", "F#m", {6, 9, 1}},
      {"Db/Ab", "Db/Ab", {1, 5, 8}},
      {"C/C", "C", {0, 4, 7}},
      {"  Dm7  ", "Dm7", {2, 5, 9, 0}},
      {"am", "Am", {9, 0, 4}},
      {"C(9)", "Cadd9", {0, 4, 7, 2}},
      {"C2", "<refused>", {-1}},
      {"Csus24", "Csus2add4", {0, 2, 5, 7}},
      {"Cm9b5", "Cm9b5", {0, 3, 6, 10, 2}},
      {"Cdim(maj7)", "CdimMaj7", {0, 3, 6, 11}},
      {"Caug(maj7)", "CaugMaj7", {0, 4, 8, 11}},
      {"C7(b13)", "C7(b13)", {0, 4, 7, 10, 8}},
      {"Cm7(b5,#5)", "Cm7(b5,#5)", {0, 3, 6, 8, 10}},
  };
  int good = 0, bad = 0;
  for (const auto& c : cases) {
    if (std::string(c.in) == "Cmaj7+5") continue;
    const std::string got = canon(c.in);
    const bool okText = got == c.canonical;
    const bool okPcs = pcsOf(c.in) == c.pcs;
    if (okText && okPcs) {
      ++good;
    } else {
      ++bad;
      std::printf("# %s -> %s (want %s)%s\n", c.in, got.c_str(), c.canonical, okPcs ? "" : " notes differ");
    }
  }
  expect(bad == 0 && good > 60, "symbols: lead-sheet spellings read to the right notes and their canonical text");
  expect(canon("Cmaj7+5") == "CaugMaj7" && canon("Cmaj7#5") == "CaugMaj7", "symbols: maj7#5 is the augmented major seventh");

  // Wrong symbols are refused.
  int accepted = 0;
  for (const char* w : {"", "H", "H7", "C8", "Cm5", "X7", "C/", "C/H", "Cmsus4", "C7(#13)", "C7(b11)", "Cadd3", "C7no7", "C 7 9 x", "7",
                        "Cmaj7)(", "C123", "C/E/G", "Cno", "Cadd", "C#13#13x"}) {
    ChordSpell s;
    if (parse(w, s)) {
      ++accepted;
      std::printf("# accepted wrong symbol '%s' as %s\n", w, format(s).c_str());
    }
  }
  expect(accepted == 0, "symbols: wrong symbols are refused");

  // Round trip, exhaustive over the quality and alterations (root C, D flat spelling for flats).
  int checked = 0, broken = 0;
  for (int tr = 0; tr < static_cast<int>(Triad::Count); ++tr)
    for (int sv = 0; sv < static_cast<int>(Seventh::Count); ++sv)
      for (int top : {0, 9, 11, 13})
        for (int alt = 0; alt < 64; ++alt)
          for (int om = 0; om < 4; ++om) {
            ChordSpell s;
            s.root = 1;
            s.flat = true;
            s.triad = static_cast<Triad>(tr);
            s.seventh = static_cast<Seventh>(sv);
            s.top = top;
            s.alter = static_cast<uint16_t>(alt);
            s.omit = static_cast<uint8_t>(om);
            const ChordSpell n = normalized(s);
            ChordSpell back;
            ++checked;
            if (!parse(format(n), back) || back != n || normalized(n) != n) {
              if (++broken < 8) std::printf("# round trip broke: %s\n", format(n).c_str());
            }
          }
  std::printf("# %d spellings checked exhaustively\n", checked);
  expect(broken == 0, "symbols: every quality x alteration x omission formats and parses back to itself");

  // Round trip, random over everything (roots, spellings, added notes, bass).
  std::mt19937 rng(102);
  broken = 0;
  std::set<std::string> distinct;
  for (int i = 0; i < 200000; ++i) {
    ChordSpell s;
    s.root = static_cast<int>(rng() % 12);
    s.flat = (rng() & 1) != 0;
    s.triad = static_cast<Triad>(rng() % static_cast<unsigned>(Triad::Count));
    s.seventh = static_cast<Seventh>(rng() % static_cast<unsigned>(Seventh::Count));
    s.top = std::vector<int>{0, 9, 11, 13}[rng() % 4];
    s.alter = static_cast<uint16_t>(rng() % 64);
    s.add = static_cast<uint16_t>(rng() % 32);
    s.omit = static_cast<uint8_t>(rng() % 4);
    s.bass = static_cast<int>(rng() % 13) - 1;
    const ChordSpell n = normalized(s);
    const std::string text = format(n);
    distinct.insert(text);
    ChordSpell back;
    if (!parse(text, back) || back != n || format(back) != text) {
      if (++broken < 8) std::printf("# random round trip broke: %s\n", text.c_str());
    }
    // tones() is consistent with pitchClasses() and starts at the root
    const auto t = tones(n);
    if (t.empty() || t[0] != 0) ++broken;
  }
  std::printf("# %zu distinct symbols in the random round trip\n", distinct.size());
  expect(broken == 0 && distinct.size() > 20000, "symbols: 200,000 random spellings (bass, added notes, flats) round trip");

  // Stored parts (quality text + tokens) rebuild the same spelling.
  broken = 0;
  for (const auto& text : distinct) {
    ChordSpell s, back;
    if (!parse(text, s)) continue;
    if (!fromParts(s.root, qualityText(s), extensionTokens(s), s.bass, s.flat, back) || back != s) {
      if (++broken < 8) std::printf("# parts broke: %s (q '%s')\n", text.c_str(), qualityText(s).c_str());
    }
  }
  expect(broken == 0, "symbols: the stored parts (root, quality, extensions, bass) rebuild every spelling");

  // Fuzz: token soup and raw bytes never break the parser; what parses formats stably.
  const std::vector<std::string> toks = {"C", "D", "Bb", "F#", "e", "m", "M", "maj", "min", "-", "+", "dim", "aug", "°", "ø", "Δ", "o", "sus",
                                         "sus2", "sus4", "add", "add9", "no", "omit", "alt", "5", "6", "7", "9", "11", "13", "69", "b", "#",
                                         "♭", "♯", "(", ")", ",", " ", "/", "/9", "/E", "/Ab", "2", "4", "3", "x", "\xE2", "\xFF", "maj7", "M7"};
  int fuzzParsed = 0, unstable = 0;
  for (int i = 0; i < 300000; ++i) {
    std::string t;
    const int n = 1 + static_cast<int>(rng() % 7);
    if (i % 5 == 4) {
      for (int k = 0; k < n * 2; ++k) t += static_cast<char>(rng() % 256);
    } else {
      for (int k = 0; k < n; ++k) t += toks[rng() % toks.size()];
    }
    ChordSpell s;
    if (!parse(t, s)) continue;
    ++fuzzParsed;
    const std::string f = format(s);
    ChordSpell again;
    if (!parse(f, again) || again != s || format(again) != f || s != normalized(s)) {
      if (++unstable < 8) std::printf("# unstable: '%s' -> %s\n", t.c_str(), f.c_str());
    }
  }
  std::printf("# fuzz: %d of 300000 inputs parsed\n", fuzzParsed);
  expect(unstable == 0 && fuzzParsed > 1000, "symbols: fuzzed text never breaks the parser; what parses formats stably");
}

// ------------------------------------------------------- 2. chord tool ----
void testChordTool() {
  const auto& qs = chord::qualities();
  int bad = 0;
  for (size_t i = 0; i < qs.size(); ++i) {
    if (std::string(qs[i].symbol) == "(8va)") continue;
    std::set<int> want;
    for (int st : qs[i].steps) want.insert(st % 12);
    if (pcsOf(std::string("C") + qs[i].symbol) != want) {
      ++bad;
      std::printf("# chord tool quality %s reads differently\n", qs[i].symbol);
    }
    chord::Chord c;
    c.root = 2;
    c.quality = static_cast<int>(i);
    const ChordSpell s = spellOf(c);
    if (chordOf(s).quality != static_cast<int>(i) && chord::qualityOfClasses(std::vector<int>(want.begin(), want.end())) == static_cast<int>(i)) {
      ++bad;
      std::printf("# chord tool quality %s does not come back\n", qs[i].symbol);
    }
  }
  expect(bad == 0, "chord tool: every quality reads as a symbol with the same notes and comes back");
  chord::Chord slash;
  slash.root = 0;
  slash.quality = chord::findQuality("m7");
  slash.fixedBass = 10;
  expect(format(spellOf(slash, 5, 1)) == "Cm7/Bb", "chord tool: a fixed bass is the slash bass, flats in F major");

  const chord::ChordProgression p = chord::generate(9, 2, 6, 384, 0.5, 7);
  Song ids = makeEmptySong();
  Harmony h;
  const auto placed = placeProgression(h, ids, p, 1536);
  expect(placed.size() == p.chords.size() && h.chords.size() == p.chords.size(), "chord tool: a progression goes into the lane");
  const chord::ChordProgression back = progressionOf(h, 0, 1 << 30, 9, 2);
  bool same = back.chords.size() == p.chords.size();
  for (size_t i = 0; same && i < p.chords.size(); ++i)
    same = back.chords[i].root == p.chords[i].root && back.chords[i].quality == p.chords[i].quality && back.chords[i].length == chord::chordLength(p, i);
  expect(same, "chord tool: the lane's chords come back as the same progression");
  expect(h.chords.front().start == 1536, "chord tool: placed where asked");
}

// ------------------------------------------------------------ 3. model ----
ChordSpell sp(const char* t) {
  ChordSpell s;
  parse(t, s);
  return s;
}

void testModel() {
  Song ids = makeEmptySong();
  Harmony h;
  const ObjectId a = placeChord(h, ids, 0, 1536, sp("C"));
  const ObjectId b = placeChord(h, ids, 1536, 1536, sp("Am"));
  expect(a != kNoId && b != kNoId && a != b && h.chords.size() == 2, "model: chords placed with their own ids");
  expect(chordAt(h, 0)->id == a && chordAt(h, 1535)->id == a && chordAt(h, 1536)->id == b && !chordAt(h, 3072), "model: chordAt");
  // A chord placed inside another splits it.
  const ObjectId c = placeChord(h, ids, 384, 384, sp("F"));
  expect(h.chords.size() == 4 && chordAt(h, 0)->id == a && chordAt(h, 400)->id == c && chordAt(h, 800)->spell == sp("C") &&
             chordAt(h, 800)->id != a,
         "model: a chord placed inside another splits it (the rest gets an id of its own)");
  // Across a boundary: trims both.
  const ObjectId d = placeChord(h, ids, 1200, 600, sp("G7"));
  expect(chordAt(h, 1199)->spell == sp("C") && chordAt(h, 1200)->id == d && chordAt(h, 1799)->id == d && chordAt(h, 1800)->id == b &&
             chordAt(h, 1800)->start == 1800,
         "model: a chord across a boundary trims its neighbours");
  // Covering: removes.
  placeChord(h, ids, 0, 4000, sp("Dm"));
  expect(h.chords.size() == 1 && h.chords[0].spell == sp("Dm"), "model: a chord covering others replaces them");
  expect(moveChord(h, h.chords[0].id, 768, 768) && h.chords[0].start == 768 && !chordAt(h, 0), "model: moveChord");
  expect(setChordSpell(h, h.chords[0].id, sp("Dm7")) && h.chords[0].symbol() == "Dm7", "model: setChordSpell");
  expect(removeChord(h, h.chords[0].id) && h.chords.empty(), "model: removeChord");

  // Typing a progression.
  std::string badWord;
  expect(typeChords(h, ids, 0, 1536, "C - Am | F, G7 % Dm7", &badWord) && h.chords.size() == 6 && h.chords[4].symbol() == "G7" &&
             h.chords[5].symbol() == "Dm7" && h.chords[5].start == 5 * 1536,
         "model: typed chords fill the lane (dashes, bars, commas, % repeats)");
  Harmony before = h;
  expect(!typeChords(h, ids, 0, 1536, "C Xq F", &badWord) && badWord == "Xq" && h == before, "model: a wrong word changes nothing and is named");
  expect(typeChords(h, ids, 0, 1536, "C-7 Bb7(b9)") && h.chords[0].symbol() == "Cm7", "model: a dash inside a word is minor");

  // Overlapping data (two people placing chords at once): the later start wins.
  Harmony o;
  HarmonyChord x;
  x.id = 100;
  x.start = 0;
  x.length = 1000;
  x.spell = sp("C");
  HarmonyChord y = x;
  y.id = 101;
  y.start = 200;
  y.length = 300;
  y.spell = sp("F");
  o.chords = {x, y};
  normalize(o);
  const auto spans = resolvedChords(o);
  expect(spans.size() == 3 && spans[0].chord->id == 100 && spans[0].end == 200 && spans[1].chord->id == 101 && spans[2].start == 500 &&
             spans[2].chord->id == 100 && spans[2].end == 1000,
         "model: overlapping chords resolve (the later start wins, the earlier one sounds again after it)");

  // Keys.
  const ObjectId k1 = setKey(h, ids, 0, 9, 2);
  const ObjectId k2 = setKey(h, ids, 6144, 0, 1);
  expect(keyAt(h, 0)->id == k1 && keyAt(h, 6143)->id == k1 && keyAt(h, 6144)->id == k2 && keyName(*keyAt(h, 0)) == "A minor",
         "model: key changes");
  expect(setKey(h, ids, 0, 2, 5) == k1 && keyAt(h, 0)->root == 2 && h.keys.size() == 2, "model: a key at the same place is replaced");
  expect(removeKey(h, k2) && h.keys.size() == 1, "model: removeKey");
  expect(Harmony().empty() && !Harmony().showsLane() && h.showsLane(), "model: the lane shows only once a chord exists");
}

// ------------------------------------------------------- 4. project file ----
void testProjectFile() {
  Song s = makeEmptySong();
  const std::string plain = projectToText(s);
  expect(plain.find("harmony") == std::string::npos, "file: an empty harmony writes nothing (old projects save byte-identical)");
  Song re;
  std::string err;
  expect(loadProjectText(plain, "x.gridline", re, &err) && projectToText(re) == plain && re.harmony.empty(),
         "file: a project without harmony loads and saves byte-identical");

  typeChords(s.harmony, s, 0, s.barTicks(), "Cmaj7 Am7 Dm9 G7(b9) F#m7b5/C Bbsus4 Ebadd9 C/E");
  setKey(s.harmony, s, 0, 0, 1);
  setKey(s.harmony, s, 4 * s.barTicks(), 9, 2);
  const std::string text = projectToText(s);
  expect(text.find("\"harmony\"") != std::string::npos && text.find("\"G7(b9)\"") != std::string::npos, "file: chords are written");
  Song back;
  expect(loadProjectText(text, "x.gridline", back, &err) && back.harmony == s.harmony && projectToText(back) == text,
         "file: the harmony round trips exactly");
  expect(back.nextId > maxId(back.harmony), "file: the next id stays above the harmony's ids");

  // Old / short / newer objects.
  Json j;
  expect(jsonParse(text, j), "file: parses");
  Json& h = j.object["harmony"];
  h.object["v"] = Json::makeNumber(99);  // a newer version: its known parts still load
  h.object["future"] = Json::makeString("whatever");
  Json& c0 = h.object["chords"].array[0];
  c0.object["quality"] = Json::makeString("hyper7");  // a quality this version does not know: the symbol is used
  c0.object["symbol"] = Json::makeString("Cmaj7");
  Json& c1 = h.object["chords"].array[1];
  c1.object.erase("quality");  // short: no parts, no symbol -> dropped
  c1.object.erase("symbol");
  c1.object.erase("root");
  Json& c2 = h.object["chords"].array[2];
  c2.object["length"] = Json::makeNumber(-5);  // invalid length -> dropped
  Json dup = h.object["chords"].array[3];  // a duplicate id -> dropped
  h.object["chords"].array.push_back(dup);
  Song odd;
  expect(songFromJson(j, odd, &err), "file: a newer / damaged harmony object still loads the project");
  expect(odd.harmony.chords.size() == 6 && odd.harmony.chords[0].symbol() == "Cmaj7" && odd.harmony.keys.size() == 2,
         "file: unknown quality falls back to the symbol; bad and duplicate items are dropped");
  Json old;
  expect(jsonParse("{\"chords\":[{\"id\":5,\"start\":0,\"length\":96,\"symbol\":\"Am7\"}]}", old), "file: parses a minimal object");
  Harmony mini;
  fromJson(old, mini);
  expect(mini.chords.size() == 1 && mini.chords[0].symbol() == "Am7", "file: a minimal hand-written object (symbol only) loads");
  Harmony none;
  fromJson(Json(), none);
  expect(none.empty(), "file: no object, no harmony");
}

// ------------------------------------------------------- 5. undo, keys ----
void testUndoAndKeys() {
  Document d(makeEmptySong());
  const Song start = d.song();
  expect(d.editHarmony("Add chord", [](Harmony& h, Song& ids) { placeChord(h, ids, 0, 1536, sp("Am")); }), "undo: an edit is recorded");
  expect(d.song().harmony.chords.size() == 1 && d.history().position() == 1, "undo: the chord is in the song");
  expect(!d.editHarmony("Nothing", [](Harmony&, Song&) {}), "undo: an edit that changes nothing records nothing");
  d.undo();
  expect(d.song() == start && d.song().harmony.empty(), "undo: back to the song before, exactly");
  d.redo();
  expect(d.song().harmony.chords.size() == 1 && d.song().harmony.chords[0].symbol() == "Am", "undo: redo brings it back");
  const ObjectId id = d.song().harmony.chords[0].id;
  for (int i = 1; i <= 5; ++i)
    d.editHarmony("Move chord", [&](Harmony& h, Song&) { moveChord(h, id, i * 96, 1536); }, 0x102);
  expect(d.song().harmony.chords[0].start == 480, "undo: a drag moves the chord");
  d.undo();
  expect(d.song().harmony.chords.size() == 1 && d.song().harmony.chords[0].start == 0, "undo: a merged drag undoes as one step");

  // The key in effect follows the key track (and key markers; the track wins at the same place).
  Song s = makeEmptySong();
  ops::KeyAt k0 = ops::keyAt(s, 0);
  expect(!k0.found(), "keys: none stated");
  setKey(s.harmony, s, 0, 9, 2);
  ops::KeyAt k1 = ops::keyAt(s, 100);
  expect(k1.found() && k1.root == 9 && k1.scale == 2 && k1.marker < 0, "keys: the key track's key is in effect");
  Marker m;
  m.pos = 3072;
  m.keyRoot = 7;
  m.keyScale = 1;
  s.markers.push_back(m);
  expect(ops::keyAt(s, 4000).root == 7 && ops::keyAt(s, 4000).marker == 0, "keys: a later key marker takes over");
  setKey(s.harmony, s, 3072, 2, 1);
  expect(ops::keyAt(s, 4000).root == 2, "keys: at the same place the key track wins");
}

// ------------------------------------------------------------ 6. MIDI ----
void testMidi() {
  Song s = makeEmptySong();
  s.tempo = 100;
  const Tick bar = s.barTicks();
  typeChords(s.harmony, s, 0, bar, "C Am7 F/A G7(b9)");
  placeChord(s.harmony, s, 6 * bar, bar, sp("Dm"));  // after a gap
  setKey(s.harmony, s, 0, 0, 1);
  const MidiFileData d = chordTrackMidi(s);
  expect(d.tracks.size() == 1 && d.tracks[0].name == "Chords", "midi: one chord track");
  std::set<std::string> marks;
  for (const auto& m : d.markers) marks.insert(m.text);
  expect(marks.count("C") && marks.count("Am7") && marks.count("F/A") && marks.count("G7(b9)") && marks.count("Dm") && marks.count("Key: C major"),
         "midi: the symbols and the key are marker events");
  bool bassOk = false, chordOk = false;
  for (const auto& n : d.tracks[0].notes) {
    if (n.start == 2 * bar && n.pitch == 57 - 12 + 12) bassOk = true;  // F/A: bass A3 = 57
    if (n.start == 3 * bar && n.pitch == 67 + 13) chordOk = true;  // G7(b9): its flat ninth Ab5 = 80
  }
  expect(bassOk && chordOk, "midi: chord notes from octave 4, the slash bass an octave below");
  bool gap = true;
  for (const auto& n : d.tracks[0].notes)
    if (n.start < 6 * bar && n.start + n.length > 4 * bar) gap = false;
  expect(gap, "midi: the gap between chords stays silent");
  const std::vector<uint8_t> bytes = encodeMidi(d);
  MidiFileData back;
  std::string err;
  expect(parseMidi(bytes, back, &err) && back.tracks.size() == 1 && back.tracks[0].notes.size() == d.tracks[0].notes.size() &&
             back.markers.size() == d.markers.size() && std::abs(back.tempo - 100.0) < 1e-6,
         "midi: the file reads back (notes, markers, tempo)");
  expect(chordTrackMidi(makeEmptySong()).tracks.empty(), "midi: no chords, no track");
}

// ------------------------------------------------------------ 7. collab ----
struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  Pair(uint32_t seed, const std::string& name, const Song& start) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    a.id = crypto::Identity::generate();
    b.id = crypto::Identity::generate();
    a.doc.reset(start);
    a.folder = tmpDir(name + "_a");
    b.folder = tmpDir(name + "_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    settle();
  }
  void settle() { sim::settle(net, {&a, &b}, clock); }
  void step() { sim::run(net, {&a, &b}, clock, 0.1); }
  bool same() const { return a.doc.song().harmony == b.doc.song().harmony && songText(a) == songText(b); }
};

const HarmonyChord* chordById(const Song& s, ObjectId id) {
  for (const auto& c : s.harmony.chords)
    if (c.id == id) return &c;
  return nullptr;
}

void testCollab() {
  Pair p(102, "k102", makeEmptySong());
  p.a.doc.editHarmony("Type chords", [](Harmony& h, Song& ids) { typeChords(h, ids, 0, 1536, "C Am F G"); });
  p.settle();
  expect(p.b.doc.song().harmony.chords.size() == 4 && p.same(), "collab: typed chords reach the collaborator");
  const ObjectId c1 = p.a.doc.song().harmony.chords[1].id, c3 = p.a.doc.song().harmony.chords[3].id;

  // Different chords at once.
  p.net.disconnect(&p.a, &p.b);
  p.a.doc.editHarmony("Chord", [&](Harmony& h, Song&) { setChordSpell(h, c1, sp("Am7")); });
  p.b.doc.editHarmony("Chord", [&](Harmony& h, Song&) { setChordSpell(h, c3, sp("G7")); });
  p.step();
  p.net.connect(&p.a, &p.b);
  p.settle();
  expect(chordById(p.a.doc.song(), c1)->symbol() == "Am7" && chordById(p.b.doc.song(), c3)->symbol() == "G7" && p.same(),
         "collab: two people editing different chords at once: both kept");

  // Different fields of the same chord at once: last writer wins per field, both survive.
  p.net.disconnect(&p.a, &p.b);
  p.a.doc.editHarmony("Chord", [&](Harmony& h, Song&) { setChordSpell(h, c1, sp("Am9")); });
  p.b.doc.editHarmony("Chord", [&](Harmony& h, Song&) {
    for (auto& c : h.chords)
      if (c.id == c1) c.length = 768;
  });
  p.step();
  p.net.connect(&p.a, &p.b);
  p.settle();
  const HarmonyChord* m1 = chordById(p.b.doc.song(), c1);
  expect(m1 && m1->symbol() == "Am9" && m1->length == 768 && p.same(), "collab: the same chord, different fields at once: both survive");

  // The same field at once: one wins, both computers agree.
  p.net.disconnect(&p.a, &p.b);
  p.a.doc.editHarmony("Chord", [&](Harmony& h, Song&) { setChordSpell(h, c3, sp("G9")); });
  p.clock.ms += 5;
  p.b.doc.editHarmony("Chord", [&](Harmony& h, Song&) { setChordSpell(h, c3, sp("Gsus4")); });
  p.step();
  p.net.connect(&p.a, &p.b);
  p.settle();
  const std::string w = chordById(p.a.doc.song(), c3)->symbol();
  expect((w == "G9" || w == "Gsus4") && p.same(), "collab: the same field at once converges (last writer wins)");

  // Both add chords at once (ids never collide).
  p.net.disconnect(&p.a, &p.b);
  p.a.doc.editHarmony("Add", [](Harmony& h, Song& ids) { placeChord(h, ids, 8 * 1536, 1536, sp("Dm")); });
  p.b.doc.editHarmony("Add", [](Harmony& h, Song& ids) { placeChord(h, ids, 10 * 1536, 1536, sp("E7")); });
  p.b.doc.editHarmony("Key", [](Harmony& h, Song& ids) { setKey(h, ids, 0, 9, 2); });
  p.step();
  p.net.connect(&p.a, &p.b);
  p.settle();
  expect(p.a.doc.song().harmony.chords.size() == 6 && p.a.doc.song().harmony.keys.size() == 1 && p.same(),
         "collab: chords and a key added on both computers at once are all kept");

  // Undo undoes only your own edit.
  p.a.doc.editHarmony("Add", [](Harmony& h, Song& ids) { placeChord(h, ids, 12 * 1536, 1536, sp("Bb")); });
  p.settle();
  p.b.doc.editHarmony("Add", [](Harmony& h, Song& ids) { placeChord(h, ids, 13 * 1536, 1536, sp("Eb")); });
  p.settle();
  p.a.doc.undo();
  p.settle();
  bool hasBb = false, hasEb = false;
  for (const auto& c : p.b.doc.song().harmony.chords) {
    hasBb = hasBb || c.symbol() == "Bb";
    hasEb = hasEb || c.symbol() == "Eb";
  }
  expect(!hasBb && hasEb && p.same(), "collab: undo takes back only your own chord");

  // One person clears the lane while the other adds a chord.
  p.net.disconnect(&p.a, &p.b);
  p.a.doc.editHarmony("Clear", [](Harmony& h, Song&) { h.chords.clear(); h.keys.clear(); });
  p.clock.ms += 5;
  p.b.doc.editHarmony("Add", [](Harmony& h, Song& ids) { placeChord(h, ids, 20 * 1536, 1536, sp("C#m")); });
  p.step();
  p.net.connect(&p.a, &p.b);
  p.settle();
  bool kept = false;
  for (const auto& c : p.a.doc.song().harmony.chords) kept = kept || c.symbol() == "C#m";
  expect(p.same(), "collab: clearing the lane while the other adds a chord converges");
  std::printf("# clear vs add: the added chord %s\n", kept ? "survives" : "is cleared too");
}

}  // namespace

int main() {
  testSymbols();
  testChordTool();
  testModel();
  testProjectFile();
  testUndoAndKeys();
  testMidi();
  testCollab();
  return finish();
}
