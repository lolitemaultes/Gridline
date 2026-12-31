// What a project uses that an older Gridline would drop: named in the file only when it is there, and a name this Gridline
// does not know is told, kept through a recovery copy and never taken for a part it has (src/core/SongParts.h).
#include <string>
#include "../Check.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/core/SongParts.h"

using namespace gl;

int main() {
  Song plain = makeEmptySong();
  Channel c;
  c.id = plain.allocateId();
  plain.channels.push_back(c);
  plain.patterns.back().notes[c.id].push_back(Note(0, 96, 60, 100));
  const std::string text = projectToText(plain);
  expect(text.find("\"uses\"") == std::string::npos, "a project that uses nothing of it says nothing");
  Song words = plain, back;
  std::string err;
  words.patterns.back().notes[c.id][0].word.text = "low";
  const std::string with = projectToText(words);
  expect(with.find("\"uses\"") != std::string::npos && with.find("Words on notes") != std::string::npos, "a word on a note is named");
  expect(loadProjectText(with, "a.gridline", back, &err) && back.unknownParts.empty(), "this Gridline knows it: nothing to tell");
  words.patterns.back().notes[c.id][0].word = {};
  expect(projectToText(words) == text, "the word taken away: the same file as before, to the byte");
  // The same project from a Gridline to come.
  Json j = songToJson(plain);
  Song same;
  expect(songFromJson(j, same, &err), "(the plain one reads back)");
  const std::string list = R"({"uses": [{"part": "noteWords", "name": "Words on notes"}, {"part": "later", "name": "Something\nnew"}, {"part": "later", "name": "twice"},
    {"part": "bare"}, {"name": "no key"}, 7, {"part": "long", "name": "01234567890123456789012345678901234567890123456789012345678é and on"}]})";
  Json extra;
  size_t pos = 0;
  expect(jsonParse(list, extra, &pos), "(the list reads)");
  j.object["uses"] = *extra.find("uses");
  Song later;
  expect(songFromJson(j, later, &err), "a project with parts from a later Gridline opens");
  expect(songparts::names(later) == "Somethingnew, bare, 01234567890123456789012345678901234567890123456789012345678", "and tells their names, each once, as one line");
  expect(loadProjectText(projectToText(later), "copy.gridline", back, &err) && back.unknownParts == later.unknownParts, "a recovery copy still tells them");
  later.unknownParts.clear();
  expect(projectToText(later) == projectToText(same), "saved under a new name it is a plain project");
  j.object["uses"] = Json::makeString("odd");
  expect(songFromJson(j, later, &err) && later.unknownParts.empty(), "something else in its place is nothing");
  return finish();
}
