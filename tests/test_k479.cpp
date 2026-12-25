// Gridline - K-479 P1: the played log (core/PlayedLog), everything played kept for a while. Pure, on simulated
// input:
//   1. the ring: wrap-around, time expiry, keepMinutes; thinning (bend / pressure / CC 74 one value per 4 ms, the
//      last value before a pause or a note-off kept); notes, the pedal and program changes never thinned;
//   2. two feeders, nothing twice: an input's note is logged by its driver thread and only marked by the
//      interface; a note played inside Gridline is logged by the interface on the same clock;
//   3. the last phrase across two channels and two inputs; the 4 s pause rule; held notes end at "now";
//   9. the settings (capture.keepMinutes, capture.enabled) persist, and the log follows them;
//   R10: the score logger's notes from the played log are the old score log's for the same input.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Keymap.h"
#include "core/TrackerKeys.h"
#include "core/MenuParity.h"
#include "core/Midi2Ump.h"
#include "core/PlayedLog.h"
#include "core/Settings.h"

using namespace gl;

namespace {

int count(const std::vector<PlayedEvent>& v, int kind) {
  return static_cast<int>(std::count_if(v.begin(), v.end(), [&](const PlayedEvent& e) { return e.kind() == kind; }));
}

PlayedMark markFor(ObjectId ch, int pitch = -1) {
  PlayedMark m;
  m.channel = ch;
  m.pitch = static_cast<int16_t>(pitch);
  return m;
}

// ---- 1. the ring ----
void testRing() {
  PlayedLog log(1);  // rounded up to the smallest ring
  expect(log.capacity() == PlayedLog::kMinCapacity, "ring: a capacity rounds up to a power of two (at least the minimum)");
  PlayedLog big(PlayedLog::kDefaultCapacity + 1);
  expect(big.capacity() == 2 * PlayedLog::kDefaultCapacity, "ring: rounds up, not down");

  const uint16_t in = log.port("Keys");
  expect(in == 1 && log.port("Keys") == 1 && log.port("Pads") == 2 && log.portName(1) == "Keys" && log.port("") == 0,
         "ring: input names get small numbers (0 = inside Gridline)");
  // Wrap-around: more notes than the ring holds; the newest are kept, oldest first.
  const size_t n = log.capacity() + 1000;
  for (size_t i = 0; i < n; ++i) log.append(1.0 + static_cast<double>(i) * 1e-4, in, i % 2 ? 0x80 : 0x90, 60, i % 2 ? 0 : 100);
  auto ev = log.events(0, 100);
  expect(ev.size() == log.capacity(), "ring: holds exactly its capacity after wrapping");
  expect(!ev.empty() && ev.front().seq == 1000 && ev.back().seq == n - 1, "ring: the oldest are the ones overwritten");
  bool ordered = true;
  for (size_t i = 1; i < ev.size(); ++i) ordered = ordered && ev[i - 1].t <= ev[i].t;
  expect(ordered, "ring: read oldest first");
  expect(log.written() == n, "ring: counts every event written");

  // Time expiry: keepSeconds skips older events at read time.
  PlayedLog k;
  k.keepSeconds = 120;  // two minutes
  const uint16_t p = k.port("Keys");
  for (int s = 0; s <= 600; s += 10) k.append(static_cast<double>(s), p, 0x90, 60, 100);
  auto recent = k.events(0, 600);
  expect(!recent.empty() && recent.front().t >= 480 && recent.size() == 13, "expiry: only the last keepMinutes are read (120 s: 13 of 61)");
  k.keepSeconds = 600;
  expect(k.events(0, 600).size() == 61, "expiry: a longer keep reads them all again (nothing was deleted)");
  expect(k.events(100, 200).size() == 11, "expiry: a window reads only its own events");
  expect(!k.shorterThanKeep(600), "expiry: a ring that has not wrapped holds the whole keep");
  PlayedLog small(1);
  small.keepSeconds = 600;
  for (size_t i = 0; i < small.capacity() + 5; ++i) small.append(500.0 + static_cast<double>(i) * 1e-3, 1, 0x90, 60, 100);
  expect(small.shorterThanKeep(600.0), "expiry: a ring that wrapped within the keep says it holds less");

  // Never kept: clock, active sensing, time code, sysex, running data bytes.
  PlayedLog z;
  for (uint8_t s : {0xF8, 0xFE, 0xF1, 0xF0, 0xFA, 0x40}) z.append(1.0, 1, s, 0, 0);
  expect(z.events(0, 10).empty(), "door: clock, active sensing, time code, sysex and data bytes are never kept");
  z.enabled = false;
  z.append(1.0, 1, 0x90, 60, 100);
  expect(z.events(0, 10).empty(), "door: nothing is kept while listening is off");
  z.enabled = true;
  z.append(1.0, 1, 0x90, 60, 100);
  z.clear();
  expect(z.events(0, 10).empty() && z.written() == 0, "clear: forgets everything");
}

void testThinning() {
  PlayedLog log;
  const uint16_t in = log.port("Keys");
  // 100 ms of pitch bend every 1 ms on channel 1: one value per 4 ms.
  for (int ms = 0; ms < 100; ++ms) log.append(1.0 + ms * 0.001, in, 0xE1, 0, static_cast<uint8_t>(ms));
  auto ev = log.events(0, 10);
  const int bends = count(ev, 0xE0);
  expect(bends >= 25 && bends <= 26, ("thinning: bend every 1 ms keeps one value per 4 ms (" + std::to_string(bends) + " of 100)").c_str());
  bool spaced = true;
  std::vector<double> times;
  for (const auto& e : ev)
    if (e.kind() == 0xE0 && !(e.flags & PlayedEvent::kHeldBack)) times.push_back(e.t);
  for (size_t i = 1; i < times.size(); ++i) spaced = spaced && times[i] - times[i - 1] >= PlayedLog::kThinSeconds - 1e-9;
  expect(spaced, "thinning: the kept values are at least 4 ms apart");
  expect(!ev.empty() && ev.back().d2 == 99, "thinning: the newest value is always read (held back, not lost)");

  // The last value before a note-off is kept: a note, bend moving under it, the note let go 1 ms after the last move.
  PlayedLog n;
  const uint16_t k = n.port("Keys");
  n.append(2.0, k, 0x90, 64, 100);
  for (int ms = 0; ms < 10; ++ms) n.append(2.0 + ms * 0.001, k, 0xE0, 0, static_cast<uint8_t>(50 + ms));
  n.append(2.0105, k, 0x80, 64, 0);
  auto nv = n.events(0, 10);
  size_t off = 0;
  for (size_t i = 0; i < nv.size(); ++i)
    if (nv[i].noteOff()) off = i;
  expect(off > 0 && nv[off - 1].kind() == 0xE0 && nv[off - 1].d2 == 59, "thinning: the last bend before the note-off is kept, before it");
  // ... and the value held before a pause (no newer value for a while) is kept when the stream moves again.
  PlayedLog q;
  const uint16_t qk = q.port("Keys");
  q.append(3.0, qk, 0xD0, 10, 0);
  q.append(3.002, qk, 0xD0, 20, 0);  // held back
  q.append(3.5, qk, 0xD0, 30, 0);    // half a second later
  auto qv = q.events(0, 10);
  expect(count(qv, 0xD0) == 3 && qv[1].d1 == 20, "thinning: the value held through a pause is kept");

  // Per stream: two channels' bends, poly pressure per key, CC 74 thin each on their own.
  PlayedLog s;
  const uint16_t sk = s.port("Keys");
  for (int ms = 0; ms < 8; ++ms) {
    const double t = 4.0 + ms * 0.001;
    s.append(t, sk, 0xE0, 0, 1);
    s.append(t, sk, 0xE1, 0, 2);
    s.append(t, sk, 0xA0, 60, 3);
    s.append(t, sk, 0xA0, 61, 4);
    s.append(t, sk, 0xB0, 74, 5);
  }
  auto sv = s.events(0, 10);
  expect(count(sv, 0xE0) == 2 * 3 && count(sv, 0xA0) == 2 * 3 && count(sv, 0xB0) == 3,
         ("thinning: per stream (each channel's bend, each key's pressure, CC 74): " + std::to_string(count(sv, 0xE0)) + " " +
          std::to_string(count(sv, 0xA0)) + " " + std::to_string(count(sv, 0xB0)))
             .c_str());

  // Never thinned: notes, the pedal, program changes, other controllers.
  PlayedLog v;
  const uint16_t vk = v.port("Keys");
  for (int i = 0; i < 20; ++i) {
    const double t = 5.0 + i * 0.0005;
    v.append(t, vk, 0x90, static_cast<uint8_t>(40 + i), 90);
    v.append(t, vk, 0xB0, 64, i % 2 ? 127 : 0);
    v.append(t, vk, 0xC0, static_cast<uint8_t>(i), 0);
    v.append(t, vk, 0xB0, 1, static_cast<uint8_t>(i));
  }
  auto vv = v.events(0, 10);
  expect(count(vv, 0x90) == 20 && count(vv, 0xC0) == 20 && count(vv, 0xB0) == 40, "never thinned: notes, the pedal, program changes, other controllers");

  // "Keep expression" off: notes, the pedal and program changes only.
  PlayedLog e;
  e.keepExpression = false;
  const uint16_t ek = e.port("Keys");
  e.append(6.0, ek, 0x90, 60, 100);
  e.append(6.0, ek, 0xE0, 0, 64);
  e.append(6.0, ek, 0xD0, 30, 0);
  e.append(6.0, ek, 0xB0, 74, 30);
  e.append(6.0, ek, 0xB0, 1, 30);
  e.append(6.0, ek, 0xB0, 64, 127);
  e.append(6.0, ek, 0xC0, 3, 0);
  auto evx = e.events(0, 10);
  expect(evx.size() == 3, "keep expression off: the note, the pedal and the program change only");

  // MIDI 2.0: a 16-bit velocity kept beside the note; per-note pitch bend thinned per note.
  PlayedLog u;
  const uint16_t uk = u.port("MIDI 2 Keys");
  u.appendUmp(7.0, uk, static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::NoteOn), 2, 0x92, 60, 101, 0xCAFE, 0, false);
  for (int ms = 0; ms < 8; ++ms)
    u.appendUmp(7.0 + ms * 0.001, uk, static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::PerNotePitchBend), 2, 0, 60, 0,
                0x80000000u + static_cast<uint32_t>(ms), 0, true);
  u.appendUmp(7.009, uk, static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::NoteOff), 2, 0x82, 60, 0, 0, 0, false);
  auto uv = u.events(0, 10);
  const auto on = std::find_if(uv.begin(), uv.end(), [](const PlayedEvent& x) { return x.noteOn(); });
  expect(on != uv.end() && on->hi == 0xCAFE && (on->flags & PlayedEvent::kUmp), "MIDI 2.0: the note keeps its 16-bit velocity");
  const int perNote = static_cast<int>(std::count_if(uv.begin(), uv.end(), [](const PlayedEvent& x) { return x.flags & PlayedEvent::kPerNote; }));
  const auto lastPn = std::find_if(uv.rbegin(), uv.rend(), [](const PlayedEvent& x) { return x.flags & PlayedEvent::kPerNote; });
  expect(perNote == 3 && lastPn != uv.rend() && lastPn->hi == 0x80000007u && lastPn->channel() == 2 && lastPn->d1 == 60,
         ("MIDI 2.0: per-note bend thinned per note, its last value before the note-off kept (" + std::to_string(perNote) + ")").c_str());
}

// ---- 2. two feeders ----
void testFeeders() {
  PlayedLog log;
  const uint16_t in = log.port("Keys");
  // An input's note: its driver thread logs it, the interface marks it (the channel it played) and adds nothing.
  const uint32_t seq = log.append(10.0, in, 0x90, 60, 100);
  const uint32_t got = log.interfaceNote(10.016, seq, 62, 100, markFor(7, 62));
  auto ev = log.events(0, 100);
  expect(got == seq && ev.size() == 1, "dedupe: an input's note is kept once (the driver's), the interface only marks it");
  const PlayedMark* m = log.markOf(seq);
  expect(m && m->channel == 7 && m->pitch == 62, "dedupe: the mark says the channel and pitch it played");
  const uint32_t offSeq = log.append(10.5, in, 0x80, 60, 0);
  log.interfaceNote(10.52, offSeq, 62, 0, markFor(7, 62));
  // A note played inside Gridline (the typing keys): the interface logs it, on the drivers' clock.
  log.interfaceNote(10.25, PlayedLog::kNoSeq, 72, 90, markFor(8));
  log.interfaceNote(10.75, PlayedLog::kNoSeq, 72, 0, markFor(8));
  ev = log.events(0, 100);
  expect(ev.size() == 4, "dedupe: two input events and two typed ones, nothing twice");
  expect(ev.size() == 4 && ev[1].port == 0 && (ev[1].flags & PlayedEvent::kInternal) && ev[1].t == 10.25 && ev[2].port == in,
         "same clock: the typed note sits between the input's note-on and note-off by time");
  auto notes = played::notesOf(log, ev, 1, 100);
  expect(notes.size() == 2 && notes[0].channel == 7 && notes[0].pitch == 62 && notes[1].channel == 8 && notes[1].pitch == 72,
         "dedupe: two notes come out, each on the channel it played");
  // An event no one marked (played while a project loaded) falls back to the selected channel, heard while stopped.
  PlayedLog l2;
  const uint16_t k = l2.port("Keys");
  l2.append(1.0, k, 0x90, 50, 80);
  l2.append(1.5, k, 0x80, 50, 0);
  auto ln = played::notesOf(l2, l2.events(0, 10), 33, 10);
  expect(ln.size() == 1 && ln[0].channel == 33 && !ln[0].marked && ln[0].at.mode == PlayedMark::Stopped,
         "load: an unmarked note goes to the fallback channel, heard while stopped");
  // A note used as a control (a template button): left out, with its note-off.
  PlayedLog l3;
  const uint16_t k3 = l3.port("Keys");
  PlayedMark used;
  used.consumed = 1;
  l3.mark(l3.append(1.0, k3, 0x90, 36, 100), used);
  l3.append(1.1, k3, 0x80, 36, 0);
  expect(played::notesOf(l3, l3.events(0, 10), 1, 10).empty(), "a note used as a control is not a played note");
}

// ---- 3. the last phrase ----
void testPhrase() {
  PlayedLog log;
  const uint16_t a = log.port("Keys A"), b = log.port("Keys B");
  auto note = [&](uint16_t port, int midiCh, ObjectId ch, int pitch, double on, double off) {
    log.mark(log.append(on, port, static_cast<uint8_t>(0x90 | midiCh), static_cast<uint8_t>(pitch), 100), markFor(ch, pitch));
    if (off >= 0) log.mark(log.append(off, port, static_cast<uint8_t>(0x80 | midiCh), static_cast<uint8_t>(pitch), 0), markFor(ch, pitch));
  };
  // An old phrase, a pause over 4 s, then the last phrase: two inputs, two channels, overlapping.
  note(a, 0, 1, 40, 1.0, 1.5);
  note(a, 0, 1, 41, 2.0, 2.5);
  note(a, 0, 1, 60, 8.0, 8.4);   // (5.5 s later)
  note(b, 3, 2, 36, 8.2, 8.3);   // the other input, another channel
  note(a, 0, 1, 62, 11.0, 11.3);  // 2.6 s after the last note ended: the same phrase
  note(b, 3, 2, 38, 12.0, -1);   // still held
  const double now = 13.0;
  auto notes = played::notesOf(log, log.events(0, now), 99, now);
  auto ph = played::lastPhrase(notes, now);
  expect(ph.size() == 4, ("phrase: the last phrase across two inputs and two channels (" + std::to_string(ph.size()) + " notes)").c_str());
  expect(ph.size() == 4 && ph[0].pitch == 60 && ph[1].pitch == 36 && ph[1].channel == 2 && ph[3].pitch == 38,
         "phrase: in the order played, each on its channel");
  expect(ph.size() == 4 && ph[3].held && ph[3].off == now, "phrase: a note still held ends at now");
  // The 4 s rule: exactly 4 s of pause keeps the phrase together; a little more splits it.
  PlayedLog g;
  const uint16_t gk = g.port("Keys");
  auto gn = [&](double on, double off) {
    g.append(on, gk, 0x90, 60, 100);
    g.append(off, gk, 0x80, 60, 0);
  };
  gn(1.0, 1.5);
  gn(5.5, 6.0);  // 4.0 s after
  gn(10.01, 10.5);  // 4.01 s after
  auto gp = played::lastPhrase(played::notesOf(g, g.events(0, 20), 1, 20), 20);
  expect(gp.size() == 1 && gp[0].on == 10.01, "phrase: a pause over 4 s ends a phrase");
  g.clear();
  gn(1.0, 1.5);
  gn(5.5, 6.0);
  auto gp2 = played::lastPhrase(played::notesOf(g, g.events(0, 20), 1, 20), 20);
  expect(gp2.size() == 2, "phrase: a pause of exactly 4 s does not");
  // A recording's notes are left out.
  PlayedLog r;
  const uint16_t rk = r.port("Keys");
  PlayedMark rec = markFor(1);
  rec.recording = 1;
  r.mark(r.append(1.0, rk, 0x90, 60, 100), rec);
  r.mark(r.append(1.2, rk, 0x80, 60, 0), rec);
  r.mark(r.append(1.4, rk, 0x90, 64, 100), markFor(1));
  r.mark(r.append(1.6, rk, 0x80, 64, 0), markFor(1));
  auto rp = played::lastPhrase(played::notesOf(r, r.events(0, 5), 1, 5), 5);
  expect(rp.size() == 1 && rp[0].pitch == 64, "phrase: a note a recording took is not captured again");
}

// ---- 9. settings ----
void testSettings() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "gl_k479_settings";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string path = (dir / "settings.json").string();
  Settings s;
  expect(s.getBool("capture.enabled") && played::keepMinutesOf(s) == 10 && s.getBool("capture.keepExpression"),
         "settings: listening on, 10 minutes, expression kept by default");
  expect(s.set("capture.keepMinutes", 30) && s.set("capture.enabled", false) && s.save(path), "settings: saved");
  Settings t;
  expect(t.load(path) && played::keepMinutesOf(t) == 30 && !t.getBool("capture.enabled"), "settings: keepMinutes and enabled come back");
  PlayedLog log;
  played::applySettings(log, t);
  expect(!log.enabled && std::fabs(log.keepSeconds - 1800) < 1e-9, "settings: the log follows them (30 minutes, not listening)");
  t.set("capture.keepMinutes", 7);
  expect(played::keepMinutesOf(t) == 10, "settings: a value that is not a choice reads as 10 minutes");
  expect(played::capacityFor(2) == PlayedLog::kDefaultCapacity / 4 && played::capacityFor(5) == PlayedLog::kDefaultCapacity / 2 &&
             played::capacityFor(10) == PlayedLog::kDefaultCapacity && played::capacityFor(60) == PlayedLog::kDefaultCapacity,
         "settings: the ring's size for the keep (2 minutes a quarter)");
  fs::remove_all(dir);
}

// ---- R10: the score logger ----
void testScoreLogger() {
  // A fixed input: notes on one input and channel, some overlapping, one still held.
  struct In {
    double t;
    int pitch, vel;  // vel 0 = off
  };
  const std::vector<In> input = {{100.0, 60, 100}, {100.4, 64, 90}, {100.5, 60, 0}, {101.0, 67, 80}, {101.2, 64, 0},
                                 {101.25, 60, 70}, {101.9, 67, 0}, {102.0, 60, 0}, {103.0, 72, 110}};
  ops::ScoreLog old;
  PlayedLog log;
  const uint16_t k = log.port("Keys");
  for (const In& e : input) {
    if (e.vel) old.noteOn(e.t, e.pitch, e.vel);
    else old.noteOff(e.t, e.pitch);
    log.append(e.t, k, e.vel ? 0x90 : 0x80, static_cast<uint8_t>(e.pitch), static_cast<uint8_t>(e.vel));
  }
  const double now = 103.5;
  for (double seconds : {60.0, 300.0, 3.0}) {
    const auto a = ops::scoreLogNotes(old, now, seconds, 120, 96);
    const auto b = ops::scoreLogNotes(played::notesOf(log, log.events(0, now), 1, now), now, seconds, 120, 96);
    bool same = a.size() == b.size();
    for (size_t i = 0; same && i < a.size(); ++i)
      same = a[i].start == b[i].start && a[i].length == b[i].length && a[i].pitch == b[i].pitch && a[i].velocity == b[i].velocity;
    expect(same && !a.empty(), ("score logger: the same notes from the played log (last " + std::to_string(static_cast<int>(seconds)) + " s, " +
                                std::to_string(a.size()) + " notes)")
                                   .c_str());
  }
  // ... and into a pattern as before.
  Document d1(makeEmptySong()), d2(makeEmptySong());
  const ObjectId ch = d1.addChannel("Keys", "gl.synth");
  d2.addChannel("Keys", "gl.synth");  // (the same id)
  const ObjectId pat = d1.song().patterns.front().id;
  const int n1 = ops::dumpScoreLog(d1, pat, ch, old, now, 300, false);
  const int n2 = ops::dumpScoreLog(d2, pat, ch, played::notesOf(log, log.events(0, now), 1, now), now, 300, false);
  const auto& p1 = d1.song().pattern(pat)->notes.at(ch);
  const auto& p2 = d2.song().pattern(pat)->notes.at(ch);
  bool same = n1 == n2 && p1.size() == p2.size();
  for (size_t i = 0; same && i < p1.size(); ++i) same = p1[i].start == p2[i].start && p1[i].length == p2[i].length && p1[i].pitch == p2[i].pitch;
  expect(same && n1 == 5, "score logger: \"Put the notes played in the last 5 minutes\" writes the same notes");
}

// ---- P5: Capture's keys: Studio Ctrl+Alt+R; the Tracker none (its Ctrl+Alt+R is Clean up, Ctrl+Alt+Shift+R
// Record), but a person can give it one there and it runs Capture ----
void testTrackerKey() {
  using namespace keys;
  Keymap s;
  s.setProfile(Profile::Studio);
  const auto& sb = s.bindings("transport.capture");
  expect(sb.size() == 1 && sb[0].key == Key::R && sb[0].mods == (kCtrl | kAlt), "keys: Studio's Capture is Ctrl+Alt+R");
  Keymap k;
  k.setProfile(Profile::Tracker);
  expect(k.bindings("transport.capture").empty(), "keys: the Tracker's Capture has no key of its own");
  // A chord nothing in the Tracker set uses (its commands, and its pattern editor's own keys), bound by the person:
  // it runs Capture, and stays after a reload.
  auto ownKey = [](const Chord& c) {
    for (const trackerkeys::Row& row : trackerkeys::rows())
      for (const std::string& s : row.chords) {
        if (parse(s) == c) return true;
      }
    // The pattern editor reads its jump keys (F9 to F12) with any modifier held.
    return c.key == Key::F9 || c.key == Key::F10 || c.key == Key::F11 || c.key == Key::F12;
  };
  Chord free{};
  for (Key c : {Key::Y, Key::Q, Key::J, Key::G, Key::V, Key::B})
    if (free.key == Key{} && !ownKey(Chord{c, static_cast<uint8_t>(kCtrl | kAlt | kShift)}) &&
        k.conflicts("transport.capture", Chord{c, static_cast<uint8_t>(kCtrl | kAlt | kShift)}).empty() &&
        k.shadows("transport.capture", Chord{c, static_cast<uint8_t>(kCtrl | kAlt | kShift)}).empty())
      free = Chord{c, static_cast<uint8_t>(kCtrl | kAlt | kShift)};
  expect(free.key != Key{}, ("keys: a free chord for Capture in the Tracker (" + format(free) + ")").c_str());
  const auto lost = k.assign("transport.capture", free);
  const auto hits = k.lookup(Context::Global, free);
  expect(lost.empty() && hits.size() == 1 && std::string(hits[0]->id) == "transport.capture" && k.allConflicts().empty(),
         "keys: bound in the Tracker, that chord runs Capture and nothing else loses a key");
  Keymap r;
  r.setProfile(Profile::Tracker);
  r.load(k.serialize());
  expect(r.bindings("transport.capture").size() == 1 && r.bindings("transport.capture")[0] == free, "keys: the person's key is kept (saved and loaded)");
  std::printf("# the Tracker's free chord used: %s\n", format(free).c_str());
}

// K-573: anyFresh() says what freshNotes() > 0 says, for any log: times out of order, control changes and per-note
// values between the notes, notes a recording or a control took, older than the keep, a mark at any seq, a full ring.
void testAnyFresh() {
  uint32_t x = 12345;
  auto rnd = [&x](int n) {
    x = x * 1664525u + 1013904223u;
    return static_cast<int>((x >> 8) % static_cast<uint32_t>(n));
  };
  int asked = 0, differ = 0, yes = 0;
  for (int round = 0; round < 60; ++round) {
    PlayedLog log(PlayedLog::kMinCapacity);
    log.keepSeconds = 120;
    std::vector<uint32_t> seqs{PlayedLog::kNoSeq};
    const int n = round == 0 ? static_cast<int>(PlayedLog::kMinCapacity) + 500 : 1 + rnd(400);
    const int taken = rnd(4);  // 0 none .. 3 nearly all notes taken
    for (int i = 0; i < n; ++i) {
      const double t = 1000.0 * i / n + rnd(100) * 0.01;
      const int what = rnd(6);
      const uint32_t s = what == 0 ? log.append(t, 0, 0xB0, 74, static_cast<uint8_t>(rnd(128)))
                                   : log.append(t, 0, what < 4 ? 0x90 : 0x80, static_cast<uint8_t>(rnd(128)), 100);
      if (s == PlayedLog::kNoSeq) continue;
      if (rnd(20) == 0 || i > n - 5) seqs.push_back(s);
      if (rnd(3) < taken || (taken == 3 && rnd(50) != 0)) {
        PlayedMark m;
        m.recording = rnd(2) ? 1 : 0;
        m.consumed = m.recording ? 0 : 1;
        log.mark(s, m);
      }
    }
    for (uint32_t after : seqs)
      for (double now : {500.0, 1000.0, 1090.0, 1121.5, 1300.0}) {
        const bool want = log.freshNotes(after, now) > 0;
        ++asked, yes += want ? 1 : 0, differ += log.anyFresh(after, now) != want ? 1 : 0;
      }
  }
  char why[160];
  std::snprintf(why, sizeof why, "anyFresh: the same answer as counting them (%d asked, %d with fresh notes, %d differ)", asked, yes, differ);
  expect(asked > 1000 && yes > asked / 20 && yes < asked && differ == 0, why);
}

}  // namespace

int main() {
  testRing();
  testThinning();
  testFeeders();
  testPhrase();
  testSettings();
  testScoreLogger();
  testTrackerKey();
  testAnyFresh();
  return finish();
}
