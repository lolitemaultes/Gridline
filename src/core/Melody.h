// Gridline — K-102: the melody generator. Rule-based and original (no services, no learned data): it
// writes a melody over the song's chords (core/Harmony.h) in the key, shaped by a few controls.
//
// Rules, in order:
//   1. Rhythm: each bar is filled with rhythm cells of the chosen family (straight, swing, syncopated,
//      dotted, triplet), the cells picked by how many notes a beat Density asks for; a phrase ends on a
//      held note and a rest.
//   2. Pitch: the Contour curve (arch, rise, fall, wave, free) mapped into the Range gives a target per
//      note; candidates are scale notes within a fifth of the last note; a chord tone on a strong beat,
//      closeness to the target, steps and a leap answered by a step back score; long leaps cost (less
//      with Leaps); a repeated pitch costs a little; the leading tone rises to the root. On strong beats
//      a share of the notes (Chord tones) must be chord tones. A seeded pick among the best three.
//   3. Motif: with Repeat, later phrases reuse the first phrase's rhythm and its interval shape, moved
//      onto the new chords; strong beats are then fitted to chord tones again.
//   4. Cadence: the last note of each phrase is the root or the third of the chord under it.
//   5. Velocity: strong beats louder, offbeats softer, a little seeded variation.
// The same settings and seed give the same notes on every computer (own random numbers, no library
// distributions).
#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "Types.h"

namespace gl::melody {

enum class Rhythm : uint8_t { Straight = 0, Swing, Syncopated, Dotted, Triplet, Count };
enum class Length : uint8_t { Short = 0, Mixed, Long, Count };
enum class Contour : uint8_t { Arch = 0, Rise, Fall, Wave, Free, Count };

const char* rhythmName(Rhythm r);
const char* lengthName(Length l);
const char* contourName(Contour c);

struct Settings {
  int low = 60, high = 84;  // range (MIDI notes, inclusive)
  Rhythm rhythm = Rhythm::Straight;
  double density = 0.45;    // 0..1: one note a bar .. sixteenths
  Length length = Length::Mixed;
  Contour contour = Contour::Arch;
  int phraseBars = 2;       // 1, 2, 4 or 8
  double chordTones = 0.7;  // 0..1: share of strong-beat notes on chord tones
  double leaps = 0.3;       // 0..1: how freely wider intervals come
  double repeat = 0.4;      // 0..1: how often later phrases reuse the first phrase's motif
  uint32_t seed = 1;
  bool operator==(const Settings& o) const {
    return low == o.low && high == o.high && rhythm == o.rhythm && density == o.density && length == o.length && contour == o.contour &&
           phraseBars == o.phraseBars && chordTones == o.chordTones && leaps == o.leaps && repeat == o.repeat && seed == o.seed;
  }
  bool operator!=(const Settings& o) const { return !(*this == o); }
};

// A chord under the melody: its span (in the melody's own time) and its pitch classes.
struct ChordSpan {
  Tick start = 0, end = 0;
  int root = 0;                 // pitch class
  int third = -1;               // pitch class of its third (-1: none, a suspension)
  std::array<bool, 12> tones{};  // its pitch classes
};

struct Context {
  Tick start = 0, end = 0;  // the stretch to fill
  int ppq = 96;
  Tick beat = 96, bar = 384;  // one meter for the stretch
  int keyRoot = 0, keyScale = 1;  // tools::scales() index (0 chromatic: treated as major)
  std::vector<ChordSpan> chords;  // sorted; where none sounds the key's tonic triad is used
};

// The melody's notes (start, length, pitch, velocity), in time order. Settings are clamped.
std::vector<Note> generate(const Context& c, const Settings& s);

// Measures (tests and the panel's readout): the share of notes on strong beats that are chord tones.
double strongBeatChordShare(const Context& c, const std::vector<Note>& notes);

}  // namespace gl::melody
