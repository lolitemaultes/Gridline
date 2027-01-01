// Gridline - K-603: words on notes, for an instrument that sings. A line of text becomes one syllable for each note, a note's
// word becomes the sounds it is sung with, and both survive the edits notes go through. Not for the audio thread.
#pragma once
#include <string>
#include <vector>
#include "SpeechFront.h"
#include "Types.h"

namespace gl::singing {

inline constexpr const char* kVoiceType = "gl.voice";  // the instrument that sings (packs/voice)
inline constexpr const char* kHold = "-";  // a note with this word holds the vowel of the one before

using OwnWords = std::vector<OwnWord>;
inline constexpr size_t kMaxOwnWords = 4096;
inline constexpr size_t kMaxText = 256;  // bytes of one note's word and of its sounds

const OwnWord* findOwn(const OwnWords& own, const std::string& word);
// Remembers a correction (an entry with neither a split nor sounds is taken out).
void remember(OwnWords& own, OwnWord w);
std::string plainWord(const std::string& text);  // "Low," is "low"

// A line, a verse or a whole song as pieces, one for each note. Words are split by syllable; a "-" inside a word splits it just
// there ("riv-er"); a "-" alone holds. Line breaks count as spaces.
std::vector<NoteWord> pieces(const std::string& line, const OwnWords& own = {});
// The other way round: the pieces as a line to edit ("the ri-ver runs low").
std::string lineOf(const std::vector<NoteWord>& words);

struct Spread {
  size_t notes = 0;     // starts that got a word (notes that start together sing the same one)
  size_t left = 0;      // pieces for which there was no note
  std::string rest;     // those, as a line
};
// Gives the notes in `which` (indices; in order of their start) their words. Notes left over keep what they had.
Spread spread(std::vector<Note>& notes, const std::vector<size_t>& which, const std::string& line, const OwnWords& own = {});

// What one note sings.
struct Sung {
  std::vector<speech::front::Sound> onset;    // consonants before its vowel
  std::vector<speech::front::Sound> body;     // its vowel; more syllables than notes: the whole rest of the word, up to the last vowel
  std::vector<speech::front::Sound> coda;     // consonants after it
  bool holds = false;                         // goes on with the vowel of the note before
  bool wordStart = false;
};
// The sounds of a run of notes that follow each other in one voice. A note without a word sings "ah" after silence and holds
// after a note with one.
std::vector<Sung> pronounce(const std::vector<NoteWord>& words, const OwnWords& own = {});
// The sounds as they are written below a note ("r ih"), and as they are typed back in ("R IH1").
std::string shown(const Sung& s);

// One note's word as somebody typed it: trimmed, on one line, at most kMaxText bytes. Another text than before is said as it is
// written (sounds made by hand go); the word goes on in the next note as it did, unless there is no word left to go on.
void setText(NoteWord& w, const std::string& text);

// Edits. After a cut the first part keeps the word and what follows holds; two notes made one sing both words.
void afterCut(NoteWord& right);
NoteWord glued(const NoteWord& a, const NoteWord& b);

}  // namespace gl::singing
