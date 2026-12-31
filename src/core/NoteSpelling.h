// Gridline — K-657: how a person chose a note to be written (Note::writtenAs), "Db" and not "C#". For reading only: it never
// changes the sound. A letter with its signs is a pitch class, and it counts only while the note has that one: an octave up
// a Db is still a Db, any other move makes it an ordinary note.
#pragma once
#include <string>
#include <string_view>
#include "Types.h"

namespace gl::spelling {

struct Name {
  int letter = 0;      // C D E F G A B = 0..6
  int accidental = 0;  // -2 (double flat) .. 2 (double sharp)
};

constexpr int kSemitones[7] = {0, 2, 4, 5, 7, 9, 11};

// What Note::writtenAs holds: 0 for none, else 1..35.
constexpr uint8_t code(Name n) {
  return n.letter < 0 || n.letter > 6 || n.accidental < -2 || n.accidental > 2 ? uint8_t{0} : static_cast<uint8_t>(1 + n.letter * 5 + n.accidental + 2);
}
constexpr bool valid(uint8_t c) { return c >= 1 && c <= 35; }
constexpr Name name(uint8_t c) { return valid(c) ? Name{(c - 1) / 5, (c - 1) % 5 - 2} : Name{}; }
constexpr int pitchClass(uint8_t c) { return (kSemitones[name(c).letter] + name(c).accidental + 12) % 12; }

// Whether it counts for a note of this pitch.
constexpr bool counts(uint8_t c, int pitch) { return valid(c) && pitch >= 0 && pitch % 12 == pitchClass(c); }
inline bool counts(const Note& n) { return counts(n.writtenAs, n.pitch); }

// "Db", "F##" and back (0: no such name).
inline std::string text(uint8_t c) {
  if (!valid(c)) return {};
  const Name n = name(c);
  return std::string(1, "CDEFGAB"[n.letter]) + (n.accidental < 0 ? std::string(static_cast<size_t>(-n.accidental), 'b') : std::string(static_cast<size_t>(n.accidental), '#'));
}
inline uint8_t parse(std::string_view s) {
  if (s.empty() || s.size() > 3) return 0;
  const size_t letter = std::string_view("CDEFGAB").find(s[0]);
  if (letter == std::string_view::npos) return 0;
  for (size_t i = 1; i < s.size(); ++i)
    if ((s[i] != '#' && s[i] != 'b') || s[i] != s[1]) return 0;
  const int signs = static_cast<int>(s.size()) - 1;
  return code({static_cast<int>(letter), signs == 0 ? 0 : s[1] == '#' ? signs : -signs});
}

}  // namespace gl::spelling
