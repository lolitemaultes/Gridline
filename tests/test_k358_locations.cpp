// Gridline — K-358 R1: markers as locations (core/Locations.h).
//  1. number_unique: a number another marker has moves to the new one; each edit is one undo step;
//  2. first_free: the lowest unused number; 0 when all 99 are used;
//  3. store: the marker at the position gets a number (no second marker), else a new "Location N" marker,
//     a range when an end is given; no number free: nothing stored;
//  4. range_to_next and set_range (end before the marker: a point again);
//  5. end_after_pos: a range keeps its length when markers move (insert / delete space), so its end is never
//     before its start;
//  6. recall: a point moves the song position only, a range also gives the time selection; unknown: not found;
//  7. round_trip_all_arrangements: number and range survive save / load in the current arrangement and in
//     another one; the file keeps "location" and "end" (song ticks);
//  8. old files: markers without the keys load as plain markers; a bad number or an end at / before the
//     marker loads as none / a point; a project without locations saves without the keys and the same
//     bytes after a second load and save;
//  9. exports: FL Studio gets a plain marker (name and position); DAWproject keeps the marker and its
//     report says the numbers and ranges were left out;
// 10. unique: a file with one number on two markers keeps it on the first (each arrangement on its own); a number
//     given through MCP moves to that marker; two people giving the same number at once end with one, the same.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Arrangements.h"
#include "core/DawProject.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Locations.h"
#include "core/Mcp.h"
#include "core/MenuOpsExtra.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "core/flp/Flp.h"
#include "core/flp/FlpExport.h"

using namespace gl;
namespace loc = gl::locations;

namespace {

Song twoMarkers(Tick bar) {
  Song s = makeEmptySong();
  Marker a, b;
  a.pos = 0, a.name = "Intro";
  b.pos = 4 * bar, b.name = "Verse";
  s.markers = {a, b};
  return s;
}

std::string dumpSong(const Song& s) { return jsonCompact(songToJson(s, false)); }

void testNumbers() {
  Document d;
  d.reset(twoMarkers(makeEmptySong().barTicks()));
  const size_t h0 = d.history().position();
  expect(loc::setNumber(d, 0, 3) && d.song().markers[0].location == 3, "1: marker 1 becomes location 3");
  expect(d.history().position() == h0 + 1, "1: one undo step");
  expect(loc::setNumber(d, 1, 3) && d.song().markers[1].location == 3 && d.song().markers[0].location == 0,
         "1: number_unique: location 3 moves to marker 2");
  expect(d.history().position() == h0 + 2, "1: the move is one undo step");
  d.undo();
  expect(d.song().markers[0].location == 3 && d.song().markers[1].location == 0, "1: undo gives 3 back to marker 1");
  expect(loc::indexOf(d.song(), 3) == 0 && loc::indexOf(d.song(), 4) == -1, "1: indexOf");
  expect(!loc::setNumber(d, 0, 100) && !loc::setNumber(d, 5, 1), "1: out of range number or marker: refused");

  // 2
  expect(loc::firstFree(d.song()) == 1, "2: first_free with 3 used: 1");
  loc::setNumber(d, 1, 1);
  expect(loc::firstFree(d.song()) == 2, "2: first_free with 1 and 3 used: 2");
  Song full = makeEmptySong();
  for (int k = 1; k <= loc::kMaxLocation; ++k) {
    Marker m;
    m.pos = k * 96, m.location = k;
    full.markers.push_back(m);
  }
  expect(loc::firstFree(full) == 0, "2: all 99 used: 0");
}

void testStoreRange() {
  Document d;
  const Tick bar = makeEmptySong().barTicks();
  d.reset(twoMarkers(bar));
  const int at = loc::store(d, 4 * bar);  // the Verse marker is there
  expect(at == 1 && d.song().markers.size() == 2 && d.song().markers[1].location == 1 && d.song().markers[1].name == "Verse",
         "3: store at a marker numbers that marker");
  const int nw = loc::store(d, 2 * bar, 3 * bar);
  expect(nw == 1 && d.song().markers.size() == 3 && d.song().markers[1].location == 2 && d.song().markers[1].name == "Location 2" &&
             d.song().markers[1].rangeLen == bar,
         "3: store elsewhere: a new marker 'Location 2', a one-bar range");
  Document f;
  Song full = makeEmptySong();
  for (int k = 1; k <= loc::kMaxLocation; ++k) {
    Marker m;
    m.pos = k * 96, m.location = k;
    full.markers.push_back(m);
  }
  f.reset(full);
  expect(loc::store(f, 100000) == -1 && f.song().markers.size() == static_cast<size_t>(loc::kMaxLocation), "3: no number free: nothing stored");

  // 4
  Document r;
  r.reset(twoMarkers(bar));
  expect(loc::rangeToNext(r, 0) && r.song().markers[0].rangeLen == 4 * bar && r.song().markers[0].end() == 4 * bar,
         "4: range_to_next: Intro runs to Verse");
  expect(!loc::rangeToNext(r, 1), "4: the last marker has no next");
  expect(loc::setRange(r, 1, 6 * bar) && r.song().markers[1].rangeLen == 2 * bar, "4: set_range");
  expect(loc::setRange(r, 1, 2 * bar) && r.song().markers[1].rangeLen == 0, "4: an end before the marker: a point again");

  // 5
  loc::setRange(r, 1, 6 * bar);
  ops::insertSpace(r, bar, bar);
  const Marker& v = r.song().markers[1];
  expect(v.pos == 5 * bar && v.end() == 7 * bar && v.end() > v.pos, "5: end_after_pos: insert space moves the range whole");
  ops::deleteSpace(r, 0, 2 * bar);  // (Intro at 0 is inside the deleted range: it goes)
  const Marker& w = r.song().markers.back();
  expect(w.name == "Verse" && w.pos == 3 * bar && w.end() == 5 * bar, "5: delete space too");
}

void testRecall() {
  Song s = twoMarkers(makeEmptySong().barTicks());
  const Tick bar = s.barTicks();
  s.markers[0].location = 1;
  s.markers[1].location = 2, s.markers[1].rangeLen = 2 * bar;
  const loc::Recall p = loc::recall(s, 1);
  expect(p.found && p.pos == 0 && p.selEnd <= p.selStart, "6: a point: the position, no selection");
  const loc::Recall r = loc::recall(s, 2);
  expect(r.found && r.pos == 4 * bar && r.selStart == 4 * bar && r.selEnd == 6 * bar, "6: a range: the position and the selection");
  expect(!loc::recall(s, 9).found, "6: unknown number: not found");
}

void testRoundTrip() {
  Song s = twoMarkers(makeEmptySong().barTicks());
  const Tick bar = s.barTicks();
  s.markers[0].location = 4;
  s.markers[1].location = 7, s.markers[1].rangeLen = 3 * bar;
  ensureArrangementList(s);
  addArrangement(s, "Radio edit", true);  // a copy of the current one, then edited there
  selectArrangement(s, 1);
  s.markers[0].location = 12, s.markers[0].rangeLen = bar;
  selectArrangement(s, 0);
  const Json j = songToJson(s, false);
  const std::string text = jsonCompact(j);
  expect(text.find("\"location\"") != std::string::npos && text.find("\"end\"") != std::string::npos, "7: the file has location and end");
  Song back;
  std::string err;
  expect(songFromJson(j, back, &err), "7: loads");
  expect(back.markers.size() == 2 && back.markers[0].location == 4 && back.markers[1].location == 7 && back.markers[1].rangeLen == 3 * bar,
         "7: current arrangement: numbers and range kept");
  expect(back.arrangements.size() == 2 && back.arrangements[1].markers.size() == 2 && back.arrangements[1].markers[0].location == 12 &&
             back.arrangements[1].markers[0].rangeLen == bar,
         "7: the other arrangement too");
  expect(back.markers == s.markers && back.arrangements == s.arrangements, "7: round_trip_all_arrangements: equal");
}

void testOldFiles() {
  Song s = twoMarkers(makeEmptySong().barTicks());
  Json j = songToJson(s, false);
  const std::string plain = jsonCompact(j);
  expect(plain.find("\"location\"") == std::string::npos && plain.find("\"end\"") == std::string::npos, "8: no locations: no new keys");
  // a file written by hand: a bad number, an end before the marker
  Json& m0 = j.object["markers"].array[0];
  m0.object["location"] = Json::makeNumber(150);
  Json& m1 = j.object["markers"].array[1];
  m1.object["location"] = Json::makeNumber(2.0);
  m1.object["end"] = Json::makeNumber(10.0);  // before the marker (bar 5)
  Song back;
  std::string err;
  expect(songFromJson(j, back, &err) && back.markers[0].location == 0 && back.markers[1].location == 2 && back.markers[1].rangeLen == 0,
         "8: a bad number loads as none, an end before the marker as a point");
  // the fixture song saves the same bytes after a second load and save, and without the new keys
  std::ifstream in(std::string(GRIDLINE_SOURCE_DIR) + "/tests/fixtures/test_song.gridline.json");
  std::stringstream ss;
  ss << in.rdbuf();
  Json fj;
  Song f1, f2;
  expect(jsonParse(ss.str(), fj) && songFromJson(fj, f1, &err), "8: the fixture loads");
  const std::string t1 = dumpSong(f1);
  Json fj2;
  expect(jsonParse(t1, fj2) && songFromJson(fj2, f2, &err) && dumpSong(f2) == t1, "8: the fixture saves the same bytes again");
  expect(t1.find("\"location\"") == std::string::npos, "8: and has no location key");
}

void testExports() {
  Song s = twoMarkers(makeEmptySong().barTicks());
  const Tick bar = s.barTicks();
  s.markers[1].location = 3, s.markers[1].rangeLen = 2 * bar;
  flp::Bytes bytes;
  flp::ExportReport rep;
  flp::ExportOptions eo;
  eo.useOrigin = false;
  expect(flp::exportFlp(s, bytes, rep, eo), "9: FL export");
  Song imp;
  flp::Report ir;
  std::string err;
  expect(importFlpBytes(bytes, imp, ir, &err), "9: FL re-import");
  bool plain = false;
  for (const Marker& m : imp.markers)
    if (m.name == "Verse" && m.pos == 4 * bar) plain = m.location == 0 && m.rangeLen == 0;
  expect(plain, "9: FL Studio gets Verse as a plain marker at its position");
  dawproject::Report dr;
  const dawproject::Parts parts = dawproject::toParts(s, &dr);
  const std::string lost = dr.text();
  expect(lost.find("location") != std::string::npos, "9: the DAWproject report names the locations left out");
  std::printf("# DAWproject report: %s\n", lost.c_str());
}

}  // namespace

namespace {

void testUnique() {
  Song s = twoMarkers(makeEmptySong().barTicks());
  Marker c;
  c.pos = s.markers[1].pos * 2, c.name = "Chorus";
  s.markers.push_back(c);
  for (Marker& m : s.markers) m.location = 5;
  s.markers[0].location = 0;
  ensureArrangementList(s);
  addArrangement(s, "Radio", true);
  selectArrangement(s, 1);
  s.markers[1].location = s.markers[2].location = 7;
  selectArrangement(s, 0);
  Song back;
  std::string err;
  expect(songFromJson(songToJson(s, false), back, &err) && back.markers[1].location == 5 && back.markers[2].location == 0,
         "10: a file with location 5 on two markers: the first keeps it");
  expect(selectArrangement(back, 1) && back.markers[1].location == 7 && back.markers[2].location == 0, "10: in another arrangement too");

  Document d;
  s.markers[1].location = 5, s.markers[2].location = 6;
  d.reset(s);
  script::SimpleProjectHost host{d};
  mcp::Environment env{d, host};
  mcp::Session session{env};
  auto send = [&](const std::string& text) { return session.handle(text); };
  send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"k574"}}})");
  const size_t h0 = d.history().position();
  send(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"patch","arguments":{"path":"marker/3","set":{"location":5}}}})");
  expect(d.song().markers[2].location == 5 && d.song().markers[1].location == 0 && d.history().position() == h0 + 1,
         "10: MCP: number 5 given to marker 3 moves there, one undo step");
  send(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"patch","arguments":{"path":"marker/1","set":{"name":"Start"}}}})");
  expect(d.song().markers[2].location == 5 && d.song().markers[0].name == "Start", "10: MCP: another change leaves the numbers");
}

void testUniqueCollab() {
  sim::Clock clock;
  sim::Net net(5740);
  sim::Peer pa, pb;
  pa.label = "Alex", pb.label = "Sam";
  pa.id = collab::crypto::Identity::generate();
  pb.id = collab::crypto::Identity::generate();
  pa.doc.reset(twoMarkers(makeEmptySong().barTicks()));
  pa.folder = sim::tmpDir("k574_locations_a");
  pb.folder = sim::tmpDir("k574_locations_b");
  std::string err;
  pa.s = collab::Session::create(pa.doc, sim::config(pa.folder, pa.id, pa.label, &clock), &err);
  net.add(&pa);
  pb.s = collab::Session::join(pb.doc, sim::config(pb.folder, pb.id, pb.label, &clock), sim::ticketOf(*pa.s), &err);
  pa.s->admitMember(sim::memberOf(pb));
  net.add(&pb);
  net.connect(&pa, &pb);
  sim::settle(net, {&pa, &pb}, clock);
  loc::setNumber(pa.doc, 0, 4);
  loc::setNumber(pb.doc, 1, 4);  // at the same moment
  sim::settle(net, {&pa, &pb}, clock);
  const std::vector<Marker>&a = pa.doc.song().markers, &b = pb.doc.song().markers;
  expect(a.size() == 2 && a == b, "10: shared: both have the same markers");
  expect(a.size() == 2 && a[0].location == 4 && a[1].location == 0, "10: shared: one marker has the number both gave");
  expect(collab::sharedSongDigest(pa.doc.song()) == collab::sharedSongDigest(pb.doc.song()), "10: shared: the projects are the same");
  loc::setNumber(pb.doc, 1, 4);
  sim::settle(net, {&pa, &pb}, clock);
  expect(pa.doc.song().markers[1].location == 4 && pa.doc.song().markers[0].location == 0 && a == b, "10: shared: given again, it moves for both");
}

}  // namespace

int main() {
  testNumbers();
  testStoreRange();
  testRecall();
  testRoundTrip();
  testOldFiles();
  testExports();
  testUnique();
  testUniqueCollab();
  return finish();
}
