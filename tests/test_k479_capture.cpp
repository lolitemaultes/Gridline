// Gridline - K-479 P3: Capture what I just played (core/PlayedCapture), on simulated input:
//   4. replay: the notes as played (velocity, lengths), the pedal (also one held before the phrase: R17), an MPE
//      member channel's bend into the note's lane, MIDI 2.0 per-note pitch bend; one undo step;
//   5. placement: Studio stopped (an empty pattern from bar 1, else a new "Captured N"), pattern mode where heard,
//      song mode into a take clip at the bar heard, the Tracker stopped from the cursor row, several channels;
//   6. loops: the last pass (with the current partial one), all passes merged, each pass a take; the punch range
//      off and on; a pickup before the loop's start;
//   7. the capture mark: a capture marks what it took, the same phrase again is "already captured", undo brings it
//      back, capturing again works, redo brings back the same notes;
//  10. R6 / R12: a pattern gone, the tempo changed, notes played while a project loaded: placed as played stopped;
//  R16: 20,000 notes at once (the recorder writes them per pass, not one edit per note).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Midi2Ump.h"
#include "core/PatternAutomation.h"
#include "core/PlayedCapture.h"
#include "core/PlayedLog.h"

using namespace gl;
using namespace gl::played;

namespace {

constexpr Tick kBar = 384;  // makeEmptySong: 4/4, 96 ticks a beat; the rig sets 120 BPM: 192 ticks a second

std::vector<Note> notesIn(const Document& d, ObjectId pat, ObjectId ch) {
  const Pattern* p = d.song().pattern(pat);
  if (!p) return {};
  auto it = p->notes.find(ch);
  if (it == p->notes.end()) return {};
  std::vector<Note> v = it->second;
  std::sort(v.begin(), v.end(), [](const Note& a, const Note& b) { return a.start < b.start || (a.start == b.start && a.pitch < b.pitch); });
  return v;
}
bool has(const std::vector<Note>& v, Tick start, int pitch, Tick len = -1, int vel = -1) {
  for (const Note& n : v)
    if (n.start == start && n.pitch == pitch && (len < 0 || n.length == len) && (vel < 0 || n.velocity == vel)) return true;
  return false;
}
std::string dump(const std::vector<Note>& v) {
  std::string s;
  for (const Note& n : v) s += " " + std::to_string(n.start) + ":" + std::to_string(n.pitch) + "/" + std::to_string(n.length);
  return s;
}

struct Rig {
  Document doc{makeEmptySong()};
  ObjectId ch = 0, ch2 = 0, pat = 0;
  PlayedLog log;
  uint16_t in = 0, in2 = 0;
  Rig() {
    ch = doc.addChannel("Keys", "gl.synth");
    ch2 = doc.addChannel("Pad", "gl.synth");
    pat = doc.song().patterns[0].id;
    doc.setParam(songParam(SongParam::Tempo), 120.0);  // (192 ticks a second)
    in = log.port("Keys A");
    in2 = log.port("Keys B");
  }
  uint16_t hash() const { return tempoHash(doc.song()); }
  PlayedMark mark(ObjectId c, int pitch, PlayedMark::Mode mode = PlayedMark::Stopped, double tick = -1, ObjectId pattern = kNoId) const {
    PlayedMark m;
    m.channel = c;
    m.pitch = static_cast<int16_t>(pitch);
    m.mode = mode;
    m.tick = tick;
    m.pattern = pattern;
    m.tempoHash = hash();
    return m;
  }
  // A note from an input (driver + interface mark); off < 0: still held.
  void note(double on, double off, int pitch, int vel = 100, ObjectId c = 0, PlayedMark::Mode mode = PlayedMark::Stopped, double onTick = -1,
            double offTick = -1, ObjectId pattern = kNoId, uint16_t port = 0, int midiCh = 0) {
    if (!c) c = ch;
    if (!port) port = in;
    log.mark(log.append(on, port, static_cast<uint8_t>(0x90 | midiCh), static_cast<uint8_t>(pitch), static_cast<uint8_t>(vel)), mark(c, pitch, mode, onTick, pattern));
    if (off >= 0)
      log.mark(log.append(off, port, static_cast<uint8_t>(0x80 | midiCh), static_cast<uint8_t>(pitch), 0), mark(c, pitch, mode, offTick, pattern));
  }
  CaptureContext ctx(double now) const {
    CaptureContext c;
    c.pattern = pat;
    c.fallbackChannel = ch;
    c.now = now;
    c.tempoHash = hash();
    return c;
  }
  CaptureResult capture(double now, CaptureOptions opt = {}, CaptureContext c = {}) {
    if (c.now == 0) c = ctx(now);
    const Snapshot s = snapshot(log, now);
    return apply(doc, prepare(s, c, opt), c, opt);
  }
};

// ---- 4. replay ----
void testReplay() {
  Rig r;
  // Stopped: two notes half a second apart, velocities as played.
  r.note(10.0, 10.5, 60, 90);
  r.note(10.5, 10.75, 64, 70);
  const size_t steps = r.doc.history().position();
  const CaptureResult c = r.capture(11.0);
  const auto v = notesIn(r.doc, r.pat, r.ch);
  expect(c.notes == 2 && has(v, 0, 60, 96, 90) && has(v, 96, 64, 48, 70), ("replay: the notes as played, from the start (" + dump(v) + ")").c_str());
  expect(r.doc.history().position() == steps + 1 && r.doc.history().undoLabel() == "Capture 2 notes", "replay: one undo step, \"Capture 2 notes\"");
  r.doc.undo();
  expect(notesIn(r.doc, r.pat, r.ch).empty(), "replay: undo takes it all back");

  // The pedal: held down before the phrase (R17), let up during it.
  Rig p;
  p.log.mark(p.log.append(20.0, p.in, 0xB0, 64, 127), p.mark(p.ch, -1));
  p.note(30.0, 30.25, 60);
  p.log.mark(p.log.append(30.5, p.in, 0xB0, 64, 0), p.mark(p.ch, -1));
  p.note(30.6, 30.7, 62);
  p.capture(31.0);
  const PatternAutomation* lane = findPatternLane(*p.doc.song().pattern(p.pat), p.ch, static_cast<uint32_t>(ChannelParam::Sustain));
  expect(lane && lane->points.size() >= 2 && lane->points.front().value >= 0.5, "replay: the pedal held before the phrase is down at its start, then let up");

  // MPE: a member channel's bend belongs to its note (the setup in force when played).
  Rig m;
  MpeZoneConfig z;
  z.enabled = true;
  z.lowerMembers = 15;
  m.log.mpeSetup(1.0, z, 48.0f);
  m.note(40.0, 40.5, 60, 100, 0, PlayedMark::Stopped, -1, -1, kNoId, 0, 1);
  m.log.append(40.1, m.in, 0xE1, 0, 96);  // up a bit
  m.log.append(40.3, m.in, 0xE1, 0, 112);
  m.capture(41.0);
  const auto mv = notesIn(m.doc, m.pat, m.ch);
  expect(mv.size() == 1 && !mv[0].bend.empty(), "replay: an MPE member channel's bend goes into its note's bend line");
  // ... not without MPE: then the bend is the channel's, not the note's.
  Rig n;
  n.note(40.0, 40.5, 60, 100, 0, PlayedMark::Stopped, -1, -1, kNoId, 0, 1);
  n.log.append(40.1, n.in, 0xE1, 0, 96);
  n.capture(41.0);
  const auto nv = notesIn(n.doc, n.pat, n.ch);
  expect(nv.size() == 1 && nv[0].bend.empty(), "replay: without an MPE setup a channel's bend stays out of the note");

  // MIDI 2.0: a per-note pitch bend into the note's line; an unknown per-note control is counted.
  Rig u;
  u.note(50.0, 50.5, 62);
  u.log.appendUmp(50.2, u.in, static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::PerNotePitchBend), 0, 0, 62, 0, 0xA0000000u, 0, true);
  u.log.appendUmp(50.3, u.in, static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::AssignablePerNoteCtrl), 0, 0, 62, 0, 1234, 9, true);
  const CaptureResult uc = u.capture(51.0);
  const auto uv = notesIn(u.doc, u.pat, u.ch);
  expect(uv.size() == 1 && !uv[0].bend.empty() && uc.unusedPerNote == 1, "replay: MIDI 2.0 per-note bend into the note; an unknown per-note control counted");
}

// ---- 5. placement ----
void testPlacement() {
  {  // Studio, stopped, the current pattern empty: from its bar 1
    Rig r;
    r.note(5.0, 5.5, 60);
    const CaptureResult c = r.capture(6.0);
    expect(c.where == CaptureResult::Where::CurrentPattern && c.pattern == r.pat && has(notesIn(r.doc, r.pat, r.ch), 0, 60),
           "placement: Studio stopped, an empty current pattern from bar 1");
    // ... it has notes now: the next capture makes "Captured 1"
    r.note(10.0, 10.5, 62);
    const CaptureResult d = r.capture(11.0);
    const Pattern* np = r.doc.song().pattern(d.pattern);
    expect(d.where == CaptureResult::Where::NewPattern && np && np->name == "Captured 1" && has(notesIn(r.doc, d.pattern, r.ch), 0, 62),
           "placement: Studio stopped, a pattern with notes: a new pattern \"Captured 1\"");
    r.note(20.0, 20.5, 64);
    const CaptureResult e = r.capture(21.0, {}, [&] {
      CaptureContext x = r.ctx(21.0);
      x.pattern = d.pattern;
      return x;
    }());
    expect(e.where == CaptureResult::Where::NewPattern && r.doc.song().pattern(e.pattern)->name == "Captured 2", "placement: then \"Captured 2\"");
  }
  {  // Pattern mode: where heard in the pattern that played
    Rig r;
    r.note(5.0, 5.25, 60, 100, 0, PlayedMark::Pattern, 96, 144, r.pat);
    r.note(5.5, 5.75, 64, 100, 0, PlayedMark::Pattern, 192, 240, r.pat);
    const CaptureResult c = r.capture(6.0);
    const auto v = notesIn(r.doc, r.pat, r.ch);
    expect(c.timed && c.where == CaptureResult::Where::Pattern && has(v, 96, 60) && has(v, 192, 64), ("placement: pattern mode, where heard (" + dump(v) + ")").c_str());
  }
  {  // Song mode: a take clip at the bar heard
    Rig r;
    r.note(10.0, 10.2, 60, 100, 0, PlayedMark::Song, 2 * kBar + 48, 2 * kBar + 120);
    r.note(11.0, 11.1, 62, 100, 0, PlayedMark::Song, 3 * kBar + 10, 3 * kBar + 50);
    const CaptureResult c = r.capture(12.0);
    const Clip* clip = r.doc.song().clip(c.clip);
    const auto v = notesIn(r.doc, c.pattern, r.ch);
    expect(c.timed && c.where == CaptureResult::Where::SongTake && clip && clip->start == 2 * kBar && has(v, 48, 60, 72) && has(v, kBar + 10, 62, 40),
           ("placement: song mode, a take clip at the bar heard (" + dump(v) + ")").c_str());
  }
  {  // P6: song mode, two channels: a take per channel (its own pattern and clip), placed together, one undo step
    Rig r;
    const size_t h0 = r.doc.history().position();
    r.note(10.0, 10.2, 60, 100, r.ch, PlayedMark::Song, 2 * kBar + 48, 2 * kBar + 120);
    r.note(10.5, 10.7, 40, 100, r.ch2, PlayedMark::Song, 2 * kBar + 96, 2 * kBar + 160);
    r.note(11.0, 11.1, 62, 100, r.ch, PlayedMark::Song, 3 * kBar + 10, 3 * kBar + 50);
    const CaptureResult c = r.capture(12.0);
    const Song& s = r.doc.song();
    const Clip* c1 = c.clips.size() == 2 ? s.clip(c.clips[0]) : nullptr;
    const Clip* c2 = c.clips.size() == 2 ? s.clip(c.clips[1]) : nullptr;
    const auto v1 = c1 ? notesIn(r.doc, c1->pattern, r.ch) : std::vector<Note>{};
    const auto v2 = c2 ? notesIn(r.doc, c2->pattern, r.ch2) : std::vector<Note>{};
    const auto x1 = c1 ? notesIn(r.doc, c1->pattern, r.ch2) : std::vector<Note>{};
    const auto x2 = c2 ? notesIn(r.doc, c2->pattern, r.ch) : std::vector<Note>{};
    expect(c.where == CaptureResult::Where::SongTake && c.notes == 3 && c1 && c2 && c1->pattern != c2->pattern,
           "placement: song mode, two channels: two takes, a pattern each");
    expect(c1 && c2 && v1.size() == 2 && v2.size() == 1 && x1.empty() && x2.empty() && has(v1, 48, 60) && has(v2, 96, 40),
           ("placement: each take holds only its channel's notes (" + dump(v1) + " | " + dump(v2) + ")").c_str());
    expect(c1 && c2 && c1->start == 2 * kBar && c2->start == 2 * kBar && c1->track != c2->track, "placement: the takes start together, on tracks of their own");
    expect(r.doc.history().position() == h0 + 1 && r.doc.undo() && s.clip(c.clips[0]) == nullptr && s.clip(c.clips[1]) == nullptr,
           "placement: one undo step takes both back");
  }
  {  // The Tracker, stopped: from the cursor row (4 rows a beat: 24 ticks a row)
    Rig r;
    r.doc.setNotes(r.pat, r.ch2, {Note(0, 24, 40, 100)}, "a note");
    r.note(5.0, 5.125, 60);
    CaptureContext x = r.ctx(6.0);
    x.tracker = true;
    x.trackerRow = 8;
    x.rowTicks = 24;
    const CaptureResult c = r.capture(6.0, {}, x);
    expect(c.where == CaptureResult::Where::CurrentPattern && c.pattern == r.pat && has(notesIn(r.doc, r.pat, r.ch), 8 * 24, 60, 24),
           "placement: the Tracker stopped, the current pattern from the cursor row");
  }
  {  // Several channels and inputs in pattern mode: one pattern holds them all
    Rig r;
    r.note(5.0, 5.25, 60, 100, r.ch, PlayedMark::Pattern, 0, 48, r.pat, r.in);
    r.note(5.1, 5.3, 36, 100, r.ch2, PlayedMark::Pattern, 19, 58, r.pat, r.in2);
    const CaptureResult c = r.capture(6.0);
    expect(c.notes == 2 && has(notesIn(r.doc, r.pat, r.ch), 0, 60) && notesIn(r.doc, r.pat, r.ch2).size() == 1,
           "placement: two channels from two inputs, in one pattern, one step");
  }
}

// ---- 6. loops and punch ----
void testLoops() {
  // A one-bar pattern looping (2 s a pass at 120 BPM): a note in each of three passes, the third still going.
  auto rig = [](Rig& r) {
    r.note(100.0, 100.1, 60, 100, 0, PlayedMark::Pattern, 10, 29, r.pat);   // pass 0
    r.note(102.0, 102.1, 62, 100, 0, PlayedMark::Pattern, 10, 29, r.pat);   // pass 1
    r.note(104.5, 104.6, 64, 100, 0, PlayedMark::Pattern, 106, 125, r.pat);  // pass 2
  };
  {
    Rig r;
    rig(r);
    r.capture(105.0);  // pass 2 still playing: the last complete pass and this one
    const auto v = notesIn(r.doc, r.pat, r.ch);
    expect(v.size() == 2 && has(v, 10, 62) && has(v, 106, 64), ("loops: the last pass and the current one (" + dump(v) + ")").c_str());
  }
  {
    Rig r;
    rig(r);
    r.capture(106.5);  // the pass with the newest note is over: that pass only
    const auto v = notesIn(r.doc, r.pat, r.ch);
    expect(v.size() == 1 && has(v, 106, 64), ("loops: the newest pass only once it is over (" + dump(v) + ")").c_str());
  }
  {
    Rig r;
    rig(r);
    CaptureOptions o;
    o.passes = Passes::Merged;
    r.capture(105.0, o);
    const auto v = notesIn(r.doc, r.pat, r.ch);
    expect(v.size() == 3 && has(v, 10, 60) && has(v, 10, 62) && has(v, 106, 64), ("loops: all passes merged (" + dump(v) + ")").c_str());
  }
  {
    Rig r;
    rig(r);
    const size_t before = r.doc.song().patterns.size();
    CaptureOptions o;
    o.passes = Passes::Takes;
    const CaptureResult c = r.capture(105.0, o);
    expect(c.notes == 3 && r.doc.song().patterns.size() > before, "loops: each pass as a take (new patterns)");
  }
  {  // The last N bars, as heard: song mode, notes in bars 2, 5 and 6; the last 2 bars before "now" (bar 7)
    Rig r;
    r.note(10.0, 10.1, 60, 100, 0, PlayedMark::Song, 1 * kBar, 1 * kBar + 19);
    r.note(16.0, 16.1, 62, 100, 0, PlayedMark::Song, 4 * kBar, 4 * kBar + 19);
    r.note(18.0, 18.1, 64, 100, 0, PlayedMark::Song, 5 * kBar, 5 * kBar + 19);
    CaptureOptions o;
    o.what = What::Bars;
    o.bars = 2;
    const CaptureResult c = r.capture(19.5, o);  // (heard at bar 6 and a half)
    const auto v = notesIn(r.doc, c.pattern, r.ch);
    expect(c.notes == 2 && v.size() == 2 && v[0].pitch == 62 && v[1].pitch == 64, ("bars: the last 2 bars as heard (" + dump(v) + ")").c_str());
  }
  // Song mode, the punch range: ignored by default, honoured when asked.
  auto songRig = [](Rig& r) {
    r.note(10.0, 10.1, 60, 100, 0, PlayedMark::Song, 1 * kBar, 1 * kBar + 19);
    r.note(10.5, 10.6, 62, 100, 0, PlayedMark::Song, 1 * kBar + 96, 1 * kBar + 115);
    r.note(11.0, 11.1, 64, 100, 0, PlayedMark::Song, 1 * kBar + 192, 1 * kBar + 211);
  };
  {
    Rig r;
    songRig(r);
    CaptureContext x = r.ctx(12.0);
    x.punchIn = kBar + 90;
    x.punchOut = kBar + 150;
    const CaptureResult c = r.capture(12.0, {}, x);
    expect(c.notes == 3, "punch: ignored by default");
    Rig q;
    songRig(q);
    CaptureOptions o;
    o.punchOnly = true;
    CaptureContext y = q.ctx(12.0);
    y.punchIn = kBar + 90;
    y.punchOut = kBar + 150;
    const CaptureResult d = q.capture(12.0, o, y);
    const auto pv = notesIn(q.doc, d.pattern, q.ch);
    expect(d.notes == 1 && pv.size() == 1 && pv[0].pitch == 62, ("punch: only inside the range when asked (" + dump(pv) + ")").c_str());
  }
  {  // A pickup: a note in the beat before a song loop's start goes to the take's start
    Rig r;
    r.note(20.0, 20.1, 59, 100, 0, PlayedMark::Song, 4 * kBar - 20, 4 * kBar - 1);
    r.note(20.2, 20.3, 60, 100, 0, PlayedMark::Song, 4 * kBar + 18, 4 * kBar + 37);
    CaptureContext x = r.ctx(21.0);
    x.loopStart = 4 * kBar;
    x.loopEnd = 8 * kBar;
    const CaptureResult c = r.capture(21.0, {}, x);
    const Clip* clip = r.doc.song().clip(c.clip);
    const auto v = notesIn(r.doc, c.pattern, r.ch);
    expect(c.notes == 2 && clip && clip->start == 4 * kBar && has(v, 0, 59), ("pickup: kept at the take's start (" + dump(v) + ")").c_str());
  }
}

// ---- 7. the capture mark ----
void testMarks() {
  Rig r;
  r.note(10.0, 10.5, 60);
  r.note(10.5, 11.0, 62);
  CaptureContext x = r.ctx(12.0);
  const CaptureResult c = r.capture(12.0, {}, x);
  const uint32_t up = capturedUpTo(r.doc, PlayedLog::kNoSeq);
  expect(c.notes == 2 && up != PlayedLog::kNoSeq && !newerThan(r.log.newestNoteSeq(), up), "mark: a capture marks what it took (no dot)");
  x.capturedUpTo = up;
  const CaptureResult again = r.capture(12.5, {}, x);
  expect(again.where == CaptureResult::Where::Already && r.doc.history().undoLabel() == "Capture 2 notes", "mark: the same phrase again is already captured (nothing changes)");
  const std::vector<Note> taken = notesIn(r.doc, r.pat, r.ch);
  r.doc.undo();
  const uint32_t back = capturedUpTo(r.doc, PlayedLog::kNoSeq);
  expect(back == PlayedLog::kNoSeq && newerThan(r.log.newestNoteSeq(), back), "mark: undo brings the dot back");
  r.doc.redo();
  expect(notesIn(r.doc, r.pat, r.ch).size() == taken.size() && has(notesIn(r.doc, r.pat, r.ch), 0, 60) && capturedUpTo(r.doc, PlayedLog::kNoSeq) == up,
         "mark: redo brings back the same notes and the mark (the log is not read again)");
  r.doc.undo();
  x.capturedUpTo = capturedUpTo(r.doc, PlayedLog::kNoSeq);
  CaptureOptions q;
  q.quantize = true;
  q.grid = 96;
  const CaptureResult redo = r.capture(13.0, q, x);
  expect(redo.notes == 2 && has(notesIn(r.doc, r.pat, r.ch), 96, 62), "mark: after undo it can be captured again, differently (quantised)");
  // "Everything kept" ignores the mark.
  x.capturedUpTo = capturedUpTo(r.doc, PlayedLog::kNoSeq);
  CaptureOptions all;
  all.what = What::All;
  const CaptureResult e = r.capture(14.0, all, x);
  expect(e.notes == 2 && e.where != CaptureResult::Where::Already, "mark: Everything kept ignores it");
  // New notes after a capture: the dot, and only they are taken.
  Rig n;
  n.note(1.0, 1.2, 60);
  n.capture(2.0);
  n.note(2.5, 2.7, 67);
  CaptureContext y = n.ctx(3.0);
  y.capturedUpTo = capturedUpTo(n.doc, PlayedLog::kNoSeq);
  expect(newerThan(n.log.newestNoteSeq(), y.capturedUpTo), "mark: something new played: the dot");
  const CaptureResult f = n.capture(3.0, {}, y);
  expect(f.notes == 1, "mark: only what is new is taken");
  // A note a recording took is not captured.
  Rig rec;
  PlayedMark m = rec.mark(rec.ch, 60);
  m.recording = 1;
  rec.log.mark(rec.log.append(1.0, rec.in, 0x90, 60, 100), m);
  rec.log.mark(rec.log.append(1.5, rec.in, 0x80, 60, 0), m);
  expect(rec.capture(2.0).where == CaptureResult::Where::Nothing, "mark: a recording's notes are not captured again");
  CaptureContext z = rec.ctx(2.5);
  z.includeRecorded = true;
  expect(rec.capture(2.5, all, z).notes == 1, "mark: Everything kept takes them when that recording was undone");
}

// ---- 10. R6 / R12: placed as played while stopped ----
void testFallback() {
  {  // the pattern that played is gone
    Rig r;
    const ObjectId gone = r.doc.addPattern("Gone");
    r.note(5.0, 5.25, 60, 100, 0, PlayedMark::Pattern, 96, 144, gone);
    r.doc.removePattern(gone);
    const CaptureResult c = r.capture(6.0);
    expect(!c.timed && c.fellBack && has(notesIn(r.doc, r.pat, r.ch), 0, 60), "R6: the pattern is gone: placed as played while stopped");
  }
  {  // the tempo changed since
    Rig r;
    r.note(5.0, 5.25, 60, 100, 0, PlayedMark::Pattern, 96, 144, r.pat);
    r.doc.setParam(songParam(SongParam::Tempo), 100.0);
    const CaptureResult c = r.capture(6.0);
    expect(!c.timed && c.fellBack, "R6: the tempo map changed: not placed by the old ticks");
  }
  {  // notes played while a project loaded: no marks
    Rig r;
    r.log.append(5.0, r.in, 0x90, 60, 100);
    r.log.append(5.5, r.in, 0x80, 60, 0);
    const CaptureResult c = r.capture(6.0);
    expect(c.notes == 1 && !c.timed && !c.fellBack && has(notesIn(r.doc, r.pat, r.ch), 0, 60, 96), "R12: unmarked notes on the selected channel, from the start");
  }
}

// ---- R16: a long performance at once (20,000 notes): written per pass, one undo step, not one edit per note ----
void testLarge() {
  Rig r;
  double t = 100.0;
  for (int i = 0; i < 20000; ++i) {
    const uint8_t k = static_cast<uint8_t>(36 + i % 48);
    r.log.append(t, r.in, 0x90, k, 100);
    r.log.append(t + 0.004, r.in, 0x80, k, 0);
    t += 0.01;
  }
  const size_t steps = r.doc.history().size();
  CaptureOptions all;
  all.what = What::All;
  const CaptureResult c = r.capture(t + 1.0, all);
  expect(c.notes == 20000 && notesIn(r.doc, r.pat, r.ch).size() == 20000 && r.doc.history().size() == steps + 1,
         "R16: 20,000 notes captured at once, one undo step");
}

}  // namespace

// ---- P6 (Q7): notes a recording took: never captured while the recording stands; undone, on asking ----
void testUndoneRecording() {
  Rig r;
  r.doc.addChannel("Before", "gl.synth");  // an edit before the recording: its step is not the recording's
  const size_t from = r.doc.history().position();
  r.doc.beginGroup("record");  // the recording's step (NoteRecorder::edit labels it so)
  r.doc.addChannel("Take", "gl.synth");
  r.doc.endGroup(false);
  PlayedMark m = r.mark(r.ch, 60);
  m.recording = 1;
  r.log.mark(r.log.append(1.0, r.in, 0x90, 60, 100), m);
  r.log.mark(r.log.append(1.5, r.in, 0x80, 60, 0), m);
  noteRecording(r.doc, 0, 0.9, 1.6);
  const auto inEffect = recordingsInEffect(r.doc);
  expect(inEffect.size() == 1 && inEffect[0].first == 0.9 && inEffect[0].second == 1.6, "recorded: only the recording's step gets its window");
  expect(r.doc.stepNote(from - 1, NoteSlot::Recording) == nullptr, "recorded: the edit before it is not noted");
  CaptureOptions all;
  all.what = What::All;
  CaptureContext c = r.ctx(3.0);
  c.recordings = inEffect;
  c.includeRecorded = true;
  expect(r.capture(3.0, {}, c).where == CaptureResult::Where::Nothing && r.capture(3.0, all, c).notes == 0,
         "recorded: the recording stands: its notes are never captured, even when asked");
  r.doc.undo();
  CaptureContext u = r.ctx(3.0);
  u.recordings = recordingsInEffect(r.doc);
  expect(u.recordings.empty(), "recorded: undone, the recording is no longer in effect");
  expect(r.capture(3.0, {}, u).where == CaptureResult::Where::Nothing, "recorded: undone, its notes are still not taken unless asked");
  u.includeRecorded = true;
  const CaptureResult got = r.capture(3.0, {}, u);
  expect(got.notes == 1, "recorded: undone and asked: the last phrase takes them");
  Rig s;
  s.doc.beginGroup("record");
  s.doc.addChannel("Take", "gl.synth");
  s.doc.endGroup(false);
  PlayedMark k = s.mark(s.ch, 62);
  k.recording = 1;
  s.log.mark(s.log.append(1.0, s.in, 0x90, 62, 100), k);
  s.log.mark(s.log.append(1.2, s.in, 0x80, 62, 0), k);
  s.note(2.0, 2.2, 64);  // a note no recording took
  noteRecording(s.doc, 0, 0.9, 1.3);
  s.doc.undo();
  s.doc.redo();  // the recording back: in effect again
  CaptureContext w = s.ctx(3.0);
  w.recordings = recordingsInEffect(s.doc);
  w.includeRecorded = true;
  const CaptureResult back = s.capture(3.0, all, w);
  expect(w.recordings.size() == 1 && back.notes == 1, "recorded: redone, the recording stands again: only the note it did not take");
}

// ---- P6: a linked control moved while the notes played: replayed as a recording records it (automation) ----
void testLinkedControls() {
  auto linkAt = [](Rig& r, double t, ObjectId owner, uint32_t index, double norm, bool recorded = false) {
    PlayedMark m = r.mark(owner, -1);
    m.link = 1;
    m.pattern = static_cast<ObjectId>(index);
    m.pitch = static_cast<int16_t>(std::lround(norm * kLinkScale));
    m.consumed = 1;
    m.recording = recorded ? 1 : 0;
    r.log.mark(r.log.append(t, r.in, 0xB0, 7, static_cast<uint8_t>(norm * 127)), m);
  };
  const uint32_t vol = static_cast<uint32_t>(ChannelParam::Volume);
  {
    Rig r;
    r.note(1.0, 2.0, 60);
    linkAt(r, 1.25, r.ch, vol, 0.25);
    linkAt(r, 1.5, r.ch, vol, 0.75);
    linkAt(r, 5.0, r.ch, vol, 0.5);  // long after the notes: not theirs
    const CaptureResult c = r.capture(6.0);
    const Pattern* p = r.doc.song().pattern(c.pattern);
    const PatternAutomation* lane = p ? findPatternLane(*p, r.ch, vol) : nullptr;
    expect(c.notes == 1 && c.controls == 2 && lane && lane->points.size() >= 2,
           ("linked: the moves made while the notes played are written as the pattern's automation (" + std::to_string(c.controls) + ")").c_str());
    bool quarter = false, threeQ = false;
    if (lane)
      for (const auto& q : lane->points) quarter = quarter || std::fabs(q.value - 0.25) < 0.001, threeQ = threeQ || std::fabs(q.value - 0.75) < 0.001;
    expect(quarter && threeQ, "linked: at the values the link set");
    const size_t at = r.doc.history().position();
    expect(r.doc.undo() && r.doc.history().position() == at - 1 && !(r.doc.song().pattern(c.pattern) && findPatternLane(*r.doc.song().pattern(c.pattern), r.ch, vol)),
           "linked: in the capture's one undo step");
  }
  {  // a move a recording in effect took stays the recording's
    Rig r;
    r.note(1.0, 2.0, 60);
    linkAt(r, 1.5, r.ch, vol, 0.75, true);
    CaptureContext c = r.ctx(6.0);
    c.recordings = {{1.0, 2.0}};
    c.includeRecorded = true;
    expect(r.capture(6.0, {}, c).controls == 0, "linked: a move a recording in effect took is not taken again");
  }
}

// ---- P6b: a capture inside a caller's group (an assistant's call, a batch) marks the step that group makes ----
void testCaptureInGroup() {
  Rig r;
  r.note(1.0, 1.2, 60);
  r.doc.beginGroup("AI: capture");
  const CaptureResult a = r.capture(2.0);
  r.doc.endGroup();
  expect(a.notes == 1 && capturedUpTo(r.doc, PlayedLog::kNoSeq) != PlayedLog::kNoSeq, "group: the capture's mark is on the step the outer group made");
  r.note(3.0, 3.2, 64);
  CaptureOptions bars;
  bars.what = What::Bars;
  bars.bars = 8;
  CaptureContext c = r.ctx(4.0);
  c.capturedUpTo = capturedUpTo(r.doc, PlayedLog::kNoSeq);
  expect(r.capture(4.0, bars, c).notes == 1, "group: the next capture takes only what is new");
  r.doc.beginGroup("AI: nothing");
  r.doc.setStepNoteOnCommit(NoteSlot::Capture, std::make_shared<CaptureNote>());
  r.doc.cancelGroup();
  expect(r.doc.history().position() > 0 && capturedUpTo(r.doc, PlayedLog::kNoSeq) != PlayedLog::kNoSeq, "group: a cancelled group's note goes nowhere");
}

int main() {
  testReplay();
  testPlacement();
  testLoops();
  testMarks();
  testFallback();
  testLarge();
  testUndoneRecording();
  testLinkedControls();
  testCaptureInGroup();
  return finish();
}
