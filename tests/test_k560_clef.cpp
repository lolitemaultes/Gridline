// Gridline — K-560 S9: the clef chosen for a channel in the Score is kept in the project.
#include "Check.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Project.h"
#include "core/SmoothScore.h"

using namespace gl;

int main() {
  Song made = makeEmptySong(), s;
  if (made.channels.empty()) made.channels.emplace_back().id = made.nextId++;
  std::string err;
  expect(songFromJson(songToJson(made), s, &err), "a song to start from, as it is once loaded");
  Channel& c = s.channels.front();
  const std::string plain = jsonCompact(songToJson(s));
  expect(c.scoreClef == -1 && plain.find("\"clef\"") == std::string::npos, "automatic at first, and nothing about it in the file");
  for (int i = 0; i < 6; ++i) {
    c.scoreClef = i;
    Song back;
    expect(songFromJson(songToJson(s), back, &err) && back.channels.front().scoreClef == i && back == s, ("clef " + std::to_string(i) + " is saved and read").c_str());
  }
  c.scoreClef = static_cast<int>(gl::smoothscore::ClefMode::Alto);
  Json json = songToJson(s);
  expect(jsonCompact(json).find("\"clef\":\"alto\"") != std::string::npos, "written by its name");
  json.object["channels"].array[0].object["score"].object["clef"] = Json::makeString("of a later version");
  Song later;
  expect(songFromJson(json, later, &err) && later.channels.front().scoreClef == -1, "an unknown clef is automatic");
  json.object["channels"].array[0].object["score"] = Json::makeString("not an object");
  expect(songFromJson(json, later, &err) && later.channels.front().scoreClef == -1, "and so is one that is no clef at all");
  c.scoreClef = -1;
  expect(jsonCompact(songToJson(s)) == plain, "automatic again: the file as before");
  for (int by : {2, -12, 21}) {
    c.scoreWritten = by;
    Song back;
    expect(songFromJson(songToJson(s), back, &err) && back.channels.front().scoreWritten == by && back.channels.front().scoreClef == -1 && back == s, "a transposed part is saved and read");
  }
  json = songToJson(s);
  json.object["channels"].array[0].object["score"].object["written"] = Json::makeNumber(1e9);
  expect(songFromJson(json, later, &err) && later.channels.front().scoreWritten == 36, "within reason");
  c.scoreWritten = 0;
  expect(jsonCompact(songToJson(s)) == plain, "as it sounds: the file as before");

  Document d(s);
  const ObjectId id = d.song().channels.front().id;
  d.editChannel(id, "choose the clef", [](Channel& ch) { ch.scoreClef = 4; });
  expect(d.song().channel(id)->scoreClef == 4, "chosen");
  d.undo();
  expect(d.song().channel(id)->scoreClef == -1, "undone");
  return finish();
}
