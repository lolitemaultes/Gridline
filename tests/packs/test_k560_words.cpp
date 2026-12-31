// K-560: the words under the notes of the Score: which stand there, what goes on after each, and the way from note to note.
#include <string>
#include <vector>

#include "../Check.h"
#include "../../src/core/ScoreWords.h"

using namespace gl;
using namespace gl::notation;

namespace {

constexpr int kPpq = 96;
Note note(Tick at, Tick len, int pitch, const char* word = "", bool goesOn = false) {
  Note n(at, len, pitch, 100);
  n.word.text = word, n.word.goesOn = goesOn;
  return n;
}
Page pageOf(const std::vector<Note>& notes, bool grand = false) {
  Layout l;
  l.staves = grand ? std::vector<Clef>{Clef::Treble, Clef::Bass} : std::vector<Clef>{Clef::Treble};
  return engrave(notes, Meter{4, 4}, kPpq, kPpq * 8, l);
}
std::string marks(const std::vector<Note>& notes) {
  std::string s;
  const auto places = wordPlaces(pageOf(notes), 0, 1, notes);
  for (const WordMark& m : wordMarks(places)) {
    s += (s.empty() ? "" : " ") + m.text;
    if (m.after != WordMark::After::None) s += (m.after == WordMark::After::Hyphen ? "-" : "_") + (m.to < 0 ? std::string("?") : std::to_string(places[static_cast<size_t>(m.to)].at / kPpq));
  }
  return s;
}

void testMarks() {
  expect(marks({note(0, 96, 67), note(96, 96, 69)}).empty(), "no words: nothing stands there");
  expect(marks({note(0, 96, 67, "In"), note(96, 96, 69, "the")}) == "In the", "words");
  expect(marks({note(0, 96, 67, "ri", true), note(96, 96, 69, "ver")}) == "ri-1 ver", "a hyphen to the next syllable");
  expect(marks({note(0, 96, 67, "gold"), note(96, 96, 69, "-"), note(192, 96, 71, "-"), note(288, 96, 72, "Be")}) == "gold_2 Be", "a line to the last note it is held over");
  expect(marks({note(0, 96, 67, "ri", true), note(96, 96, 69, "-"), note(192, 96, 71, "ver")}) == "ri-2 ver", "held inside a word: hyphens go on");
  expect(marks({note(0, 96, 67, "ri", true), note(96, 96, 69)}) == "ri-?", "a syllable with nothing after it");
  expect(marks({note(0, 96, 67, "-"), note(96, 96, 69, "me")}) == "me", "held with no word before it: nothing");
  expect(marks({note(0, 96, 67, "a"), note(96, 96, 69), note(192, 96, 71, "-")}) == "a", "a note without a word ends the line");
}

void testPlaces() {
  std::vector<Note> chord = {note(0, 96, 60, "low"), note(0, 96, 67), note(0, 96, 64, "mid"), note(96, 96, 65)};
  auto p = wordPlaces(pageOf(chord), 0, 1, chord);
  expect(p.size() == 2 && p[0].notes == std::vector<size_t>({1, 2, 0}) && p[0].word.text == "mid", "a chord shows the first word from the top");
  setWord(chord, p[0], "one", true);
  expect(chord[0].word.text == "one" && chord[1].word.text == "one" && chord[2].word.text == "one" && chord[1].word.goesOn && chord[3].word.empty(), "and all its notes get the word");
  setWord(chord, p[0], "", true);
  expect(chord[0].word == NoteWord() && chord[1].word == NoteWord(), "an empty one takes it away");
  setWord(chord, p[0], "-", true);
  expect(chord[0].word.text == "-" && !chord[0].word.goesOn, "a held note is no syllable");

  const std::vector<Note> tied = {note(288, 192, 67, "long"), note(480, 96, 69, "note")};  // (over the bar line)
  p = wordPlaces(pageOf(tied), 0, 1, tied);
  expect(p.size() == 2 && p[0].at == 288 && p[1].at == 480, "a tied note has one place, at its start");

  std::vector<Note> muted = {note(0, 96, 67, "a"), note(0, 96, 64), note(96, 96, 67, "b")};
  muted[0].muted = true, muted[2].muted = true;
  p = wordPlaces(pageOf(muted), 0, 1, muted);
  expect(p.size() == 2 && !p[0].muted && p[1].muted, "muted when all its notes are");

  std::vector<Note> slide = {note(0, 96, 67, "a"), note(96, 96, 69, "b")};
  slide[1].slide = true;
  p = wordPlaces(pageOf(slide), 0, 1, slide);
  expect(p.size() == 1, "a slide note has none");

  const std::vector<Note> loose = {note(0, 90, 60), note(3, 90, 67, "hey"), note(97, 90, 65)};  // (played, not on the grid)
  p = wordPlaces(pageOf(loose), 0, 1, loose);
  expect(p.size() == 2 && p[0].notes.size() == 2 && p[0].word.text == "hey", "a chord played a little apart is one place");
}

void testWay() {
  // The upper staff at 0, 1 and 3, the lower one at 0, 2 and 3.
  const std::vector<Note> two = {note(0, 96, 72), note(96, 192, 74), note(288, 96, 76), note(0, 192, 48), note(192, 96, 50), note(288, 96, 52)};
  const auto p = wordPlaces(pageOf(two, true), 0, 2, two);
  expect(p.size() == 4 && p[0].staves == 3 && p[1].staves == 1 && p[2].staves == 2, "two staves: one row of places");
  expect(p[0].notes == std::vector<size_t>({0, 3}) && p[0].on == std::vector<size_t>({0, 1}), "and the staff each note is on");
  expect(wordPlaceNext(p, 96, 0, 1) == 3 && wordPlaceNext(p, 0, 1, 1) == 2, "the way goes along the staff one is on");
  expect(wordPlaceNext(p, 288, 0, -1) == 1 && wordPlaceNext(p, 192, 1, -1) == 0, "and back");
  expect(wordPlaceNext(p, 288, 0, 1) == -1 && wordPlaceNext(p, 0, 0, -1) == -1, "to its ends");
  // A second channel's staves on the same page: heads numbered from an offset, notes from 0.
  Page page = pageOf(two, true);
  for (auto& st : page.staves)
    for (auto& b : st.bars)
      for (auto& e : b.events)
        for (auto& h : e.heads) h.note += 1000;
  const auto q = wordPlaces(page, 0, 2, two, 1000);
  expect(q.size() == 4 && q[1].notes == p[1].notes && wordPlaces(page, 0, 2, two).empty(), "another channel's");
}

}  // namespace

int main() {
  testMarks();
  testPlaces();
  testWay();
  return finish();
}
