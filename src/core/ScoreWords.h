// Gridline — K-560: the words under the notes of a written page (no drawing code).
//
// A note carries its word (Types.h NoteWord; "-" holds the word before it). Here: which words stand under a channel's
// staves and what goes on after each, and the places one goes to while typing them, from note to note.
#pragma once
#include <string>
#include <vector>
#include "Engrave.h"

namespace gl::notation {

// A moment of a channel's staves where notes begin.
struct WordPlace {
  Tick at = 0;                 // as written
  unsigned staves = 0;         // the staves they are on: bit 0 the channel's first
  std::vector<size_t> notes;   // their places in the list, high to low; all of them have the moment's word
  std::vector<size_t> on;      // and the staff of each
  NoteWord word;               // the first of theirs that is not empty
  bool muted = false;          // all of them
  bool holds() const { return word.text == "-"; }
};
// The moments of `count` staves from `first` on, in time order. `notes`: what the heads' numbers less `offset` are places in.
// A tied note is at its first head only; slide notes are left out.
std::vector<WordPlace> wordPlaces(const Page& page, size_t first, size_t count, const std::vector<Note>& notes, size_t offset = 0);

// The place before or after `at` on a staff of the channel; -1: none.
int wordPlaceNext(const std::vector<WordPlace>& places, Tick at, size_t staff, int by);

struct WordMark {
  size_t place = 0;
  std::string text;
  enum class After : uint8_t { None, Hyphen, Line } after = After::None;  // hyphens to the next word; a line under the notes it is held over
  int to = -1;  // the place that word, or the last held note, is at; -1: a hyphen with no word after it
};
std::vector<WordMark> wordMarks(const std::vector<WordPlace>& places);

// Gives a moment's notes this word. `goesOn`: it is a syllable, the word goes on in the next one.
void setWord(std::vector<Note>& notes, const WordPlace& place, const std::string& text, bool goesOn);

}  // namespace gl::notation
