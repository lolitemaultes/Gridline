// Gridline - K-499 (GitHub #93): a group of notes stretched in time (tools::scaleTime).
//  * x2 and x0.5 around the selection's first start; around its last end (the end stays put).
//  * Only the selected notes move; none selected: every note; the selection stays with its notes.
//  * A length never goes under one tick; a start never before 0; the factor is kept in 1/16..16.
//  * Triplet spacing stays even (x1.5, x0.75).
//  * On a grid (the Tracker's rows): starts and ends land on it, a note keeps one cell.
//  * Bend points stretch with their note.
//  * The Note lengths tool's Stretch mode is the same call around the first start.
//  * A typed factor: 1.5, x2, 150%, 3/2; anything else refused.
//  * The Tracker's Stretch selection: the block's notes around the block's first row, rows rounded,
//    refused when a note would land past the block's end.
//  * Through Document it is one undo step and reaches a collaborator (the shared song digests equal).
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/NoteTools.h"
#include "core/Project.h"
#include "core/TrackerGrid.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

Note note(Tick start, Tick len, int pitch = 60) {
  Note n;
  n.start = start;
  n.length = len;
  n.pitch = pitch;
  return n;
}

bool at(const std::vector<Note>& v, size_t i, Tick start, Tick len) { return i < v.size() && v[i].start == start && v[i].length == len; }

void testAroundFirstStart() {
  const std::vector<Note> base = {note(96, 24), note(120, 24, 62), note(192, 48, 64)};
  {
    auto x = base;
    ops::NoteSel sel = {true, true, true};
    Tick f = 0, l = 0;
    tools::timeSpan(x, sel, f, l);
    expect(f == 96 && l == 240, "the span: first start 96, last end 240");
    tools::scaleTime(x, sel, f, 2.0);
    expect(at(x, 0, 96, 48) && at(x, 1, 144, 48) && at(x, 2, 288, 96), "x2 around the first start: starts and lengths doubled, the first start stays");
  }
  {
    auto x = base;
    ops::NoteSel sel = {true, true, true};
    tools::scaleTime(x, sel, 96, 0.5);
    expect(at(x, 0, 96, 12) && at(x, 1, 108, 12) && at(x, 2, 144, 24), "x0.5 around the first start");
  }
  {
    auto x = base;
    ops::NoteSel sel;  // none selected: every note
    tools::scaleTime(x, sel, 96, 2.0);
    expect(at(x, 0, 96, 48) && at(x, 2, 288, 96), "none selected: every note");
  }
}

void testAroundLastEnd() {
  std::vector<Note> x = {note(384, 24), note(408, 24, 62), note(480, 48, 64)};
  ops::NoteSel sel = {true, true, true};
  Tick f = 0, l = 0;
  tools::timeSpan(x, sel, f, l);
  expect(l == 528, "the last end");
  tools::scaleTime(x, sel, l, 2.0);
  expect(at(x, 0, 240, 48) && at(x, 1, 288, 48) && at(x, 2, 432, 96), "x2 around the last end: the end stays put, the starts move earlier");
  expect(x[2].start + x[2].length == 528, "the last end is where it was");
  std::vector<Note> y = {note(10, 10), note(30, 10)};
  ops::NoteSel s2 = {true, true};
  tools::scaleTime(y, s2, 40, 8.0);
  expect(y[0].start == 0 && y[0].length == 80 && y[1].start == 0, "a start never goes before 0");
}

void testSelectionOnly() {
  // The unselected note at 150 sits between the selected ones; after x2 the selected note at 192
  // passes it: the list is sorted again and the selection follows its notes.
  std::vector<Note> x = {note(96, 24), note(150, 10, 70), note(160, 24, 64)};
  ops::NoteSel sel = {true, false, true};
  tools::scaleTime(x, sel, 96, 2.0);
  expect(x.size() == 3 && sel.size() == 3, "same count");
  bool okSel = true, okOther = false;
  for (size_t i = 0; i < x.size(); ++i) {
    if (x[i].pitch == 70) okOther = x[i].start == 150 && x[i].length == 10 && !sel[i];
    else okSel = okSel && sel[i];
  }
  expect(okOther, "an unselected note stays as it is (and unselected)");
  expect(okSel, "the selection follows its notes after sorting");
  expect(x[0].start == 96 && x[1].start == 150 && x[2].start == 224, "sorted by start");
}

void testFloorAndClamp() {
  std::vector<Note> x = {note(0, 1), note(4, 3, 62)};
  ops::NoteSel sel = {true, true};
  tools::scaleTime(x, sel, 0, 0.5);
  expect(x[0].length == 1 && x[1].length >= 1, "a length never goes under one tick");
  std::vector<Note> y = {note(0, 10), note(10, 10, 62)};
  ops::NoteSel s2 = {true, true};
  tools::scaleTime(y, s2, 0, 100.0);
  expect(at(y, 1, 160, 160), "the factor is kept at 16 at most");
  std::vector<Note> z = {note(0, 320), note(320, 320, 62)};
  ops::NoteSel s3 = {true, true};
  tools::scaleTime(z, s3, 0, 0.001);
  expect(at(z, 1, 20, 20), "and at 1/16 at least");
}

void testTriplets() {
  std::vector<Note> x = {note(0, 32), note(32, 32, 62), note(64, 32, 64)};
  ops::NoteSel sel = {true, true, true};
  tools::scaleTime(x, sel, 0, 1.5);
  expect(at(x, 0, 0, 48) && at(x, 1, 48, 48) && at(x, 2, 96, 48), "triplets x1.5: eighths");
  std::vector<Note> y = {note(0, 32), note(32, 32, 62), note(64, 32, 64)};
  tools::scaleTime(y, sel, 0, 0.75);
  expect(at(y, 0, 0, 24) && at(y, 1, 24, 24) && at(y, 2, 48, 24), "triplets x0.75: sixteenths");
}

void testGrid() {
  std::vector<Note> x = {note(0, 24), note(24, 24, 62), note(48, 24, 64)};
  ops::NoteSel sel = {true, true, true};
  tools::scaleTime(x, sel, 0, 1.5, 24);
  bool onGrid = true;
  for (const Note& n : x) onGrid = onGrid && n.start % 24 == 0 && n.length % 24 == 0 && n.length >= 24;
  expect(onGrid, "on a grid: starts and lengths on it, at least one cell");
  expect(x[0].start == 0 && x[1].start == 48 && x[2].start == 72, "starts rounded to the nearest row");
  std::vector<Note> y = {note(0, 24), note(24, 24, 62)};
  ops::NoteSel s2 = {true, true};
  tools::scaleTime(y, s2, 0, 0.25, 24);
  expect(at(y, 0, 0, 24) && at(y, 1, 0, 24), "shrunk on a grid: a note keeps one cell");
}

void testBendStretches() {
  std::vector<Note> x = {note(0, 48), note(48, 48, 62)};
  x[0].bend = {BendPoint(0, 0), BendPoint(24, 2)};
  ops::NoteSel sel = {true, true};
  tools::scaleTime(x, sel, 0, 2.0);
  expect(x[0].bend.size() == 2 && x[0].bend[1].tick == 48.0f && x[0].bend[1].semis == 2.0f, "a bend point stretches with its note");
}

void testLengthsStretchMode() {
  std::vector<Note> x = {note(96, 24), note(120, 24, 62), note(300, 12, 64)};
  ops::NoteSel sel = {true, true, false};
  tools::LengthOpts o;
  o.mode = tools::LengthOpts::Stretch, o.factor = 2.0;
  tools::setLengths(x, sel, o);
  expect(at(x, 0, 96, 48) && at(x, 1, 144, 48) && at(x, 2, 300, 12), "Note lengths, Stretch: starts and lengths around the first selected start");
}

void testTrackerStretch() {
  Song s = makeEmptySong();
  const Pattern& p = s.patterns[0];
  const trk::Grid g = trk::gridOf(s, p);
  const Tick r = g.rowTicks;
  std::vector<Note> x = {note(0, r), note(r, r, 62), note(2 * r, r, 64), note(10 * r, r, 65)};
  // Block rows 0..7: x2 puts the notes on rows 0, 2, 4 (the note on row 10 is outside the block).
  trk::Result res = trk::stretchRows(x, g, 0, 7, 2.0);
  expect(res.changed && res.refused.empty(), "the block stretched");
  expect(at(x, 0, 0, 2 * r) && at(x, 1, 2 * r, 2 * r) && at(x, 2, 4 * r, 2 * r) && at(x, 3, 10 * r, r), "x2: rows 0, 2, 4, the note outside stays");
  std::vector<Note> y = {note(0, r), note(r, r, 62), note(2 * r, r, 64)};
  res = trk::stretchRows(y, g, 0, 3, 1.5);
  expect(res.changed && y[1].start == 2 * r && y[2].start == 3 * r, "x1.5: rows rounded (1.5 -> 2, 3 -> 3)");
  std::vector<Note> z = {note(0, r), note(3 * r, r, 62)};
  const std::vector<Note> zBefore = z;
  res = trk::stretchRows(z, g, 0, 3, 2.0);
  expect(!res.changed && !res.refused.empty() && z == zBefore, "refused when a note would land past the block's end");
}

void testParseFactor() {
  double f = 0;
  expect(tools::parseScaleFactor("1.5", &f) && f == 1.5, "typed 1.5");
  expect(tools::parseScaleFactor(" x2 ", &f) && f == 2.0, "typed x2");
  expect(tools::parseScaleFactor("150%", &f) && f == 1.5, "typed 150%");
  expect(tools::parseScaleFactor("3/2", &f) && f == 1.5, "typed 3/2");
  expect(!tools::parseScaleFactor("", &f) && !tools::parseScaleFactor("abc", &f) && !tools::parseScaleFactor("1/0", &f), "not a number: refused");
  expect(!tools::parseScaleFactor("0", &f) && !tools::parseScaleFactor("100", &f) && !tools::parseScaleFactor("-2", &f), "out of range: refused");
}

void testDocumentAndCollab() {
  Clock clock;
  Net net(7811);
  Peer a, b;
  a.label = "Alex", b.label = "Sam";
  a.id = crypto::Identity::generate(), b.id = crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  const ObjectId lead = a.doc.addChannel("Lead", "gl.synth");
  const ObjectId pat = a.doc.song().patterns[0].id;
  a.doc.setNotes(pat, lead, {note(0, 24), note(48, 24, 64)});
  a.folder = tmpDir("k499_scale_a"), b.folder = tmpDir("k499_scale_b");
  std::string err;
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  settle(net, {&a, &b}, clock);
  const size_t undoBefore = a.doc.history().position();
  std::vector<Note> ns = a.doc.song().pattern(pat)->notes.at(lead);
  ops::NoteSel sel = {true, true};
  tools::scaleTime(ns, sel, 0, 1.5);
  a.doc.setNotes(pat, lead, ns, "stretch notes");
  expect(a.doc.history().position() == undoBefore + 1, "one undo step");
  settle(net, {&a, &b}, clock);
  const auto& bn = b.doc.song().pattern(pat)->notes.at(lead);
  expect(at(bn, 0, 0, 36) && at(bn, 1, 72, 36), "the stretch reaches the collaborator");
  expect(songText(a) == songText(b), "the shared song digests are equal");
  a.doc.undo();
  settle(net, {&a, &b}, clock);
  const auto& bu = b.doc.song().pattern(pat)->notes.at(lead);
  expect(at(bu, 0, 0, 24) && at(bu, 1, 48, 24) && songText(a) == songText(b), "undo takes it back for both");
}

}  // namespace

int main() {
  testAroundFirstStart();
  testAroundLastEnd();
  testSelectionOnly();
  testFloorAndClamp();
  testTriplets();
  testGrid();
  testBendStretches();
  testLengthsStretchMode();
  testTrackerStretch();
  testParseFactor();
  testDocumentAndCollab();
  return finish();
}
