// Gridline - K-479 P4: the tempo guess (core/PlayedTempo) on a generated corpus (no recordings): straight 8ths at
// 72, 96, 128 and 174 BPM humanised +-15 ms (accented on the beats), swung 16ths, 8th-note triplets, a pickup, chords;
// rubato and fewer than 8 notes give no guess; the song's tempo within 5 % is kept. Within 1 BPM, the right octave,
// and the downbeat on the first note on a beat. In a capture: an empty project takes the tempo (one undo step), one
// with music keeps its own and gets the notes on the beat grid played; a pickup; "Starts on"; Use N BPM.
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/PlayedCapture.h"
#include "core/PlayedTempo.h"

using namespace gl;
using namespace gl::played;

namespace {

std::mt19937 rng(479);
double jitter(double ms) { return std::uniform_real_distribution<double>(-ms / 1000.0, ms / 1000.0)(rng); }

struct Gen {
  std::vector<PlayedNote> notes;
  void note(double t, int vel, int pitch = 60) {
    PlayedNote n;
    n.on = t;
    n.off = t + 0.1;
    n.velocity = vel;
    n.pitch = pitch;
    notes.push_back(n);
  }
};

// `bars` bars of 4/4 at `bpm`: `per` notes a beat (2: 8ths, 3: triplets, 4: 16ths), the beat accented, `swing` (0..1)
// delaying every second subdivision, humanised by +-`hum` ms.
Gen pattern(double bpm, int per, int bars, double swing = 0, double hum = 15, double t0 = 10.0) {
  Gen g;
  const double T = 60.0 / bpm;
  for (int b = 0; b < bars * 4; ++b)
    for (int s = 0; s < per; ++s) {
      double t = t0 + b * T + s * T / per;
      if (swing > 0 && s % 2 == 1) t += swing * T / per / 2;
      g.note(t + jitter(hum), s == 0 ? (b % 4 == 0 ? 120 : 105) : 60);
    }
  return g;
}

void check(const char* what, const Gen& g, double want, double songBpm = 0) {
  const TempoGuess r = guessTempo(onsetsOf(g.notes), songBpm);
  char buf[200];
  std::snprintf(buf, sizeof buf, "%s: %.2f BPM (wanted %.0f, confidence %.3f)", what, r.ok ? r.bpm : 0.0, want, r.confidence);
  expect(r.ok && std::fabs(r.bpm - want) <= 1.0, buf);
}

// ---- the guess in a capture (played while stopped) ----
struct Rig {
  Document doc{makeEmptySong()};
  ObjectId ch = 0, pat = 0;
  PlayedLog log;
  uint16_t in = 0;
  Rig() {
    ch = doc.addChannel("Keys", "gl.synth");
    pat = doc.song().patterns[0].id;
    in = log.port("Keys");
  }
  void play(const Gen& g) {
    for (const PlayedNote& n : g.notes) {
      log.append(n.on, in, 0x90, static_cast<uint8_t>(n.pitch), static_cast<uint8_t>(n.velocity));
      log.append(n.on + 0.08, in, 0x80, static_cast<uint8_t>(n.pitch), 0);
    }
  }
  CaptureResult capture(double now, CaptureOptions opt = {}) {
    CaptureContext c;
    c.pattern = pat;
    c.fallbackChannel = ch;
    c.now = now;
    c.tempoHash = tempoHash(doc.song());
    return apply(doc, prepare(snapshot(log, now), c, opt), c, opt);
  }
  std::vector<Note> notes(ObjectId p) const {
    std::vector<Note> v = doc.song().pattern(p)->notes.at(ch);
    std::sort(v.begin(), v.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    return v;
  }
};

void testCapture() {
  {  // An empty project takes the tempo played (one undo step with the notes)
    Rig r;
    rng.seed(92);
    const double tempoBefore = r.doc.song().tempo;
    r.play(pattern(92, 2, 4, 0, 10));
    const CaptureResult c = r.capture(30.0);
    const auto v = r.notes(c.pattern);
    expect(c.tempoSet && std::fabs(r.doc.song().tempo - 92) <= 1 && v.size() == 32 && v[0].start == 0 && std::abs(static_cast<int>(v[1].start) - 48) <= 3,
           ("guess: an empty project takes the tempo played (" + std::to_string(r.doc.song().tempo) + " BPM), the 8ths on the grid").c_str());
    r.doc.undo();
    expect(std::fabs(r.doc.song().tempo - tempoBefore) < 1e-9, "guess: one undo takes the tempo back with the notes");
  }
  {  // A project with music keeps its tempo; the notes go on the beat grid played
    Rig r;
    rng.seed(93);
    const ObjectId other = r.doc.addPattern("Other");
    r.doc.setNotes(other, r.ch, {Note(0, 96, 40, 100)}, "music");
    r.doc.setParam(songParam(SongParam::Tempo), 120.0);
    r.play(pattern(92, 2, 4, 0, 10));
    const CaptureResult c = r.capture(30.0);
    const auto v = r.notes(c.pattern);
    expect(!c.tempoSet && r.doc.song().tempo == 120.0 && c.guess.ok && std::fabs(c.guess.bpm - 92) <= 1,
           ("guess: a project with music keeps its tempo; played at about " + std::to_string(c.guess.bpm)).c_str());
    expect(v.size() == 32 && std::abs(static_cast<int>(v[1].start) - 48) <= 3 && std::abs(static_cast<int>(v[2].start) - 96) <= 3,
           ("guess: its notes on the beat grid played (an 8th: 48 ticks, not " + std::to_string(v.size() > 1 ? v[1].start : 0) + ")").c_str());
    played::useTempo(r.doc, c.guess.bpm);
    expect(std::fabs(r.doc.song().tempo - 92) <= 1 && r.doc.history().undoLabel() == "Use 92 BPM", "Use 92 BPM: one undo step");
  }
  {  // A pickup: two 8ths before bar 1 put the phrase a bar on; "Starts on" beat 2
    Rig r;
    rng.seed(94);
    Gen g;
    const double T = 60.0 / 100;
    g.note(10.0 - 0.75 * T, 60);
    g.note(10.0 - 0.25 * T, 60);
    const Gen body = pattern(100, 2, 4, 0, 8, 10.0);
    g.notes.insert(g.notes.end(), body.notes.begin(), body.notes.end());
    r.play(g);
    const CaptureResult c = r.capture(30.0);
    const auto v = r.notes(c.pattern);
    const Tick bar = r.doc.song().barTicks();
    expect(v.size() == 34 && std::abs(static_cast<int>(v[2].start - bar)) <= 3 && std::abs(static_cast<int>(v[0].start - (bar - 72))) <= 3,
           ("pickup: bar 1 on the first note on a beat, the pickup before it (" + std::to_string(v.size() > 2 ? v[2].start : 0) + ")").c_str());
    Rig q;
    rng.seed(95);
    q.play(pattern(100, 2, 4, 0, 8));
    CaptureOptions o;
    o.startsOnBeat = 2;
    const CaptureResult d = q.capture(30.0, o);
    const auto w = q.notes(d.pattern);
    expect(!w.empty() && std::abs(static_cast<int>(w[0].start) - 96) <= 3, "Starts on beat 2: the first note on beat 2");
  }
  {  // No guess (fewer than 8 notes): the song's tempo, from the first note, as before
    Rig r;
    Gen g;
    for (int i = 0; i < 4; ++i) g.note(10.0 + i * 0.5, 100);
    r.play(g);
    const CaptureResult c = r.capture(20.0);
    expect(!c.guess.ok && !c.tempoSet && r.notes(c.pattern).front().start == 0, "no guess: placed at the song's tempo from the first note");
  }
}

}  // namespace

int main() {
  testCapture();
  for (double bpm : {72.0, 96.0, 128.0, 174.0}) check(("straight 8ths at " + std::to_string(static_cast<int>(bpm))).c_str(), pattern(bpm, 2, 4), bpm);
  check("swung 16ths at 100", pattern(100, 4, 4, 0.33), 100);
  check("8th-note triplets at 90", pattern(90, 3, 4), 90);
  check("quarters at 110", pattern(110, 1, 6), 110);
  // Chords: three notes within 30 ms count as one onset.
  {
    Gen c = pattern(120, 2, 4);
    Gen chords;
    for (const PlayedNote& n : c.notes) {
      chords.note(n.on, n.velocity, 60);
      chords.note(n.on + 0.008, n.velocity, 64);
      chords.note(n.on + 0.017, n.velocity, 67);
    }
    expect(onsetsOf(chords.notes).size() == c.notes.size(), "chords: notes within 30 ms are one onset");
    check("chords in 8ths at 120", chords, 120);
  }
  // A pickup: two notes on the last 8th offbeats before bar 1.
  {
    const double bpm = 100, T = 0.6;
    Gen p;
    p.note(10.0 - 0.75 * T, 70);
    p.note(10.0 - 0.25 * T, 70);
    Gen body = pattern(bpm, 2, 4, 0, 10, 10.0);
    for (const PlayedNote& n : body.notes) p.notes.push_back(n);
    const TempoGuess r = guessTempo(onsetsOf(p.notes));
    expect(r.ok && std::fabs(r.bpm - bpm) <= 1.0 && std::fabs(r.downbeat - body.notes.front().on) < 0.001,
           ("pickup: the downbeat is the first note on a beat (" + std::to_string(r.downbeat) + ")").c_str());
  }
  // Rubato: no steady beat.
  {
    Gen r;
    double t = 10.0;
    std::uniform_real_distribution<double> gap(0.18, 1.1);
    for (int i = 0; i < 40; ++i) {
      r.note(t, 90);
      t += gap(rng);
    }
    const TempoGuess g = guessTempo(onsetsOf(r.notes));
    expect(!g.ok, ("rubato: no guess (confidence " + std::to_string(g.confidence) + ")").c_str());
  }
  // Robust to the humanising: ten different takes of each straight-8ths tempo.
  for (double bpm : {72.0, 96.0, 128.0, 174.0}) {
    int good = 0;
    std::string got;
    for (unsigned seed = 1; seed <= 10; ++seed) {
      rng.seed(seed * 7919u);
      const TempoGuess r = guessTempo(onsetsOf(pattern(bpm, 2, 4).notes));
      if (r.ok && std::fabs(r.bpm - bpm) <= 1.0) ++good;
      else got += " " + std::to_string(r.ok ? r.bpm : 0.0);
    }
    expect(good == 10, ("ten takes at " + std::to_string(static_cast<int>(bpm)) + " BPM: " + std::to_string(good) + " within 1 BPM" + got).c_str());
  }
  // Too little to go on.
  expect(!guessTempo(onsetsOf(pattern(100, 1, 1).notes)).ok, "fewer than 8 notes: no guess");
  {
    Gen s;
    for (int i = 0; i < 10; ++i) s.note(10.0 + i * 0.25, 100);  // 10 notes in 2.25 s
    expect(!guessTempo(onsetsOf(s.notes)).ok, "under 3 seconds: no guess");
  }
  // The song's tempo within 5 % of the best: kept.
  {
    // (played a little under the song's 120: its tempo fits about as well as the exact one)
    rng.seed(479);
    const TempoGuess g = guessTempo(onsetsOf(pattern(119.6, 2, 2).notes), 120);
    expect(g.ok && g.songTempo && g.bpm == 120, ("the song's 120 BPM kept for playing at 119.6 (" + std::to_string(g.bpm) + ")").c_str());
    const TempoGuess h = guessTempo(onsetsOf(pattern(120, 2, 4, 0, 5).notes), 96);
    expect(h.ok && !h.songTempo && std::fabs(h.bpm - 120) <= 1, "a song tempo far off is not kept");
  }
  return finish();
}
