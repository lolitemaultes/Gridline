// Gridline — K-560 S3: pitch spelling (core/NotationSpell.h).
//  1. every signature: its scale is written on seven letters with no accidental drawn;  2. known places, E# and Cb too;
//  6. a transposed part: letter and sign move together.
//  3. every pitch in every key and under chords sounds as written;  4. chords;  5. accidentals through a bar.
#include <cstdio>
#include <set>
#include <string>
#include "Check.h"
#include "core/NotationSpell.h"

using namespace gl::notation;

namespace {
std::string name(const Written& w) {
  static const char* const acc[] = {"bb", "b", "", "#", "##"};
  return std::string(1, "CDEFGAB"[w.step % 7]) + acc[w.accidental + 2] + std::to_string(w.step / 7);
}
void is(int pitch, int fifths, const char* want, const char* what, const ChordNames& c = {}) {
  const std::string got = name(spell(pitch, fifths, c));
  if (got != want) std::printf("#   got %s, want %s\n", got.c_str(), want);
  expect(got == want, what);
}
// The note that sounds as `pitch` in the key `from`, in a part written `by` semitones higher.
void moves(int pitch, int from, int by, int to, const char* want, const char* what, const ChordNames& c = {}) {
  const std::string got = name(spellTransposed(pitch + by, from, c, by, to));
  if (got != want) std::printf("#   got %s, want %s\n", got.c_str(), want);
  expect(got == want, what);
}
constexpr ChordNames kB7{11, false, (1u << 11) | (1u << 3) | (1u << 6) | (1u << 9)};
}  // namespace

int main() {
  bool letters = true, sounds = true;
  for (int k = -7; k <= 7; ++k) {
    std::set<int> steps;
    BarAccidentals bar(k);
    const int tonic = 60 + ((k * 7) % 12 + 12) % 12;
    for (int st : {0, 2, 4, 5, 7, 9, 11}) {
      const Written w = spell(tonic + st, k);
      steps.insert(w.step % 7);
      letters = letters && bar.draw(w, false) == kNoAccidental;
    }
    letters = letters && steps.size() == 7;
    for (int p = 0; p < 128; ++p) {
      const Written w = spell(p, k);
      sounds = sounds && (w.step < 0 || pitchOf(w.step, w.accidental) == p) && w.accidental >= -2 && w.accidental <= 2;
      for (int r = 0; r < 12; ++r)
        for (bool flat : {false, true}) {
          const Written c = spell(p, k, ChordNames{r, flat, 0xFFF});
          sounds = sounds && (c.step < 0 || pitchOf(c.step, c.accidental) == p) && c.accidental >= -2 && c.accidental <= 2;
        }
    }
  }
  expect(letters, "1: every signature writes its scale on seven letters without accidentals");
  expect(sounds, "3: every pitch, key and chord: the written note is the pitch");
  is(60, 0, "C4", "2: middle C is C4");
  is(66, 0, "F#4", "2: C major: F#");
  is(70, 0, "Bb4", "2: C major: Bb, not A#");
  is(68, 0, "G#4", "2: A minor's leading note: G#");
  is(65, 6, "E#4", "2: F# major: E#, not F");
  is(71, -6, "Cb5", "2: Gb major: Cb, an octave up by name");
  is(60, 7, "B#3", "2: C# major: B#, an octave down by name");
  is(63, -3, "Eb4", "2: Eb major: Eb");
  is(63, 3, "D#4", "2: A major: D#");
  is(68, 0, "Ab4", "4: over F minor in C: Ab", ChordNames{5, true, (1u << 5) | (1u << 8) | 1u});
  is(68, 0, "G#4", "4: over E in C: G#", ChordNames{4, false, (1u << 4) | (1u << 8) | (1u << 11)});
  is(66, 0, "Gb4", "4: over Cm7b5 in C: Gb", ChordNames{0, true, 1u | (1u << 3) | (1u << 6) | (1u << 10)});
  is(64, 0, "E4", "4: a note of the key keeps its name under a chord", ChordNames{1, true, 0xFFF});
  BarAccidentals b(0);
  const Written fs = spell(66, 0), f = spell(65, 0), fsHigh = spell(78, 0);
  expect(b.draw(fs, false) == 1 && b.draw(fs, false) == kNoAccidental, "5: F# is marked once in a bar");
  expect(b.draw(f, false) == 0 && b.draw(f, false) == kNoAccidental, "5: then F needs a natural, once");
  expect(b.draw(fsHigh, false) == 1, "5: another octave has its own");
  BarAccidentals next(0);
  expect(next.draw(fs, true) == kNoAccidental && next.draw(fs, false) == 1, "5: tied over the bar line it is not marked again; the next one is");
  // 6. from D Phrygian dominant (2 flats) to E Phrygian dominant (none), a clarinet
  const ChordNames cs7 = transposed(kB7, -2, 2, 0);
  expect(cs7.root == 1 && !cs7.flat && cs7.tones == ((1u << 1) | (1u << 5) | (1u << 8) | (1u << 11)), "6: B7 a tone higher is C#7");
  moves(59, -2, 2, 0, "C#4", "6: B a tone higher is C#");
  moves(61, 2, 2, 4, "D#4", "6: C# a tone higher is D#");
  moves(61, 0, 2, 2, "D#4", "6: C# in C major too");
  moves(63, 0, 2, 2, "E#4", "6: over B7, D# a tone higher is E#, C#7's third", kB7);
  moves(63, -2, 2, 0, "F4", "6: where the song's own part has Eb (its key has it), F", kB7);
  moves(66, -2, 2, 0, "G#4", "6: and F# is G#", kB7);
  moves(66, 3, 2, 5, "G#4", "6: F# in A major a tone higher");
  moves(65, 3, 2, 5, "F##4", "6: F# minor's leading note E# is F## in G# minor");
  moves(65, 0, 9, 3, "D5", "6: F for an alto saxophone");
  moves(63, -3, 9, 0, "C5", "6: Eb for an alto saxophone");
  moves(59, 5, 2, -5, "Db4", "6: B in B major, for a part in Db: Db");
  const ChordNames as7{10, false, (1u << 10) | (1u << 2) | (1u << 5) | (1u << 8)};
  const ChordNames c7 = transposed(as7, 0, 2, 2);
  expect(c7.root == 0, "6: A#7 a tone higher is C7: no symbol has B#");
  moves(58, 0, 2, 2, "C4", "6: Bb a tone higher is C");
  moves(62, -4, 2, -2, "E4", "6: and that chord's notes are C7's", as7);
  const int keys[12] = {0, -5, 2, -3, 4, -1, 6, 1, -4, 3, -2, 5};
  bool heard = true, interval = true, single = true;
  for (int root = 0; root < 12; ++root)
    for (int by : {2, 7, 9, 14, 21, -5}) {
      const int from = keys[root], to = keys[((root + by) % 12 + 12) % 12];
      for (int p = 21; p < 100; ++p)
        for (int r = -1; r < 12; ++r)
          for (bool flat : {false, true}) {
            const ChordNames c{r, flat, 0x891};
            const Written w = spellTransposed(p + by, from, c, by, to), plain = spell(p, from, c);
            heard = heard && pitchOf(w.step, w.accidental) == p + by;
            single = single && (std::abs(w.accidental) < 2 || w == spell(p + by, to, transposed(c, from, by, to)));
            // the same letters apart as the keys' own tonics, unless the key or the name had to change
            if (to - from == 2 && by == 2 && r < 0 && w.accidental < 2) interval = interval && w.step - plain.step == 1;
          }
    }
  expect(heard, "6: every pitch, key and chord: the written note is the pitch asked for");
  expect(single, "6: two signs only where the part's own key or chord writes them");
  expect(interval, "6: a tone higher is always the next letter");
  return finish();
}
