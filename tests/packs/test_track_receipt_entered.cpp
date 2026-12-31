// Gridline - K-321f (0.8.0): samples Gridline cannot measure (inside third-party plugins) are
// listed as "Not measured" with hints, and the user can enter, per use, the parts or the length
// used. The per-file parts typed before keep their old effect exactly.
//  - a use not measured: Use::source NotMeasured, the whole file counted, a hint (notes, note
//    seconds, an upper bound; "stand-in for <plugin>");
//  - per use (FileFields::uses["<owner>:<slot>"]): parts replace the whole file on the timeline;
//    a length (seconds) adds to the song's total without a place (Timeline::enteredSeconds);
//  - order: the use's own entry, else the file's typed parts, else the file's typed length;
//  - marker areas: an entered length counts in every area the use may play in (rough);
//  - no per-use entry and no length: the report is what it was.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include "../../src/core/ReceiptEntered.h"
#include "../../src/core/TrackReceipt.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::receipt;

namespace {

const char* kA = "Neon Harbor-Paper Lanterns-Drums_separated--130.00bpm-Am-[Clearance Required].wav";
const std::string kSong = "Neon Harbor-Paper Lanterns";

bool near(double v, double want, double tol = 1e-6) { return std::fabs(v - want) <= tol; }

Use notMeasured(const std::string& file, ObjectId owner, int slot, double len) {
  Use u;
  u.file = file;
  u.owner = owner;
  u.slot = slot;
  u.where = "Used inside Serum 2 on 'Lead " + std::to_string(owner) + "'";
  u.ranges = {{0, len}};
  u.estimated = true;
  u.source = Use::Source::NotMeasured;
  u.note = "played part unknown";
  return u;
}
Use measuredUse(const std::string& file, ObjectId owner, Ranges r) {
  Use u;
  u.file = file;
  u.owner = owner;
  u.where = "Channel 1 'Chops' (Sampler)";
  u.ranges = std::move(r);
  u.measured = true;
  u.plays = 1;
  return u;
}
Measurement oneFile(double len = 30) {
  Measurement m;
  m.files = {{std::string("/s/") + kA, len, true, false, {}}};
  return m;
}
const SongRow* song(const Report& r) {
  for (const SongRow& s : r.songs)
    if (s.key == kSong) return &s;
  return nullptr;
}
const FileRow* file(const Report& r) { return r.files.empty() ? nullptr : &r.files[0]; }
bool warned(const SongRow* s, const std::string& what) {
  if (!s) return false;
  for (const std::string& w : s->warnings)
    if (w.find(what) != std::string::npos) return true;
  return false;
}

void testParse() {
  Entry e = parseEntry("0:01-0:03, 0:10-0:11.5");
  expect(e.kind == Entry::Kind::Ranges && e.ranges.size() == 2 && near(total(e.ranges), 3.5), "entry: parts");
  e = parseEntry(" 4.5 ");
  expect(e.kind == Entry::Kind::Seconds && near(e.seconds, 4.5), "entry: a length in seconds");
  e = parseEntry("4.5 s");
  expect(e.kind == Entry::Kind::Seconds && near(e.seconds, 4.5), "entry: a length with its unit");
  e = parseEntry("0:04.5");
  expect(e.kind == Entry::Kind::Seconds && near(e.seconds, 4.5), "entry: a length as a time");
  expect(parseEntry("").kind == Entry::Kind::None && parseEntry("  ").kind == Entry::Kind::None, "entry: empty is none");
  expect(parseEntry("soon").kind == Entry::Kind::Invalid && parseEntry("0:03-0:01").kind == Entry::Kind::Invalid &&
             parseEntry("-2").kind == Entry::Kind::Invalid,
         "entry: text that is neither is not used");
  expect(useKey(12, -1) == "12:-1" && useKey(7, 2) == "7:2", "entry: a use's key is <owner>:<slot>");
}

void testPerUse() {
  const std::string f = std::string("/s/") + kA;
  // Nothing entered: the whole file, Not measured.
  {
    Measurement m = oneFile();
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    const Report r = build(m, Saved{}, "p");
    const SongRow* s = song(r);
    expect(s && near(s->seconds, 30) && s->timelines.size() == 1 && s->timelines[0].parts.size() == 1 &&
               s->timelines[0].parts[0].source == Use::Source::NotMeasured && s->timelines[0].parts[0].estimated,
           "per use: nothing entered counts the whole file, Not measured");
    expect(warned(s, "the whole file is counted"), "per use: ... and says so");
  }
  // Parts for the use.
  {
    Measurement m = oneFile();
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    Saved sv;
    sv.files[f].uses["5:-1"] = "0:01-0:03";
    const Report r = build(m, sv, "p");
    const SongRow* s = song(r);
    expect(s && near(s->seconds, 2) && s->timelines[0].parts.size() == 1 && s->timelines[0].parts[0].source == Use::Source::EnteredRanges &&
               !s->timelines[0].parts[0].estimated,
           "per use: entered parts replace the whole file, marked as entered");
    expect(!warned(s, "the whole file is counted"), "per use: ... and the whole-file warning goes");
    expect(file(r) && file(r)->uses.size() == 1 && file(r)->uses[0].source == Use::Source::EnteredRanges, "per use: the use says it was entered");
  }
  // A length for the use: counted, not placed.
  {
    Measurement m = oneFile();
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    Saved sv;
    sv.files[f].uses["5:-1"] = "4.5";
    const Report r = build(m, sv, "p");
    const SongRow* s = song(r);
    expect(s && near(s->seconds, 4.5) && s->tier == 15, "per use: an entered length counts in the song's total and tier");
    expect(s && s->timelines.size() == 1 && s->timelines[0].used.empty() && near(s->timelines[0].enteredSeconds, 4.5),
           "per use: ... on the timeline as a length, without a place");
    expect(file(r) && file(r)->uses[0].source == Use::Source::EnteredSeconds && near(file(r)->enteredSeconds, 4.5), "per use: the use says a length was entered");
    sv.files[f].uses["5:-1"] = "45";
    const Report big = build(m, sv, "p");
    expect(song(big) && near(song(big)->seconds, 30), "per use: a length longer than the file counts the file's length");
  }
  // Two uses of one file: one entered, the other whole, or the file's typed parts, or its length.
  {
    Measurement m = oneFile();
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    m.uses.push_back(notMeasured(f, 6, -1, 30));
    Saved sv;
    sv.files[f].uses["5:-1"] = "0:01-0:02";
    expect(song(build(m, sv, "p")) && near(song(build(m, sv, "p"))->seconds, 30), "order: the other use still counts the whole file");
    sv.files[f].ranges = "0:10-0:12";
    expect(song(build(m, sv, "p")) && near(song(build(m, sv, "p"))->seconds, 3), "order: the file's typed parts count for the use without its own entry");
    sv.files[f].ranges.clear();
    sv.files[f].seconds = "4";
    const Report r = build(m, sv, "p");
    expect(song(r) && near(song(r)->seconds, 5) && near(song(r)->timelines[0].enteredSeconds, 4), "order: then the file's typed length");
  }
  // Measured reads and an entered length add up.
  {
    Measurement m = oneFile();
    m.uses.push_back(measuredUse(f, 1, {{0, 5}}));
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    Saved sv;
    sv.files[f].uses["5:-1"] = "4.5";
    const Report r = build(m, sv, "p");
    expect(song(r) && near(song(r)->seconds, 9.5) && near(total(song(r)->timelines[0].used), 5), "per use: measured parts and an entered length add up");
    bool measuredPart = song(r) && !song(r)->timelines[0].parts.empty() && song(r)->timelines[0].parts[0].source == Use::Source::Measured;
    expect(measuredPart, "per use: measured parts stay Measured");
  }
  // A text that is neither parts nor a length: as if nothing was entered (and said).
  {
    Measurement m = oneFile();
    m.uses.push_back(notMeasured(f, 5, -1, 30));
    Saved sv;
    sv.files[f].uses["5:-1"] = "soon";
    const Report r = build(m, sv, "p");
    expect(song(r) && near(song(r)->seconds, 30) && warned(song(r), "not parts or a length"), "per use: an unreadable entry counts the whole file and says why");
  }
}

void testAreas() {
  const std::string f = std::string("/s/") + kA;
  Measurement m = oneFile();
  m.areas = {{"Verse", 0, 10, 1, 5, false}, {"Chorus", 10, 20, 6, 10, false}};
  Use u = notMeasured(f, 5, -1, 30);
  u.spans = {{12, 18}};  // its channel's patterns play in the chorus only
  m.uses.push_back(u);
  Saved sv;
  sv.files[f].uses["5:-1"] = "4.5";
  const Report r = build(m, sv, "p");
  const AreaSong* verse = nullptr;
  const AreaSong* chorus = nullptr;
  for (const AreaRow& a : r.areas)
    for (const AreaSong& s : a.songs)
      (a.area.name == "Verse" ? verse : chorus) = &s;
  expect(!verse && chorus && near(chorus->seconds, 4.5) && chorus->rough, "areas: an entered length counts where the use may play, marked rough");
}

// The old behaviour, exactly: no per-use entry and no length.
void testUnchanged() {
  const std::string f = std::string("/s/") + kA;
  Measurement m = oneFile();
  m.uses.push_back(measuredUse(f, 1, {{0, 5}}));
  m.uses.push_back(notMeasured(f, 5, -1, 30));
  Saved sv;
  sv.files[f].ranges = "0:02-0:04";
  const Report r = build(m, sv, "p");
  expect(spreadsheetXml(r).find("0:02.0-0:04.0") != std::string::npos || song(r), "unchanged: report builds");
  expect(song(r) && near(song(r)->seconds, 5) && near(song(r)->timelines[0].enteredSeconds, 0), "unchanged: the file's typed parts as before");
}

// A project saved before 0.8.0 with parts typed for the whole file: after loading, the window still
// shows the field (with what was typed) and the receipt still counts those parts.
void testOldTypedAfterLoad() {
  const std::string f = std::string("/s/") + kA;
  const std::string old = std::string("{\"files\": {\"") + f + "\": {\"ticked\": 1, \"ranges\": \"0:02-0:04\"}}}";
  const Saved sv = savedFromJson(old);
  const FileFields& ff = sv.files.count(f) ? sv.files.at(f) : FileFields{};
  expect(ff.ranges == "0:02-0:04" && showsFileParts(ff), "old typed parts: loaded, and the field still shows them");
  Measurement m = oneFile();
  m.uses.push_back(notMeasured(f, 5, -1, 30));
  const Report r = build(m, sv, "p");
  expect(song(r) && near(song(r)->seconds, 2) && !file(r)->wholeFile, "old typed parts: still counted (2 s, not the whole file)");
  const Saved again = savedFromJson(savedToJson(sv));
  expect(again.files.count(f) && again.files.at(f).ranges == "0:02-0:04" && showsFileParts(again.files.at(f)), "old typed parts: kept when saved again");
  FileFields none;
  expect(!showsFileParts(none), "old typed parts: no field for a file with nothing typed");
}

void testHints(const std::string& dir) {
  using namespace prj;
  Song s = base();
  const std::string f = writeFile(dir, kA, 20.0);
  // A third-party instrument that names the file in its state, playing 3 notes of 0.5 s.
  const ObjectId ch = addChannel(s, "vst3:00000000000000000000000000000001", f, "Lead");
  addNotes(s, ch, {{0.0, 0.5}, {1.0, 0.5}, {2.0, 0.5}});
  PassOptions o;
  o.sampleRate = kRate;
  const Measurement m = measure(s, o);
  const Use* u = nullptr;
  for (const Use& x : m.uses)
    if (x.file == f) u = &x;
  expect(u && u->estimated && u->source == Use::Source::NotMeasured, "hints: a use inside a third-party plugin is Not measured");
  expect(u && u->hint.notes == 3 && near(u->hint.noteSeconds, 1.5, 0.01), "hints: the notes its channel plays and their length");
  expect(u && near(u->hint.upperBound, 1.5, 0.01), "hints: at most the note length of the file (at its own speed)");
  expect(u && u->slot == -1 && useKey(u->owner, u->slot) == std::to_string(ch) + ":-1", "hints: the use's key names its channel");
}

}  // namespace

int main() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_test_track_receipt_entered").string();
  std::filesystem::remove_all(dir);
  testParse();
  testPerUse();
  testAreas();
  testUnchanged();
  testOldTypedAfterLoad();
  testHints(dir);
  std::filesystem::remove_all(dir);
  return finish();
}
