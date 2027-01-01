// Gridline — K-560: MusicXML (core/MusicXml.h).
//  1. a song written out and read in again has the same notes, names, words, loudness, chords, keys, metres and tempo, also
//     as parts for transposing instruments and for drums;
//  2. the file itself: measures that are full, beams that begin and end, ties and tuplets in pairs;
//  3. what other programs write: pickup bars, voices, chords by their kind, octave clefs of a transposing part, held words;
//  4. what is left out is said; what cannot be read is refused with a reason;
//  5. a file cut short at any place, or with any of its letters changed, never crashes.
// With GRIDLINE_SHEET_OUT=<folder> the files are written there to be looked at.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include "Check.h"
#include "core/Meter.h"
#include "core/MusicXml.h"
#include "core/NoteSpelling.h"
#include "core/SmoothScore.h"
#include "core/SongTools.h"
#include "core/XmlDom.h"
#include "core/Zip.h"

using namespace gl;
using musicxml::Fault;
using musicxml::LeftOut;

namespace {
void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }
constexpr Tick kQ = 96, kBar = 384;

Song blank() {
  Song s;
  s.ppq = 96, s.tempo = 120;
  s.channels.clear(), s.patterns.clear(), s.playlist.clear();
  return s;
}
ObjectId channel(Song& s, const char* name, int written = 0, const char* plugin = "gl.synth") {
  Channel c;
  c.id = s.allocateId(), c.name = name, c.scoreWritten = written, c.plugin.type = plugin;
  s.channels.push_back(c);
  return c.id;
}
void pattern(Song& s, std::map<ObjectId, std::vector<Note>> notes, Tick length) {
  Pattern p;
  p.id = s.allocateId(), p.name = "P", p.notes = std::move(notes);
  s.patterns.push_back(p);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Pattern, c.pattern = p.id, c.start = 0, c.length = length;
  s.playlist.push_back(c);
}
void chord(Song& s, Tick start, Tick length, const char* name) {
  HarmonyChord c;
  c.id = s.allocateId(), c.start = start, c.length = length;
  expect(harmony::parse(name, c.spell), std::string("0: ") + name);
  s.harmony.chords.push_back(c);
}
void key(Song& s, Tick pos, int root, int scale) {
  HarmonyKey k;
  k.id = s.allocateId(), k.pos = pos, k.root = root, k.scale = scale;
  s.harmony.keys.push_back(k);
}
void meter(Song& s, Tick pos, int num, int den) {
  Marker m;
  m.id = s.allocateId(), m.pos = pos, m.timeSigNum = num, m.timeSigDen = den;
  s.markers.push_back(m);
}
Note N(Tick a, Tick len, int p, int v = 100, const char* word = "", bool goesOn = false, const char* as = "") {
  Note n(a, len, p, v);
  n.word.text = word, n.word.goesOn = goesOn, n.writtenAs = spelling::parse(as);
  return n;
}
using Row = std::tuple<Tick, int, Tick, int, std::string, bool, int>;
std::vector<Row> rows(const std::vector<Note>& notes) {
  std::vector<Row> out;
  for (const Note& n : notes) out.emplace_back(n.start, n.pitch, n.length, n.velocity, n.word.text, n.word.goesOn, n.writtenAs);
  std::sort(out.begin(), out.end());
  return out;
}
std::string outFile(const Song& s, const char* name, const sheet::Choice& c = {}) {
  const std::string f = musicxml::write(sheet::write(s, c), {"A & B <song>", "Somebody", "", true, true, true});
  if (const char* const dir = std::getenv("GRIDLINE_SHEET_OUT"); dir && *dir) std::ofstream(std::string(dir) + "/" + name + ".musicxml", std::ios::binary) << f;
  return f;
}
// Out, in, and into an empty song.
bool same(const Song& s, const char* name, musicxml::Piece* piece = nullptr, Song* made = nullptr) {
  musicxml::Piece p;
  const std::string f = outFile(s, name);
  if (musicxml::read(f, s.ppq, p) != Fault::None) return std::printf("# %s: not read\n", name), false;
  Song t = blank();
  const auto ids = musicxml::addToSong(t, p, "In");
  std::vector<std::vector<Row>> a, b;
  const Tick from = 0;
  for (const Channel& c : s.channels)
    if (auto r = rows(sheet::arrangedNotes(s, c.id, from)); !r.empty()) a.push_back(r);
  for (const Channel& c : t.channels)
    if (auto r = rows(sheet::arrangedNotes(t, c.id, from)); !r.empty()) b.push_back(r);
  bool ok = a == b && a.size() == ids.size();
  if (!ok) {
    std::printf("# %s: %zu and %zu channels\n", name, a.size(), b.size());
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
      for (size_t k = 0, said = 0; k < std::max(a[i].size(), b[i].size()) && said < 4; ++k) {
        const Row x = k < a[i].size() ? a[i][k] : Row{}, y = k < b[i].size() ? b[i][k] : Row{};
        if (x == y) continue;
        ++said;
        std::printf("#   %d: %d p%d l%d v%d \"%s\" %d %d / %d p%d l%d v%d \"%s\" %d %d\n", static_cast<int>(i), static_cast<int>(std::get<0>(x)), std::get<1>(x), static_cast<int>(std::get<2>(x)), std::get<3>(x), std::get<4>(x).c_str(),
                    std::get<5>(x) ? 1 : 0, std::get<6>(x), static_cast<int>(std::get<0>(y)), std::get<1>(y), static_cast<int>(std::get<2>(y)), std::get<3>(y), std::get<4>(y).c_str(), std::get<5>(y) ? 1 : 0, std::get<6>(y));
      }
  }
  if (piece) *piece = p;
  if (made) *made = t;
  return ok;
}

// ---- the file by itself ----
double num(const xml::Node& n, const char* child) {
  const auto* const c = n.child(child);
  return c ? std::atof(c->text.c_str()) : 0;
}
bool sound(const std::string& file) {
  xml::Node root;
  if (!xml::parse(file, root)) return false;
  bool ok = true;
  for (const auto* const part : root.all("part")) {
    double full = 0;
    std::map<std::string, int> beams;  // open ones, by voice and level
    std::map<std::string, int> tuplets;
    std::map<std::string, int> ties;
    for (const auto* const m : part->all("measure")) {
      if (const auto* const a = m->child("attributes"))
        if (const auto* const t = a->child("time")) full = num(*t, "beats") * 384 / num(*t, "beat-type");
      double at = 0, far = 0;
      for (const auto& n : m->children) {
        if (n.name == "backup") ok = ok && std::abs(at - full) < 0.5, at -= num(n, "duration");
        if (n.name == "forward") at += num(n, "duration");
        if (n.name != "note") continue;
        if (!n.child("chord")) at += num(n, "duration");
        far = std::max(far, at);
        const std::string voice = std::to_string(static_cast<int>(num(n, "voice")));
        for (const auto* const b : n.all("beam")) {
          int& open = beams[voice + "/" + b->get("number")];
          if (b->text == "begin") ok = ok && open == 0, open = 1;
          if (b->text == "continue") ok = ok && open == 1;
          if (b->text == "end") ok = ok && open == 1, open = 0;
        }
        for (const auto* const t : n.all("notations"))
          for (const auto* const u : t->all("tuplet")) {
            int& open = tuplets[voice];
            if (u->get("type") == "start") ok = ok && open == 0, open = 1;
            else ok = ok && open == 1, open = 0;
          }
        const auto* const p = n.child("pitch");
        const std::string name = p ? p->child("step")->text + p->child("octave")->text + std::to_string(static_cast<int>(num(*p, "alter"))) : std::string("-");
        for (const auto* const t : n.all("tie")) t->get("type") == "stop" ? --ties[name] : ++ties[name];
      }
      if (std::abs(far - full) > 0.5) ok = false, std::printf("# measure %s: %.0f of %.0f\n", m->get("number").c_str(), far, full);
      for (const auto& [k, open] : beams)
        if (open) ok = false, std::printf("# measure %s: beam %s open\n", m->get("number").c_str(), k.c_str());
    }
    for (const auto& [k, open] : tuplets) ok = ok && open == 0;
    for (const auto& [k, open] : ties)
      if (open) ok = false, std::printf("# tie %s: %d\n", k.c_str(), open);
  }
  return ok;
}

void testRound() {
  Song s = blank();
  s.tempo = 124.5;
  const ObjectId lead = channel(s, "Lead & <more>"), piano = channel(s, "Piano");
  key(s, 0, 7, 1), key(s, 4 * kBar, 4, 2);
  std::vector<Note> l, p;
  for (int b = 0; b < 8; ++b) {
    const Tick o = b * kBar;
    l.push_back(N(o, kQ, 67, 30 + b * 9, "riv", true)), l.push_back(N(o + kQ, 48, 69, 90, "er")), l.push_back(N(o + kQ + 48, 48, 71, 1, "-"));
    l.push_back(N(o + 2 * kQ, 32, 72, 127, "-")), l.push_back(N(o + 2 * kQ + 32, 32, 74)), l.push_back(N(o + 2 * kQ + 64, 32, 76)), l.push_back(N(o + 3 * kQ, kQ, b % 2 ? 73 : 70, 64, "x"));
    p.push_back(N(o, kBar, 43)), p.push_back(N(o, kQ * 2, 60)), p.push_back(N(o, kQ * 2, 64)), p.push_back(N(o + kQ * 2, kQ * 2, 61, 80, "", false, b % 3 ? "Db" : "")), p.push_back(N(o + kQ, kQ, 67));
  }
  p.push_back(N(6 * kBar + 3 * kQ, kBar + kQ, 36));  // tied over a bar line and more
  pattern(s, {{lead, l}, {piano, p}}, 8 * kBar);
  const char* const names[] = {"G", "Am7", "D7(b9)", "F#m7b5", "Bb/D", "Cmaj9", "Esus4", "E7(#9)", "C6/9", "G5", "Bdim7", "Eaug", "AmMaj7", "Dadd9", "Gm11", "C13"};
  for (int i = 0; i < 16; ++i) chord(s, i * kBar / 2, kBar / 2, names[i]);
  musicxml::Piece piece;
  Song t;
  expect(same(s, "round", &piece, &t), "1: the same notes, names, words and loudness");
  expect(piece.title == "A & B <song>" && piece.composer == "Somebody" && piece.parts.size() == 2 && piece.parts[0].name == "Lead & <more>", "1: titles and names, whatever letters are in them");
  bool chords = piece.chords.size() == 16;
  for (size_t i = 0; i < 16 && chords; ++i) {
    const auto want = harmony::normalized(s.harmony.chords[i].spell);
    if (!(piece.chords[i].spell == want) || piece.chords[i].start != s.harmony.chords[i].start || piece.chords[i].end != s.harmony.chords[i].end())
      chords = false, std::printf("# chord %s: %s\n", names[i], harmony::format(piece.chords[i].spell).c_str());
  }
  expect(chords, "1: the same chords");
  expect(t.harmony.keys.size() == 2 && t.harmony.keys[0].root == 7 && t.harmony.keys[1].root == 4 && t.harmony.keys[1].scale == 2 && t.harmony.keys[1].pos == 4 * kBar, "1: the same keys");
  expect(std::abs(t.tempo - 124.5) < 0.01, "1: the same tempo");
  expect(sound(outFile(s, "round")), "2: full measures; beams, ties and tuplets in pairs");
  expect(std::none_of(std::begin(piece.leftOut), std::end(piece.leftOut), [](bool x) { return x; }), "4: nothing is left out of Gridline's own files");

  {
    musicxml::Piece q;
    musicxml::About about;
    about.tempo = about.chords = about.words = false;
    expect(musicxml::read(musicxml::write(sheet::write(s, {}), about), 96, q) == Fault::None && q.bpm <= 0 && q.chords.empty() && q.parts[0].notes[0].word.text.empty() && q.notes() == piece.notes(), "1: without the tempo, chords and words when they are not wanted");
    sheet::Choice one;
    one.channel = lead, about.part = "Clarinet in B";
    expect(musicxml::read(musicxml::write(sheet::write(s, one), about), 96, q) == Fault::None && q.parts.size() == 1 && q.parts[0].name == "Clarinet in B", "1: one part, by its name on the page");
  }

  Song m = blank();  // metres
  const ObjectId a = channel(m, "A");
  std::vector<Note> n;
  meter(m, 2 * kBar, 3, 4), meter(m, 2 * kBar + 2 * 288, 6, 8), meter(m, 2 * kBar + 4 * 288, 4, 4);
  for (Tick x = 0; x < 2 * kBar + 4 * 288 + kBar; x += 48) n.push_back(N(x, 48, 60 + static_cast<int>(x / 48) % 14));
  pattern(m, {{a, n}}, 2 * kBar + 4 * 288 + kBar);
  Song u;
  expect(same(m, "metres", &piece, &u), "1: over changes of metre");
  const MeterMap map(u);
  expect(piece.meters.size() == 4 && map.segAt(2 * kBar).num == 3 && map.segAt(2 * kBar + 2 * 288).den == 8 && map.segAt(2 * kBar + 4 * 288).num == 4, "1: the metres where they were");
  expect(sound(outFile(m, "metres")), "2: full measures in every metre");
}

void testParts() {
  for (const int by : {2, 7, 9, 14, 21, 12, -12}) {
    Song s = blank();
    const ObjectId a = channel(s, "Part", by);
    key(s, 0, 5, 1);
    std::vector<Note> n;
    for (int i = 0; i < 16; ++i) n.push_back(N(i * kQ, kQ, 55 + i, 90, "", false, i == 6 ? "C#" : i == 8 ? "Eb" : ""));
    pattern(s, {{a, n}}, 4 * kBar);
    chord(s, 0, 2 * kBar, "Bb"), chord(s, 2 * kBar, 2 * kBar, "C7");
    musicxml::Piece p;
    Song t;
    sheet::Choice c;
    c.channel = a;
    const std::string f = outFile(s, ("part" + std::to_string(by)).c_str(), c);
    const bool read = musicxml::read(f, 96, p) == Fault::None;
    musicxml::addToSong(t = blank(), p, "In");
    const bool ok = read && t.channels.size() == 1 && rows(sheet::arrangedNotes(t, t.channels[0].id, 0)).size() == 16 && t.channels[0].scoreWritten == by;
    bool notes = ok;
    if (ok) {
      const auto x = rows(sheet::arrangedNotes(s, a, 0)), y = rows(sheet::arrangedNotes(t, t.channels[0].id, 0));
      for (size_t i = 0; i < 16; ++i) {
        const int was = std::get<6>(x[i]), is = std::get<6>(y[i]);
        notes = notes && std::get<1>(x[i]) == std::get<1>(y[i]) && std::get<0>(x[i]) == std::get<0>(y[i]);
        if (is != was && (is != 0 || was == 0)) notes = false, std::printf("# by %d: pitch %d named %d, was %d\n", by, std::get<1>(x[i]), is, was);
      }
    }
    expect(notes, "1: a part written " + std::to_string(by) + " higher sounds the same, its names too");
    expect(ok && t.harmony.keys.size() == 1 && t.harmony.keys[0].root == 5 && t.harmony.chords.size() == 2 && t.harmony.chords[0].symbol() == "Bb" && t.harmony.chords[1].symbol() == "C7", "1: and its key and chords are the song's");
  }
  for (const int by : {2, -12, 9}) {  // the whole song: the chords stand over its first part, and are written as that part is
    Song s = blank();
    const ObjectId a = channel(s, "Clarinet", by), b = channel(s, "Piano", 0);
    key(s, 0, 5, 1);
    pattern(s, {{a, {N(0, kBar, 65), N(kBar, kBar, 64)}}, {b, {N(0, kBar, 53), N(kBar, kBar, 48)}}}, 2 * kBar);
    chord(s, 0, kBar, "Bb/D"), chord(s, kBar, kBar, "C7");
    musicxml::Piece p;
    Song t = blank();
    const bool read = musicxml::read(outFile(s, ("whole" + std::to_string(by)).c_str()), 96, p) == Fault::None;
    musicxml::addToSong(t, p, "In");
    expect(read && t.channels.size() == 2 && t.channels[0].scoreWritten == by && t.harmony.chords.size() == 2 && t.harmony.chords[0].symbol() == "Bb/D" && t.harmony.chords[1].symbol() == "C7",
           "1: a whole song whose first part is written " + std::to_string(by) + " higher: its chords come back as they were");
  }
  Song two = blank();  // (words under a part that is not the first)
  const ObjectId up = channel(two, "Flute", 0), sung = channel(two, "Voice", 0);
  pattern(two, {{up, {N(0, 2 * kQ, 79), N(2 * kQ, 2 * kQ, 77)}}, {sung, {N(0, 2 * kQ, 67, 90, "gold", true), N(2 * kQ, 2 * kQ, 69, 90, "en")}}}, kBar);
  musicxml::Piece w;
  expect(musicxml::read(outFile(two, "second"), 96, w) == Fault::None && w.parts.size() == 2 && w.parts[1].notes.size() == 2 && w.parts[1].notes[0].word.text == "gold" && w.parts[1].notes[0].word.goesOn &&
             w.parts[1].notes[1].word.text == "en" && w.parts[0].notes[0].word.text.empty(),
         "1: the second part's words stand under its own notes");
  Song d = blank();
  const ObjectId kit = channel(d, "Drums", 0, "gl.drumkit");
  std::vector<Note> n;
  for (int i = 0; i < 8; ++i) n.push_back(N(i * 48, 48, 42, 70 + i)), n.push_back(N(i * 48, 48, i % 4 == 2 ? 38 : 36, 110));
  d.channels[0].scoreClef = static_cast<int>(smoothscore::ClefMode::Drums);
  pattern(d, {{kit, n}}, kBar);
  musicxml::Piece p;
  expect(same(d, "drums", &p) && p.parts[0].drums, "1: drums stay the drums they are");
  expect(sound(outFile(d, "drums")), "2: full measures of drums");
}

void testRandom() {
  std::mt19937 rng(561);
  bool ok = true, whole = true;
  for (int round = 0; round < 60; ++round) {
    Song s = blank();
    const int root = static_cast<int>(rng() % 12), scale = 1 + static_cast<int>(rng() % 2);  // (one draw at a time: see below)
    key(s, 0, root, scale);
    std::map<ObjectId, std::vector<Note>> all;
    const int bars = 1 + static_cast<int>(rng() % 6);
    for (int c = 0; c < 1 + round % 3; ++c) {
      std::vector<Note> n;
      for (Tick t = 0; t < bars * kBar;) {
        const Tick len = (1 + static_cast<Tick>(rng() % 6)) * 24;
        if (rng() % 5)
          for (int v = 0; v <= static_cast<int>(rng() % 3); ++v) {  // (in one argument list each compiler draws in an order of its own)
            const int pitch = 40 + static_cast<int>(rng() % 12) + 12 * v, loud = 1 + static_cast<int>(rng() % 127);
            n.push_back(N(t, std::min<Tick>(len, bars * kBar - t), pitch, loud));
          }
        t += len;
      }
      if (n.empty()) n.push_back(N(0, kQ, 60));
      all[channel(s, "C")] = n;
    }
    pattern(s, all, bars * kBar);
    const std::string f = outFile(s, "random");
    musicxml::Piece p;
    Song t = blank();
    ok = ok && musicxml::read(f, 96, p) == Fault::None;
    musicxml::addToSong(t, p, "In");
    // The page leaves short gaps between notes out, and so does the file: starts and pitches are the same, lengths up to a gap.
    size_t at = 0;
    for (const Channel& c : s.channels) {
      const auto x = rows(sheet::arrangedNotes(s, c.id, 0));
      if (at >= t.channels.size()) ok = false;
      if (!ok) break;
      const auto y = rows(sheet::arrangedNotes(t, t.channels[at++].id, 0));
      ok = ok && x.size() == y.size();
      for (size_t i = 0; ok && i < x.size(); ++i)
        ok = std::get<0>(x[i]) == std::get<0>(y[i]) && std::get<1>(x[i]) == std::get<1>(y[i]) && std::get<3>(x[i]) == std::get<3>(y[i]) && std::get<2>(y[i]) >= std::get<2>(x[i]) && std::get<2>(y[i]) - std::get<2>(x[i]) <= 48;
    }
    ok = ok && outFile(t, "again") == f;  // written again, the same file
    whole = whole && sound(f);
  }
  expect(ok, "1: any notes come back as they were");
  expect(whole, "2: and are full measures");
}

const std::string kHead = "<?xml version=\"1.0\"?>\n<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 3.1 Partwise//EN\" \"http://www.musicxml.org/dtds/partwise.dtd\">\n";
std::string piece(const std::string& measures, const std::string& more = "") {
  return kHead + "<score-partwise version=\"3.1\"><part-list><score-part id=\"P1\"><part-name>Voice</part-name></score-part></part-list><part id=\"P1\">" + measures + "</part>" + more + "</score-partwise>";
}
std::string note(const char* step, int octave, int duration, const std::string& more = "") {
  return "<note><pitch><step>" + std::string(step) + "</step><octave>" + std::to_string(octave) + "</octave></pitch><duration>" + std::to_string(duration) + "</duration>" + more + "</note>";
}
const std::string kFour = "<attributes><divisions>2</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>";

void testOthers() {
  musicxml::Piece p;
  // A pickup of one quarter, then a full bar; two divisions a quarter.
  expect(musicxml::read(piece("<measure number=\"0\">" + kFour + note("G", 4, 2) + "</measure><measure number=\"1\">" + note("C", 5, 8) + "</measure>"), 96, p) == Fault::None && p.notes() == 2 && p.parts[0].notes[1].start == 96 &&
             p.parts[0].notes[1].length == 384 && p.length == 480,
         "3: a pickup bar is as long as its notes");
  expect(musicxml::read(piece("<measure number=\"1\">" + kFour + note("C", 5, 4, "<voice>1</voice>") + note("E", 5, 4, "<voice>1</voice>") + "<backup><duration>8</duration></backup><forward><duration>2</duration></forward>" + note("C", 4, 6, "<voice>2</voice>") +
                                      "<note><chord/><pitch><step>E</step><alter>-1</alter><octave>4</octave></pitch><duration>6</duration><voice>2</voice></note></measure>"),
                        96, p) == Fault::None && p.notes() == 4 && p.parts[0].notes[1].start == 96 && p.parts[0].notes[1].pitch == 60 && p.parts[0].notes[2].start == 96 && p.parts[0].notes[2].pitch == 63,
         "3: voices, chords and gaps");
  auto one = [&](const std::string& h) {
    const Fault f = musicxml::read(piece("<measure number=\"1\">" + kFour + h + note("C", 4, 8) + "</measure>"), 96, p);
    return f == Fault::None && p.chords.size() == 1 ? harmony::format(p.chords[0].spell) : std::string("?");
  };
  const std::string root = "<harmony><root><root-step>B</root-step><root-alter>-1</root-alter></root>";
  expect(one(root + "<kind>dominant</kind><degree><degree-value>9</degree-value><degree-alter>-1</degree-alter><degree-type>add</degree-type></degree></harmony>") == "Bb7(b9)", "3: a chord by its kind and what is added");
  expect(one(root + "<kind>major-minor</kind><bass><bass-step>D</bass-step></bass></harmony>") == harmony::format([] {
           harmony::ChordSpell c;
           harmony::parse("BbmMaj7/D", c);
           return c;
         }()),
         "3: a minor chord with its major seventh, over another bass");
  expect(one(root + "<kind text=\"mi7\">minor-seventh</kind></harmony>") == "Bbm7", "3: whatever its text says");
  expect(one("<harmony><root><root-step>C</root-step></root><kind text=\"xyz\">Neapolitan</kind></harmony>") == "?", "3: a kind that Gridline has not is no chord");
  // Held words, by a line without an end and by one with it.
  const std::string sung = "<lyric><syllabic>single</syllabic><text>Ah</text><extend/></lyric>";
  expect(musicxml::read(piece("<measure number=\"1\">" + kFour + note("C", 5, 2, sung) + note("D", 5, 2) + note("E", 5, 2) + "<note><rest/><duration>2</duration></note></measure><measure number=\"2\">" + note("C", 5, 8) + "</measure>"), 96, p) == Fault::None &&
             p.parts[0].notes[0].word.text == "Ah" && p.parts[0].notes[1].word.text == "-" && p.parts[0].notes[2].word.text == "-" && p.parts[0].notes[3].word.text.empty(),
         "3: a word is held up to the next rest");
  expect(musicxml::read(piece("<measure number=\"1\"><attributes><divisions>1</divisions><transpose><diatonic>-1</diatonic><chromatic>-2</chromatic></transpose></attributes>" + note("D", 5, 4) + "</measure>"), 96, p) == Fault::None && p.parts[0].notes[0].pitch == 72 &&
             p.parts[0].written == 2 && p.parts[0].notes[0].writtenAs == 0,
         "3: a part without a key of its own for a clarinet");
  expect(musicxml::read(piece("<measure number=\"1\">" + kFour + "<direction><direction-type><dynamics><pp/></dynamics></direction-type></direction>" + note("D", 5, 4) + "<direction><direction-type><metronome><beat-unit>half</beat-unit><per-minute>60</per-minute></metronome></direction-type></direction>" + note("D", 5, 4) + "</measure>"), 96, p) == Fault::None &&
             p.parts[0].notes[0].velocity == 36 && p.bpm == 120,
         "3: loudness by its letters, a tempo in half notes");
}

void testInto() {
  Song s = blank();
  s.tempo = 90;
  const ObjectId a = channel(s, "Mine");
  key(s, 0, 2, 1);
  expect(!musicxml::blank(s) && musicxml::blank(blank()), "3: a song with a key is not empty, a new one is");
  pattern(s, {{a, {N(0, kQ, 60)}}}, kBar);
  const Song was = s;
  musicxml::Piece p;
  const std::string file = piece("<measure number=\"1\"><attributes><divisions>1</divisions><key><fifths>-3</fifths></key><time><beats>3</beats><beat-type>4</beat-type></time></attributes><sound tempo=\"150\"/>"
                                 "<harmony><root><root-step>C</root-step></root><kind>minor</kind></harmony>" + note("C", 5, 3) + "</measure><measure number=\"2\"><attributes><time><beats>4</beats><beat-type>4</beat-type></time></attributes>" + note("D", 5, 4) + "</measure>");
  expect(musicxml::read(file, 96, p) == Fault::None && p.chords.size() == 1 && p.meters.size() == 2, "3: a piece with its own tempo, key, metres and chords");
  const auto ids = musicxml::addToSong(s, p, "In", false);
  expect(ids.size() == 1 && s.tempo == was.tempo && s.timeSigNum == was.timeSigNum && s.markers == was.markers && s.harmony.keys == was.harmony.keys && s.harmony.chords == was.harmony.chords, "3: a song with music in it keeps its own");
  const auto r = ids.empty() ? std::vector<Row>{} : rows(sheet::arrangedNotes(s, ids[0], 0));
  expect(r.size() == 2 && std::get<0>(r[1]) == 3 * kQ && std::get<2>(r[1]) == kBar && rows(sheet::arrangedNotes(s, a, 0)) == rows(sheet::arrangedNotes(was, a, 0)), "3: and gets the new notes beside its own");
}

void testLeft() {
  musicxml::Piece p;
  const std::string file = piece("<measure number=\"1\">" + kFour + "<note><grace/><pitch><step>B</step><octave>4</octave></pitch></note>" +
                                 note("C", 5, 4, "<notations><articulations><staccato/></articulations></notations><lyric number=\"1\"><text>one</text></lyric><lyric number=\"2\"><text>two</text></lyric>") + "<sound tempo=\"100\"/>" + note("C", 5, 4) +
                                 "<barline><repeat direction=\"backward\"/></barline></measure><measure number=\"2\"><sound tempo=\"140\"/><note><pitch><step>C</step><alter>0.5</alter><octave>5</octave></pitch><duration>8</duration></note></measure>");
  expect(musicxml::read(file, 96, p) == Fault::None && p.notes() == 3, "4: a file with more than Gridline has is read");
  expect(std::all_of(std::begin(p.leftOut), std::end(p.leftOut), [](bool x) { return x; }), "4: and says what it left out: grace notes, repeats, verses, tempo changes, signs and quarter tones");
  expect(p.parts[0].notes[0].word.text == "one", "4: the first verse is the one that is kept");
  expect(musicxml::read("", 96, p) == Fault::Damaged && musicxml::read("hello", 96, p) == Fault::Damaged, "4: not a file of this kind");
  expect(musicxml::read("<svg><g/></svg>", 96, p) == Fault::NotMusic, "4: another kind of file");
  expect(musicxml::read("<score-timewise version=\"3.1\"/>", 96, p) == Fault::ByTime, "4: the format's other form");
  expect(musicxml::read(piece("<measure number=\"1\">" + kFour + "<note><rest/><duration>8</duration></note></measure>"), 96, p) == Fault::Empty, "4: a file without notes");
  std::string big = "<score-partwise><part-list/><part id=\"P1\">";
  big += "<measure><attributes><divisions>1</divisions></attributes>" + note("C", 4, 900000000) + note("C", 4, 900000000) + "</measure></part></score-partwise>";
  expect(musicxml::read(big, 96, p) == Fault::TooBig, "4: a song longer than any");
  expect(musicxml::mainFile("<?xml version=\"1.0\"?><container><rootfiles><rootfile full-path=\"a/song.musicxml\" media-type=\"application/vnd.recordare.musicxml+xml\"/></rootfiles></container>") == "a/song.musicxml" && musicxml::mainFile("<x").empty(), "4: the song file inside a compressed one");
}

void testFiles() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("gridline_musicxml_" + std::to_string(std::random_device{}()));
  fs::create_directories(dir);
  const std::string file = piece("<measure number=\"1\">" + kFour + note("C", 5, 8, "<lyric><text>\xC3\xBC\xE2\x99\xAD\xF0\x9D\x84\x9E</text></lyric>") + "</measure>");
  const auto put = [&](const char* name, const std::string& s) {
    std::ofstream((dir / name), std::ios::binary) << s;
    return (dir / name).u8string();
  };
  const auto good = [&](const std::string& path) {
    musicxml::Piece p;
    return musicxml::load(path, 96, p) == Fault::None && p.notes() == 1 && p.parts[0].notes[0].word.text == "\xC3\xBC\xE2\x99\xAD\xF0\x9D\x84\x9E";
  };
  expect(good(put("a.musicxml", file)) && good(put("b.xml", "\xEF\xBB\xBF" + file)), "5: a file, with a mark at its start too");
  for (const bool low : {true, false}) {  // UTF-16, both ways round
    std::string wide = low ? "\xFF\xFE" : "\xFE\xFF";
    const auto unit = [&](unsigned c) { wide += static_cast<char>(low ? c & 255 : c >> 8), wide += static_cast<char>(low ? c >> 8 : c & 255); };
    for (size_t i = 0; i < file.size(); ++i) {
      if (file.compare(i, 2, "\xC3\xBC") == 0) unit(0xFC), i += 1;
      else if (file.compare(i, 3, "\xE2\x99\xAD") == 0) unit(0x266D), i += 2;
      else if (file.compare(i, 4, "\xF0\x9D\x84\x9E") == 0) unit(0xD834), unit(0xDD1E), i += 3;
      else unit(static_cast<unsigned char>(file[i]));
    }
    expect(good(put(low ? "c.xml" : "d.xml", wide)), low ? "5: in two-byte letters" : "5: in two-byte letters, the other way round");
  }
  const auto bytes = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
  const auto zip = [&](const char* name, const std::vector<std::pair<std::string, std::string>>& files) {
    ZipWriter z;
    const std::string path = (dir / name).u8string();
    z.open(path);
    for (const auto& [n, s] : files) z.add(n, bytes(s));
    z.close();
    return path;
  };
  const std::string list = "<container><rootfiles><rootfile full-path=\"scores/song.xml\"/></rootfiles></container>";
  expect(good(zip("e.mxl", {{"META-INF/container.xml", list}, {"other.xml", "<x/>"}, {"scores/song.xml", file}})), "5: a compressed file, by its list");
  expect(good(zip("f.mxl", {{"song.musicxml", file}})), "5: and without one");
  musicxml::Piece p;
  std::string why;
  expect(musicxml::load(zip("g.mxl", {{"readme.txt", "hello"}}), 96, p) == Fault::NotMusic, "5: another archive");
  expect(musicxml::load((dir / "none.xml").u8string(), 96, p, &why) == Fault::Closed && !why.empty(), "5: a file that is not there");
  std::ifstream in(dir / "e.mxl", std::ios::binary);
  const std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  bool refused = true;
  for (size_t cut = 0; cut < whole.size(); cut += 7) refused = musicxml::load(put("h.mxl", whole.substr(0, cut)), 96, p) != Fault::None && refused;
  expect(refused, "5: a compressed file cut short is refused");
  std::error_code ec;
  fs::remove_all(dir, ec);
}

void testDamaged() {
  Song s = blank();
  const ObjectId a = channel(s, "A", 2);
  key(s, 0, 2, 1), chord(s, 0, kBar, "Bm7b5");
  pattern(s, {{a, {N(0, 48, 60, 90, "la"), N(48, 48, 62), N(96, 32, 64), N(128, 32, 65), N(160, 32, 64), N(192, 192, 67), N(192, 96, 55)}}}, kBar);
  const std::string f = outFile(s, "small");
  size_t read = 0;
  for (size_t cut = 0; cut < f.size(); ++cut) {
    musicxml::Piece p;
    if (musicxml::read(f.substr(0, cut), 96, p) == Fault::None) ++read;
  }
  expect(read <= 2, "5: a file cut short is refused");  // (only without the line's end at its end)
  std::mt19937 rng(7);
  const std::string letters = "<>/\"=&;0123456789-.eE ANaN\xFF";
  for (int i = 0; i < 6000; ++i) {
    std::string x = f;
    for (int k = 0; k <= static_cast<int>(rng() % 4); ++k) {
      const size_t at = rng() % x.size();
      x[at] = letters[rng() % letters.size()];
    }
    musicxml::Piece p;
    if (musicxml::read(x, 96, p) != Fault::None) continue;
    Song t = blank();
    musicxml::addToSong(t, p, "In");
    for (const auto& part : p.parts)
      for (const auto& n : part.notes)
        if (n.pitch < 0 || n.pitch > 127 || n.length <= 0 || n.start < 0 || n.velocity < 1 || n.velocity > 127) expect(false, "5: a note out of range");
  }
  expect(true, "5: changed letters never crash it");
}

// Files made to keep the program busy: each is read or refused at once, however its parts are repeated.
void testHostile() {
  const auto timed = [](const std::string& f, const char* what, bool refused, bool intoSong = false) {
    const auto t0 = std::chrono::steady_clock::now();
    musicxml::Piece p;
    const Fault got = musicxml::read(f, 96, p);
    if (intoSong && got == Fault::None) {
      Song s = blank();
      musicxml::addToSong(s, p, "In");
    }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("# %s: %.2f s\n", what, took);
    expect(took < 5 && (got == Fault::TooBig) == refused, std::string("6: ") + what);
  };
  const auto times = [](int n, const std::string& s) {
    std::string out;
    out.reserve(s.size() * static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) out += s;
    return out;
  };
  const std::string bar = "<measure>" + note("C", 4, 8) + "</measure>", key = "<attributes><key><fifths>1</fifths></key></attributes>";
  const std::string chordC = "<harmony><root><root-step>C</root-step></root><kind>major</kind></harmony>";
  timed(piece("<measure>" + kFour + times(120000, note("C", 4, 1, "<lyric><extend type=\"start\"/></lyric>") + "<note><rest/><duration>1</duration></note>") + "</measure>"), "every note holds a word that never ends", false);
  timed(piece("<measure>" + kFour + times(4000, chordC + note("C", 4, 1) + note("D", 4, 1)) + "</measure>"), "a chord for every other note", false, true);
  timed(piece("<measure>" + kFour + times(60000, chordC + note("C", 4, 1)) + "</measure>"), "more chords than any song has", true);
  timed(piece("<measure>" + kFour + times(60000, key + note("C", 4, 1)) + "</measure>"), "more keys than any song has", true);
  timed(piece("<measure>" + kFour + "</measure>" + times(120000, bar)), "more bars than any song has", true);
  std::string many = kHead + "<score-partwise>";
  for (int i = 0; i < 20000; ++i) many += "<part id=\"P" + std::to_string(i) + "\">" + bar + "</part>";
  timed(many + "</score-partwise>", "more parts than any song has", true);
}
}  // namespace

int main() {
  testRound();
  testParts();
  testRandom();
  testOthers();
  testInto();
  testLeft();
  testFiles();
  testDamaged();
  testHostile();
  return finish();
}
