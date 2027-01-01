// Gridline — K-560: the written page of a pattern: staves, voices, chords, stems and accidentals (no drawing code).
//
// Notes (the piano roll's list) in, for each staff and bar the events of one or two voices out, with everything the
// window needs to draw them: steps, accidentals and their columns, heads set aside for seconds, stems, 8va bars.
#pragma once
#include <functional>
#include <vector>
#include "DrumStaff.h"
#include "Notation.h"
#include "NotationSpell.h"

namespace gl::notation {

enum class Clef : uint8_t { Treble = 0, Bass, Alto, Tenor, Drums };
// The step of a staff's middle line: B4 on the treble staff, D3 on the bass staff, C4 and A3 on the alto and tenor
// staff. Its lines are 2 and 4 away. (The drum staff: as on the treble staff, DrumStaff.h.)
constexpr int middleLine(Clef c) { return c == Clef::Bass ? 22 : c == Clef::Alto ? 28 : c == Clef::Tenor ? 26 : 34; }

// The lines and spaces of a key signature on a staff, in the order they are written.
std::vector<int> signatureSteps(Clef c, int fifths);

struct Layout {
  std::vector<Clef> staves{Clef::Treble, Clef::Bass};
  int split = 60;          // two staves: notes from this pitch on the upper one
  int fifths = 0;          // key signature
  bool twoVoices = true;   // write a second voice where notes sound past the next one's start
  Options reading;
  DrumKit kit;             // the drum staff: what the keys play
  std::function<ChordNames(Tick)> chordAt;  // the chord over a tick, as it sounds (none: by the key alone)
  // The notes that sound over an end of what is written here, by their places: 1 from before, 2 on after it (ties go there).
  std::vector<uint8_t> over;
  int by = 0, soundingFifths = 0;           // a part written `by` semitones higher than it sounds: the notes given are the written ones
};

struct PageHead {
  size_t note = 0;
  int pitch = 60;
  Written written;
  int accidental = kNoAccidental;  // drawn
  int accidentalColumn = 0;        // 0: next to the heads, 1, 2 .. further left
  int aside = 0;                   // -1 / 1: on the other side of the stem (a second)
  DrumHead shape = DrumHead::Round;  // (the drum staff)
  bool tieFrom = false, tieTo = false;
};
struct PageEvent {
  Tick start = 0, length = 0;
  Value value = Value::Quarter;
  int dots = 0;
  bool barRest = false;
  int beam = -1, tuplet = -1;  // in its voice
  int voice = 0;               // 0, or 1 (the lower one)
  bool stemUp = true;
  bool moved = false;          // the lower voice's heads stand right of the upper one's (they would touch)
  std::vector<PageHead> heads;  // low to high; none: a rest
};
struct PageBar {
  Tick start = 0, length = 0;
  bool twoVoices = false;
  int octave = 0;  // 1, 2: all of it written that many octaves down under "8va", "15ma"; -1, -2: up over "8vb", "15mb"
  std::vector<PageEvent> events;  // by start, the upper voice first
};
struct PageStaff {
  Clef clef = Clef::Treble;
  std::vector<PageBar> bars;
  std::vector<Tuplet> tuplets[2];
};
// A piece of text over, between or under the staves (a chord's name, a note's word) and how far it reaches from the place of
// its moment, in staff spaces. Texts of one line never touch: where they would, the bar grows (Plate.h).
struct PageText {
  Tick at = 0;
  int line = 0;
  float left = 0, right = 0;
};
// A bar that starts with something of its own (a new key, a new metre): the room for it before the bar's first note, in
// staff spaces, and how much of it is needed at the start of a row, where the key is written anyway.
struct PageRoom {
  Tick at = 0;
  float room = 0, atRow = 0;
};
struct Page {
  Meter meter;
  std::vector<PageRoom> rooms;  // in time order
  std::vector<PageStaff> staves;
  std::vector<PageText> texts;  // in time order
};

Page engrave(const std::vector<Note>& notes, const Meter& meter, int ppq, Tick length, const Layout& l);

// Which notes of a staff are the lower voice (1), else 0. One voice while notes start and end together or follow on.
std::vector<int> splitVoices(const Reading& r, const std::vector<size_t>& which);

}  // namespace gl::notation
