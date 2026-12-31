// Gridline — K-560: how a pitch is written: its staff step and accidental, from the key and the chord over it.
//
// Names lie on a line of fifths (.. Bb F C G D A E B F# ..): a key takes the twelve nearest its own seven, so
// E# is E# in F# major and Cb is Cb in Gb major; a chord takes those that build it from its root.
#pragma once
#include <cstdint>
#include <map>

namespace gl::notation {

// A staff step counts letters: C0 = 0, D0 = 1, .. C4 (middle C) = 28. Accidentals: -2 (double flat) .. 2 (double sharp).
struct Written {
  int step = 28;
  int accidental = 0;
  bool operator==(const Written& o) const { return step == o.step && accidental == o.accidental; }
};
inline constexpr int kNoAccidental = -9;  // none is drawn

// The chord sounding over a note: its root as written (a pitch class, spelled flat or sharp) and its pitch classes.
struct ChordNames {
  int root = -1;  // -1: no chord
  bool flat = false;
  uint16_t tones = 0;
};

// `fifths`: the key signature, -7 flats .. 7 sharps.
Written spell(int pitch, int fifths, const ChordNames& chord = {});
// A part for a transposing instrument: written `by` semitones higher, in a key of `to` sharps (< 0: flats) where the song's
// has `from`. Letter and sign move together by the interval between the two keys, so C# a tone higher is D#, never Eb.
//   * A chord whose root would get a name no chord symbol has (B#, E#, Cb, two sharps) takes the other name of that key, and
//     its notes with it.
//   * Two sharps or flats are written only where the part's own key or chord writes them (F## in G# minor); else the simpler name.
ChordNames transposed(ChordNames chord, int from, int by, int to);
Written spellTransposed(int written, int from, const ChordNames& chord, int by, int to);  // (the key as written, the chord as it sounds)

// A name a person chose (letter 0..6 = C..B with a sign), as it sounds, in a part written `by` semitones higher; and the
// name on the page as it sounds. A name with more than two signs has none: spellAs takes the simpler one, soundingName says so.
Written spellAs(int written, int letter, int accidental, int from, int by, int to);
bool soundingName(const Written& w, int from, int by, int to, int& letter, int& accidental);

// The signature's accidental on a step's letter, and the pitch of a step with an accidental (0..127).
int signatureOn(int step, int fifths);
int pitchOf(int step, int accidental);

// The accidentals drawn in one bar of one staff: one holds for its step to the bar's end; a tied head needs none.
class BarAccidentals {
 public:
  explicit BarAccidentals(int fifths) : fifths_(fifths) {}
  int draw(const Written& w, bool tiedFromBefore);  // kNoAccidental: nothing is drawn

 private:
  int fifths_;
  std::map<int, int> now_;
};

}  // namespace gl::notation
