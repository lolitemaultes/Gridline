// Gridline - 0.7.9 review of the .xm export (GitHub #81): what plays in the playlist is what the
// module plays. Each case below failed on the first exporter:
//   - a clip's offset, length and loop passes, gaps between clips, overlapping clips (merged into one
//     pattern), muted clips, tracks and notes;
//   - the channel count the validator reports is the one the export lays the notes out in (notes and
//     steps share a channel's columns as the Tracker shows them);
//   - a note that sounds into the next order position gets its key off there;
//   - transposed tracker notes and channel transpose, note delays for notes between rows, imported
//     speed changes, patterns longer than 256 rows, effects the format does not have;
//   - the export's warnings are the validator's findings, in the same words.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Project.h"
#include "core/TrackerModule.h"
#include "core/TrackerStream.h"
#include "core/XmCompat.h"
#include "core/XmExport.h"

using namespace gl;

namespace {

constexpr Tick kRow = kDefaultPpq / 4;  // one row of a 16-step bar

struct Fixture {
  Song s;
  ObjectId c1 = kNoId, c2 = kNoId;
};

// A song with two Tracker Sampler channels and no clips.
Fixture makeSong() {
  Document doc;
  doc.reset(makeEmptySong());
  Fixture f;
  f.c1 = doc.addChannel("One", "gl.tracker");
  f.c2 = doc.addChannel("Two", "gl.tracker");
  f.s = doc.song();
  f.s.playlist.clear();
  f.s.patterns[0].bars = 1;
  f.s.patterns[0].stepsPerBar = 16;
  return f;
}

Note note(int row, int rows, int pitch) {
  Note n;
  n.start = static_cast<Tick>(row) * kRow;
  n.length = static_cast<Tick>(rows) * kRow;
  n.pitch = pitch;
  n.velocity = 100;
  return n;
}

ObjectId addPattern(Song& s, int bars) {
  Pattern p;
  p.id = s.allocateId();
  p.name = "P" + std::to_string(s.patterns.size() + 1);
  p.bars = bars;
  p.stepsPerBar = 16;
  s.patterns.push_back(p);
  return p.id;
}

Clip& addClip(Song& s, ObjectId pat, int track, Tick start, Tick length = 0) {
  Clip c;
  c.id = s.allocateId();
  c.pattern = pat;
  c.track = track;
  c.start = start;
  c.length = length;
  s.playlist.push_back(c);
  return s.playlist.back();
}

struct Out {
  tracker::Module mod;
  xm::ExportReport rep;
  bool ok = false;
};

Out exportParse(const Song& s) {
  Out o;
  std::vector<uint8_t> bytes;
  std::string err;
  o.ok = xm::exportXmBytes(s, bytes, o.rep, {}, &err) && tracker::parseModule(bytes, o.mod, &err);
  return o;
}

const tracker::Cell& at(const Out& o, int order, int row, int ch) {
  static const tracker::Cell none{};
  if (order < 0 || order >= static_cast<int>(o.mod.orders.size())) return none;
  return o.mod.patterns[o.mod.orders[static_cast<size_t>(order)]].at(row, ch);
}
int rowsAt(const Out& o, int order) {
  if (order < 0 || order >= static_cast<int>(o.mod.orders.size())) return -1;
  return o.mod.patterns[o.mod.orders[static_cast<size_t>(order)]].rows;
}
uint8_t ft2(int midi) { return static_cast<uint8_t>(midi - 11); }

bool hasWarning(const xm::ExportReport& r, const std::string& part) {
  for (const auto& w : r.warnings)
    if (w.find(part) != std::string::npos) return true;
  return false;
}

// 1. A clip with an offset and a length plays that part of its pattern, from its first row.
void testClipOffsetLength() {
  Fixture f = makeSong();
  Pattern& p = f.s.patterns[0];
  p.bars = 4;  // 64 rows
  p.notes[f.c1] = {note(0, 1, 60), note(16, 1, 64), note(20, 1, 67)};
  Clip& c = addClip(f.s, p.id, 0, 0, 16 * kRow);
  c.offset = 16 * kRow;
  const Out o = exportParse(f.s);
  expect(o.ok, "offset clip: exports and parses");
  expect(o.mod.orders.size() == 1 && rowsAt(o, 0) == 16, "offset clip: one order position of 16 rows");
  expect(at(o, 0, 0, 0).note == ft2(64), "offset clip: its first row is the pattern's row 16");
  expect(at(o, 0, 4, 0).note == ft2(67), "offset clip: the pattern's row 20 is its row 4");
  expect(at(o, 0, 1, 0).note == tracker::kNoteOff, "offset clip: the one-row note ends with a key off");
}

// 2. Gaps between clips are silent rows; a looping clip plays its pattern once per pass.
void testGapsAndLoops() {
  Fixture f = makeSong();
  Pattern& p = f.s.patterns[0];
  p.notes[f.c1] = {note(0, 1, 60)};
  addClip(f.s, p.id, 0, 0);
  addClip(f.s, p.id, 0, 32 * kRow);
  {
    const Out o = exportParse(f.s);
    expect(o.ok && o.mod.orders.size() == 3, "gap: three order positions (clip, gap, clip)");
    if (rowsAt(o, 1) != 16 || at(o, 1, 0, 0).note != 0) std::printf("# gap rows %d note %d\n", rowsAt(o, 1), at(o, 1, 0, 0).note);
    expect(rowsAt(o, 1) == 16 && at(o, 1, 0, 0).note == 0, "gap: the middle position is 16 empty rows");
    expect(at(o, 2, 0, 0).note == ft2(60), "gap: the second clip starts after the gap");
  }
  f.s.playlist.clear();
  Clip& c = addClip(f.s, p.id, 0, 0, 32 * kRow);
  c.loop = true;
  {
    const Out o = exportParse(f.s);
    expect(o.ok && o.mod.orders.size() == 2, "loop: a clip twice its pattern's length is two order positions");
    expect(o.mod.orders.size() == 2 && o.mod.orders[0] == o.mod.orders[1], "loop: both passes play the same pattern");
    expect(at(o, 1, 0, 0).note == ft2(60), "loop: the second pass plays the note again");
  }
}

// 3. Overlapping clips merge into one pattern; muted clips, tracks and notes stay out.
void testLayersAndMutes() {
  Fixture f = makeSong();
  const ObjectId a = f.s.patterns[0].id;
  const ObjectId b = addPattern(f.s, 1);
  f.s.pattern(a)->notes[f.c1] = {note(0, 1, 60)};
  f.s.pattern(b)->notes[f.c2] = {note(4, 1, 72)};
  addClip(f.s, a, 0, 0);
  addClip(f.s, b, 1, 0);
  {
    const Out o = exportParse(f.s);
    expect(o.ok && o.mod.orders.size() == 1, "layers: one order position");
    expect(at(o, 0, 0, 0).note == ft2(60) && at(o, 0, 4, 1).note == ft2(72), "layers: both clips' notes are in its pattern");
    expect(!xm::validateSong(f.s).hasCode(xm::Code::LayeredOrder), "layers: clips that merge cleanly are no issue");
  }
  // The same channel on the same row in both clips: the top track's note is kept, and both say so.
  f.s.pattern(b)->notes[f.c1] = {note(0, 1, 48)};
  {
    const Out o = exportParse(f.s);
    expect(at(o, 0, 0, 0).note == ft2(60), "layers: on a collision the top track's note is kept");
    expect(xm::validateSong(f.s).hasCode(xm::Code::LayeredOrder), "layers: the validator reports the collision");
    expect(hasWarning(o.rep, "top track"), "layers: the export warns about the collision");
  }
  f.s.pattern(b)->notes.erase(f.c1);
  f.s.tracks.resize(3);
  f.s.tracks[1].muted = true;
  {
    const Out o = exportParse(f.s);
    expect(at(o, 0, 4, 1).note == 0, "mutes: a muted track's clip is left out");
  }
  f.s.tracks[1].muted = false;
  f.s.playlist[1].muted = true;
  f.s.pattern(a)->notes[f.c1].push_back(note(8, 1, 62));
  f.s.pattern(a)->notes[f.c1].back().muted = true;
  {
    const Out o = exportParse(f.s);
    expect(at(o, 0, 4, 1).note == 0, "mutes: a muted clip is left out");
    expect(at(o, 0, 8, 0).note == 0, "mutes: a muted note is left out");
  }
}

// 4. The validator's channel count is the export's: notes and steps share columns as in the Tracker.
void testLaneLayout() {
  Fixture f = makeSong();
  const ObjectId a = f.s.patterns[0].id;
  const ObjectId b = addPattern(f.s, 1);
  // One: three notes at once in A; Two: three at once in B.
  f.s.pattern(a)->notes[f.c1] = {note(0, 4, 60), note(0, 4, 64), note(0, 4, 67)};
  f.s.pattern(a)->notes[f.c2] = {note(0, 4, 48)};
  f.s.pattern(b)->notes[f.c1] = {note(0, 4, 60)};
  f.s.pattern(b)->notes[f.c2] = {note(0, 4, 48), note(0, 4, 52), note(0, 4, 55)};
  addClip(f.s, a, 0, 0);
  addClip(f.s, b, 0, 16 * kRow);
  expect(xm::usedChannels(f.s) == 6, "lanes: the validator counts 3 + 3 channels");
  const Out o = exportParse(f.s);
  int notes = 0;
  for (int ord = 0; ord < 2; ++ord)
    for (int ch = 0; ch < 8; ++ch) notes += at(o, ord, 0, ch).note >= 1 && at(o, ord, 0, ch).note <= 96 ? 1 : 0;
  expect(o.ok && o.mod.channels == 6, "lanes: the module has 6 channels");
  expect(notes == 8, "lanes: all 8 notes are in the module (none left out)");
  expect(!hasWarning(o.rep, "left out"), "lanes: no notes are reported left out");

  // A step and a note on the same row each get a column.
  Fixture g = makeSong();
  Pattern& p = g.s.patterns[0];
  p.notes[g.c1] = {note(0, 1, 64)};
  p.steps[g.c1] = std::vector<uint8_t>(16, 0);
  p.steps[g.c1][0] = 100;
  addClip(g.s, p.id, 0, 0);
  const Out q = exportParse(g.s);
  int starts = 0;
  for (int ch = 0; ch < q.mod.channels; ++ch) starts += at(q, 0, 0, ch).note >= 1 && at(q, 0, 0, ch).note <= 96 ? 1 : 0;
  expect(q.ok && starts == 2, "lanes: a step on a note's row is kept in a column of its own");
}

// 5. A note sounding into the next order position gets its key off there.
void testKeyOffAcrossOrders() {
  Fixture f = makeSong();
  const ObjectId a = f.s.patterns[0].id;
  const ObjectId b = addPattern(f.s, 1);
  f.s.pattern(a)->notes[f.c1] = {note(12, 4, 60)};  // rows 12..15: ends where its pattern ends
  f.s.pattern(b)->notes[f.c2] = {note(0, 1, 72)};
  addClip(f.s, a, 0, 0);
  addClip(f.s, b, 0, 16 * kRow);
  const Out o = exportParse(f.s);
  expect(o.ok && at(o, 0, 12, 0).note == ft2(60), "key off: the note starts on row 12");
  expect(at(o, 1, 0, 0).note == tracker::kNoteOff, "key off: it stops on the next position's first row");
}

// 6. Transposed tracker notes, channel transpose, note delays, invalid effects, long patterns.
void testNotesAndCells() {
  Fixture f = makeSong();
  Pattern& p = f.s.patterns[0];
  // A note with drawn tracker cells, moved up 2 semitones in the piano roll (cells say C-4).
  Note t = note(0, 2, 62);
  {
    tracker::StreamHeader h;
    tracker::StreamWriter w(h);
    tracker::StreamRow r;
    r.cell = {49, 1, 0, 0, 0};
    w.row(r);
    r.cell = {0, 0, 0, 35, 0x11};  // effect 35: not an .xm effect
    w.row(r);
    t.tracker = w.finish();
  }
  p.notes[f.c1] = {t};
  Note late = note(2, 1, 60);
  late.start += kRow / 2;  // half a row late: ED3 at speed 6
  p.notes[f.c2] = {late};
  f.s.channel(f.c2)->transpose = 12;
  addClip(f.s, p.id, 0, 0);
  const Out o = exportParse(f.s);
  expect(o.ok && at(o, 0, 0, 0).note == ft2(62), "cells: a transposed tracker note plays its own pitch");
  expect(at(o, 0, 1, 0).efx == 0 && at(o, 0, 1, 0).param == 0, "cells: an effect .xm does not have is left out");
  expect(at(o, 0, 2, 1).note == ft2(72), "cells: channel transpose moves the note");
  expect(at(o, 0, 2, 1).efx == 0x0E && at(o, 0, 2, 1).param == 0xD3, "cells: a note half a row late gets ED3");
  expect(xm::isValidXmEffect(0x0C, 0x50) && xm::isValidXmEffect(0x10, 0x60) && xm::isValidXmEffect(0x0F, 0x00),
         "cells: C50, G60 and F00 are legal .xm cells (the player clamps or ignores them)");

  // A pattern longer than 256 rows is split, not cut.
  Fixture g = makeSong();
  Pattern& q = g.s.patterns[0];
  q.bars = 20;  // 320 rows
  q.notes[g.c1] = {note(300, 1, 60)};
  addClip(g.s, q.id, 0, 0);
  const Out r = exportParse(g.s);
  if (r.mod.orders.size() != 2 || rowsAt(r, 0) != 256 || rowsAt(r, 1) != 64)
    std::printf("# long: orders %zu rows %d %d\n", r.mod.orders.size(), rowsAt(r, 0), rowsAt(r, 1));
  expect(r.ok && r.mod.orders.size() == 2 && rowsAt(r, 0) == 256 && rowsAt(r, 1) == 64, "long pattern: split into 256 + 64 rows");
  expect(at(r, 1, 44, 0).note == ft2(60), "long pattern: the note on row 300 is kept");
}

// 7. An imported voice's speed change on a row without an Fxx cell is written as one.
void testImportedSpeed() {
  Fixture f = makeSong();
  Pattern& p = f.s.patterns[0];
  tracker::StreamHeader h;
  h.flags = tracker::kHasState;
  h.lane = 0;
  tracker::StreamWriter w(h);
  for (int k = 0; k < 4; ++k) {
    tracker::StreamRow r;
    r.cell = k == 0 ? tracker::Cell{49, 1, 0, 0, 0} : tracker::Cell{};
    r.speed = k < 2 ? 6 : 3;  // another channel's F03 on row 2, which the voice does not carry
    r.bpm = 125;
    w.row(r);
  }
  Note n = note(0, 4, 60);
  n.tracker = w.finish();
  p.notes[f.c1] = {n};
  addClip(f.s, p.id, 0, 0, 4 * kRow);
  const Out o = exportParse(f.s);
  bool f03 = false;
  for (int ch = 0; ch < o.mod.channels; ++ch) f03 = f03 || (at(o, 0, 2, ch).efx == 0x0F && at(o, 0, 2, ch).param == 3);
  expect(o.ok && f03, "imported speed: row 2 gets F03");
  expect(o.mod.speed == 6 && o.mod.bpm == 125, "imported speed: the module starts at the voice's speed and BPM");
}

// 8. The export's warnings are the validator's findings in the same words (one rule table).
void testWarningsFromValidator() {
  Fixture f = makeSong();
  Pattern& p = f.s.patterns[0];
  p.notes[f.c1] = {note(0, 1, 60)};
  addClip(f.s, p.id, 0, 0);
  f.s.mixer[0].slots[0].plugin.type = "gl.reverb";
  f.s.swing = 0.3f;
  const xm::ValidationReport v = xm::validateSong(f.s);
  const Out o = exportParse(f.s);
  int matched = 0, expected = 0;
  for (const auto& iss : v.issues) {
    if (iss.code != xm::Code::MixerEffects && iss.code != xm::Code::SwingGroove) continue;
    ++expected;
    matched += hasWarning(o.rep, iss.title) ? 1 : 0;
  }
  expect(expected == 2 && matched == 2, "warnings: the mixer effect and swing warnings carry the validator's titles");
}

}  // namespace

int main() {
  testClipOffsetLength();
  testGapsAndLoops();
  testLayersAndMutes();
  testLaneLayout();
  testKeyOffAcrossOrders();
  testNotesAndCells();
  testImportedSpeed();
  testWarningsFromValidator();
  return finish();
}
