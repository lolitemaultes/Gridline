// Gridline — K-560: written music from a pattern's notes (the Score window's model; no interface code).
//
// Reads notes, never writes them. Played starts and ends are rounded to the finest shown value, a small gap or
// overlap at the next note is read as none, a beat played in three is a triplet, swung eighths are written straight, and every length is written with the values, dots, ties and rests the
// meter asks for. A note that sounds on past the next one is written on, tied. Each written head names its note by
// its place in the list given (the piano roll's: stepnotes::view), so the window's selection is the piano roll's.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "Types.h"

namespace gl::notation {

enum class Value : uint8_t { Whole = 0, Half, Quarter, Eighth, Sixteenth, ThirtySecond };

struct Meter {
  int num = 4, den = 4;
};

struct Options {
  Value finest = Value::Sixteenth;  // the shortest value written
  bool exactLengths = false;        // on: small gaps and overlaps are written as they are
  bool triplets = true;             // read beats played in three as triplets (not in 6/8 and its kind)
};

struct Head {
  size_t note = 0;  // its place in the list
  int pitch = 60;
  bool tieFrom = false, tieTo = false;  // tied from the event before / to the one after
};

// One chord, note or rest of a bar.
struct Event {
  Tick start = 0, length = 0;  // song of the pattern: ticks from its start
  Value value = Value::Quarter;
  int dots = 0;
  bool barRest = false;  // the rest of an empty bar (drawn in the middle whatever its value)
  int beam = -1;         // events of one beam share a number (-1: none)
  int tuplet = -1;       // Score::tuplets (-1: none): `value` lasts two thirds of itself in one
  std::vector<Head> heads;  // low to high; none: a rest
  bool rest() const { return heads.empty(); }
};

struct Bar {
  Tick start = 0, length = 0;
  std::vector<Event> events;  // in order; their lengths fill the bar
};

// A beat in three (number 3) or six (6).
struct Tuplet {
  Tick start = 0, length = 0;
  int number = 3;
};

struct Score {
  Meter meter;
  std::vector<Tuplet> tuplets;
  std::vector<Bar> bars;
};

// Flags of a written value (0: none), the ticks of a value with its dots.
int flags(Value v);
Tick ticksOf(Value v, int dots, int ppq);
// The written values from `from` to `to` (ticks inside one bar), as lengths: joined by ties for a note.
struct Piece {
  Tick start = 0, length = 0;
  Value value = Value::Quarter;
  int dots = 0;
};
std::vector<Piece> writeSpan(const Meter& m, int ppq, Value finest, Tick from, Tick to, bool rest);
// The bar's beam groups, in ticks: 4/4 = four quarters, 6/8 = two dotted quarters, 7/8 = 2 + 2 + 3 eighths.
std::vector<Tick> beamGroups(const Meter& m, int ppq);

// The notes' rounded places and each beat's reading, so that several voices and staves are written from one reading.
struct Reading {
  struct Span {
    Tick start = 0, end = 0;
    int pitch = 60;
  };
  Meter meter;
  int ppq = 96;
  Value finest = Value::Sixteenth;
  Tick end = 0;  // of the last note
  std::vector<Span> spans;     // a note each, in the list's order
  std::vector<uint8_t> feel;   // a beat each (inside)
};
Reading read(const std::vector<Note>& notes, const Meter& meter, int ppq, const Options& o = {});
// One voice: the notes `which` (places in the list) of the reading, over at least `length` ticks.
Score writeVoice(const Reading& r, const std::vector<size_t>& which, Tick length);

// `length`: the pattern's (at least that many bars are written; notes past it add bars).
Score write(const std::vector<Note>& notes, const Meter& meter, int ppq, Tick length, const Options& o = {});

}  // namespace gl::notation
