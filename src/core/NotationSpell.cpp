// Gridline — K-560: pitch spelling. See NotationSpell.h.
#include "NotationSpell.h"
#include <algorithm>
#include <cstddef>

namespace gl::notation {

namespace {
constexpr int kSemitone[7] = {0, 2, 4, 5, 7, 9, 11};  // C D E F G A B
constexpr int kLetter[7] = {3, 0, 4, 1, 5, 2, 6};     // F C G D A E B, in fifths

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int mod(int a, int b) { return a - floorDiv(a, b) * b; }

// The place on the line of fifths (C = 0) of pitch class `pc` in the twelve places from `low`.
int fifthIn(int pc, int low) { return low + mod(pc * 7 - low, 12); }
int accidentalAt(int fifth) { return floorDiv(fifth + 1, 7); }
int letterAt(int fifth) { return kLetter[static_cast<size_t>(mod(fifth + 1, 7))]; }
}  // namespace

int signatureOn(int step, int fifths) {
  const int letter = mod(step, 7);
  for (int f = fifths - 1; f <= fifths + 5; ++f)
    if (letterAt(f) == letter) return accidentalAt(f);
  return 0;
}

int pitchOf(int step, int accidental) {
  return std::clamp((floorDiv(step, 7) + 1) * 12 + kSemitone[static_cast<size_t>(mod(step, 7))] + accidental, 0, 127);
}

namespace {
struct Named {
  int fifth;
  bool byChord;  // (outside the key: named from the chord's root)
};
// The root as the chord's name has it: flats Db Ab Eb Bb F .., sharps .. B F# C# G# D#.
int rootOf(const ChordNames& chord) { return fifthIn(mod(chord.root, 12), chord.flat ? -6 : -1); }
Named nameIn(int pc, int fifths, const ChordNames& chord) {
  int f = fifthIn(pc, fifths - 3);
  const bool inKey = f >= fifths - 1 && f <= fifths + 5;
  if (!inKey && chord.root >= 0 && ((chord.tones >> pc) & 1u)) {
    const int g = fifthIn(pc, rootOf(chord) - 6);
    if (std::abs(accidentalAt(g)) <= 2) return {g, true};
  }
  return {f, false};
}
Written at(int pitch, int fifth) {
  const int acc = accidentalAt(fifth), letter = letterAt(fifth);
  return Written{(floorDiv(pitch - acc, 12) - 1) * 7 + letter, acc};
}
// How far a chord moves on the line of fifths: with the key, or to the root's other name where no symbol has that one.
int chordShift(const ChordNames& chord, int shift) {
  const int root = rootOf(chord) + shift;
  return root > 10 ? shift - 12 : root < -6 ? shift + 12 : shift;
}
}  // namespace

Written spell(int pitch, int fifths, const ChordNames& chord) {
  pitch = std::clamp(pitch, 0, 127);
  return at(pitch, nameIn(pitch % 12, std::clamp(fifths, -7, 7), chord).fifth);
}

ChordNames transposed(ChordNames chord, int from, int by, int to) {
  if (mod(by, 12) == 0 || chord.root < 0) return chord;
  const int root = rootOf(chord) + chordShift(chord, to - from);
  uint16_t tones = 0;
  for (int pc = 0; pc < 12; ++pc)
    if ((chord.tones >> pc) & 1u) tones = static_cast<uint16_t>(tones | (1u << mod(pc + by, 12)));
  return {mod(chord.root + by, 12), root < -1 || (root <= 5 && chord.flat), tones};
}

Written spellTransposed(int written, int from, const ChordNames& chord, int by, int to) {
  written = std::clamp(written, 0, 127);
  if (mod(by, 12) == 0) return spell(written, to, chord);
  const Named n = nameIn(mod(written - by, 12), std::clamp(from, -7, 7), chord);
  int f = n.fifth + (n.byChord ? chordShift(chord, to - from) : to - from);
  if (std::abs(accidentalAt(f)) > 1 && f != nameIn(written % 12, to, transposed(chord, from, by, to)).fifth) f += f > 0 ? -12 : 12;
  return at(written, f);
}

namespace {
int fifthOf(int letter, int accidental) {
  int f = -1;
  while (letterAt(f) != letter) ++f;
  return f + accidental * 7;
}
}  // namespace

Written spellAs(int written, int letter, int accidental, int from, int by, int to) {
  int f = fifthOf(mod(letter, 7), accidental) + (mod(by, 12) == 0 ? 0 : to - from);
  if (std::abs(accidentalAt(f)) > 2) f += f > 0 ? -12 : 12;
  return at(std::clamp(written, 0, 127), f);
}

bool soundingName(const Written& w, int from, int by, int to, int& letter, int& accidental) {
  const int f = fifthOf(mod(w.step, 7), w.accidental) - (mod(by, 12) == 0 ? 0 : to - from);
  letter = letterAt(f), accidental = accidentalAt(f);
  return std::abs(accidental) <= 2;
}

int BarAccidentals::draw(const Written& w, bool tiedFromBefore) {
  if (tiedFromBefore) return kNoAccidental;
  const auto it = now_.find(w.step);
  if (w.accidental == (it != now_.end() ? it->second : signatureOn(w.step, fifths_))) return kNoAccidental;
  now_[w.step] = w.accidental;
  return w.accidental;
}

}  // namespace gl::notation
