// Gridline — K-102: chord symbols as lead sheets write them ("C", "Cm7", "F#maj9/A", "Bb7(b9)",
// "Gsus4", "Dadd9", "Bdim7", "Eaug", "Am7b5", "C6/9", "G7alt", "C5", "E7(#9)"), parsed into a
// structured spelling and written back in one canonical form.
//
// The spelling is what the song's chord track stores (core/Harmony.h): a root, a quality (triad,
// sixth or seventh, highest natural extension), alterations, added and left-out notes and a bass.
// format(parse(text)) is the canonical text; parse(format(s)) == normalized(s) for every spelling.
// Original grammar and tables (no chord library from another product).
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gl::harmony {

enum class Triad : uint8_t { Major = 0, Minor, Diminished, Augmented, Sus2, Sus4, Power, Count };
enum class Seventh : uint8_t {
  None = 0,
  Sixth,       // 6 (with top 9: 6/9)
  Minor7,      // b7 ("7", "m7", half-diminished "m7b5")
  Major7,      // 7 ("maj7", "mMaj7")
  Diminished,  // bb7 ("dim7"; only on a diminished triad)
  Count
};

// Alterations (bit flags of ChordSpell::alter).
enum Alter : uint16_t { kFlat5 = 1, kSharp5 = 2, kFlat9 = 4, kSharp9 = 8, kSharp11 = 16, kFlat13 = 32 };
inline constexpr uint16_t kAltered = kFlat5 | kSharp5 | kFlat9 | kSharp9;  // "alt"
// Added notes (bit flags of ChordSpell::add).
enum Add : uint16_t { kAdd2 = 1, kAdd4 = 2, kAdd9 = 4, kAdd11 = 8, kAdd13 = 16 };
// Left-out notes (bit flags of ChordSpell::omit).
enum Omit : uint8_t { kNo3 = 1, kNo5 = 2 };

struct ChordSpell {
  int root = 0;  // pitch class 0..11 (C = 0)
  Triad triad = Triad::Major;
  Seventh seventh = Seventh::None;
  int top = 0;  // highest natural extension stacked on the seventh: 0, 9, 11 or 13 (Sixth: 0 or 9)
  uint16_t alter = 0;
  uint16_t add = 0;
  uint8_t omit = 0;
  int bass = -1;      // pitch class of a slash bass, -1 = the root
  bool flat = false;  // spell the root and bass with flats ("Bb", "Eb/Gb") instead of sharps
  bool operator==(const ChordSpell& o) const {
    return root == o.root && triad == o.triad && seventh == o.seventh && top == o.top && alter == o.alter && add == o.add &&
           omit == o.omit && bass == o.bass && flat == o.flat;
  }
  bool operator!=(const ChordSpell& o) const { return !(*this == o); }
};

// The one form of a spelling that means the same chord (pitch classes in range, a bass equal to the
// root dropped, redundant or contradicting parts folded: "9(b9)" -> "7(b9)", dim + 6 -> dim7, ...).
ChordSpell normalized(ChordSpell s);

// Parses a chord symbol (leading / trailing spaces allowed). False (out unchanged) for anything that
// is not a complete chord symbol. Accepts the usual alternatives: "maj"/"M"/"Δ"/"^" (major seventh),
// "m"/"min"/"mi"/"-" (minor), "dim"/"°"/"o", "ø" (half-diminished), "aug"/"+", "sus" (= sus4),
// "add2..add13", "no3"/"omit5", "+5"/"-9" for #5/b9, "6/9", "(b9,#11)", "alt", "♭"/"♯", "/E" (bass).
bool parse(std::string_view text, ChordSpell& out);
// Canonical text: root, quality, "(alterations)", additions, omissions, "/bass" ("Bb7(b9)", "F#maj9/A").
std::string format(const ChordSpell& s);
// The quality part alone ("", "m7", "maj9", "7sus4", "m7b5", "dim7", "69", "5"), and the extension
// tokens ("b9", "#11", "add9", "no3"), as the project file stores them.
std::string qualityText(const ChordSpell& s);
std::vector<std::string> extensionTokens(const ChordSpell& s);
// Builds a spelling from the stored parts (root, quality text, tokens, bass); false when the quality
// or a token is unknown.
bool fromParts(int root, std::string_view quality, const std::vector<std::string>& tokens, int bass, bool flat, ChordSpell& out);

// Semitones above the root (0 first, ascending, up to 21 for a 13th), the slash bass not included.
std::vector<int> tones(const ChordSpell& s);
// The pitch classes the chord sounds (relative to C), bass included.
std::array<bool, 12> pitchClasses(const ChordSpell& s);
// Note names: "C", "C#" / "Db".
std::string noteName(int pitchClass, bool flat);
// Parses a note name at the start of `text` ("F#", "Bb", "E♭", "cb"); returns the characters used
// (0 = none) and the pitch class.
size_t parseNote(std::string_view text, int& pitchClass, bool* flat = nullptr);

}  // namespace gl::harmony
